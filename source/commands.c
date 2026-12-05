#include "commands.h"
#include <gio/gdesktopappinfo.h>

#define MPRIS_PREFIX "org.mpris.MediaPlayer2."
#define MPRIS_PATH "/org/mpris/MediaPlayer2"
#define MPRIS_PLAYER "org.mpris.MediaPlayer2.Player"
#define BUS_TIMEOUT_MS 500

G_LOCK_DEFINE_STATIC(last_toggle_player);
static char *last_toggle_player;

static const TekaCommand commands[] = {
    {.name = "!play/pause", .icon = "media-playback-start-symbolic", .method = "PlayPause"},
    {.name = "!stop",       .icon = "media-playback-stop-symbolic",  .method = "Stop"},
    {.name = "!next",       .icon = "media-skip-forward-symbolic",   .method = "Next",     .capability = "CanGoNext"},
    {.name = "!previous",   .icon = "media-skip-backward-symbolic",  .method = "Previous", .capability = "CanGoPrevious"},
    {.name = "!forward",    .icon = "media-seek-forward-symbolic",  .method = "Seek",     .capability = "CanSeek",
     .seek_offset = 10 * G_USEC_PER_SEC},
    {.name = "!rewind",     .icon = "media-seek-backward-symbolic", .method = "Seek",     .capability = "CanSeek",
     .seek_offset = -10 * G_USEC_PER_SEC},
    {.kind = TEKA_COMMAND_VOLUME, .name = "!volume", .icon = "audio-volume-high-symbolic"},
    {.kind = TEKA_COMMAND_WEB, .name = "!web", .icon = "web-browser-symbolic"},
};

const TekaCommand *teka_commands(gsize *count)
{
    *count = G_N_ELEMENTS(commands);
    return commands;
}

gboolean teka_command_matches(const TekaCommand *command, const char *query)
{
    if (query[0] != '!')
        return FALSE;

    gsize length = strcspn(query, " \t");
    if (query[length])
        return (command->kind == TEKA_COMMAND_VOLUME || command->kind == TEKA_COMMAND_WEB)
            && length == strlen(command->name)
            && g_ascii_strncasecmp(command->name, query, length) == 0;
    return g_ascii_strncasecmp(command->name, query, length) == 0;
}

int teka_command_parse_volume(const char *query)
{
    const gsize prefix_length = sizeof("!volume") - 1;
    if (g_ascii_strncasecmp(query, "!volume", prefix_length) != 0
        || !g_ascii_isspace(query[prefix_length]))
        return -1;

    guint64 volume;
    g_autofree char *value = g_strdup(query + prefix_length);
    return g_ascii_string_to_unsigned(g_strstrip(value), 10, 0, 100, &volume, NULL)
        ? (int)volume : -1;
}

static GAppInfo *find_browser(void)
{
    GAppInfo *browser = g_app_info_get_default_for_uri_scheme("https");
    if (!browser)
        browser = g_app_info_get_default_for_uri_scheme("http");
    if (browser)
        return browser;

    GList *apps = g_app_info_get_all();
    for (GList *item = apps; item; item = item->next) {
        GAppInfo *app = item->data;
        if (!G_IS_DESKTOP_APP_INFO(app) || !g_app_info_should_show(app))
            continue;

        const char *categories = g_desktop_app_info_get_categories(G_DESKTOP_APP_INFO(app));
        g_auto(GStrv) values = categories ? g_strsplit(categories, ";", -1) : NULL;
        if (values && g_strv_contains((const char * const *)values, "WebBrowser")
            && (!browser || g_strcmp0(g_app_info_get_id(app), g_app_info_get_id(browser)) < 0))
            browser = app;
    }

    if (browser)
        g_object_ref(browser);
    g_list_free_full(apps, g_object_unref);
    return browser;
}

gboolean teka_command_open_web(const char *terms, GAppLaunchContext *context, GError **error)
{
    g_autoptr(GAppInfo) browser = find_browser();
    if (!browser) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "No web browser found.");
        return FALSE;
    }

    g_autofree char *query = g_strdup(terms ? terms : "");
    if (!*g_strstrip(query))
        return g_app_info_launch(browser, NULL, context, error);

    g_autofree char *escaped = g_uri_escape_string(query, NULL, FALSE);
    g_autofree char *url = g_strconcat("https://www.google.com/search?q=", escaped, NULL);
    GList uri = {.data = url};
    return g_app_info_launch_uris(browser, &uri, context, error);
}

static gboolean supports(GVariant *properties, const char *capability)
{
    gboolean value = FALSE;
    return g_variant_lookup(properties, capability, "b", &value) && value;
}

static int playback_rank(GVariant *properties)
{
    const char *status = "";
    g_variant_lookup(properties, "PlaybackStatus", "&s", &status);
    if (g_str_equal(status, "Playing"))
        return 2;
    return g_str_equal(status, "Paused") ? 1 : 0;
}

static gboolean set_system_volume(int volume, GCancellable *cancellable, GError **error)
{
    if (g_cancellable_set_error_if_cancelled(cancellable, error))
        return FALSE;

    g_autofree char *percentage = g_strdup_printf("%d%%", volume);
    const char *argv[] = {"pactl", "set-sink-volume", "@DEFAULT_SINK@", percentage, NULL};
    g_autoptr(GSubprocess) process = g_subprocess_newv(argv,
        G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, error);
    return process && g_subprocess_wait_check(process, cancellable, error);
}

static gboolean execute(const TekaCommand *command, GCancellable *cancellable,
                        GError **error)
{
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, cancellable, error);
    if (!bus)
        return FALSE;

    g_autoptr(GVariant) names_reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames", NULL, G_VARIANT_TYPE("(as)"),
        G_DBUS_CALL_FLAGS_NONE, BUS_TIMEOUT_MS, cancellable, error);
    if (!names_reply)
        return FALSE;

    g_autoptr(GVariant) names = g_variant_get_child_value(names_reply, 0);
    GVariantIter iter;
    const char *name, *player = NULL;
    gboolean toggle = g_str_equal(command->method, "PlayPause");
    g_autofree char *last_player = NULL;
    if (toggle) {
        G_LOCK(last_toggle_player);
        last_player = g_strdup(last_toggle_player);
        G_UNLOCK(last_toggle_player);
    }
    int best_rank = -1;
    const char *method = command->method;
    g_variant_iter_init(&iter, names);

    while (!g_cancellable_is_cancelled(cancellable) && g_variant_iter_next(&iter, "&s", &name)) {
        if (!g_str_has_prefix(name, MPRIS_PREFIX))
            continue;

        g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, name, MPRIS_PATH,
            "org.freedesktop.DBus.Properties", "GetAll", g_variant_new("(s)", MPRIS_PLAYER), G_VARIANT_TYPE("(a{sv})"),
            G_DBUS_CALL_FLAGS_NO_AUTO_START, BUS_TIMEOUT_MS, cancellable, NULL);
        if (!reply)
            continue;

        g_autoptr(GVariant) properties = g_variant_get_child_value(reply, 0);
        if (!supports(properties, "CanControl"))
            continue;

        int rank = playback_rank(properties);
        const char *candidate_method = command->method;
        const char *capability = command->capability;
        if (toggle) {
            candidate_method = rank == 2 ? "Pause" : "Play";
            capability = rank == 2 ? "CanPause" : "CanPlay";
        }
        if (capability && !supports(properties, capability))
            continue;

        gboolean prefer_candidate = g_strcmp0(name, last_player) == 0 ||
            (g_strcmp0(player, last_player) != 0 && g_strcmp0(name, player) < 0);
        if (rank > best_rank || (rank == best_rank && prefer_candidate)) {
            best_rank = rank;
            player = name;
            method = candidate_method;
        }
    }

    if (g_cancellable_set_error_if_cancelled(cancellable, error))
        return FALSE;
    if (!player) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                            "No media player supports this command.");
        return FALSE;
    }

    GVariant *arguments = command->seek_offset ? g_variant_new("(x)", command->seek_offset) : NULL;
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(bus, player, MPRIS_PATH, MPRIS_PLAYER,
        method, arguments, G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NO_AUTO_START,
        BUS_TIMEOUT_MS, cancellable, error);
    if (result && toggle) {
        G_LOCK(last_toggle_player);
        g_free(last_toggle_player);
        last_toggle_player = g_strdup(player);
        G_UNLOCK(last_toggle_player);
    }
    return result != NULL;
}

typedef struct {
    const TekaCommand *command;
    int volume;
} MediaRequest;

static void execute_task(GTask *task, gpointer source, gpointer task_data, GCancellable *cancellable)
{
    (void)source;
    g_autoptr(GError) error = NULL;
    MediaRequest *request = task_data;
    gboolean success = request->command->kind == TEKA_COMMAND_PLAYBACK
        ? execute(request->command, cancellable, &error)
        : set_system_volume(request->volume, cancellable, &error);
    if (success)
        g_task_return_boolean(task, TRUE);
    else
        g_task_return_error(task, g_steal_pointer(&error));
}

void teka_media_execute_async(const TekaCommand *command, int volume, GCancellable *cancellable,
                              GAsyncReadyCallback callback, gpointer data)
{
    g_autoptr(GTask) task = g_task_new(NULL, cancellable, callback, data);
    if (command->kind == TEKA_COMMAND_VOLUME && (volume < 0 || volume > 100)) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                                "Enter a volume from 0 to 100.");
        return;
    }
    MediaRequest *request = g_new(MediaRequest, 1);
    *request = (MediaRequest){.command = command, .volume = volume};
    g_task_set_task_data(task, request, g_free);
    g_task_run_in_thread(task, execute_task);
}

gboolean teka_media_execute_finish(GAsyncResult *result, GError **error)
{
    return g_task_propagate_boolean(G_TASK(result), error);
}
