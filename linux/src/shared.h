/* shared.h - what this program uses of src/shared (see shared.c).
 * Strings are UTF-8, and what is returned is freed with g_free. */
#ifndef SPEAKALIVE_SHARED_H
#define SPEAKALIVE_SHARED_H

#include <glib.h>

char    *shared_check_markup(const char *text);          /* NULL: nothing is wrong */
gboolean shared_has_markup(const char *text);
char    *shared_signed(int v);
char    *shared_date(int day_of_week, int day, int month, int year);
char    *shared_time(int hour, int minute);
char    *shared_html_to_text(const char *html);

/* Text of a Windows computer in its western code page, 1252. */
char    *shared_from_windows(const char *s, gssize len);
char    *shared_to_windows(const char *utf8);

/* The .savn file: a table of original names and the user's own names. */
char    *shared_names_write(GHashTable *names, int *count);
int      shared_names_read(const char *data, gsize len, GHashTable *names);   /* -1: not such a file */

#endif
