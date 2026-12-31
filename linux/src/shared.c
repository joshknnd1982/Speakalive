/* shared.c - the parts of the Windows program that this one uses unchanged:
 * the check of the markup, the text of a web page, the date and the time as
 * sentences, the file with the voice names.  They are in src/shared. */
#include <glib.h>

#include "win.h"
#include "shared.h"

void *Mem_Alloc(SIZE_T n) { return g_malloc0(n ? n : 1); }
void *Mem_ReAlloc(void *p, SIZE_T n) { return g_realloc(p, n ? n : 1); }
void  Mem_Free(void *p) { g_free(p); }

#include "../../src/shared/textutil.h"
#include "../../src/shared/sentences.h"
#include "../../src/shared/markup.h"
#include "../../src/shared/voicenames.h"
#include "../../src/shared/htmltext.h"

char *shared_check_markup(const char *text)
{
    const char *why = CheckMarkup(text);
    /* a name longer than the 63 bytes the check keeps may be cut inside a letter */
    return why ? g_utf8_make_valid(why, -1) : NULL;
}

gboolean shared_has_markup(const char *text) { return TextHasMarkup(text); }

char *shared_signed(int v)
{
    char b[16];
    FormatSigned(v, b, sizeof(b));
    return g_strdup(b);
}

char *shared_date(int day_of_week, int day, int month, int year)
{
    char b[80];
    DateSentence(b, day_of_week, day, month, year);
    return g_strdup(b);
}

char *shared_time(int hour, int minute)
{
    char b[40];
    TimeSentence(b, hour, minute);
    return g_strdup(b);
}

char *shared_html_to_text(const char *html)
{
    char *raw = HtmlToText(html), *valid, *out, *d;
    const char *s;
    if (!raw) return NULL;
    valid = g_utf8_make_valid(raw, -1);      /* a page can name characters that do not exist */
    g_free(raw);
    out = d = g_malloc(strlen(valid) + 1);
    for (s = valid; *s; s++) if (*s != '\r') *d++ = *s;     /* Windows ends its lines with CR LF */
    *d = 0;
    g_free(valid);
    return out;
}

/* ---- the characters of Windows-1252 ------------------------------------ */

static const guint16 cp1252[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178
};

char *shared_from_windows(const char *s, gssize len)
{
    GString *out = g_string_new(NULL);
    gssize i;
    if (len < 0) len = (gssize)strlen(s);
    for (i = 0; i < len; i++) {
        guchar c = (guchar)s[i];
        gunichar u = (c >= 0x80 && c < 0xA0) ? cp1252[c - 0x80] : c;
        if (u) g_string_append_unichar(out, u);
        else if (c) g_string_append_unichar(out, 0xFFFD);
    }
    return g_string_free(out, FALSE);
}

/* NULL if it holds a character that Windows-1252 does not have */
char *shared_to_windows(const char *utf8)
{
    GString *out = g_string_new(NULL);
    const char *p;
    int i;
    for (p = utf8; *p; p = g_utf8_next_char(p)) {
        gunichar u = g_utf8_get_char(p);
        if (u < 0x80 || (u >= 0xA0 && u < 0x100)) { g_string_append_c(out, (char)u); continue; }
        for (i = 0; i < 32; i++) if (cp1252[i] == u) break;
        if (i == 32) { g_string_free(out, TRUE); return NULL; }
        g_string_append_c(out, (char)(0x80 + i));
    }
    return g_string_free(out, FALSE);
}

/* ---- the file with the voice names --------------------------------------- */

char *shared_names_write(GHashTable *names, int *count)
{
    GString *out = g_string_new(SA_VNBACKUP_HDR "\r\n");
    GList *keys = g_list_sort(g_hash_table_get_keys(names), (GCompareFunc)strcmp), *k;
    char *windows, *utf8;
    *count = 0;
    for (k = keys; k; k = k->next) {
        const char *friendly = g_hash_table_lookup(names, k->data);
        char *line = g_malloc(strlen(k->data) + strlen(friendly) + 4);
        VoiceNamesLine(line, k->data, friendly);
        g_string_append(out, line);
        g_free(line);
        (*count)++;
    }
    g_list_free(keys);
    utf8 = g_string_free(out, FALSE);
    /* Windows reads the file in its own code page, so it is written in that one if the names allow it */
    windows = shared_to_windows(utf8);
    if (!windows) return utf8;
    g_free(utf8);
    return windows;
}

static GHashTable *reading;
static void one_name(const char *orig, const char *friendly)
{
    g_hash_table_replace(reading, g_strdup(orig), g_strdup(friendly));
}

int shared_names_read(const char *data, gsize len, GHashTable *names)
{
    char *text = g_utf8_validate(data, (gssize)len, NULL) ? g_strndup(data, len) : shared_from_windows(data, (gssize)len);
    int n;
    reading = names;
    n = VoiceNamesRead(text, (DWORD)strlen(text), one_name);
    g_free(text);
    return n;
}
