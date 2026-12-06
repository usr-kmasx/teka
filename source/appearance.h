#pragma once

#include <gtk/gtk.h>

GKeyFile *teka_appearance_config(void);
char *teka_appearance_colors(GKeyFile *config);
GdkTexture *teka_appearance_logo(GKeyFile *config);
