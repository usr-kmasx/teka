#ifndef TEKA_CATALOG_H
#define TEKA_CATALOG_H

#include <gio/gio.h>

typedef struct {
    GAppInfo *info;
    char *path;
    char *name;
    char *name_key;
    char *search_key;
} TekaApp;

GPtrArray *teka_catalog_load(GStrv appimages);
const char *teka_app_id(const TekaApp *app);
gboolean teka_app_launch(TekaApp *app, GAppLaunchContext *context, GError **error);
GPtrArray *teka_catalog_search(GPtrArray *catalog, const char *query);

#endif
