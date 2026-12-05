#include "shortcut.h"
#include "shortcut-portal.h"
#include <libportal/portal-helpers.h>
#include <gtk/gtk.h>

#define MEDIA_KEYS "org.gnome.settings-daemon.plugins.media-keys"
#define CUSTOM_KEY MEDIA_KEYS ".custom-keybinding"
#define TEKA_PATH "/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/local-teka-launcher/"

typedef struct {
    GSettings *media;
    GSettingsSchema *custom;
    GSettings *teka;
    char *command;
    char *pending;
    GtkLabel *status;
    GtkWidget *capture;
    GtkWidget *save;
    gboolean recording;
    gboolean awaiting_release;
    guint keycode;
    XdpPortal *portal;
    GApplication *application;
    GtkWindow *window;
    XdpGlobalShortcutsSession *session;
    GCancellable *binding;
    char *trigger;
    const char *executable;
    gboolean restore;
    int exit_status;
} Shortcut;

static gboolean running_gnome(void)
{
    const char *desktop = g_getenv("XDG_CURRENT_DESKTOP");
    g_auto(GStrv) names = g_strsplit(desktop ? desktop : "", ":", -1);
    for (guint i = 0; names[i]; i++) {
        if (g_ascii_strcasecmp(names[i], "GNOME") == 0)
            return TRUE;
    }
    return FALSE;
}

static gboolean same_accelerator(const char *left, const char *right)
{
    guint key;
    GdkModifierType mods;
    if (!gtk_accelerator_parse(left, &key, &mods) || key == 0)
        return FALSE;
    g_autofree char *canonical = gtk_accelerator_name(key, mods);
    return g_str_equal(canonical, right);
}

static gboolean is_reserved(const char *accelerator)
{
    static const char *schemas[] = {
        MEDIA_KEYS, "org.gnome.desktop.wm.keybindings", "org.gnome.mutter.keybindings",
        "org.gnome.mutter.wayland.keybindings", "org.gnome.shell.keybindings"
    };
    GSettingsSchemaSource *source = g_settings_schema_source_get_default();

    for (guint i = 0; i < G_N_ELEMENTS(schemas); i++) {
        g_autoptr(GSettingsSchema) schema = g_settings_schema_source_lookup(source, schemas[i], TRUE);
        if (!schema)
            continue;
        g_autoptr(GSettings) settings = g_settings_new_full(schema, NULL, NULL);
        g_auto(GStrv) keys = g_settings_schema_list_keys(schema);

        for (guint j = 0; keys[j]; j++) {
            g_autoptr(GVariant) value = g_settings_get_value(settings, keys[j]);
            if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)
                && same_accelerator(g_variant_get_string(value, NULL), accelerator))
                return TRUE;
            if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING_ARRAY))
                continue;
            GVariantIter iter;
            const char *binding;
            g_variant_iter_init(&iter, value);
            while (g_variant_iter_next(&iter, "&s", &binding)) {
                if (same_accelerator(binding, accelerator))
                    return TRUE;
            }
        }
    }
    return FALSE;
}

static const char *validate_shortcut(Shortcut *shortcut, const char *accelerator,
                                     GStrv paths, gboolean registered)
{
    if (is_reserved(accelerator))
        return "GNOME already uses this shortcut.";

    for (guint i = 0; paths[i]; i++) {
        if (g_str_equal(paths[i], TEKA_PATH))
            continue;
        g_autoptr(GSettings) other = g_settings_new_full(shortcut->custom, NULL, paths[i]);
        g_autofree char *binding = g_settings_get_string(other, "binding");
        if (same_accelerator(binding, accelerator))
            return "This key is already assigned to another custom shortcut.";
    }

    if (registered) {
        g_autofree char *name = g_settings_get_string(shortcut->teka, "name");
        if (!g_str_equal(name, "Teka"))
            return "Another shortcut already uses the Teka settings path.";
    }
    if ((!registered && !g_settings_is_writable(shortcut->media, "custom-keybindings"))
        || !g_settings_is_writable(shortcut->teka, "name")
        || !g_settings_is_writable(shortcut->teka, "command")
        || !g_settings_is_writable(shortcut->teka, "binding"))
        return "GNOME shortcut settings are locked.";

    return NULL;
}

static const char *save_shortcut(Shortcut *shortcut, const char *accelerator)
{
    g_auto(GStrv) paths = g_settings_get_strv(shortcut->media, "custom-keybindings");
    gboolean registered = g_strv_contains((const char * const *)paths, TEKA_PATH);
    const char *error = validate_shortcut(shortcut, accelerator, paths, registered);
    if (error)
        return error;

    g_settings_delay(shortcut->teka);
    if (!g_settings_set_string(shortcut->teka, "name", "Teka")
        || !g_settings_set_string(shortcut->teka, "command", shortcut->command)
        || !g_settings_set_string(shortcut->teka, "binding", accelerator)) {
        g_settings_revert(shortcut->teka);
        return "Could not save the shortcut.";
    }
    g_settings_apply(shortcut->teka);

    if (!registered) {
        g_autoptr(GStrvBuilder) updated = g_strv_builder_new();
        g_strv_builder_addv(updated, (const char **)paths);
        g_strv_builder_add(updated, TEKA_PATH);
        g_auto(GStrv) new_paths = g_strv_builder_end(updated);
        if (!g_settings_set_strv(shortcut->media, "custom-keybindings",
                                (const char * const *)new_paths))
            return "Could not register the shortcut.";
    }
    g_settings_sync();
    return NULL;
}

static gboolean shortcut_key_valid(guint key)
{
    return key != 0 && key != GDK_KEY_VoidSymbol
        && !(key >= GDK_KEY_Shift_L && key <= GDK_KEY_Hyper_R)
        && key != GDK_KEY_ISO_Level3_Shift && key != GDK_KEY_ISO_Level5_Shift
        && key != GDK_KEY_Mode_switch && key != GDK_KEY_Num_Lock;
}

static gboolean parse_shortcut(const char *input, guint *key, GdkModifierType *mods)
{
    g_autofree char *text = g_strdup(input);
    g_strstrip(text);
    if (text[0] == '<') {
        if (!gtk_accelerator_parse(text, key, mods))
            return FALSE;
    } else {
        g_auto(GStrv) parts = g_strsplit(text, "+", -1);
        const char *name = NULL;
        *mods = 0;
        for (guint i = 0; parts[i]; i++) {
            const char *part = g_strstrip(parts[i]);
            if (g_ascii_strcasecmp(part, "ctrl") == 0 ||
                g_ascii_strcasecmp(part, "control") == 0)
                *mods |= GDK_CONTROL_MASK;
            else if (g_ascii_strcasecmp(part, "super") == 0)
                *mods |= GDK_SUPER_MASK;
            else if (g_ascii_strcasecmp(part, "alt") == 0)
                *mods |= GDK_ALT_MASK;
            else if (g_ascii_strcasecmp(part, "shift") == 0)
                *mods |= GDK_SHIFT_MASK;
            else if (g_ascii_strcasecmp(part, "meta") == 0)
                *mods |= GDK_META_MASK;
            else if (!*part || name)
                return FALSE;
            else
                name = part;
        }
        if (!name || !g_utf8_validate(name, -1, NULL))
            return FALSE;
        g_autofree char *folded = g_utf8_casefold(name, -1);
        if (g_str_equal(folded, "space") || g_str_equal(folded, "espaço"))
            *key = GDK_KEY_space;
        else if (g_str_equal(folded, "enter"))
            *key = GDK_KEY_Return;
        else if (g_str_equal(folded, "escape") || g_str_equal(folded, "esc"))
            *key = GDK_KEY_Escape;
        else if (g_utf8_strlen(name, -1) == 1)
            *key = gdk_unicode_to_keyval(g_utf8_get_char(name));
        else
            *key = gdk_keyval_from_name(name);
        if (*key == GDK_KEY_VoidSymbol)
            return FALSE;
    }

    *key = gdk_keyval_to_lower(*key);
    return shortcut_key_valid(*key);
}

static const char *validate_candidate(Shortcut *shortcut, const char *accelerator)
{
    if (shortcut->portal) {
        g_autofree char *trigger = teka_portal_trigger(accelerator);
        return trigger ? NULL : "The desktop shortcut portal does not support this key combination.";
    }

    g_auto(GStrv) paths = g_settings_get_strv(shortcut->media, "custom-keybindings");
    gboolean registered = g_strv_contains((const char * const *)paths, TEKA_PATH);
    return validate_shortcut(shortcut, accelerator, paths, registered);
}

static void set_capture_error(Shortcut *shortcut, const char *message)
{
    shortcut->recording = TRUE;
    shortcut->awaiting_release = FALSE;
    g_clear_pointer(&shortcut->pending, g_free);
    gtk_widget_set_sensitive(shortcut->save, FALSE);
    gtk_widget_add_css_class(GTK_WIDGET(shortcut->status), "error");
    gtk_label_set_text(shortcut->status, message);
    gtk_widget_set_visible(GTK_WIDGET(shortcut->status), TRUE);
}

static void portal_session_closed(XdpSession *session, gpointer data)
{
    (void)session;
    Shortcut *shortcut = data;
    g_clear_object(&shortcut->session);
    g_application_release(shortcut->application);
}

static void close_portal_session(Shortcut *shortcut)
{
    if (!shortcut->session)
        return;

    XdpSession *session = xdp_global_shortcuts_session_get_session(shortcut->session);
    g_signal_handlers_disconnect_by_data(session, shortcut);
    xdp_global_shortcuts_session_close(shortcut->session);
    g_clear_object(&shortcut->session);
    g_application_release(shortcut->application);
}

static void portal_binding_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    Shortcut *shortcut = data;
    g_autoptr(GError) error = NULL;
    g_autoptr(XdpGlobalShortcutsSession) session = teka_portal_bind_finish(result, &error);
    g_clear_object(&shortcut->binding);

    if (session && !shortcut->restore
        && !teka_portal_save_trigger(shortcut->executable, shortcut->trigger, &error)) {
        xdp_global_shortcuts_session_close(session);
        g_clear_object(&session);
    }
    g_clear_pointer(&shortcut->trigger, g_free);

    if (!session) {
        if (shortcut->window) {
            gtk_widget_set_sensitive(shortcut->capture, TRUE);
            set_capture_error(shortcut, error->message);
            gtk_widget_grab_focus(shortcut->capture);
        } else if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
            g_printerr("Could not register the global shortcut: %s\n", error->message);
            shortcut->exit_status = 1;
        }
        g_application_release(shortcut->application);
        return;
    }

    close_portal_session(shortcut);
    shortcut->session = g_steal_pointer(&session);
    g_signal_connect(shortcut->session, "activated", G_CALLBACK(teka_portal_toggle),
                     (gpointer)shortcut->executable);
    g_signal_connect(xdp_global_shortcuts_session_get_session(shortcut->session), "closed",
                     G_CALLBACK(portal_session_closed), shortcut);

    if (shortcut->window && !shortcut->restore)
        gtk_window_close(shortcut->window);
}

static void bind_portal_shortcut(Shortcut *shortcut, char *trigger, gboolean restore)
{
    shortcut->restore = restore;
    shortcut->trigger = trigger;
    shortcut->binding = g_cancellable_new();
    if (!restore) {
        shortcut->recording = FALSE;
        gtk_widget_set_sensitive(shortcut->capture, FALSE);
        gtk_widget_set_sensitive(shortcut->save, FALSE);
        gtk_widget_remove_css_class(GTK_WIDGET(shortcut->status), "error");
        gtk_label_set_text(shortcut->status, "Waiting for desktop confirmation…");
        gtk_widget_set_visible(GTK_WIDGET(shortcut->status), TRUE);
    }
    g_application_hold(shortcut->application);
    teka_portal_bind(shortcut->portal, trigger, shortcut->binding, portal_binding_ready, shortcut);
}

static void save_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Shortcut *shortcut = data;
    if (!shortcut->pending || shortcut->awaiting_release || shortcut->binding)
        return;
    if (shortcut->portal) {
        char *trigger = teka_portal_trigger(shortcut->pending);
        if (trigger)
            bind_portal_shortcut(shortcut, trigger, FALSE);
        return;
    }

    const char *error = save_shortcut(shortcut, shortcut->pending);
    if (error) {
        set_capture_error(shortcut, error);
        gtk_widget_grab_focus(shortcut->capture);
    } else {
        gtk_window_close(shortcut->window);
    }
}

static void record_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    Shortcut *shortcut = data;
    shortcut->recording = TRUE;
    shortcut->awaiting_release = FALSE;
    g_clear_pointer(&shortcut->pending, g_free);
    gtk_button_set_label(GTK_BUTTON(shortcut->capture), "Press a key or combination");
    gtk_widget_set_visible(GTK_WIDGET(shortcut->status), FALSE);
    gtk_widget_set_sensitive(shortcut->save, FALSE);
    gtk_widget_grab_focus(shortcut->capture);
}

static gboolean capture_key(GtkEventControllerKey *controller, guint key, guint code,
                            GdkModifierType state, gpointer data)
{
    Shortcut *shortcut = data;
    if (shortcut->awaiting_release)
        return TRUE;
    if (!shortcut->recording)
        return FALSE;

    key = key == GDK_KEY_ISO_Left_Tab ? GDK_KEY_Tab : gdk_keyval_to_lower(key);
    GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
    if (!shortcut_key_valid(key) || (event && gdk_key_event_is_modifier(event))) {
        gboolean super_key = key == GDK_KEY_Super_L || key == GDK_KEY_Super_R;
        const char *message = super_key && !shortcut->portal
            ? "GNOME handles Super on its own. Press another key with Super."
            : "Press another key with this modifier.";
        set_capture_error(shortcut, message);
        return TRUE;
    }

    GdkModifierType mods = state & gtk_accelerator_get_default_mod_mask();
    g_autofree char *accelerator = gtk_accelerator_name(key, mods);
    g_autofree char *label = gtk_accelerator_get_label(key, mods);
    gtk_button_set_label(GTK_BUTTON(shortcut->capture), label);

    const char *error = validate_candidate(shortcut, accelerator);
    if (error) {
        set_capture_error(shortcut, error);
        return TRUE;
    }

    gtk_widget_set_visible(GTK_WIDGET(shortcut->status), FALSE);
    shortcut->pending = g_steal_pointer(&accelerator);
    shortcut->recording = FALSE;
    shortcut->awaiting_release = TRUE;
    shortcut->keycode = code;
    return TRUE;
}

static void capture_released(GtkEventControllerKey *controller, guint key, guint code,
                             GdkModifierType state, gpointer data)
{
    (void)controller;
    (void)key;
    (void)state;
    Shortcut *shortcut = data;
    if (shortcut->awaiting_release && code == shortcut->keycode) {
        shortcut->awaiting_release = FALSE;
        gtk_widget_set_sensitive(shortcut->save, TRUE);
        gtk_widget_grab_focus(shortcut->save);
    }
}

static void cancel_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    gtk_window_close(GTK_WINDOW(data));
}

static gboolean chooser_close(GtkWindow *window, gpointer data)
{
    (void)window;
    Shortcut *shortcut = data;
    shortcut->window = NULL;
    if (shortcut->binding && !shortcut->restore)
        g_cancellable_cancel(shortcut->binding);
    return FALSE;
}

static void show_chooser(GtkApplication *application, gpointer data)
{
    Shortcut *shortcut = data;
    if (shortcut->window) {
        gtk_window_present(shortcut->window);
        return;
    }

    GtkWindow *window = GTK_WINDOW(gtk_application_window_new(application));
    shortcut->window = window;
    g_signal_connect(window, "close-request", G_CALLBACK(chooser_close), shortcut);
    gtk_window_set_title(window, "Teka Shortcut");
    GtkIconTheme *icons = gtk_icon_theme_get_for_display(gtk_widget_get_display(GTK_WIDGET(window)));
    gtk_icon_theme_add_resource_path(icons, "/local/teka/Launcher/icons");
    gtk_window_set_icon_name(window, "local.teka.Launcher");
    gtk_window_set_default_size(window, 410, -1);
    gtk_window_set_resizable(window, FALSE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_start(box, 22);
    gtk_widget_set_margin_end(box, 22);
    gtk_widget_set_margin_top(box, 20);
    gtk_widget_set_margin_bottom(box, 20);
    gtk_window_set_child(window, box);

    shortcut->capture = gtk_button_new();
    gtk_box_append(GTK_BOX(box), shortcut->capture);
    shortcut->status = GTK_LABEL(gtk_label_new(NULL));
    gtk_label_set_wrap(shortcut->status, TRUE);
    gtk_label_set_xalign(shortcut->status, 0);
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(shortcut->status));

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    shortcut->save = gtk_button_new_with_label("Confirm");
    gtk_widget_add_css_class(shortcut->save, "suggested-action");
    gtk_widget_set_sensitive(shortcut->save, FALSE);
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), shortcut->save);
    gtk_box_append(GTK_BOX(box), buttons);

    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(capture_key), shortcut);
    g_signal_connect(keys, "key-released", G_CALLBACK(capture_released), shortcut);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    g_signal_connect(shortcut->capture, "clicked", G_CALLBACK(record_clicked), shortcut);
    g_signal_connect(cancel, "clicked", G_CALLBACK(cancel_clicked), window);
    g_signal_connect(shortcut->save, "clicked", G_CALLBACK(save_clicked), shortcut);
    record_clicked(GTK_BUTTON(shortcut->capture), shortcut);
    gtk_window_set_focus(window, shortcut->capture);
    gtk_window_present(window);
}

static int portal_command_line(GApplication *app, GApplicationCommandLine *command, gpointer data)
{
    Shortcut *shortcut = data;
    GVariantDict *options = g_application_command_line_get_options_dict(command);
    if (g_variant_dict_contains(options, "listen")) {
        if (!shortcut->session && !shortcut->binding) {
            char *trigger = teka_portal_saved_trigger();
            if (trigger)
                bind_portal_shortcut(shortcut, trigger, TRUE);
        }
        return 0;
    }

    g_auto(GStrv) args = g_application_command_line_get_arguments(command, NULL);
    guint key = 0;
    GdkModifierType mods = 0;
    if (args[1] && !parse_shortcut(args[1], &key, &mods)) {
        g_application_command_line_printerr(command, "Enter a key or combination, or run teka --key.\n");
        return 2;
    }

    show_chooser(GTK_APPLICATION(app), shortcut);
    if (args[1] && !shortcut->binding) {
        g_autofree char *accelerator = gtk_accelerator_name(key, mods);
        g_autofree char *label = gtk_accelerator_get_label(key, mods);
        gtk_button_set_label(GTK_BUTTON(shortcut->capture), label);
        const char *error = validate_candidate(shortcut, accelerator);
        if (error) {
            set_capture_error(shortcut, error);
        } else {
            g_free(shortcut->pending);
            shortcut->pending = g_steal_pointer(&accelerator);
            shortcut->recording = FALSE;
            shortcut->awaiting_release = FALSE;
            gtk_widget_set_visible(GTK_WIDGET(shortcut->status), FALSE);
            gtk_widget_set_sensitive(shortcut->save, TRUE);
            gtk_widget_grab_focus(shortcut->save);
        }
    }
    return 0;
}

static int run_portal_shortcut(const char *requested, gboolean listen)
{
    if (listen) {
        g_autofree char *trigger = teka_portal_saved_trigger();
        if (!trigger)
            return 0;
    }

    g_setenv("GSK_RENDERER", "cairo", FALSE);
    g_autoptr(GError) error = NULL;
    g_autofree char *executable = g_file_read_link("/proc/self/exe", NULL);
    g_autoptr(XdpPortal) portal = xdp_portal_initable_new(&error);
    if (!portal || !executable) {
        g_printerr("Could not open the desktop shortcut portal: %s\n",
                   error ? error->message : "Teka executable not found.");
        return 1;
    }

    g_autoptr(GtkApplication) app = gtk_application_new("local.teka.Shortcut",
                                                        G_APPLICATION_HANDLES_COMMAND_LINE);
    g_application_add_main_option(G_APPLICATION(app), "listen", 0, G_OPTION_FLAG_HIDDEN,
                                  G_OPTION_ARG_NONE, "Restore the configured shortcut", NULL);
    Shortcut shortcut = {.portal = portal, .application = G_APPLICATION(app), .executable = executable};
    g_signal_connect(app, "command-line", G_CALLBACK(portal_command_line), &shortcut);

    char *args[] = {executable, listen ? "--listen" : (char *)requested, NULL};
    int status = g_application_run(G_APPLICATION(app), args[1] && *args[1] ? 2 : 1, args);
    close_portal_session(&shortcut);
    g_free(shortcut.pending);
    return status ? status : shortcut.exit_status;
}

int teka_shortcut_listen(void)
{
    return running_gnome() ? 0 : run_portal_shortcut("", TRUE);
}

int teka_shortcut(const char *requested)
{
    GSettingsSchemaSource *source = g_settings_schema_source_get_default();
    if (!running_gnome() || !source)
        return run_portal_shortcut(requested, FALSE);

    g_autoptr(GSettingsSchema) media_schema = g_settings_schema_source_lookup(source, MEDIA_KEYS, TRUE);
    g_autoptr(GSettingsSchema) custom = g_settings_schema_source_lookup(source, CUSTOM_KEY, TRUE);
    g_autofree char *executable = g_file_read_link("/proc/self/exe", NULL);
    if (!media_schema || !custom || !executable)
        return run_portal_shortcut(requested, FALSE);
    g_autoptr(GSettings) media = g_settings_new_full(media_schema, NULL, NULL);
    g_autoptr(GSettings) teka = g_settings_new_full(custom, NULL, TEKA_PATH);
    g_autofree char *command = g_shell_quote(executable);
    Shortcut shortcut = {.media = media, .custom = custom, .teka = teka, .command = command};

    if (requested[0]) {
        guint key;
        GdkModifierType mods;
        if (!parse_shortcut(requested, &key, &mods)) {
            g_autofree char *text = g_strdup(requested);
            g_strstrip(text);
            if (g_ascii_strcasecmp(text, "super") == 0 ||
                g_ascii_strcasecmp(text, "super_l") == 0 ||
                g_ascii_strcasecmp(text, "super_r") == 0) {
                g_printerr("GNOME handles Super on its own. Custom shortcuts use Super with another key.\n");
                return 2;
            }
            g_printerr("Enter a key or combination, such as F8 or Ctrl + L, or run teka --key.\n");
            return 2;
        }
        g_autofree char *accelerator = gtk_accelerator_name(key, mods);
        const char *error = save_shortcut(&shortcut, accelerator);
        if (error) {
            g_printerr("%s\n", error);
            return 1;
        }
        g_autofree char *label = gtk_accelerator_get_label(key, mods);
        g_print("Teka shortcut: %s\n", label);
        return 0;
    }

    g_setenv("GSK_RENDERER", "cairo", FALSE);
    g_autoptr(GtkApplication) app = gtk_application_new(NULL, G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(show_chooser), &shortcut);
    int status = g_application_run(G_APPLICATION(app), 0, NULL);
    g_free(shortcut.pending);
    return status;
}
