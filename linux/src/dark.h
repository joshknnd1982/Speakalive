/* dark.h - the dark theme, and whether the desktop has one. */
#ifndef SPEAKALIVE_DARK_H
#define SPEAKALIVE_DARK_H

#include <gtk/gtk.h>

void     dark_open(void (*desktop_changed)(void));
gboolean dark_desktop(void);             /* the desktop is set to dark */
void     dark_set(gboolean on);
void     dark_dress(GtkWidget *window);  /* each new window: gives it the colours of now */

#endif
