#ifndef SLAX_FBKEYBOARD_H
#define SLAX_FBKEYBOARD_H

#include <gtk/gtk.h>

void fbkeyboard_start(GtkWidget *anchor, const char *locale);
void fbkeyboard_set_locale(const char *locale);
void fbkeyboard_show_direct(gboolean direct);

#endif
