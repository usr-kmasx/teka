#ifndef TEKA_SHORTCUT_PORTAL_H
#define TEKA_SHORTCUT_PORTAL_H

#include <libportal/portal.h>

char *teka_portal_trigger(const char *accelerator);
void teka_portal_bind(XdpPortal *portal, const char *trigger, GCancellable *cancellable,
                      GAsyncReadyCallback callback, gpointer data);
XdpGlobalShortcutsSession *teka_portal_bind_finish(GAsyncResult *result, GError **error);
char *teka_portal_saved_trigger(void);
gboolean teka_portal_save_trigger(const char *executable, const char *trigger, GError **error);
void teka_portal_toggle(XdpGlobalShortcutsSession *session, const char *shortcut,
                        guint64 timestamp, GVariant *options, gpointer data);

#endif
