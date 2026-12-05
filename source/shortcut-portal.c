#include "shortcut-portal.h"
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#define SHORTCUT_ID "toggle-teka"
#define TRIGGER_KEY "X-Teka-GlobalShortcut"

char *teka_portal_trigger(const char *accelerator)
{
    guint key;
    GdkModifierType mods;
    if (!gtk_accelerator_parse(accelerator, &key, &mods) || !key)
        return NULL;

    const char *name = gdk_keyval_name(key);
    if (!name || strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != strlen(name)
        || (mods & ~(GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)))
        return NULL;

    return g_strconcat(mods & GDK_CONTROL_MASK ? "CTRL+" : "",
                       mods & GDK_ALT_MASK ? "ALT+" : "",
                       mods & GDK_SHIFT_MASK ? "SHIFT+" : "",
                       mods & GDK_SUPER_MASK ? "LOGO+" : "", name, NULL);
}

static void bind_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GTask) task = data;
    XdpGlobalShortcutsSession *session = XDP_GLOBAL_SHORTCUTS_SESSION(source);
    g_autoptr(GError) error = NULL;
    g_autoptr(GPtrArray) assigned = xdp_global_shortcuts_session_bind_shortcuts_finish(session, result, &error);
    if (!assigned) {
        xdp_global_shortcuts_session_close(session);
        g_task_return_error(task, g_steal_pointer(&error));
        return;
    }

    for (guint i = 0; i < assigned->len; i++) {
        XdpGlobalShortcutAssigned *shortcut = g_ptr_array_index(assigned, i);
        if (g_str_equal(xdp_global_shortcut_assigned_get_shortcut_id(shortcut), SHORTCUT_ID)) {
            if (!g_task_return_error_if_cancelled(task)) {
                g_task_return_pointer(task, g_object_ref(session), g_object_unref);
                return;
            }
            xdp_global_shortcuts_session_close(session);
            return;
        }
    }

    xdp_global_shortcuts_session_close(session);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                            "The desktop did not assign the shortcut.");
}

static void session_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GTask) task = data;
    g_autoptr(GError) error = NULL;
    g_autoptr(XdpGlobalShortcutsSession) session =
        xdp_portal_create_global_shortcuts_session_finish(XDP_PORTAL(source), result, &error);
    if (!session) {
        g_task_return_error(task, g_steal_pointer(&error));
        return;
    }

    g_autoptr(GPtrArray) shortcuts = g_ptr_array_new_with_free_func((GDestroyNotify)xdp_global_shortcut_free);
    g_ptr_array_add(shortcuts, xdp_global_shortcut_new(SHORTCUT_ID, "Open or close Teka",
                                                      g_task_get_task_data(task)));
    xdp_global_shortcuts_session_bind_shortcuts(session, shortcuts, "", g_task_get_cancellable(task),
                                               bind_ready, g_object_ref(task));
}

void teka_portal_bind(XdpPortal *portal, const char *trigger, GCancellable *cancellable,
                      GAsyncReadyCallback callback, gpointer data)
{
    GTask *task = g_task_new(portal, cancellable, callback, data);
    g_task_set_task_data(task, g_strdup(trigger), g_free);
    xdp_portal_create_global_shortcuts_session(portal, cancellable, session_ready, task);
}

XdpGlobalShortcutsSession *teka_portal_bind_finish(GAsyncResult *result, GError **error)
{
    return g_task_propagate_pointer(G_TASK(result), error);
}

static char *autostart_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "autostart", "local.teka.Shortcut.desktop", NULL);
}

char *teka_portal_saved_trigger(void)
{
    g_autofree char *path = autostart_path();
    g_autoptr(GKeyFile) entry = g_key_file_new();
    if (!g_key_file_load_from_file(entry, path, G_KEY_FILE_NONE, NULL))
        return NULL;
    return g_key_file_get_string(entry, G_KEY_FILE_DESKTOP_GROUP, TRIGGER_KEY, NULL);
}

gboolean teka_portal_save_trigger(const char *executable, const char *trigger, GError **error)
{
    g_autofree char *path = autostart_path();
    g_autofree char *directory = g_path_get_dirname(path);
    if (g_mkdir_with_parents(directory, 0700) != 0) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Could not create the autostart directory.");
        return FALSE;
    }

    g_autoptr(GKeyFile) entry = g_key_file_new();
    if (g_file_test(path, G_FILE_TEST_EXISTS)
        && (!g_key_file_load_from_file(entry, path, G_KEY_FILE_NONE, error)
            || !g_key_file_has_key(entry, G_KEY_FILE_DESKTOP_GROUP, TRIGGER_KEY, NULL))) {
        if (error && !*error)
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_EXISTS, "Another entry uses the Teka autostart path.");
        return FALSE;
    }

    g_autoptr(GString) exec = g_string_new("\"");
    for (const char *ch = executable; *ch; ch++) {
        if (strchr("\\\"$`", *ch))
            g_string_append_c(exec, '\\');
        if (*ch == '%')
            g_string_append_c(exec, '%');
        g_string_append_c(exec, *ch);
    }
    g_string_append(exec, "\" --key-listen");
    g_key_file_set_string(entry, G_KEY_FILE_DESKTOP_GROUP, "Type", "Application");
    g_key_file_set_string(entry, G_KEY_FILE_DESKTOP_GROUP, "Name", "Teka Shortcut");
    g_key_file_set_string(entry, G_KEY_FILE_DESKTOP_GROUP, "Exec", exec->str);
    g_key_file_set_boolean(entry, G_KEY_FILE_DESKTOP_GROUP, "NoDisplay", TRUE);
    g_key_file_set_string(entry, G_KEY_FILE_DESKTOP_GROUP, TRIGGER_KEY, trigger);
    return g_key_file_save_to_file(entry, path, error);
}

void teka_portal_toggle(XdpGlobalShortcutsSession *session, const char *shortcut,
                        guint64 timestamp, GVariant *options, gpointer data)
{
    (void)session;
    (void)timestamp;
    if (!g_str_equal(shortcut, SHORTCUT_ID))
        return;

    const char *token = NULL;
    g_variant_lookup(options, "activation_token", "&s", &token);
    g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
    if (token && *token)
        g_subprocess_launcher_setenv(launcher, "XDG_ACTIVATION_TOKEN", token, TRUE);

    g_autoptr(GError) error = NULL;
    g_autoptr(GSubprocess) child = g_subprocess_launcher_spawn(launcher, &error, data, NULL);
    if (!child)
        g_printerr("Could not open Teka: %s\n", error->message);
}
