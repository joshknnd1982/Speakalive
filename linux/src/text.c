/* text.c - makes what is typed into what a module of Speech Dispatcher takes
 * (see text.h).
 *
 * A module gets SSML.  Plain text goes to it in pieces of some paragraphs, so
 * that a whole book needs neither much memory nor much time before the first
 * word; text with markup goes in one piece, because a tag may reach from its
 * start to its end. */
#include <string.h>

#include "shared.h"
#include "text.h"

/* In bytes: from here on, a piece ends at the next such place. */
#define END_AT_PARAGRAPH  1200
#define END_AT_SENTENCE   2400
#define END_AT_LINE       4000
#define END_AT_BLANK      5000
#define END_ANYWHERE      8000

static void piece_free(gpointer data)
{
    Piece *p = data;
    g_free(p->ssml);
    g_free(p);
}

void text_free(Prepared *p)
{
    if (!p) return;
    g_ptr_array_free(p->pieces, TRUE);
    g_array_free(p->words, TRUE);
    g_free(p);
}

static void add_piece(Prepared *p, GString *ssml, gboolean spoken)
{
    Piece *piece = g_new0(Piece, 1);
    piece->ssml = g_string_free(ssml, FALSE);
    piece->spoken = spoken;
    g_ptr_array_add(p->pieces, piece);
}

/* One character of ordinary text.  Characters that XML does not allow, and the
 * place holder of a picture, become blanks. */
static void put_char(GString *out, const char *p, const char *next)
{
    gunichar u = g_utf8_get_char(p);
    switch (u) {
    case '&': g_string_append(out, "&amp;"); return;
    case '<': g_string_append(out, "&lt;");  return;
    case '>': g_string_append(out, "&gt;");  return;
    case '\n': case '\t': g_string_append_c(out, (char)u); return;
    }
    if (u < 0x20 || u == 0x7F || u == 0xFFFC || u == 0xFFFE || u == 0xFFFF) g_string_append_c(out, ' ');
    else g_string_append_len(out, p, next - p);
}

static gboolean blank(gunichar u) { return u < 0x20 || g_unichar_isspace(u); }

/* The word that starts at 'p' (not at a blank), as it will be selected: from
 * its first letter or digit to its last.  FALSE if it has none. */
static gboolean word_at(const char *p, gboolean stop_at_tag, int *before, int *length)
{
    int n = 0, first = -1, last = -1;
    for (; *p && !blank(g_utf8_get_char(p)); p = g_utf8_next_char(p), n++) {
        if (stop_at_tag && *p == '<') break;
        if (g_unichar_isalnum(g_utf8_get_char(p))) { if (first < 0) first = n; last = n; }
    }
    if (first < 0) return FALSE;
    *before = first;
    *length = last - first + 1;
    return TRUE;
}

static void put_mark(Prepared *out, GString *s, int at, int before, int length)
{
    Word w = { at + before, length };
    g_string_append_printf(s, "<mark name=\"w%u\"/>", out->words->len);
    g_array_append_val(out->words, w);
}

/* ---- plain text ------------------------------------------------------------ */

static gboolean ends_sentence(gunichar u)
{
    return u == '.' || u == '!' || u == '?' || u == 0x2026 || u == 0x3002 || u == 0xFF01 || u == 0xFF1F || u == 0x0964;
}

/* The end of the piece that starts at 'p'. */
static const char *piece_end(const char *p, gboolean short_pieces)
{
    const char *s;
    gunichar last = 0;                       /* the last character that is no blank and no quote */
    gboolean any = FALSE;
    for (s = p; *s; s = g_utf8_next_char(s)) {
        gunichar u = g_utf8_get_char(s);
        gsize n = (gsize)(s - p);
        if (short_pieces && any && ((ends_sentence(last) && blank(u)) || (u == '\n' && n > 0))) return s;
        if (u == '\n') {
            const char *l = s + 1;
            while (*l == ' ' || *l == '\t' || *l == '\r') l++;
            if (n >= END_AT_PARAGRAPH && (*l == '\n' || ends_sentence(last) || last == ':')) return s;
            if (n >= END_AT_LINE) return s;
        }
        if (n >= END_AT_SENTENCE && ends_sentence(last) && (blank(u) || last >= 0x3000)) return s;
        if (n >= END_AT_BLANK && blank(u)) return s;
        if (n >= END_ANYWHERE) return s;
        if (!blank(u)) {
            any |= g_unichar_isalnum(u);
            if (u != '"' && u != '\'' && u != ')' && u != 0x201D && u != 0x2019 && u != 0xBB) last = u;
        }
    }
    return s;
}

static void plain(Prepared *out, const char *text, gboolean marks, gboolean short_pieces)
{
    const char *p = text;
    int at = 0;                                          /* in characters */
    while (*p) {
        const char *end;
        GString *s;
        gboolean spoken = FALSE, in_word = FALSE;
        while (*p && blank(g_utf8_get_char(p))) { p = g_utf8_next_char(p); at++; }
        if (!*p) break;
        end = piece_end(p, short_pieces);
        s = g_string_new("<speak>");
        while (p < end) {
            const char *next = g_utf8_next_char(p);
            gunichar u = g_utf8_get_char(p);
            int before, length;
            if (blank(u)) in_word = FALSE;
            else if (!in_word) {
                in_word = TRUE;
                if (marks && word_at(p, FALSE, &before, &length)) put_mark(out, s, at, before, length);
            }
            if (u > ' ') spoken = TRUE;
            put_char(s, p, next);
            p = next;
            at++;
        }
        g_string_append(s, "</speak>");
        add_piece(out, s, spoken);
    }
}

/* ---- text with markup --------------------------------------------------------- */

/* The length of an entity such as &lt; or &#233;, or 0. */
static int entity_length(const char *p)
{
    static const char *const known[] = { "&amp;", "&lt;", "&gt;", "&quot;", "&apos;" };
    guint i;
    for (i = 0; i < G_N_ELEMENTS(known); i++) if (g_str_has_prefix(p, known[i])) return (int)strlen(known[i]);
    if (p[1] == '#') {
        const char *e = p + 2;
        gboolean hex = (*e == 'x' || *e == 'X');
        if (hex) e++;
        for (i = 0; hex ? g_ascii_isxdigit(e[i]) : g_ascii_isdigit(e[i]); i++) ;
        if (i && i < 8 && e[i] == ';') return (int)(e - p) + (int)i + 1;
    }
    return 0;
}

/* The end of the tag that starts at 'p', behind its '>'. */
static const char *tag_end(const char *p)
{
    char quote = 0;
    gboolean declaration = (p[1] == '?' || p[1] == '!');       /* ends at the next '>', as in the check */
    for (p++; *p; p++) {
        if (quote) { if (*p == quote) quote = 0; }
        else if (!declaration && (*p == '"' || *p == '\'')) quote = *p;
        else if (*p == '>') return p + 1;
    }
    return p;
}

static gboolean tag_is(const char *p, const char *name)       /* <name or </name */
{
    gsize n = strlen(name);
    p++;
    if (*p == '/') p++;
    return !strncmp(p, name, n) && !g_ascii_isalnum(p[n]) && p[n] != '-' && p[n] != ':';
}

/* What stands in these is not read as words. */
static gboolean no_marks_inside(const char *p)
{
    return tag_is(p, "say-as") || tag_is(p, "sub") || tag_is(p, "phoneme");
}

static gboolean has_codes(const char *text, const EngineKind *kind)
{
    for (; kind->codes != CODES_NONE && *text; text++) if (engine_code_length(kind->codes, text)) return TRUE;
    return FALSE;
}

static void with_markup(Prepared *out, const char *text, const EngineKind *kind, gboolean marks)
{
    GString *s = g_string_new(NULL);
    const char *p = text;
    int at = 0, quiet = 0;                               /* quiet: inside a tag that takes no marks */
    gboolean spoken = FALSE, in_word = FALSE, own_speak = FALSE;
    /* An engine sets its codes back at places it chooses, and marks would add such places. */
    if (has_codes(text, kind)) marks = FALSE;

    while (*p) {
        int code = engine_code_length(kind->codes, p), before, length;
        const char *next = g_utf8_next_char(p);
        gunichar u = g_utf8_get_char(p);
        if (code) {                                      /* the engine's own: its signs must arrive as they are */
            const char *end = p + code;
            if (p[0] == '~' && p[1] == '|') {                    /* "say what is waiting": nothing waits here */
                p = end;
                at += 2;
                continue;
            }
            if (kind->codes == CODES_KEYNOTE && *p == '~') {     /* ~r50] of the Windows library is [r50] here */
                g_string_append_c(s, '[');
                p++;
                at++;
            }
            for (; p < end; p = next, at++) { next = g_utf8_next_char(p); put_char(s, p, next); }
            spoken = TRUE;
            in_word = TRUE;
            continue;
        }
        if (*p == '<') {
            const char *end = tag_end(p);
            if (p[1] != '?' && p[1] != '!') {            /* declarations and comments say nothing */
                if (tag_is(p, "speak") && !spoken && p[1] != '/') own_speak = TRUE;
                if (no_marks_inside(p) && end - p > 2 && end[-2] != '/') quiet += p[1] == '/' ? -1 : 1;
                g_string_append_len(s, p, end - p);
                if (tag_is(p, "sub") || tag_is(p, "audio")) spoken = TRUE;
            }
            at += (int)g_utf8_strlen(p, end - p);
            p = end;
            in_word = FALSE;
            continue;
        }
        if (blank(u)) in_word = FALSE;
        else if (!in_word) {
            in_word = TRUE;
            if (marks && quiet <= 0 && word_at(p, TRUE, &before, &length)) put_mark(out, s, at, before, length);
        }
        if (u > ' ') spoken = TRUE;
        if (*p == '&') {
            int n = entity_length(p);
            if (n) {
                g_string_append_len(s, p, n);
                p += n;
                at += n;
                continue;
            }
        }
        put_char(s, p, next);
        p = next;
        at++;
    }
    if (!own_speak) {
        g_string_prepend(s, "<speak>");
        g_string_append(s, "</speak>");
    }
    add_piece(out, s, spoken);
}

/* ---- both ------------------------------------------------------------------------ */

Prepared *text_prepare(const char *text, TextMode mode, const EngineKind *kind, gboolean marks, gboolean short_pieces)
{
    Prepared *out = g_new0(Prepared, 1);
    out->pieces = g_ptr_array_new_with_free_func(piece_free);
    out->words = g_array_new(FALSE, FALSE, sizeof(Word));
    if (mode == TEXT_MARKUP && (shared_has_markup(text) || strchr(text, '&') || has_codes(text, kind)))
        with_markup(out, text, kind, marks);
    else
        plain(out, text, marks, short_pieces);
    return out;
}

char *text_for_check(const char *text, const EngineKind *kind)
{
    GString *s = g_string_new(NULL);
    while (*text) {
        int code = engine_code_length(kind->codes, text);
        if (!code) { g_string_append_c(s, *text++); continue; }
        for (; code > 0; code--, text++) {
            if (*text == '<') g_string_append(s, "&lt;");
            else if (*text == '>') g_string_append(s, "&gt;");
            else g_string_append_c(s, *text);
        }
    }
    return g_string_free(s, FALSE);
}
