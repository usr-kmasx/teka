#include "appimage.h"
#include <fcntl.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

gboolean teka_appimage_name_matches(const char *name)
{
    const size_t suffix_length = sizeof(".AppImage") - 1;
    size_t length = strlen(name);
    return length > suffix_length
        && g_ascii_strcasecmp(name + length - suffix_length, ".AppImage") == 0;
}

static gboolean has_appimage_header(const char *path)
{
    int fd = g_open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK, 0);
    if (fd < 0)
        return FALSE;

    struct stat info;
    unsigned char header[11];
    gboolean valid = fstat(fd, &info) == 0 && S_ISREG(info.st_mode)
        && read(fd, header, sizeof(header)) == sizeof(header)
        && memcmp(header, "\177ELF", 4) == 0
        && header[8] == 'A' && header[9] == 'I'
        && (header[10] == 1 || header[10] == 2);
    close(fd);
    return valid;
}

static void scan_directory(const char *root, GPtrArray *paths, GHashTable *seen,
                           GCancellable *cancellable)
{
    if (!g_path_is_absolute(root) || g_cancellable_is_cancelled(cancellable))
        return;

    g_autoptr(GDir) directory = g_dir_open(root, 0, NULL);
    if (!directory)
        return;

    const char *entry;
    while (!g_cancellable_is_cancelled(cancellable) && (entry = g_dir_read_name(directory))) {
        if (entry[0] == '.')
            continue;

        g_autofree char *path = g_build_filename(root, entry, NULL);
        struct stat info;
        if (g_lstat(path, &info) != 0)
            continue;

        if (S_ISDIR(info.st_mode)) {
            scan_directory(path, paths, seen, cancellable);
        } else if ((S_ISREG(info.st_mode) || S_ISLNK(info.st_mode))
                   && teka_appimage_name_matches(entry)) {
            g_autofree char *resolved = realpath(path, NULL);
            if (resolved && !g_hash_table_contains(seen, resolved)
                && has_appimage_header(resolved)) {
                g_hash_table_add(seen, resolved);
                g_ptr_array_add(paths, g_steal_pointer(&resolved));
            }
        }
    }
}

static int compare_paths(gconstpointer left, gconstpointer right)
{
    return g_strcmp0(*(char * const *)left, *(char * const *)right);
}

GStrv teka_appimages_scan(GCancellable *cancellable)
{
    g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
    GPtrArray *paths = g_ptr_array_new();
    const char *configured = g_getenv("TEKA_APPIMAGE_DIRS");

    if (configured) {
        g_auto(GStrv) roots = g_strsplit(configured, G_SEARCHPATH_SEPARATOR_S, -1);
        for (guint i = 0; roots[i]; i++)
            scan_directory(roots[i], paths, seen, cancellable);
    } else {
        const char *home = g_get_home_dir();
        g_autofree char *apps = g_build_filename(home, "Applications", NULL);
        g_autofree char *images = g_build_filename(home, "AppImages", NULL);
        g_autofree char *downloads = g_build_filename(home, "Downloads", NULL);
        g_autofree char *desktop = g_build_filename(home, "Desktop", NULL);
        const char *user_downloads = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
        const char *user_desktop = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP);

        scan_directory(apps, paths, seen, cancellable);
        scan_directory(images, paths, seen, cancellable);
        scan_directory(user_downloads && !g_str_equal(user_downloads, home) ? user_downloads : downloads,
                       paths, seen, cancellable);
        /* An XDG directory can be set to HOME to indicate that it is disabled. */
        if (user_desktop && !g_str_equal(user_desktop, home))
            scan_directory(user_desktop, paths, seen, cancellable);
        else
            scan_directory(desktop, paths, seen, cancellable);
    }

    g_ptr_array_sort(paths, compare_paths);
    g_ptr_array_add(paths, NULL);
    return (GStrv)g_ptr_array_free(paths, FALSE);
}
