/* dialogs.h - the messages and the small windows. */
#ifndef SPEAKALIVE_DIALOGS_H
#define SPEAKALIVE_DIALOGS_H

#include <gtk/gtk.h>

#include "engines.h"
#include "savefile.h"

#define APP_TITLE "Speakalive"

extern GtkWidget *main_window;

typedef enum { ASK_OK, ASK_YES_NO, ASK_YES_NO_CANCEL, ASK_RECOVER } Ask;     /* ASK_RECOVER: yes or no, and Escape is yes */

/* Shows a message and waits.  Gives GTK_RESPONSE_YES, _NO, _CANCEL or _OK. */
int   message(const char *title, GtkMessageType type, Ask ask, const char *text);

/* These give NULL when the user cancels. */
char *ask_line(const char *title, const char *label, const char *hint, const char *start);
char *ask_audio_file(SaveFormat *format);
char *ask_save_file(const char *title, const char *kind, const char *pattern, const char *extension, const char *name);
char *ask_open_file(const char *title, const char *kind, const char *pattern);

void  show_tags(const EngineInfo *engine);

/* The label of a control: its letter with Alt goes there, and screen readers read it. */
GtkWidget *label_for(const char *text, GtkWidget *control);

#endif
