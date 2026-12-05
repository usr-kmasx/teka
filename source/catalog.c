#include "catalog.h"
#include "appimage.h"
#include <gio/gdesktopappinfo.h>
#include <stdlib.h>
#include <string.h>

static char *search_key(const char *value)
{
    g_autofree char *folded = g_utf8_casefold(value, -1);
    g_autofree char *normalized = g_utf8_normalize(folded, -1, G_NORMALIZE_NFKD);
    GString *result = g_string_new(NULL);

    for (const char *cursor = normalized; *cursor; cursor = g_utf8_next_char(cursor)) {
        gunichar ch = g_utf8_get_char(cursor);
        if (!g_unichar_ismark(ch))
            g_string_append_unichar(result, ch);
    }
    return g_string_free(result, FALSE);
}

static void app_free(gpointer data)
{
    TekaApp *app = data;
    g_clear_object(&app->info);
    g_free(app->path);
    g_free(app->name);
    g_free(app->name_key);
    g_free(app->search_key);
    g_free(app);
}

const char *teka_app_id(const TekaApp *app)
{
    return app->path ? app->path : g_app_info_get_id(app->info);
}

gboolean teka_app_launch(TekaApp *app, GAppLaunchContext *context, GError **error)
{
    if (!app->path)
        return g_app_info_launch(app->info, NULL, context, error);

    g_auto(GStrv) environment = g_app_launch_context_get_environment(context);
    char *argv[] = {app->path, NULL};
    return g_spawn_async(NULL, argv, environment, G_SPAWN_DEFAULT, NULL, NULL, NULL, error);
}

static int compare_apps(gconstpointer a, gconstpointer b)
{
    const TekaApp *left = *(TekaApp * const *)a;
    const TekaApp *right = *(TekaApp * const *)b;
    int order = g_strcmp0(left->name_key, right->name_key);
    return order ? order : g_strcmp0(teka_app_id(left), teka_app_id(right));
}

GPtrArray *teka_catalog_load(GStrv appimages)
{
    GPtrArray *catalog = g_ptr_array_new_with_free_func(app_free);
    g_autoptr(GHashTable) integrated = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GList *entries = g_app_info_get_all();

    for (GList *item = entries; item; item = item->next) {
        GAppInfo *info = item->data;
        if (!G_IS_DESKTOP_APP_INFO(info) || !g_app_info_should_show(info))
            continue;

        GDesktopAppInfo *desktop = G_DESKTOP_APP_INFO(info);
        const char * const *keywords = g_desktop_app_info_get_keywords(desktop);
        g_autofree char *tags = keywords ? g_strjoinv(" ", (char **)keywords) : g_strdup("");
        const char *name = g_app_info_get_display_name(info);
        const char *generic = g_desktop_app_info_get_generic_name(desktop);
        g_autofree char *fields = g_strdup_printf("%s %s %s %s %s",
            name, g_app_info_get_name(info), g_app_info_get_id(info),
            generic ? generic : "", tags);

        TekaApp *app = g_new0(TekaApp, 1);
        app->info = g_object_ref(info);
        app->name = g_strdup(name);
        app->name_key = search_key(name);
        app->search_key = search_key(fields);
        g_ptr_array_add(catalog, app);

        const char *command = g_app_info_get_commandline(info);
        g_auto(GStrv) argv = NULL;
        if (command && g_shell_parse_argv(command, NULL, &argv, NULL)
            && g_path_is_absolute(argv[0]) && teka_appimage_name_matches(argv[0])) {
            char *resolved = realpath(argv[0], NULL);
            if (resolved)
                g_hash_table_add(integrated, resolved);
        }
    }

    for (guint i = 0; appimages && appimages[i]; i++) {
        if (g_hash_table_contains(integrated, appimages[i]))
            continue;

        TekaApp *app = g_new0(TekaApp, 1);
        app->path = g_strdup(appimages[i]);
        app->name = g_filename_display_basename(app->path);
        if (teka_appimage_name_matches(app->name))
            app->name[strlen(app->name) - (sizeof(".AppImage") - 1)] = '\0';
        app->name_key = search_key(app->name);
        g_autofree char *fields = g_strdup_printf("%s AppImage", app->name);
        app->search_key = search_key(fields);
        g_ptr_array_add(catalog, app);
    }

    g_list_free_full(entries, g_object_unref);
    g_ptr_array_sort(catalog, compare_apps);
    return catalog;
}

GPtrArray *teka_catalog_search(GPtrArray *catalog, const char *query)
{
    GPtrArray *matches = g_ptr_array_new();
    g_autofree char *key = search_key(query);
    g_auto(GStrv) words = g_strsplit_set(g_strstrip(key), " \t\n", -1);
    guint preferred = 0;

    for (guint i = 0; i < catalog->len; i++) {
        TekaApp *app = g_ptr_array_index(catalog, i);
        gboolean match = TRUE;

        for (guint j = 0; words[j]; j++) {
            if (!strstr(app->search_key, words[j])) {
                match = FALSE;
                break;
            }
        }
        if (!match)
            continue;

        if (g_str_has_prefix(app->name_key, key))
            g_ptr_array_insert(matches, preferred++, app);
        else
            g_ptr_array_add(matches, app);
    }
    return matches;
}
