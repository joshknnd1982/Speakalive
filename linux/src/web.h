/* web.h - fetches a web page and reduces it to readable text. */
#ifndef SPEAKALIVE_WEB_H
#define SPEAKALIVE_WEB_H

#include <glib.h>

typedef struct {
    guint  number;       /* the one web_fetch gave                                  */
    char  *text;         /* NULL: nothing was loaded, or it could not be read       */
    gsize  bytes;        /* downloaded                                              */
    int    error;        /* the number of the network error, or 0                   */
    char  *error_text;   /* and what it means                                       */
} WebPage;

/* Works in a thread of its own; 'done' is called in the window's thread and owns the page. */
guint web_fetch(const char *url, void (*done)(WebPage *page));
void  web_page_free(WebPage *page);

/* The text of a page as UTF-8; 'charset' is what the server said, or NULL. */
char *web_decode(const char *data, gsize length, const char *charset);

#endif
