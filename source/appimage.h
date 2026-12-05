#ifndef TEKA_APPIMAGE_H
#define TEKA_APPIMAGE_H

#include <gio/gio.h>

gboolean teka_appimage_name_matches(const char *name);
GStrv teka_appimages_scan(GCancellable *cancellable);

#endif
