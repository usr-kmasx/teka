#include "catalog.h"
#include "commands.h"
#include "appimage.h"
#include "shortcut.h"
#include "appearance.h"
#include <gtk/gtk.h>
#include <gdk/x11/gdkx.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <stdio.h>
#include <locale.h>

#define TEKA_ICON "local.teka.Launcher"

static const char *const session_variables[] = {
    "DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE",
};

typedef struct {
    GtkWindow *window;
    GtkEntry *entry;
    GtkImage *logo;
    GtkCssProvider *css;
    char *appearance;
    gboolean resident;
    GtkListBox *list;
    GtkScrolledWindow *scroll;
    GtkLabel *message;
    GPtrArray *catalog;
    GStrv appimages;
    GCancellable *appimage_scan;
    GCancellable *media_request;
    guint query_generation;
    guint media_generation;
    GAppInfoMonitor *monitor;
    gulong monitor_signal;
    gboolean dirty;
    gboolean default_renderer;
    gboolean software_graphics;
    char *launch_environment[G_N_ELEMENTS(session_variables)];
} Launcher;

static const char style[] =
    "window.teka { background: transparent; box-shadow: none; }"
    ".panel { background: linear-gradient(to bottom, @teka_panel_top,"
    " @teka_panel_middle 56%, @teka_panel_bottom); color: #f4f5f8;"
    " border: 1px solid rgba(255,255,255,0.18); border-radius: 20px;"
    " box-shadow: 0 8px 18px rgba(0,0,0,0.42); }"
    ".query-bar { padding: 13px 19px; border-bottom: 1px solid rgba(255,255,255,0.12); }"
    ".query-bar image { color: #c3c8d5; }"
    ".query { background: transparent; color: #f4f5f8; border: 0;"
    " box-shadow: none; outline: none; padding: 4px 0; font-size: 22px; }"
    ".query placeholder { color: #b9bfcd; }"
    ".results { background: transparent; color: #f4f5f8; padding: 7px 9px; }"
    ".results row { min-height: 38px; padding: 3px 10px; border-radius: 8px; }"
    ".results row:hover { background: rgba(255,255,255,0.08); }"
    ".results row:selected { background: @teka_accent; color: white; }"
    ".results-scroll > scrollbar.vertical { background: transparent;"
    " border: solid transparent; border-width: 0 0 0 1px; transition: none; }"
    ".results-scroll > scrollbar.vertical > range > trough > slider {"
    " min-width: 3px; min-height: 40px; margin: 2px 0;"
    " border: 1px solid rgba(255,255,255,0.4); border-radius: 10px;"
    " background: rgba(255,255,255,0.4); background-clip: padding-box; transition: none; }"
    ".status { padding: 10px 19px; color: #d0d4df; }";

static void select_first_result(Launcher *launcher)
{
    gtk_list_box_select_row(launcher->list, gtk_list_box_get_row_at_index(launcher->list, 0));
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(launcher->scroll), 0);
}

static void fill_command_results(Launcher *launcher, const char *query)
{
    gsize count;
    const TekaCommand *commands = teka_commands(&count);
    gboolean found = FALSE;

    for (gsize i = 0; i < count; i++) {
        const TekaCommand *command = &commands[i];
        if (!teka_command_matches(command, query))
            continue;

        GtkListBoxRow *row = GTK_LIST_BOX_ROW(gtk_list_box_row_new());
        GtkWidget *content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        GtkWidget *image = gtk_image_new_from_icon_name(command->icon);
        gtk_image_set_pixel_size(GTK_IMAGE(image), 24);
        gtk_box_append(GTK_BOX(content), image);
        gtk_box_append(GTK_BOX(content), gtk_label_new(command->name));
        gtk_list_box_row_set_child(row, content);
        g_object_set_data(G_OBJECT(row), "teka-command", (gpointer)command);
        gtk_list_box_append(launcher->list, GTK_WIDGET(row));
        found = TRUE;
    }

    gtk_label_set_text(launcher->message, "No commands found");
    gtk_widget_set_visible(GTK_WIDGET(launcher->message), !found);
    select_first_result(launcher);
}

static GtkWidget *create_result_icon(GIcon *icon)
{
    GtkWidget *image = NULL;
    if (G_IS_FILE_ICON(icon)) {
        GFile *file = g_file_icon_get_file(G_FILE_ICON(icon));
        g_autofree char *path = g_file_get_path(file);
        const char *extension = path ? strrchr(path, '.') : NULL;
        if (extension && g_ascii_strcasecmp(extension, ".ico") == 0) {
            // Render Windows shortcut icons as textures instead of asking the icon theme.
            g_autoptr(GdkPixbuf) pixbuf = gdk_pixbuf_new_from_file_at_scale(path, 24, 24, TRUE, NULL);
            if (pixbuf) {
                g_autoptr(GBytes) pixels = gdk_pixbuf_read_pixel_bytes(pixbuf);
                GdkMemoryFormat format = gdk_pixbuf_get_has_alpha(pixbuf)
                    ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8;
                g_autoptr(GdkTexture) texture = gdk_memory_texture_new(
                    gdk_pixbuf_get_width(pixbuf), gdk_pixbuf_get_height(pixbuf), format,
                    pixels, gdk_pixbuf_get_rowstride(pixbuf));
                image = gtk_image_new_from_paintable(GDK_PAINTABLE(texture));
            } else {
                icon = NULL;
            }
        }
    }

    if (!image)
        image = icon ? gtk_image_new_from_gicon(icon)
                     : gtk_image_new_from_icon_name("application-x-executable");
    gtk_image_set_pixel_size(GTK_IMAGE(image), 24);
    return image;
}

static void fill_results(Launcher *launcher)
{
    gtk_list_box_remove_all(launcher->list);
    const char *query = gtk_editable_get_text(GTK_EDITABLE(launcher->entry));
    if (query[0] == '!') {
        g_autofree char *command = g_strdup(query);
        fill_command_results(launcher, g_strchomp(command));
        return;
    }

    if (launcher->dirty || !launcher->catalog) {
        g_clear_pointer(&launcher->catalog, g_ptr_array_unref);
        launcher->catalog = teka_catalog_load(launcher->appimages);
        launcher->dirty = FALSE;
    }

    g_autoptr(GPtrArray) matches = teka_catalog_search(launcher->catalog, query);
    for (guint i = 0; i < matches->len; i++) {
        TekaApp *app = g_ptr_array_index(matches, i);
        GtkListBoxRow *row = GTK_LIST_BOX_ROW(gtk_list_box_row_new());
        GtkWidget *content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        GIcon *icon = app->info ? g_app_info_get_icon(app->info) : NULL;
        gtk_box_append(GTK_BOX(content), create_result_icon(icon));

        GtkWidget *name = gtk_label_new(app->name);
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
        gtk_label_set_xalign(GTK_LABEL(name), 0);
        gtk_widget_set_hexpand(name, TRUE);
        gtk_box_append(GTK_BOX(content), name);
        gtk_list_box_row_set_child(row, content);
        if (app->path) {
            g_autofree char *display_path = g_filename_display_name(app->path);
            gtk_widget_set_tooltip_text(GTK_WIDGET(row), display_path);
        }
        g_object_set_data(G_OBJECT(row), "teka-app", app);
        gtk_list_box_append(launcher->list, GTK_WIDGET(row));
    }

    gtk_label_set_text(launcher->message, launcher->appimage_scan ? "Looking for AppImages…" : "No apps found");
    gtk_widget_set_visible(GTK_WIDGET(launcher->message), matches->len == 0);
    select_first_result(launcher);
}

static void scan_appimages(GTask *task, gpointer source, gpointer task_data,
                           GCancellable *cancellable)
{
    (void)source;
    (void)task_data;
    g_task_return_pointer(task, teka_appimages_scan(cancellable), (GDestroyNotify)g_strfreev);
}

static void appimages_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    Launcher *launcher = data;
    g_auto(GStrv) paths = g_task_propagate_pointer(G_TASK(result), NULL);
    g_clear_object(&launcher->appimage_scan);

    if (!paths)
        return;

    gboolean same = launcher->appimages
        && g_strv_equal((const char * const *)paths, (const char * const *)launcher->appimages);
    if (!same) {
        g_clear_pointer(&launcher->appimages, g_strfreev);
        launcher->appimages = g_steal_pointer(&paths);
        launcher->dirty = TRUE;
    }

    if (!gtk_widget_get_visible(GTK_WIDGET(launcher->window))
        || gtk_editable_get_text(GTK_EDITABLE(launcher->entry))[0] == '!')
        return;
    if (same) {
        if (g_str_equal(gtk_label_get_text(launcher->message), "Looking for AppImages…"))
            gtk_label_set_text(launcher->message, "No apps found");
        return;
    }

    GtkListBoxRow *previous = gtk_list_box_get_selected_row(launcher->list);
    TekaApp *app = previous ? g_object_get_data(G_OBJECT(previous), "teka-app") : NULL;
    g_autofree char *selected_id = app ? g_strdup(teka_app_id(app)) : NULL;
    fill_results(launcher);

    if (selected_id) {
        for (GtkWidget *row = gtk_widget_get_first_child(GTK_WIDGET(launcher->list));
             row; row = gtk_widget_get_next_sibling(row)) {
            TekaApp *candidate = g_object_get_data(G_OBJECT(row), "teka-app");
            if (candidate && g_str_equal(teka_app_id(candidate), selected_id)) {
                gtk_list_box_select_row(launcher->list, GTK_LIST_BOX_ROW(row));
                break;
            }
        }
    }
}

static void catalog_changed(GAppInfoMonitor *monitor, gpointer data)
{
    (void)monitor;
    Launcher *launcher = data;
    launcher->dirty = TRUE;
    if (gtk_widget_get_visible(GTK_WIDGET(launcher->window))
        && gtk_editable_get_text(GTK_EDITABLE(launcher->entry))[0] != '!')
        fill_results(launcher);
}

static void search_changed(GtkEditable *entry, gpointer data)
{
    (void)entry;
    Launcher *launcher = data;
    launcher->query_generation++;
    fill_results(launcher);
}

static void media_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    Launcher *launcher = data;
    g_autoptr(GError) error = NULL;
    gboolean success = teka_media_execute_finish(result, &error);
    g_clear_object(&launcher->media_request);

    if (!gtk_widget_get_visible(GTK_WIDGET(launcher->window))) {
        GtkApplication *app = gtk_window_get_application(launcher->window);
        if (!launcher->resident)
            g_application_quit(G_APPLICATION(app));
        return;
    }
    if (launcher->media_generation != launcher->query_generation)
        return;
    if (success) {
        gtk_widget_set_visible(GTK_WIDGET(launcher->window), FALSE);
    } else {
        const char *message = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)
            ? error->message : "Could not run the command.";
        gtk_label_set_text(launcher->message, message);
        gtk_widget_set_visible(GTK_WIDGET(launcher->message), TRUE);
    }
}

static void focus_entry_end(GtkEntry *entry)
{
    gtk_entry_grab_focus_without_selecting(entry);
    gtk_editable_set_position(GTK_EDITABLE(entry), -1);
}

static void run_media_command(Launcher *launcher, const TekaCommand *command)
{
    int volume = -1;
    if (command->kind == TEKA_COMMAND_VOLUME) {
        GtkEditable *entry = GTK_EDITABLE(launcher->entry);
        const char *query = gtk_editable_get_text(entry);
        volume = teka_command_parse_volume(query);
        if (volume < 0) {
            g_autofree char *text = g_strdup(query);
            if (teka_command_matches(command, g_strchomp(text)) && !strchr(text, ' ')) {
                gtk_editable_set_text(entry, "!volume ");
                focus_entry_end(launcher->entry);
            }
            gtk_label_set_text(launcher->message, "Enter a volume from 0 to 100.");
            gtk_widget_set_visible(GTK_WIDGET(launcher->message), TRUE);
            return;
        }
    }
    if (launcher->media_request)
        return;

    launcher->media_request = g_cancellable_new();
    launcher->media_generation = launcher->query_generation;
    gtk_label_set_text(launcher->message, "Controlling media…");
    gtk_widget_set_visible(GTK_WIDGET(launcher->message), TRUE);
    teka_media_execute_async(command, volume, launcher->media_request, media_ready, launcher);
}

static GdkAppLaunchContext *launch_context(Launcher *launcher)
{
    GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(launcher->window));
    GdkAppLaunchContext *context = gdk_display_get_app_launch_context(display);
    if (launcher->default_renderer)
        g_app_launch_context_unsetenv(G_APP_LAUNCH_CONTEXT(context), "GSK_RENDERER");
    if (launcher->software_graphics)
        g_app_launch_context_unsetenv(G_APP_LAUNCH_CONTEXT(context), "GDK_DISABLE");
    for (gsize i = 0; i < G_N_ELEMENTS(session_variables); i++) {
        if (launcher->launch_environment[i] && *launcher->launch_environment[i])
            g_app_launch_context_setenv(G_APP_LAUNCH_CONTEXT(context),
                                        session_variables[i], launcher->launch_environment[i]);
    }
    return context;
}

static void launch_row(GtkListBox *list, GtkListBoxRow *row, gpointer data)
{
    (void)list;
    Launcher *launcher = data;
    const TekaCommand *command = g_object_get_data(G_OBJECT(row), "teka-command");
    if (command) {
        if (command->kind == TEKA_COMMAND_WEB) {
            g_autoptr(GdkAppLaunchContext) context = launch_context(launcher);
            g_autoptr(GError) error = NULL;
            const char *query = gtk_editable_get_text(GTK_EDITABLE(launcher->entry));
            if (teka_command_open_web(strpbrk(query, " \t"), G_APP_LAUNCH_CONTEXT(context), &error)) {
                gtk_widget_set_visible(GTK_WIDGET(launcher->window), FALSE);
            } else {
                const char *message = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)
                    ? error->message : "Could not open the web browser.";
                gtk_label_set_text(launcher->message, message);
                gtk_widget_set_visible(GTK_WIDGET(launcher->message), TRUE);
            }
        } else {
            run_media_command(launcher, command);
        }
        return;
    }

    TekaApp *app = g_object_get_data(G_OBJECT(row), "teka-app");
    g_autoptr(GdkAppLaunchContext) context = launch_context(launcher);
    g_autoptr(GError) error = NULL;
    if (teka_app_launch(app, G_APP_LAUNCH_CONTEXT(context), &error)) {
        gtk_widget_set_visible(GTK_WIDGET(launcher->window), FALSE);
    } else {
        g_autofree char *message = g_strdup_printf("Could not open %s",
                                                   app->name);
        gtk_label_set_text(launcher->message, message);
        gtk_widget_set_visible(GTK_WIDGET(launcher->message), TRUE);
        g_printerr("%s: %s\n", message, error->message);
    }
}

static void entry_activate(GtkEntry *entry, gpointer data)
{
    (void)entry;
    Launcher *launcher = data;
    GtkListBoxRow *row = gtk_list_box_get_selected_row(launcher->list);
    if (row)
        launch_row(launcher->list, row, launcher);
}

static gboolean complete_first_result(Launcher *launcher)
{
    GtkListBoxRow *row = gtk_list_box_get_row_at_index(launcher->list, 0);
    if (!row)
        return FALSE;

    GtkEditable *entry = GTK_EDITABLE(launcher->entry);
    const TekaCommand *command = g_object_get_data(G_OBJECT(row), "teka-command");
    TekaApp *app = g_object_get_data(G_OBJECT(row), "teka-app");
    if (command && (command->kind == TEKA_COMMAND_VOLUME || command->kind == TEKA_COMMAND_WEB)) {
        const char *query = gtk_editable_get_text(entry);
        if (!teka_command_matches(command, query) || !strpbrk(query, " \t")) {
            g_autofree char *completion = g_strdup_printf("%s ", command->name);
            gtk_editable_set_text(entry, completion);
        }
    } else {
        gtk_editable_set_text(entry, command ? command->name : app->name);
    }

    focus_entry_end(launcher->entry);
    return TRUE;
}

static gboolean handle_key(GtkEventControllerKey *controller, guint key, guint code,
                           GdkModifierType modifiers, gpointer data)
{
    (void)controller;
    (void)code;
    Launcher *launcher = data;

    if (key == GDK_KEY_Escape) {
        gtk_widget_set_visible(GTK_WIDGET(launcher->window), FALSE);
        return TRUE;
    }
    if (key == GDK_KEY_Tab && !(modifiers & gtk_accelerator_get_default_mod_mask()))
        return complete_first_result(launcher);

    if ((modifiers & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SHIFT_MASK | GDK_SUPER_MASK))
        || (key != GDK_KEY_Up && key != GDK_KEY_Down))
        return FALSE;

    GtkListBoxRow *selected = gtk_list_box_get_selected_row(launcher->list);
    int index = selected ? gtk_list_box_row_get_index(selected) : -1;
    int next = index + (key == GDK_KEY_Down ? 1 : -1);
    GtkListBoxRow *row = gtk_list_box_get_row_at_index(launcher->list, next);
    if (!row)
        return TRUE;

    gtk_list_box_select_row(launcher->list, row);
    graphene_rect_t bounds;
    if (gtk_widget_compute_bounds(GTK_WIDGET(row), GTK_WIDGET(launcher->list), &bounds)) {
        GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment(launcher->scroll);
        gtk_adjustment_clamp_page(adjustment, bounds.origin.y,
                                  bounds.origin.y + bounds.size.height);
    }
    return TRUE;
}

/* GTK 4 deprecates X11-specific APIs, but still provides the X11 backend. */
G_GNUC_BEGIN_IGNORE_DEPRECATIONS

static void prepare_x11(GtkWidget *widget, gpointer data)
{
    (void)data;
    GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(widget));
    if (!GDK_IS_X11_SURFACE(surface))
        return;

    Display *display = gdk_x11_display_get_xdisplay(gdk_surface_get_display(surface));
    Window window = gdk_x11_surface_get_xid(surface);
    /* A managed dialog can receive keyboard focus from the compositor. */
    Atom kind = XInternAtom(display, "_NET_WM_WINDOW_TYPE", False);
    Atom dialog = XInternAtom(display, "_NET_WM_WINDOW_TYPE_DIALOG", False);
    XChangeProperty(display, window, kind, XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&dialog, 1);
    gdk_x11_surface_set_skip_pager_hint(surface, TRUE);
}

static void center_x11(GtkWindow *window)
{
    GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(window));
    if (!GDK_IS_X11_SURFACE(surface))
        return;

    GdkDisplay *gdk_display = gdk_surface_get_display(surface);
    Display *display = gdk_x11_display_get_xdisplay(gdk_display);
    Window xid = gdk_x11_surface_get_xid(surface);
    XWindowAttributes attributes;
    if (!XGetWindowAttributes(display, xid, &attributes))
        return;

    Window root, child;
    int px, py, local_x, local_y;
    unsigned int mask;
    gboolean have_pointer = XQueryPointer(display, attributes.root, &root, &child,
                                           &px, &py, &local_x, &local_y, &mask);
    GdkRectangle area = {0, 0, WidthOfScreen(attributes.screen), HeightOfScreen(attributes.screen)};
    GListModel *monitors = gdk_display_get_monitors(gdk_display);

    for (guint i = 0; i < g_list_model_get_n_items(monitors); i++) {
        g_autoptr(GdkMonitor) monitor = g_list_model_get_item(monitors, i);
        GdkRectangle geometry;
        gdk_monitor_get_geometry(monitor, &geometry);
        int scale = gdk_monitor_get_scale_factor(monitor);
        GdkRectangle candidate = {geometry.x * scale, geometry.y * scale,
                                  geometry.width * scale, geometry.height * scale};
        if (i == 0)
            area = candidate;
        if (have_pointer && gdk_rectangle_contains_point(&candidate, px, py)) {
            area = candidate;
            break;
        }
    }

    int width = attributes.width, height = attributes.height;
    if (width <= 1 || height <= 1) {
        /* GTK can still be negotiating the initial size when X11 maps the window. */
        gtk_window_get_default_size(window, &width, &height);
        int scale = gdk_surface_get_scale_factor(surface);
        width *= scale;
        height *= scale;
    }

    gdk_x11_display_error_trap_push(gdk_display);
    XMoveWindow(display, xid, area.x + (area.width - width) / 2,
                             area.y + (area.height - height) / 2);
    gdk_x11_display_error_trap_pop_ignored(gdk_display);
    XFlush(display);
}

G_GNUC_END_IGNORE_DEPRECATIONS

static void window_activation_changed(GtkWindow *window, GParamSpec *property, gpointer data)
{
    (void)property;
    (void)data;
    if (!gtk_window_is_active(window))
        gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
}

static void window_visibility_changed(GtkWindow *window, GParamSpec *property, gpointer data)
{
    (void)property;
    Launcher *launcher = data;
    GtkApplication *app = gtk_window_get_application(window);
    if (gtk_widget_get_visible(GTK_WIDGET(window)))
        return;

    if (launcher->resident) {
        gtk_list_box_remove_all(launcher->list);
        g_clear_pointer(&launcher->catalog, g_ptr_array_unref);
    } else if (app && !launcher->media_request) {
        g_application_quit(G_APPLICATION(app));
    }
}

static void load_appearance(Launcher *launcher)
{
    g_autoptr(GKeyFile) config = teka_appearance_config();
    g_autofree char *appearance = g_key_file_to_data(config, NULL, NULL);
    if (g_strcmp0(appearance, launcher->appearance) == 0)
        return;

    g_free(launcher->appearance);
    launcher->appearance = g_steal_pointer(&appearance);
    g_autofree char *colors = teka_appearance_colors(config);
    g_autofree char *css = g_strconcat(colors, style, NULL);
    gtk_css_provider_load_from_string(launcher->css, css);

    g_autoptr(GdkTexture) logo = teka_appearance_logo(config);
    if (logo)
        gtk_image_set_from_paintable(launcher->logo, GDK_PAINTABLE(logo));
    else
        gtk_image_set_from_icon_name(launcher->logo, TEKA_ICON);
}

static void create_window(GtkApplication *application, Launcher *launcher)
{
    GtkWindow *window = GTK_WINDOW(gtk_application_window_new(application));
    launcher->window = window;
    gtk_window_set_title(window, "Teka");
    gtk_window_set_icon_name(window, TEKA_ICON);
    gtk_window_set_default_size(window, 652, 374);
    gtk_window_set_resizable(window, FALSE);
    gtk_window_set_decorated(window, FALSE);
    gtk_window_set_hide_on_close(window, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(window), "teka");
    g_signal_connect(window, "realize", G_CALLBACK(prepare_x11), NULL);
    g_signal_connect(window, "notify::is-active", G_CALLBACK(window_activation_changed), NULL);
    g_signal_connect(window, "notify::visible", G_CALLBACK(window_visibility_changed), launcher);

    launcher->css = gtk_css_provider_new();
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(GTK_WIDGET(window)),
        GTK_STYLE_PROVIDER(launcher->css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(panel, "panel");
    gtk_widget_set_margin_top(panel, 16);
    gtk_widget_set_margin_bottom(panel, 26);
    gtk_widget_set_margin_start(panel, 20);
    gtk_widget_set_margin_end(panel, 20);
    gtk_window_set_child(window, panel);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_add_css_class(bar, "query-bar");
    GtkIconTheme *icons = gtk_icon_theme_get_for_display(gtk_widget_get_display(GTK_WIDGET(window)));
    gtk_icon_theme_add_resource_path(icons, "/local/teka/Launcher/icons");
    launcher->logo = GTK_IMAGE(gtk_image_new());
    gtk_image_set_pixel_size(launcher->logo, 28);
    gtk_box_append(GTK_BOX(bar), GTK_WIDGET(launcher->logo));
    load_appearance(launcher);
    launcher->entry = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_placeholder_text(launcher->entry, "Search apps");
    gtk_widget_set_hexpand(GTK_WIDGET(launcher->entry), TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(launcher->entry), "query");
    gtk_box_append(GTK_BOX(bar), GTK_WIDGET(launcher->entry));
    gtk_box_append(GTK_BOX(panel), bar);

    launcher->scroll = GTK_SCROLLED_WINDOW(gtk_scrolled_window_new());
    gtk_widget_add_css_class(GTK_WIDGET(launcher->scroll), "results-scroll");
    gtk_widget_set_vexpand(GTK_WIDGET(launcher->scroll), TRUE);
    gtk_scrolled_window_set_policy(launcher->scroll, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    launcher->list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(launcher->list), "results");
    gtk_scrolled_window_set_child(launcher->scroll, GTK_WIDGET(launcher->list));
    gtk_box_append(GTK_BOX(panel), GTK_WIDGET(launcher->scroll));

    launcher->message = GTK_LABEL(gtk_label_new(NULL));
    gtk_label_set_xalign(launcher->message, 0);
    gtk_widget_add_css_class(GTK_WIDGET(launcher->message), "status");
    gtk_box_append(GTK_BOX(panel), GTK_WIDGET(launcher->message));

    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(handle_key), launcher);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    g_signal_connect(launcher->entry, "changed", G_CALLBACK(search_changed), launcher);
    g_signal_connect(launcher->entry, "activate", G_CALLBACK(entry_activate), launcher);
    g_signal_connect(launcher->list, "row-activated", G_CALLBACK(launch_row), launcher);

    launcher->monitor = g_app_info_monitor_get();
    launcher->monitor_signal = g_signal_connect(launcher->monitor, "changed",
                                                 G_CALLBACK(catalog_changed), launcher);
}

static void activate(GtkApplication *application, gpointer data)
{
    Launcher *launcher = data;
    if (!launcher->window)
        create_window(application, launcher);

    GtkWidget *window = GTK_WIDGET(launcher->window);
    if (gtk_widget_get_visible(window)) {
        gtk_widget_set_visible(window, FALSE);
        return;
    }

    if (launcher->resident)
        load_appearance(launcher);

    if (!launcher->appimage_scan) {
        launcher->appimage_scan = g_cancellable_new();
        g_autoptr(GTask) scan = g_task_new(NULL, launcher->appimage_scan, appimages_ready, launcher);
        g_task_run_in_thread(scan, scan_appimages);
    }
    launcher->dirty = TRUE;
    if (*gtk_editable_get_text(GTK_EDITABLE(launcher->entry)))
        gtk_editable_set_text(GTK_EDITABLE(launcher->entry), "");
    else
        fill_results(launcher);
    gtk_window_set_focus(launcher->window, GTK_WIDGET(launcher->entry));
    gtk_window_present(launcher->window);
    center_x11(launcher->window);
}

static int command_line(GApplication *application, GApplicationCommandLine *command, gpointer data)
{
    Launcher *launcher = data;
    GVariantDict *options = g_application_command_line_get_options_dict(command);
    if (g_variant_dict_contains(options, "quit")) {
        g_application_quit(application);
    } else if (g_variant_dict_contains(options, "resident")) {
        if (!launcher->resident) {
            launcher->resident = TRUE;
            g_application_hold(application);
            if (!launcher->window)
                create_window(GTK_APPLICATION(application), launcher);
            gtk_widget_realize(GTK_WIDGET(launcher->window));
        }
    } else {
        /* At login the service can start before the desktop exports its displays. */
        for (gsize i = 0; i < G_N_ELEMENTS(session_variables); i++) {
            g_free(launcher->launch_environment[i]);
            launcher->launch_environment[i] = g_strdup(
                g_application_command_line_getenv(command, session_variables[i]));
        }
        g_application_activate(application);
    }
    return 0;
}

static int list_apps(const char *query)
{
    g_auto(GStrv) paths = teka_appimages_scan(NULL);
    g_autoptr(GPtrArray) catalog = teka_catalog_load(paths);
    g_autoptr(GPtrArray) matches = teka_catalog_search(catalog, query);
    for (guint i = 0; i < matches->len; i++) {
        TekaApp *app = g_ptr_array_index(matches, i);
        printf("%s\t%s\n", app->name, teka_app_id(app));
    }
    return 0;
}

int main(int argc, char **argv)
{
    setlocale(LC_CTYPE, "");
    gtk_disable_setlocale();
    if (argc > 1 && g_str_equal(argv[1], "--list")) {
        if (argc > 3) {
            g_printerr("Usage: teka --list [query]\n");
            return 2;
        }
        return list_apps(argc == 3 ? argv[2] : "");
    }

    if (argc == 2 && g_str_equal(argv[1], "--key-listen"))
        return teka_shortcut_listen();

    if (argc > 1 && g_str_equal(argv[1], "--key")) {
        if (argc == 2)
            return teka_shortcut("");
        g_printerr("Usage: teka --key\n");
        return 2;
    }

    if (argc > 1 && g_str_has_prefix(argv[1], "--shortcut=")) {
        if (argc == 2)
            return teka_shortcut(argv[1] + sizeof("--shortcut=") - 1);
        g_printerr("Usage: teka --shortcut [key or combination]\n");
        return 2;
    }

    if (argc > 1 && g_str_equal(argv[1], "--shortcut")) {
        if (argc > 3) {
            g_printerr("Usage: teka --shortcut [key or combination]\n");
            return 2;
        }
        return teka_shortcut(argc == 3 ? argv[2] : "");
    }

    if (g_getenv("DISPLAY") && !g_getenv("GDK_BACKEND"))
        gdk_set_allowed_backends("x11,wayland");

    Launcher launcher = {0};
    if (!g_getenv("GSK_RENDERER"))
        launcher.default_renderer = g_setenv("GSK_RENDERER", "cairo", FALSE);
    if (argc == 2 && g_str_equal(argv[1], "--resident") &&
        g_getenv("GDK_DISABLE") == NULL && g_strcmp0(g_getenv("GSK_RENDERER"), "cairo") == 0) {
        /* Cairo needs no hardware renderer. Avoid loading GPU drivers in the resident process. */
        launcher.software_graphics = g_setenv("GDK_DISABLE", "gl,vulkan", FALSE);
    }
    g_autoptr(GtkApplication) application =
        gtk_application_new("local.teka.Launcher",
                            G_APPLICATION_HANDLES_COMMAND_LINE | G_APPLICATION_SEND_ENVIRONMENT);
    g_application_add_main_option(G_APPLICATION(application), "resident", 0, 0,
                                  G_OPTION_ARG_NONE, "Keep the launcher ready in the background", NULL);
    g_application_add_main_option(G_APPLICATION(application), "quit", 0, 0,
                                  G_OPTION_ARG_NONE, "Quit Teka", NULL);
    g_application_add_main_option(G_APPLICATION(application), "list", 0, 0,
                                  G_OPTION_ARG_NONE, "List or search installed apps", NULL);
    g_application_add_main_option(G_APPLICATION(application), "key", 0, 0,
                                  G_OPTION_ARG_NONE, "Open the shortcut editor", NULL);
    g_application_add_main_option(G_APPLICATION(application), "shortcut", 0, 0,
                                  G_OPTION_ARG_STRING, "Set the global launcher shortcut", "[key or combination]");
    g_signal_connect(application, "activate", G_CALLBACK(activate), &launcher);
    g_signal_connect(application, "command-line", G_CALLBACK(command_line), &launcher);
    int status = g_application_run(G_APPLICATION(application), argc, argv);
    if (launcher.monitor) {
        g_signal_handler_disconnect(launcher.monitor, launcher.monitor_signal);
        g_object_unref(launcher.monitor);
    }
    if (launcher.appimage_scan) {
        g_cancellable_cancel(launcher.appimage_scan);
        g_object_unref(launcher.appimage_scan);
    }
    if (launcher.media_request) {
        g_cancellable_cancel(launcher.media_request);
        g_object_unref(launcher.media_request);
    }
    g_clear_pointer(&launcher.appimages, g_strfreev);
    g_clear_pointer(&launcher.catalog, g_ptr_array_unref);
    g_clear_object(&launcher.css);
    g_free(launcher.appearance);
    for (gsize i = 0; i < G_N_ELEMENTS(session_variables); i++)
        g_free(launcher.launch_environment[i]);
    return status;
}
