#ifndef TEKA_COMMANDS_H
#define TEKA_COMMANDS_H

#include <gio/gio.h>

typedef enum {
    TEKA_COMMAND_PLAYBACK,
    TEKA_COMMAND_VOLUME,
    TEKA_COMMAND_WEB,
} TekaCommandKind;

typedef struct {
    TekaCommandKind kind;
    const char *name;
    const char *icon;
    const char *method;
    const char *capability;
    gint64 seek_offset;
} TekaCommand;

gboolean teka_command_open_web(const char *terms, GAppLaunchContext *context, GError **error);
const TekaCommand *teka_commands(gsize *count);
gboolean teka_command_matches(const TekaCommand *command, const char *query);
int teka_command_parse_volume(const char *query);
void teka_media_execute_async(const TekaCommand *command, int volume, GCancellable *cancellable,
                              GAsyncReadyCallback callback, gpointer data);
gboolean teka_media_execute_finish(GAsyncResult *result, GError **error);

#endif
