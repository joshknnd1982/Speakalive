/* test_parts.c - tests the parts that need no window, no engine and no sound.
 *
 * Those in src/shared are the ones the Windows program uses too; their cases
 * are the ones of tools/test_markup.c, test_datetime.c, test_hasmarkup.c and
 * test_vbackup.c. */
#include <glib/gstdio.h>
#include <string.h>

#include "engines.h"
#include "languages.h"
#include "player.h"
#include "savefile.h"
#include "shared.h"
#include "text.h"
#include "web.h"

static int failed, passed;

static void check(const char *what, gboolean good)
{
    if (good) passed++; else { failed++; printf("FAIL  %s\n", what); }
}

static void same(const char *what, char *got, const char *want)       /* frees 'got' */
{
    if (!g_strcmp0(got, want)) passed++;
    else { failed++; printf("FAIL  %s\n      got  %s\n      want %s\n", what, got ? got : "(nothing)", want ? want : "(nothing)"); }
    g_free(got);
}

/* ---- src/shared ------------------------------------------------------------ */

static void test_markup(void)
{
    static const char *const good[] = {
        "<prosody rate=\"slow\">hi</prosody>", "before <break time=\"500ms\"/> after", "just some text, 5 > 3 even", "",
        "<?xml version=\"1.0\"?><speak>a</speak>", "<!-- a > b --> x", "<a b='x>y'>z</a>"
    };
    static const char *const markup[] = {
        "Hello <emph>there</emph>", "<rate speed=\"-3\"/>slower", "done</voice>", "<speak version=\"1.0\">hi</speak>",
        "<?xml version=\"1.0\"?>", "<!-- a comment -->"
    };
    static const char *const none[] = {
        "Hello world", "This is a test of Microsoft Mary.", "It's 75 degrees & sunny today", "", "5 < 6 apples", "a < b and c", "end with a bare <"
    };
    guint i;
    for (i = 0; i < G_N_ELEMENTS(good); i++) same(good[i], shared_check_markup(good[i]), NULL);
    same("missing closing tag", shared_check_markup("<emphasis>hello there"),
         "The tag <emphasis> was opened but never closed - add a matching </emphasis>.");
    same("too few quotes", shared_check_markup("<prosody rate=\"slow>hi</prosody>"),
         "A quote mark is not matched in the tag <prosody ...> - check for a missing or extra quote around an attribute value.");
    same("too many quotes", shared_check_markup("<prosody rate=\"slow\"\">hi</prosody>"),
         "A quote mark is not matched in the tag <prosody ...> - check for a missing or extra quote around an attribute value.");
    same("< instead of >", shared_check_markup("<prosody rate=\"slow\"<hi"),
         "Inside the tag <prosody ...> there is a '<' before the '>' that should close it. Did you mean '>', or is a '>' missing?");
    same("mismatched tags", shared_check_markup("<a><b>x</a></b>"),
         "The closing tag </a> does not match the open tag <b> - tags must be closed in the order they were opened.");
    same("stray closing tag", shared_check_markup("hello</prosody>"),
         "There is a closing tag </prosody> with no matching opening tag before it.");
    same("no tag name", shared_check_markup("a < b is true"),
         "A '<' is followed by a space or nothing, so it reads as a literal less-than sign. To speak a literal <, write it as &lt;.");
    same("an open tag", shared_check_markup("<break time"), "The tag <break ...> was opened with '<' but never closed with '>'.");
    for (i = 0; i < G_N_ELEMENTS(markup); i++) check(markup[i], shared_has_markup(markup[i]));
    for (i = 0; i < G_N_ELEMENTS(none); i++) check(none[i], !shared_has_markup(none[i]));
}

static void test_sentences(void)
{
    static const struct { int dow, month, day, year; const char *want; } dates[] = {
        { 6, 7, 11, 2026, "Saturday, July 11th, 2026" },   { 0, 1, 1, 2000, "Sunday, January 1st, 2000" },
        { 1, 2, 2, 2001, "Monday, February 2nd, 2001" },   { 2, 3, 3, 2002, "Tuesday, March 3rd, 2002" },
        { 3, 4, 4, 2003, "Wednesday, April 4th, 2003" },   { 4, 12, 12, 2012, "Thursday, December 12th, 2012" },
        { 5, 11, 13, 2013, "Friday, November 13th, 2013" }, { 6, 5, 21, 2021, "Saturday, May 21st, 2021" },
        { 0, 8, 22, 2022, "Sunday, August 22nd, 2022" },   { 1, 9, 23, 2023, "Monday, September 23rd, 2023" },
        { 2, 10, 31, 2031, "Tuesday, October 31st, 2031" }
    };
    static const struct { int hour, minute; const char *want; } times[] = {
        { 16, 42, "4:42 PM" }, { 0, 0, "12:00 AM" }, { 12, 0, "12:00 PM" }, { 9, 5, "9:05 AM" }, { 23, 59, "11:59 PM" }, { 1, 0, "1:00 AM" }
    };
    guint i;
    for (i = 0; i < G_N_ELEMENTS(dates); i++)
        same("date", shared_date(dates[i].dow, dates[i].day, dates[i].month, dates[i].year), dates[i].want);
    for (i = 0; i < G_N_ELEMENTS(times); i++) same("time", shared_time(times[i].hour, times[i].minute), times[i].want);
    same("a plus", shared_signed(3), "+3");
    same("a minus", shared_signed(-10), "-10");
    same("nothing", shared_signed(0), "0");
}

static GHashTable *new_names(void) { return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free); }

static void test_names(void)
{
    GHashTable *names = new_names(), *back = new_names();
    char *file;
    int n = 0;
    g_hash_table_insert(names, g_strdup("Adult Female #1, American English (TruVoice)"), g_strdup("Bridget"));
    g_hash_table_insert(names, g_strdup("Microsoft Sam"), g_strdup("Sammy the Snake"));
    g_hash_table_insert(names, g_strdup("English (America)+Annie"), g_strdup("J\303\274rgen"));       /* ü */
    file = shared_names_write(names, &n);
    check("three names are written", n == 3);
    check("the first line and the line ends of Windows", g_str_has_prefix(file, "Speakalive Voice Names 1\r\n") && g_str_has_suffix(file, "\r\n"));
    check("in the code page of Windows", strstr(file, "J\374rgen\r\n") != NULL);
    check("three names are read", shared_names_read(file, strlen(file), back) == 3);
    same("a name with signs", g_strdup(g_hash_table_lookup(back, "Adult Female #1, American English (TruVoice)")), "Bridget");
    same("a name with \303\274", g_strdup(g_hash_table_lookup(back, "English (America)+Annie")), "J\303\274rgen");
    g_free(file);

    g_hash_table_insert(names, g_strdup("Anna"), g_strdup("\320\220\320\275\320\275\320\260"));         /* Cyrillic */
    file = shared_names_write(names, &n);
    check("letters Windows-1252 does not have make it UTF-8", g_utf8_validate(file, -1, NULL) && strstr(file, "\320\220\320\275") != NULL);
    check("and it is read again", shared_names_read(file, strlen(file), back) == 4);
    same("with them", g_strdup(g_hash_table_lookup(back, "Anna")), "\320\220\320\275\320\275\320\260");
    g_free(file);

    g_hash_table_remove_all(back);
    {
        static const char raw[] = "Speakalive Voice Names 1\nAlpha\tFirst\nno-tab-here\n\nOmega\tLast";
        check("lines without a tab are left out", shared_names_read(raw, sizeof(raw) - 1, back) == 2);
        same("the last line needs no line end", g_strdup(g_hash_table_lookup(back, "Omega")), "Last");
        check("another file is refused", shared_names_read("Something else\r\na\tb\r\n", 21, back) == -1);
        check("a file without names", shared_names_read("Speakalive Voice Names 1\r\n", 26, back) == 0);
    }
    g_hash_table_unref(names);
    g_hash_table_unref(back);
}

static void test_web(void)
{
    char *s;
    same("a page", shared_html_to_text("<html><head><title>T</title><style>p { x }</style><script>var a = '<p>';</script></head><body><!-- no -->"
         "<h1>Head&nbsp;line</h1>\n<p>One &amp; two &lt;three&gt;<br>four &#233; &#x20AC;</p><ul><li>a</li><li>b</li></ul></body></html>"),
         "T\nHead line\nOne & two <three>\nfour \303\251 \342\202\254\na\nb");
    same("no text", shared_html_to_text("<html><body><img src='x'></body></html>"), "");
    same("UTF-8", web_decode("caf\303\251", 5, NULL), "caf\303\251");
    same("the server names the characters", web_decode("\317\360\350", 3, "windows-1251"), "\320\237\321\200\320\270");
    s = web_decode("<meta charset=\"koi8-r\">\360\322\311", 26, NULL);
    check("the page names them", strstr(s, "\320\237\321\200\320\270") != NULL);
    g_free(s);
    same("nobody does", web_decode("caf\351 \223x\224", 8, NULL), "caf\303\251 \342\200\234x\342\200\235");
}

/* ---- text for a module --------------------------------------------------------- */

static char *prepared(const char *text, TextMode mode, const char *module, gboolean marks)      /* the pieces, with | between */
{
    Prepared *p = text_prepare(text, mode, engine_kind(module), marks, FALSE);
    GString *s = g_string_new(NULL);
    guint i;
    for (i = 0; i < p->pieces->len; i++) g_string_append_printf(s, "%s%s", i ? "|" : "", ((Piece *)p->pieces->pdata[i])->ssml);
    text_free(p);
    return g_string_free(s, FALSE);
}

static void test_words(const char *text, TextMode mode)
{
    Prepared *p = text_prepare(text, mode, engine_kind("espeak-ng"), TRUE, FALSE);
    guint i;
    check("there are words", p->words->len > 0);
    for (i = 0; i < p->words->len; i++) {
        Word w = g_array_index(p->words, Word, i);
        char *word = g_utf8_substring(text, w.start, w.start + w.length);
        gunichar first = g_utf8_get_char(word), last = g_utf8_get_char(g_utf8_find_prev_char(word, word + strlen(word)));
        if (!g_unichar_isalnum(first) || !g_unichar_isalnum(last) || strpbrk(word, " \n<>")) {
            printf("FAIL  the word %u of %s: %s\n", i, text, word);
            failed++;
        } else passed++;
        g_free(word);
    }
    text_free(p);
}

static void test_text(void)
{
    GString *book = g_string_new(NULL);
    Prepared *p;
    guint i;
    same("plain", prepared("Hello.", TEXT_LITERAL, "espeak-ng", FALSE), "<speak>Hello.</speak>");
    same("signs as they stand", prepared("a <b> & c", TEXT_LITERAL, "espeak-ng", FALSE), "<speak>a &lt;b&gt; &amp; c</speak>");
    same("tags", prepared("a <break time=\"1s\"/> b", TEXT_MARKUP, "espeak-ng", FALSE), "<speak>a <break time=\"1s\"/> b</speak>");
    same("an entity stays, a lone & does not", prepared("a &lt; b & c", TEXT_MARKUP, "espeak-ng", FALSE), "<speak>a &lt; b &amp; c</speak>");
    same("a speak tag of the user's own", prepared("<?xml version=\"1.0\"?><speak version=\"1.0\">a</speak>", TEXT_MARKUP, "espeak-ng", FALSE),
         "<speak version=\"1.0\">a</speak>");
    same("marks", prepared("\"One,\" two - three", TEXT_LITERAL, "espeak-ng", TRUE),
         "<speak><mark name=\"w0\"/>\"One,\" <mark name=\"w1\"/>two - <mark name=\"w2\"/>three</speak>");
    same("codes of the engine", prepared("one [r50] two", TEXT_MARKUP, "keynote-gold", TRUE), "<speak>one [r50] two</speak>");
    same("codes as on Windows", prepared("~f200]Hello ~|~f60]low ~ or ~x", TEXT_MARKUP, "keynote-gold", FALSE), "<speak>[f200]Hello [f60]low ~ or ~x</speak>");
    same("codes switched off", prepared("~f200]Hello", TEXT_LITERAL, "keynote-gold", FALSE), "<speak>~f200]Hello</speak>");
    same("codes with <<", prepared("one <<S9 two>> three", TEXT_MARKUP, "provoice", FALSE), "<speak>one &lt;&lt;S9 two&gt;&gt; three</speak>");
    same("a full stop at the start", prepared(".5 is half", TEXT_LITERAL, "espeak-ng", FALSE), "<speak>.5 is half</speak>");
    same("only blanks", prepared(" \n\t ", TEXT_LITERAL, "espeak-ng", FALSE), "");
    same("a check does not see codes", text_for_check("a <<S9 b>> <i>c</i>", engine_kind("provoice")), "a &lt;&lt;S9 b&gt;&gt; <i>c</i>");
    same("but sees them for others", text_for_check("a <<S9 b>>", engine_kind("espeak-ng")), "a <<S9 b>>");
    test_words("Hello, \"world\"! It's 5 o'clock (\303\251t\303\251).\n\nNew - line\342\200\246 end.", TEXT_LITERAL);
    test_words("Hello <prosody rate=\"slow\">slow world</prosody> &amp; more &#233; text", TEXT_MARKUP);

    for (i = 0; i < 4000; i++) g_string_append_printf(book, "Sentence number %u of \303\251 long book.%s", i, i % 7 ? " " : "\n\n");
    p = text_prepare(book->str, TEXT_LITERAL, engine_kind("espeak-ng"), FALSE, FALSE);
    check("a book comes in pieces", p->pieces->len > 20 && p->pieces->len < 400);
    {
        GString *all = g_string_new(NULL);
        const char *a, *b;
        gboolean ends = TRUE;
        for (i = 0; i < p->pieces->len; i++) {
            const char *s = ((Piece *)p->pieces->pdata[i])->ssml;
            gsize n = strlen(s) - 15;
            g_string_append_len(all, s + 7, (gssize)n);
            while (n && (s[7 + n - 1] == ' ' || s[7 + n - 1] == '\n')) n--;       /* the blanks at the end of the book */
            ends = ends && n && s[7 + n - 1] == '.';
        }
        check("each ends with a sentence", ends);
        for (a = all->str, b = book->str; ; a++, b++) {          /* nothing is lost: only the blanks differ */
            while (*a == ' ' || *a == '\n') a++;
            while (*b == ' ' || *b == '\n') b++;
            if (!*a || *a != *b) break;
        }
        check("and nothing of it is lost", !*a && !*b);
        g_string_free(all, TRUE);
    }
    text_free(p);
    p = text_prepare("One. Two! \"Three?\" Four", TEXT_LITERAL, engine_kind("x-generic"), FALSE, TRUE);
    check("short pieces are sentences", p->pieces->len == 4);
    text_free(p);
    g_string_free(book, TRUE);
}

static void test_codes(void)
{
    static const struct { const char *module, *text; int length; } cases[] = {
        { "keynote-gold", "[r-50] x", 6 }, { "keynote-gold", "[never closed", 0 }, { "softvoice", "{{rate 300}} x", 12 }, { "softvoice", "{one}", 0 },
        { "provoice", "<<S9 words>> x", 12 }, { "acuvoice", "\\Spd=250\\ x", 9 }, { "acuvoice", "\\ no", 0 }, { "prose2000", "\\e[200r x", 7 },
        { "prose2000", "\\e200r", 0 }, { "reloq", "`vs80 x", 5 }, { "reloq", "`[.1tEst] x", 9 }, { "reloq", "` x", 0 }, { "espeak-ng", "[[x]]", 0 }
    };
    guint i;
    for (i = 0; i < G_N_ELEMENTS(cases); i++) check(cases[i].text, engine_code_length(engine_kind(cases[i].module)->codes, cases[i].text) == cases[i].length);
    same("the name of a tab", g_strdup(engine_kind("keynote-gold")->display), "BestSpeech");
    check("a module nobody knows", engine_kind("something-new")->display == NULL && engine_kind("something-new")->tags != NULL);
}

static void test_languages(void)
{
    same("a language", language_name("de"), "German");
    same("with a region", language_name("en-US"), "English, United States");
    same("written with _", language_name("pt_BR"), "Portuguese, Brazil");
    same("special", language_name("en-gb-x-rp"), "English, Received Pronunciation");
    same("unknown", language_name("xx-yy"), "xx-yy");
    same("a region that is not known", language_name("en-XY"), "English, XY");
    same("none", language_name(""), "Other");
    check("the same", language_fits("en-us", "en_US.UTF-8") == 3);
    check("without a region", language_fits("de", "de_AT.UTF-8") == 2);
    check("another region", language_fits("en-GB", "en_US.UTF-8") == 1);
    check("another language", language_fits("af", "en_US.UTF-8") == 0 && language_fits("eng", "en") == 0 && language_fits("en", "C") == 0);
}

/* ---- sound -------------------------------------------------------------------------- */

static guint32 get32(const char *p) { const guint8 *b = (const guint8 *)p; return b[0] | b[1] << 8 | b[2] << 16 | (guint32)b[3] << 24; }

static void test_sound(void)
{
    static gint16 tone[22050];
    char *folder = g_dir_make_tmp("speakalive-XXXXXX", NULL), *path = g_build_filename(folder, "a.wav", NULL), *data, *why = NULL;
    gsize n;
    guint i, k;
    Conform c = { 0 };
    const gint16 *out;
    SaveFile *f;
    for (i = 0; i < G_N_ELEMENTS(tone); i++) tone[i] = (gint16)((i / 25 % 2 ? 1 : -1) * 8000);

    for (k = 0; k < 2; k++) {
        f = savefile_open(path, SAVE_WAV, k == 1, &why);
        check("a file is opened", f != NULL);
        for (i = 0; i < 22050; i += 1000) savefile_sound(f, tone + i, MIN(1000, 22050 - i), 1, 22050);
        savefile_silence_at_seam(f, 0.5);
        savefile_sound(f, tone, 11025, 1, 11025);       /* an engine that changes its rate */
        check("it is closed", savefile_close(f, &why));
        check("it can be read", g_file_get_contents(path, &data, &n, NULL));
        check("its length", n > 44 && get32(data + 4) == n - 8 && get32(data + 40) == n - 44 && ABS((int)(n - 44) - (int)(k + 1) * 2 * (22050 + 11025 + 22050)) < 100);
        check("its header", !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WAVEfmt ", 8) && data[22] == (char)(k + 1) && get32(data + 24) == 22050
              && get32(data + 28) == 22050 * 2 * (k + 1) && data[34] == 16);
        if (k) check("both sides are alike", data[44] == data[46] && data[45] == data[47] && !memcmp(data + 44 + 4 * 500, data + 46 + 4 * 500, 2));
        g_free(data);
    }
    g_free(path);
    path = g_build_filename(folder, "a.mp3", NULL);
    f = savefile_open(path, SAVE_MP3, TRUE, &why);
    for (i = 0; i < 5; i++) savefile_sound(f, tone, 22050, 1, 22050);
    check("an MP3 file is closed", savefile_close(f, &why));
    check("it can be read", g_file_get_contents(path, &data, &n, NULL));
    check("it is MP3 with 128 kilobits", (guint8)data[0] == 0xFF && ((guint8)data[1] & 0xE0) == 0xE0 && n > 78000 && n < 84000);
    g_free(data);
    g_unlink(path);
    f = savefile_open(path, SAVE_MP3, FALSE, &why);
    savefile_sound(f, tone, 22050, 1, 22050);
    savefile_cancel(f);
    check("nothing is left of a cancelled file", !g_file_test(path, G_FILE_TEST_EXISTS));
    f = savefile_open(path, SAVE_WAV, FALSE, &why);
    check("a file without sound is a failure", !savefile_close(f, &why) && why && !g_file_test(path, G_FILE_TEST_EXISTS));
    g_clear_pointer(&why, g_free);
    check("a folder that is not there", !savefile_open("/nowhere/a.wav", SAVE_WAV, FALSE, &why) && why);
    g_clear_pointer(&why, g_free);
    g_free(path);
    path = g_build_filename(folder, "a.wav", NULL);
    g_unlink(path);
    check("no other file is left", !g_rmdir(folder));
    g_free(path);
    g_free(folder);

    n = 100;
    out = conform(&c, tone, &n, 2, 16000);
    check("the first sound is not changed", out == tone && n == 100);
    n = 800;
    out = conform(&c, tone, &n, 1, 8000);
    check("another one is made like it", out != tone && ABS((int)n - 1600) <= 2 && out[2 * 700] == out[2 * 700 + 1]);
    conform_clear(&c);
}

int main(void)
{
    test_markup();
    test_sentences();
    test_names();
    test_web();
    test_text();
    test_codes();
    test_languages();
    test_sound();
    printf("%d passed, %d failed\n", passed, failed);
    return failed != 0;
}
