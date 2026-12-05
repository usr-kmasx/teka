#include "commands.h"

static const char introspection[] =
    "<node><interface name='org.mpris.MediaPlayer2.Player'>"
    "<method name='Play'/><method name='Pause'/><method name='Stop'/><method name='Next'/>"
    "<method name='Seek'><arg type='x' direction='in'/></method>"
    "<property name='PlaybackStatus' type='s' access='read'/>"
    "<property name='CanControl' type='b' access='read'/>"
    "<property name='CanPause' type='b' access='read'/>"
    "<property name='CanPlay' type='b' access='read'/>"
    "<property name='CanGoNext' type='b' access='read'/>"
    "<property name='CanSeek' type='b' access='read'/>"
    "<property name='Volume' type='d' access='readwrite'/></interface></node>";

typedef struct {
    const char *status;
    gboolean can_next;
    double volume;
    guint calls;
    gint64 offset;
    char *method;
} Player;

static void method_call(GDBusConnection *connection, const char *sender, const char *path,
                        const char *interface, const char *method, GVariant *params,
                        GDBusMethodInvocation *invocation, gpointer data)
{
    (void)connection; (void)sender; (void)path; (void)interface;
    Player *player = data;
    player->calls++;
    g_free(player->method);
    player->method = g_strdup(method);
    if (g_str_equal(method, "Seek"))
        g_variant_get(params, "(x)", &player->offset);
    g_dbus_method_invocation_return_value(invocation, NULL);
}

static GVariant *get_property(GDBusConnection *connection, const char *sender,
                             const char *path, const char *interface, const char *name,
                             GError **error, gpointer data)
{
    (void)connection; (void)sender; (void)path; (void)interface; (void)error;
    Player *player = data;
    if (g_str_equal(name, "PlaybackStatus"))
        return g_variant_new_string(player->status);
    if (g_str_equal(name, "Volume"))
        return g_variant_new_double(player->volume);
    return g_variant_new_boolean(!g_str_equal(name, "CanGoNext") || player->can_next);
}

static gboolean set_property(GDBusConnection *connection, const char *sender, const char *path,
                            const char *interface, const char *name, GVariant *value,
                            GError **error, gpointer data)
{
    (void)connection; (void)sender; (void)path; (void)interface; (void)name; (void)error;
    Player *player = data;
    player->volume = g_variant_get_double(value);
    return TRUE;
}

static const GDBusInterfaceVTable service = {
    .method_call = method_call, .get_property = get_property, .set_property = set_property,
};

static GDBusConnection *open_player(const char *address, const char *name,
                                    GDBusInterfaceInfo *interface, Player *player)
{
    g_autoptr(GError) error = NULL;
    GDBusConnection *bus = g_dbus_connection_new_for_address_sync(address,
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, NULL, &error);
    g_assert_no_error(error);
    g_autoptr(GVariant) request = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", name, 0u), G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE,
        1000, NULL, &error);
    g_assert_no_error(error);
    g_assert_nonnull(request);
    g_assert_cmpuint(g_dbus_connection_register_object(bus, "/org/mpris/MediaPlayer2",
        interface, &service, player, NULL, &error), >, 0);
    g_assert_no_error(error);
    return bus;
}

static void complete(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source;
    g_autoptr(GError) error = NULL;
    g_assert_true(teka_media_execute_finish(result, &error));
    g_assert_no_error(error);
    g_main_loop_quit(data);
}

static void run_command(const char *name, int volume)
{
    gsize count;
    const TekaCommand *commands = teka_commands(&count);
    for (gsize i = 0; i < count; i++) {
        if (g_str_equal(commands[i].name, name)) {
            g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
            teka_media_execute_async(&commands[i], volume, NULL, complete, loop);
            g_main_loop_run(loop);
            return;
        }
    }
    g_error("Missing command: %s", name);
}

int main(void)
{
    gsize count;
    const TekaCommand *commands = teka_commands(&count);
    g_assert_cmpuint(count, ==, 8);
    for (gsize i = 0; i < count; i++) {
        g_assert_true(teka_command_matches(&commands[i], "!"));
        g_assert_false(teka_command_matches(&commands[i], "!help"));
        g_assert_cmpint(teka_command_matches(&commands[i], "!web"), ==,
                        commands[i].kind == TEKA_COMMAND_WEB);
        g_assert_cmpint(teka_command_matches(&commands[i], "!web café & música"), ==,
                        commands[i].kind == TEKA_COMMAND_WEB);
        g_assert_false(teka_command_matches(&commands[i], "!we café"));
        g_assert_false(teka_command_matches(&commands[i], "!playpause"));
        g_assert_false(teka_command_matches(&commands[i], "!pause"));
        g_assert_false(teka_command_matches(&commands[i], "!volumeup"));
        g_assert_false(teka_command_matches(&commands[i], "!volumedown"));
        g_assert_cmpint(teka_command_matches(&commands[i], "!volume 20"), ==,
                        g_str_equal(commands[i].name, "!volume"));
    }
    g_assert_cmpint(teka_command_parse_volume("!volume 20"), ==, 20);
    g_assert_cmpint(teka_command_parse_volume("!VOLUME   90 "), ==, 90);
    g_assert_cmpint(teka_command_parse_volume("!volume 0"), ==, 0);
    g_assert_cmpint(teka_command_parse_volume("!volume 100"), ==, 100);
    g_assert_cmpint(teka_command_parse_volume("!volume 101"), ==, -1);
    g_assert_cmpint(teka_command_parse_volume("!volume"), ==, -1);
    g_assert_cmpint(teka_command_parse_volume("!volume 20/90"), ==, -1);

    g_autoptr(GTestDBus) server = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(server);
    const char *address = g_test_dbus_get_bus_address(server);
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(introspection, NULL);
    Player paused = {.status = "Paused", .can_next = TRUE};
    Player playing = {.status = "Playing", .volume = 0.95};
    g_autoptr(GDBusConnection) first = open_player(address, "org.mpris.MediaPlayer2.alpha",
                                                   node->interfaces[0], &paused);
    g_autoptr(GDBusConnection) second = open_player(address, "org.mpris.MediaPlayer2.beta",
                                                    node->interfaces[0], &playing);
    run_command("!play/pause", -1);
    g_assert_cmpstr(playing.method, ==, "Pause");
    g_assert_cmpuint(paused.calls, ==, 0);
    playing.status = "Paused";
    run_command("!play/pause", -1);
    g_assert_cmpstr(playing.method, ==, "Play");
    g_assert_cmpuint(paused.calls, ==, 0);
    playing.status = "Playing";
    run_command("!stop", -1);
    g_assert_cmpstr(playing.method, ==, "Stop");
    run_command("!next", -1);
    g_assert_cmpstr(paused.method, ==, "Next");
    run_command("!forward", -1);
    g_assert_cmpint(playing.offset, ==, 10000000);
    run_command("!rewind", -1);
    g_assert_cmpint(playing.offset, ==, -10000000);
    g_autofree char *pactl = g_find_program_in_path("pactl");
    g_assert_nonnull(g_getenv("TEKA_TEST_PACTL"));
    g_assert_cmpstr(pactl, ==, g_getenv("TEKA_TEST_PACTL"));
    run_command("!volume", 20);
    run_command("!volume", 90);
    g_assert_cmpfloat(playing.volume, ==, 0.95);
    g_autofree char *calls = NULL;
    g_assert_true(g_file_get_contents(g_getenv("TEKA_TEST_AUDIO_CALLS"), &calls, NULL, NULL));
    g_assert_cmpstr(calls, ==, "set-sink-volume @DEFAULT_SINK@ 20%\n"
                               "set-sink-volume @DEFAULT_SINK@ 90%\n");

    g_free(paused.method);
    g_free(playing.method);
    g_print("Media commands, volume, and player selection: OK\n");
    return 0;
}
