/* web.c - fetches a web page and reduces it to readable text (see web.h).
 *
 * The same as src/webread.c does with WinINet: 15 seconds for each stage, at
 * most 16 megabytes, redirects are followed, and the settings of the system for
 * a proxy are used.  What becomes of the HTML is in src/shared/htmltext.h. */
#include <curl/curl.h>
#include <gio/gio.h>
#include <string.h>

#include "shared.h"
#include "web.h"

#define MAX_FETCH (16u * 1024u * 1024u)   /* the same as on Windows: the rest of a larger page is left out */

typedef struct { char *url; WebPage *page; void (*done)(WebPage *); } Fetch;

void web_page_free(WebPage *p)
{
    if (!p) return;
    g_free(p->text); g_free(p->error_text);
    g_free(p);
}

/* What the page itself says about its characters: <meta charset="..."> or
 * <meta http-equiv=... content="text/html; charset=...">, near its start. */
static char *charset_in(const char *data, gsize length)
{
    char *head = g_ascii_strdown(data, (gssize)MIN(length, 4096)), *p, *out = NULL;
    for (p = head; *p && (p = strstr(p, "<meta")) && !out; p++) {
        char *end = strchr(p, '>'), *c = strstr(p, "charset=");
        gsize n;
        if (!end || !c || c > end) continue;
        c += 8;
        while (*c == '"' || *c == '\'' || *c == ' ') c++;
        n = strcspn(c, "\"' ;/>");
        if (n) out = g_strndup(c, n);
    }
    g_free(head);
    return out;
}

char *web_decode(const char *data, gsize length, const char *charset)
{
    char *said = NULL, *out = NULL, *plain;
    if (g_utf8_validate(data, (gssize)length, NULL)) return g_strndup(data, length);
    said = charset ? g_strdup(charset) : charset_in(data, length);
    if (said && g_ascii_strcasecmp(said, "utf-8") && g_ascii_strcasecmp(said, "iso-8859-1") && g_ascii_strcasecmp(said, "windows-1252"))
        out = g_convert_with_fallback(data, (gssize)length, "UTF-8", said, NULL, NULL, NULL, NULL);
    if (!out && said && !g_ascii_strcasecmp(said, "utf-8")) {       /* some broken letters in it */
        plain = g_strndup(data, length);
        out = g_utf8_make_valid(plain, -1);
        g_free(plain);
    }
    if (!out) out = shared_from_windows(data, (gssize)length);
    g_free(said);
    return out;
}

static size_t take(char *data, size_t size, size_t n, void *to)
{
    GByteArray *all = to;
    size_t len = size * n, room = MAX_FETCH - all->len;
    g_byte_array_append(all, (const guint8 *)data, (guint)MIN(len, room));
    return len <= room ? len : 0;         /* 0 ends the download */
}

/* The proxy that the desktop's settings name for this address. */
static char *proxy_for(const char *url)
{
    char **all = g_proxy_resolver_lookup(g_proxy_resolver_get_default(), url, NULL, NULL), *out = NULL;
    if (all && all[0] && g_ascii_strncasecmp(all[0], "direct", 6)) out = g_strdup(all[0]);
    g_strfreev(all);
    return out;
}

static gboolean give_back(gpointer data)
{
    Fetch *f = data;
    f->done(f->page);
    g_free(f->url);
    g_free(f);
    return G_SOURCE_REMOVE;
}

static gpointer fetch(gpointer data)
{
    Fetch *f = data;
    GByteArray *all = g_byte_array_new();
    CURL *c = curl_easy_init();
    CURLcode rc = CURLE_FAILED_INIT;
    char *proxy = proxy_for(f->url), *type = NULL, *charset = NULL;
    if (c) {
        curl_easy_setopt(c, CURLOPT_URL, f->url);
        curl_easy_setopt(c, CURLOPT_USERAGENT, "Speakalive");
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_MAXREDIRS, 20L);
        curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https,ftp");
        curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 15L);
        curl_easy_setopt(c, CURLOPT_TIMEOUT, 120L);      /* the window gives up long before */
        curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, take);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, all);
        if (proxy) curl_easy_setopt(c, CURLOPT_PROXY, proxy);
        rc = curl_easy_perform(c);
        if (curl_easy_getinfo(c, CURLINFO_CONTENT_TYPE, &type) == CURLE_OK && type) {
            char *low = g_ascii_strdown(type, -1), *at = strstr(low, "charset=");
            if (at) {
                at += 8;
                while (*at == '"' || *at == '\'') at++;
                charset = g_strndup(at, strcspn(at, "\"' ;"));
            }
            g_free(low);
        }
        curl_easy_cleanup(c);
    }
    f->page->bytes = all->len;
    if (all->len) {
        char *html;
        gsize n = all->len, i;
        for (i = 0; i < n; i++) if (!all->data[i]) all->data[i] = ' ';
        html = web_decode((const char *)all->data, n, charset);
        f->page->text = shared_html_to_text(html);
        g_free(html);
    } else if (rc != CURLE_OK) {
        f->page->error = (int)rc;
        f->page->error_text = g_strdup(curl_easy_strerror(rc));
    }
    g_byte_array_free(all, TRUE);
    g_free(proxy);
    g_free(charset);
    g_idle_add(give_back, f);
    return NULL;
}

guint web_fetch(const char *url, void (*done)(WebPage *page))
{
    static guint number;
    Fetch *f = g_new0(Fetch, 1);
    if (!number) curl_global_init(CURL_GLOBAL_DEFAULT);
    f->url = g_strdup(url);
    f->done = done;
    f->page = g_new0(WebPage, 1);
    f->page->number = ++number;
    g_thread_unref(g_thread_new("web", fetch, f));
    return f->page->number;
}
