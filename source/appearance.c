#include "appearance.h"
#include <glib/gstdio.h>
#include <string.h>

#define APPEARANCE_GROUP "Appearance"
#define LOGO_COLOR "#a0ccfa"

GKeyFile *teka_appearance_config(void)
{
    GKeyFile *config = g_key_file_new();
    g_autofree char *directory = g_build_filename(g_get_user_config_dir(), "teka", NULL);
    g_autofree char *path = g_build_filename(directory, "config.ini", NULL);
    g_autoptr(GError) error = NULL;

    if (!g_key_file_load_from_file(config, path, G_KEY_FILE_NONE, &error) &&
        g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT) &&
        g_mkdir_with_parents(directory, 0700) == 0) {
        g_autoptr(GFile) sample = g_file_new_for_uri("resource:///local/teka/Launcher/config.ini");
        g_autoptr(GFile) destination = g_file_new_for_path(path);
        g_file_copy(sample, destination, G_FILE_COPY_NONE, NULL, NULL, NULL, NULL);
        g_key_file_load_from_file(config, path, G_KEY_FILE_NONE, NULL);
    }

    return config;
}

static char *read_color(GKeyFile *config, const char *key, const char *fallback)
{
    g_autofree char *value = g_key_file_get_string(config, APPEARANCE_GROUP, key, NULL);
    if (value && strlen(value) == 7 && value[0] == '#' &&
        strspn(value + 1, "0123456789abcdefABCDEF") == 6)
        return g_steal_pointer(&value);

    return g_strdup(fallback);
}

char *teka_appearance_colors(GKeyFile *config)
{
    g_autofree char *accent = read_color(config, "accent-color", "#345baa");
    g_autofree char *top = read_color(config, "panel-top", "#184482");
    g_autofree char *middle = read_color(config, "panel-middle", "#091831");
    g_autofree char *bottom = read_color(config, "panel-bottom", "#000000");
    g_autoptr(GError) error = NULL;
    double opacity = g_key_file_get_double(config, APPEARANCE_GROUP, "panel-opacity", &error);
    if (error || !(opacity >= 0 && opacity <= 1))
        opacity = 0.80;

    char alpha[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_formatd(alpha, sizeof alpha, "%.6f", opacity);
    return g_strdup_printf(
        "@define-color teka_accent %s;"
        "@define-color teka_panel_top alpha(%s,%s);"
        "@define-color teka_panel_middle alpha(%s,%s);"
        "@define-color teka_panel_bottom alpha(%s,%s);",
        accent, top, alpha, middle, alpha, bottom, alpha);
}

GdkTexture *teka_appearance_logo(GKeyFile *config)
{
    g_autofree char *color = read_color(config, "logo-color", LOGO_COLOR);
    if (g_ascii_strcasecmp(color, LOGO_COLOR) == 0)
        return NULL;

    g_autoptr(GBytes) resource = g_resources_lookup_data(
        "/local/teka/Launcher/icons/local.teka.Launcher.svg", G_RESOURCE_LOOKUP_FLAGS_NONE, NULL);
    if (!resource)
        return NULL;

    gsize length;
    const char *svg = g_bytes_get_data(resource, &length);
    g_autoptr(GString) colored = g_string_new_len(svg, length);
    g_string_replace(colored, LOGO_COLOR, color, 1);
    g_autoptr(GInputStream) stream = g_memory_input_stream_new_from_data(
        colored->str, colored->len, NULL);
    g_autoptr(GdkPixbuf) pixbuf = gdk_pixbuf_new_from_stream_at_scale(
        stream, 28, 28, TRUE, NULL, NULL);
    if (!pixbuf)
        return NULL;

    g_autoptr(GBytes) pixels = gdk_pixbuf_read_pixel_bytes(pixbuf);
    GdkMemoryFormat format = gdk_pixbuf_get_has_alpha(pixbuf)
        ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8;
    return gdk_memory_texture_new(gdk_pixbuf_get_width(pixbuf),
        gdk_pixbuf_get_height(pixbuf), format, pixels, gdk_pixbuf_get_rowstride(pixbuf));
}
