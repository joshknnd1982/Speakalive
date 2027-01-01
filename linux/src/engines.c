/* engines.c - which speech engines this computer has (see engines.h).
 *
 * The modules are found the way Speech Dispatcher finds them: by the AddModule
 * lines of its speechd.conf, or without such lines by looking into its folders. */
#include <glob.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "engines.h"

/* ---- what the engines understand -----------------------------------------
 * Each table was made from the sources of the engine and of its module, and
 * holds only what really does something there. */

static const TagInfo tags_espeak[] = {
    { "<prosody rate=\"150%\">text</prosody>",   "Change the speed in percent of yours.  Also x-slow, slow, fast and x-fast." },
    { "<prosody pitch=\"+20%\">text</prosody>",  "Change the pitch in percent.  Also x-low, low, high and x-high." },
    { "<prosody range=\"x-low\">text</prosody>", "Change the melody.  Also low, high and x-high." },
    { "<prosody volume=\"50%\">text</prosody>",  "Change the volume in percent.  Also silent, soft, loud and x-loud." },
    { "<emphasis level=\"strong\">text</emphasis>", "Emphasise the enclosed text: reduced, moderate, strong or x-strong." },
    { "<break time=\"500ms\"/>",                 "Pause for the given number of milliseconds." },
    { "<say-as interpret-as=\"characters\">text</say-as>", "Speak the enclosed text one letter at a time." },
    { "<voice xml:lang=\"de\">Text</voice>",     "Speak the enclosed text in another language." },
    { "<voice gender=\"female\">text</voice>",   "Speak the enclosed text in a female voice.  Also male." },
    { "<sub alias=\"World Wide Web\">WWW</sub>", "Speak a substitute for the written text." },
    { "<tts:style field=\"punctuation\" mode=\"all\">text</tts:style>", "Speak the names of the punctuation marks inside." },
    { "<p>text</p>",                             "Mark a paragraph." },
    { "<s>text</s>",                             "Mark a sentence." },
    { NULL, NULL }
};

static const TagInfo tags_rhvoice[] = {
    { "<prosody rate=\"150%\">text</prosody>",   "Change the speed.  Only percent works, not words such as fast." },
    { "<prosody pitch=\"120%\">text</prosody>",  "Change the pitch, only in percent." },
    { "<prosody volume=\"50%\">text</prosody>",  "Change the volume, only in percent." },
    { "<break time=\"500ms\"/>",                 "Pause for the given length of time." },
    { "<say-as interpret-as=\"characters\">text</say-as>", "Speak the enclosed text one letter at a time." },
    { "<voice name=\"SLT\">text</voice>",        "Speak the enclosed text in another RHVoice voice." },
    { NULL, NULL }
};

static const TagInfo tags_openevv[] = {
    { "<break/>",                                "Pause as after a sentence.  A length of time is not obeyed." },
    { NULL, NULL }
};

#define TAG_BREAK { "<break time=\"500ms\"/>",   "Pause for the given number of milliseconds, up to 60000." }

static const TagInfo tags_break[] = { TAG_BREAK, { NULL, NULL } };

static const TagInfo tags_openorpheus[] = {
    { "<prosody rate=\"150%\">text</prosody>",   "Change the speed in percent of yours.  Also x-slow, slow, fast and x-fast." },
    { "<prosody pitch=\"+20%\">text</prosody>",  "Change the pitch: percent, half tones such as +2st, or hertz such as 150Hz." },
    { "<prosody volume=\"50%\">text</prosody>",  "Change the volume in percent.  Also soft, loud and silent." },
    { "<prosody range=\"x-low\">text</prosody>", "Change the melody: x-low, low, medium, high or x-high." },
    TAG_BREAK,
    { "<say-as interpret-as=\"characters\">text</say-as>", "Speak the enclosed text one letter at a time." },
    { "<voice name=\"NAME\">text</voice>",       "Speak the enclosed text in another voice of this engine." },
    { "<lang xml:lang=\"de\">Text</lang>",       "Speak the enclosed text in another language." },
    { NULL, NULL }
};

/* The engine that is called Keynote Gold as a module is BestSpeech. */
static const TagInfo tags_keynote[] = {
    { "[r0]",       "Set the speed, from 200 (slowest) to -90 (fastest).  Lower is faster." },
    { "[f80]",      "Set the pitch in hertz, from 43 (lowest) to 600 (highest)." },
    { "[u0]",       "Set the volume of unvoiced sounds, from -70 to 20." },
    { "[h0]",       "Set the amount of inflection, from -100 to 150.  Write it after f and v." },
    { "[v1]",       "Set the head size, from 1 to 3." },
    { "[e3]",       "Set the excitation, from 1 to 7." },
    { "[n1,1]",     "Speak one letter at a time; [n1,0] returns to normal." },
    { "[n10,0]",    "Expand abbreviations; [n10,1] turns expansion off." },
    { "[~1,0]",     "Predict phrasing; [~1,1] turns prediction off." },
    TAG_BREAK,
    { NULL, NULL }
};

static const TagInfo tags_klattara[] = {
    { "[:speed 400]",     "Set the speed in words per minute, from 30 to 1920.  190 is normal." },
    { "[:volume 50]",     "Set the volume in percent, from 0 to 200.  100 is normal." },
    { "[:voice Brittany]", "Change the voice: Steve, Brittany, Gary, David or Taylor." },
    { "[:cv pi 150]",     "Set the pitch in hertz, from 40 to 550." },
    { "[:cv in 50]",      "Set the inflection, from 0 (flat) to 250.  100 is normal." },
    { "[:cv hs 110]",     "Set the head size, from 64 to 135.  Larger is deeper." },
    { "[:cv br 40]",      "Set the breath in the voice, from 0 to 72." },
    { "[:cv rg 30]",      "Set the roughness, from 0 to 100." },
    { "[:cv vvl 0 br 60]", "Whisper." },
    { "[:reset]",         "Go back to the usual voice." },
    { "[:phone klattara enable] [HH AH0 L OW1] [:phone klattara disable]", "Speak phonemes." },
    { "[:phone klattara enable] [D EY1<900,27>] [:phone klattara disable]", "Sing: a length in milliseconds, then a note from 1 to 39.  25 is middle C." },
    { "[:vibdepth 25]",   "Set the vibrato of sung notes, from 0 to 200." },
    TAG_BREAK,
    { NULL, NULL }
};

static const TagInfo tags_softvoice[] = {
    { "{{rate 300}}",     "Set the speed in words per minute, from 20 to 500.  155 is normal." },
    { "{{pitch 150}}",    "Set the pitch in hertz, from 10 to 2000.  100 is normal for the male voice." },
    { "{{f0range 200}}",  "Set the inflection in percent, from 0 (flat) to 500.  125 is normal." },
    { "{{voice female}}", "Change the voice: male, female, largemale, child, giantmale, robotoid, martian, munchkin, troll, nerd, oldwoman and more." },
    { "{{voicing whispered}}", "Whisper.  Also breathy and normal." },
    { "{{f0style monotone}}", "Speak on one note.  Also style1 (the usual one), random and sing." },
    { "{{tract giant}}",  "Change the size of the throat: male, female, child or giant." },
    { "{{vfactor 200}}",  "Make vowels longer, in percent, from 10 to 500.  100 is normal." },
    { "{{tone -60}}",     "Make the sound duller, down to -100, or brighter, up to 100." },
    { "{{perturb 300}}",  "Make the voice shaky, from 0 to 500." },
    { "{{500}}",          "Pause for the given number of milliseconds, up to about 4000." },
    { "{{comma 1000}}",   "Set the pause at a comma in milliseconds.  Also period and dash." },
    { "{{f0style sing}} {{c4}} la {{e4}} la", "Sing.  Notes are a to g, # for sharp, and an octave from 0 to 8." },
    { NULL, NULL }
};

static const TagInfo tags_provoice[] = {
    { "<<S9 text>>",          "Speak the enclosed text at a speed from 0 (slowest) to 9 (fastest).  5 is normal." },
    { "<<~h'EHl-OW>>",        "Speak using the given phoneme symbols." },
    { "<<~95h'EHl-OW>>",      "The same at a pitch from 00 to 99, always two digits.  50 is normal." },
    { "<<~D2>>",              "Pause, from 1 to 9.  2 is about 0.7 seconds, 9 about 2.4 seconds." },
    TAG_BREAK,
    { NULL, NULL }
};

static const TagInfo tags_sbtalker[] = {
    { "<<S9 text>>",          "Speak the enclosed text at a speed from 0 (slowest) to 9 (fastest).  5 is normal." },
    { "<<P9 text>>",          "Speak the enclosed text at a pitch from 0 (lowest) to 9 (highest).  5 is normal." },
    { "<<V3 text>>",          "Speak the enclosed text at a volume from 0 to 9.  5 is normal, and more distorts." },
    { "<<T text>>",           "Speak the enclosed text with a thin, treble sound." },
    { "<<S9P9 text>>",        "Use several of these at once." },
    { "<<~h'EHl-OW>>",        "Speak using the given phoneme symbols." },
    { "<<D3>>",               "Pause between two words, about 1 second for each step, from 0 to 9." },
    TAG_BREAK,
    { NULL, NULL }
};

static const TagInfo tags_acuvoice[] = {
    { "\\rms=1\\",            "Speak one letter at a time; \\rms=0\\ returns to normal." },
    { "\\chr=\"monotone\"\\", "Speak in a flat voice; \\chr=\"normal\"\\ goes back." },
    { "\\chr=\"emphatic\"\\", "Speak slower and higher, with stress." },
    { "\\emp\\",              "Emphasise the word that follows a little." },
    TAG_BREAK,
    { NULL, NULL }
};

static const TagInfo tags_cybertalk[] = {
    { "\\Spd=250\\",          "Set the speed, from 100 (slowest) to 300 (fastest).  200 is normal." },
    { "\\Pit=120\\",          "Set the pitch in hertz: 70 to 150 for the man, 145 to 300 for the woman." },
    { "\\Vol=32768\\",        "Set the volume, from 0 (silent) to 65535 (loudest)." },
    { "\\Pau=500\\",          "Pause between two words for the given number of milliseconds, up to 30000." },
    { "\\Vce=Gender=\"Female\"\\", "Change to the woman; \"Male\" is the man." },
    { "\\Emp\\",              "Emphasise the word that follows." },
    { "\\Prt=\"V\"\\",        "Read the next word as a verb, for example record.  \"N\" is a noun." },
    { "\\Com=\"note\"\\",     "A note that is not read." },
    { "\\Rst\\",              "Go back to the engine's own speed, pitch and volume." },
    { NULL, NULL }
};

static const TagInfo tags_prose2000[] = {
    { "\\e[200r",             "Set the speed in words per minute, from 50 to 250.  150 is normal." },
    { "\\e[120p",             "Set the pitch in hertz, from 50 to 200.  85 is normal, and 0 whispers." },
    { "\\e[1V",               "Change the voice, 0 to 2." },
    { "\\e[5a",               "Make it quieter, from 0 (loudest) to 15 (quietest).  \\e[0a goes back." },
    { "\\e[150s",             "Pause, from 1 to 255.  Above 49 each step is about 10 milliseconds." },
    { "\\e[0P",               "Read word by word.  \\e[1P goes back." },
    { "\\e[2N",               "Speak the names of punctuation marks.  \\e[2F stops that." },
    { "\\e[1I",               "Read the text as phonemes.  \\e[0I goes back." },
    { NULL, NULL }
};

static const TagInfo tags_reloq[] = {
    { "`vs80",      "Set the speed, from 0 to 250.  50 is normal." },
    { "`vwpm200",   "Set the speed in words per minute." },
    { "`vb80",      "Set the pitch, from 0 to 100." },
    { "`vbhz150",   "Set the pitch in hertz." },
    { "`vf0",       "Set the inflection, from 0 (flat) to 100." },
    { "`vv50",      "Set the volume, from 0 to 100." },
    { "`vh70",      "Set the head size, from 0 to 100." },
    { "`vr40",      "Set the roughness, from 0 to 100." },
    { "`vy50",      "Set the breath in the voice, from 0 to 100." },
    { "`v2",        "Change the voice, 1 to 9." },
    { "`p500",      "Pause for the given number of milliseconds, up to 60000." },
    { "`4",         "Emphasise the word that follows, from 0 (least) to 4 (most)." },
    { "`ts2",       "Speak one letter at a time; `ts0 returns to normal." },
    { "`[.1tEst]",  "Speak using the given phoneme symbols." },
    { NULL, NULL }
};

/* For a module that this program does not know: the marks of SSML that most
 * engines understand. */
static const TagInfo tags_unknown[] = {
    { "<prosody rate=\"slow\" pitch=\"+20%\" volume=\"loud\">text</prosody>", "Change rate, pitch and/or volume, if this engine can." },
    { "<break time=\"500ms\"/>",                    "Pause for the given length of time." },
    { "<emphasis level=\"strong\">text</emphasis>", "Emphasise the enclosed text, if this engine can." },
    { "<say-as interpret-as=\"characters\">text</say-as>", "Speak the enclosed text one letter at a time, if this engine can." },
    { "<sub alias=\"World Wide Web\">WWW</sub>",    "Speak a substitute for the written text, if this engine can." },
    { "<p>text</p>",                                "Mark a paragraph." },
    { "<s>text</s>",                                "Mark a sentence." },
    { NULL, NULL }
};

static const EngineKind kinds[] = {
    { "espeak-ng",       "eSpeak NG",    NULL,               CODES_NONE,      tags_espeak },
    { "espeak",          "eSpeak",       NULL,               CODES_NONE,      tags_espeak },
    { "espeak-ng-mbrola", "MBROLA",      NULL,               CODES_NONE,      tags_espeak },
    { "openevv",         "OpenEVV",      NULL,               CODES_NONE,      tags_openevv },
    { "rhvoice",         "RHVoice",      NULL,               CODES_NONE,      tags_rhvoice },
    { "keynote-gold",    "BestSpeech",   "EmbeddedCommands", CODES_KEYNOTE,   tags_keynote },
    { "klattara",        "Klattara",     "EmbeddedCommands", CODES_BRACKET,   tags_klattara },
    { "reloq",           "Reloq",        "VoiceTags",        CODES_BACKQUOTE, tags_reloq },
    { "openorpheus",     "OpenOrpheus",  NULL,               CODES_NONE,      tags_openorpheus },
    { "softvoice",       "SoftVoice",    "EmbeddedCommands", CODES_BRACES,    tags_softvoice },
    { "provoice",        "ProVoice",     "EmbeddedCommands", CODES_ANGLES,    tags_provoice },
    { "sbtalker",        "SBTalker",     "EmbeddedCommands", CODES_ANGLES,    tags_sbtalker },
    { "acuvoice",        "AcuVoice",     "EmbeddedTags",     CODES_BACKSLASH, tags_acuvoice },
    { "cybertalk",       "CyberTalk",    "EmbeddedTags",     CODES_BACKSLASH, tags_cybertalk },
    { "prose2000",       "Prose 2000",   "EmbeddedCommands", CODES_ESCAPE,    tags_prose2000 },
    { "winspeech",       "WinSpeech",    NULL,               CODES_NONE,      tags_break },
    { "infovox230",      "Infovox 230",  NULL,               CODES_NONE,      tags_break },
    { "infovox330",      "Infovox 330",  NULL,               CODES_NONE,      tags_unknown },
    { "mitalk",          "MITalk",       NULL,               CODES_NONE,      tags_break },
    { "dectalk-generic", "DECtalk",      NULL,               CODES_NONE,      NULL },
    { "flite",           "Flite",        NULL,               CODES_NONE,      tags_unknown },
    { "pico",            "Pico",         NULL,               CODES_NONE,      tags_unknown },
    { "festival",        "Festival",     NULL,               CODES_NONE,      tags_unknown },
    { "voxin",           "Voxin",        NULL,               CODES_NONE,      tags_unknown },
    { "piper",           "Piper",        NULL,               CODES_NONE,      tags_unknown },
};
static const EngineKind kind_dectalk_pc = { "dtpc1", NULL, NULL, CODES_NONE, NULL };
static const EngineKind kind_generic    = { "generic", NULL, NULL, CODES_NONE, NULL };     /* strips every mark */
static const EngineKind kind_unknown    = { NULL, NULL, NULL, CODES_NONE, tags_unknown };

const EngineKind *engine_kind(const char *module)
{
    guint i;
    for (i = 0; i < G_N_ELEMENTS(kinds); i++) if (!g_ascii_strcasecmp(kinds[i].module, module)) return &kinds[i];
    if (g_str_has_prefix(module, "dtpc1")) return &kind_dectalk_pc;
    if (g_str_has_suffix(module, "-generic")) return &kind_generic;
    return &kind_unknown;
}

int engine_code_length(CodeStyle style, const char *p)
{
    const char *e = NULL;
    switch (style) {
    case CODES_NONE:
        return 0;
    case CODES_BRACKET:
        if (*p == '[') e = strchr(p, ']');
        return e ? (int)(e - p) + 1 : 0;
    case CODES_KEYNOTE:
        if (p[0] == '~' && p[1] == '|') return 2;
        if (*p == '[') e = strchr(p, ']');
        else if (*p == '~' && (g_ascii_isalpha(p[1]) || p[1] == '~')) {
            for (e = p + 2; g_ascii_isdigit(*e) || *e == '-' || *e == '+' || *e == ',' || *e == '.'; e++) ;
            if (*e != ']') e = NULL;
        }
        return e ? (int)(e - p) + 1 : 0;
    case CODES_BRACES:
        if (p[0] == '{' && p[1] == '{') e = strstr(p, "}}");
        return e ? (int)(e - p) + 2 : 0;
    case CODES_ANGLES:
        if (p[0] == '<' && p[1] == '<') e = strstr(p, ">>");
        return e ? (int)(e - p) + 2 : 0;
    case CODES_BACKSLASH:
        if (*p == '\\' && g_ascii_isalpha(p[1])) {
            for (e = p + 1; *e && *e != '\\' && *e != '\n'; e++) ;
            if (*e == '\\') return (int)(e - p) + 1;
        }
        return 0;
    case CODES_ESCAPE:
        if (p[0] == '\\' && p[1] == 'e' && p[2] == '[') {
            for (e = p + 3; g_ascii_isdigit(*e) || *e == ';' || *e == '-'; e++) ;
            if (g_ascii_isalpha(*e)) return (int)(e - p) + 1;
        }
        return 0;
    case CODES_BACKQUOTE:
        if (*p == '`' && g_ascii_isgraph(p[1])) {
            if (p[1] == '[' && (e = strchr(p, ']'))) return (int)(e - p) + 1;
            for (e = p + 1; g_ascii_isalnum(*e) || *e == '.' || *e == '-'; e++) ;
            return (int)(e - p);
        }
        return 0;
    }
    return 0;
}

/* ---- where Speech Dispatcher is ------------------------------------------ */

static void add_folder(GPtrArray *folders, char *folder)      /* takes the string */
{
    guint i;
    for (i = 0; i < folders->len; i++)
        if (!strcmp(folder, folders->pdata[i])) { g_free(folder); return; }
    if (folder[0] && g_file_test(folder, G_FILE_TEST_IS_DIR)) g_ptr_array_add(folders, folder);
    else g_free(folder);
}

/* The package that the program at 'path' belongs to: /nix/store/...-speech-dispatcher-0.12.1 */
static void add_package(GPtrArray *packages, const char *path)
{
    char *real = realpath(path, NULL), *bin;
    if (!real) return;
    bin = g_path_get_dirname(real);
    add_folder(packages, g_path_get_dirname(bin));
    g_free(bin);
    free(real);
}

/* A Speech Dispatcher that runs says best which one this system uses. */
static void add_running(GPtrArray *packages)
{
    GDir *proc = g_dir_open("/proc", 0, NULL);
    const char *name;
    if (!proc) return;
    while ((name = g_dir_read_name(proc))) {
        char *file, *text = NULL;
        struct stat st;
        if (!g_ascii_isdigit(name[0])) continue;
        file = g_strdup_printf("/proc/%s/comm", name);
        if (g_file_get_contents(file, &text, NULL, NULL) && g_str_has_prefix(text, "speech-dispatch")) {
            g_free(file);
            file = g_strdup_printf("/proc/%s/exe", name);
            if (!stat(file, &st)) add_package(packages, file);
        }
        g_free(text);
        g_free(file);
    }
    g_dir_close(proc);
}

static GPtrArray *speechd_packages(void)
{
    /* Programs are installed beside the folders that this desktop reads its menu from: /usr/share and /usr/local/share on most systems. */
    const char *const *shares = g_get_system_data_dirs();
    GPtrArray *packages = g_ptr_array_new_with_free_func(g_free);
    char *own = g_find_program_in_path("speech-dispatcher");
    guint i;
    if (own) add_package(packages, own);
    g_free(own);
    add_running(packages);
    for (i = 0; shares[i]; i++) {
        char *file = g_build_filename(shares[i], "..", "bin", "speech-dispatcher", NULL);
        add_package(packages, file);
        g_free(file);
    }
    return packages;
}

/* The folders with modules: the user's own, then the system's. */
static GPtrArray *module_folders(const GPtrArray *packages)
{
    static const char *const below[] = { "libexec/speech-dispatcher-modules", "lib/speech-dispatcher-modules" };
    GPtrArray *folders = g_ptr_array_new_with_free_func(g_free);
    guint i, k;
    add_folder(folders, g_build_filename(g_get_home_dir(), ".local", "libexec", "speech-dispatcher-modules", NULL));
    for (i = 0; i < packages->len; i++)
        for (k = 0; k < G_N_ELEMENTS(below); k++)
            add_folder(folders, g_build_filename(packages->pdata[i], below[k], NULL));
    return folders;
}

static char *find_file(const GPtrArray *folders, const char *name)
{
    guint i;
    if (g_path_is_absolute(name)) return g_strdup(name);
    for (i = 0; i < folders->len; i++) {
        char *path = g_build_filename(folders->pdata[i], name, NULL);
        if (g_file_test(path, G_FILE_TEST_EXISTS)) return path;
        g_free(path);
    }
    return NULL;
}

/* ---- speechd.conf ---------------------------------------------------------- */

typedef struct {
    char *name, *binary, *config;
} AddModule;

typedef struct {
    GPtrArray *modules;
    char      *preferred;
} Conf;

static void add_module_free(gpointer data)
{
    AddModule *m = data;
    g_free(m->name); g_free(m->binary); g_free(m->config);
    g_free(m);
}

/* The words of a line, with or without quotes, up to a comment. */
static GPtrArray *words_of(const char *p)
{
    GPtrArray *words = g_ptr_array_new_with_free_func(g_free);
    for (;;) {
        const char *start;
        while (*p == ' ' || *p == '\t' || *p == '\r') p++;
        if (!*p || *p == '#') return words;
        if (*p == '"') {
            GString *word = g_string_new(NULL);
            for (p++; *p && *p != '"'; p++) {
                if (*p == '\\' && p[1]) p++;
                g_string_append_c(word, *p);
            }
            if (*p) p++;
            g_ptr_array_add(words, g_string_free(word, FALSE));
        } else {
            for (start = p; *p && *p != ' ' && *p != '\t' && *p != '\r'; p++) ;
            g_ptr_array_add(words, g_strndup(start, (gsize)(p - start)));
        }
    }
}

static void read_conf(Conf *conf, const char *path, int depth)
{
    char *text = NULL, **lines, **l;
    if (depth > 5 || !g_file_get_contents(path, &text, NULL, NULL)) return;
    lines = g_strsplit(text, "\n", -1);
    for (l = lines; *l; l++) {
        GPtrArray *w = words_of(*l);
        const char *what = w->len ? w->pdata[0] : "";
        if (!g_ascii_strcasecmp(what, "AddModule") && w->len >= 3) {
            AddModule *m = g_new0(AddModule, 1);
            m->name = g_strdup(w->pdata[1]);
            m->binary = g_strdup(w->pdata[2]);
            m->config = g_strdup(w->len >= 4 ? w->pdata[3] : "");
            g_ptr_array_add(conf->modules, m);
        } else if (!g_ascii_strcasecmp(what, "DefaultModule") && w->len >= 2) {
            g_free(conf->preferred);
            conf->preferred = g_strdup(w->pdata[1]);
        } else if (!g_ascii_strcasecmp(what, "Include") && w->len >= 2) {
            char *folder = g_path_get_dirname(path);
            char *pattern = g_path_is_absolute(w->pdata[1]) ? g_strdup(w->pdata[1]) : g_build_filename(folder, w->pdata[1], NULL);
            glob_t found;
            size_t i;
            if (!glob(pattern, 0, NULL, &found)) {
                for (i = 0; i < found.gl_pathc; i++) read_conf(conf, found.gl_pathv[i], depth + 1);
                globfree(&found);
            }
            g_free(pattern);
            g_free(folder);
        }
        g_ptr_array_free(w, TRUE);
    }
    g_strfreev(lines);
    g_free(text);
}

/* ---- all together ------------------------------------------------------------ */

void engine_info_free(gpointer data)
{
    EngineInfo *e = data;
    if (!e) return;
    g_free(e->module); g_free(e->display); g_free(e->program); g_free(e->config);
    g_free(e);
}

/* These two are always there in Speech Dispatcher and are no voices to choose:
 * the one says that no engine works, the other stands in for a missing one. */
static gboolean no_engine(const char *name)
{
    return !g_ascii_strcasecmp(name, "dummy") || !g_ascii_strcasecmp(name, "espeak-ng-fallback");
}

static void add_engine(GPtrArray *engines, const char *name, char *program, char *config, gboolean named)
{
    EngineInfo *e;
    guint i;
    gboolean again = FALSE;
    for (i = 0; i < engines->len; i++) again |= !strcmp(((EngineInfo *)engines->pdata[i])->module, name);
    if (again || no_engine(name) || !program || access(program, X_OK) || g_file_test(program, G_FILE_TEST_IS_DIR)) {
        g_free(program);
        g_free(config);
        return;
    }
    e = g_new0(EngineInfo, 1);
    e->module = g_strdup(name);
    e->kind = engine_kind(name);
    e->display = g_strdup(e->kind->display ? e->kind->display : name);
    e->program = program;
    e->config = config;
    e->named = named;
    g_ptr_array_add(engines, e);
}

static int by_name(gconstpointer a, gconstpointer b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* The files of a folder whose names begin and end so, in order. */
static GPtrArray *files_like(const char *folder, const char *begin, const char *end)
{
    GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
    GDir *dir = g_dir_open(folder, 0, NULL);
    const char *name;
    if (!dir) return names;
    while ((name = g_dir_read_name(dir)))
        if (g_str_has_prefix(name, begin) && g_str_has_suffix(name, end)) g_ptr_array_add(names, g_strdup(name));
    g_dir_close(dir);
    g_ptr_array_sort(names, by_name);
    return names;
}

GPtrArray *engines_find(int *preferred)
{
    GPtrArray *engines = g_ptr_array_new_with_free_func(engine_info_free);
    GPtrArray *packages = speechd_packages(), *folders = module_folders(packages);
    GPtrArray *configs = g_ptr_array_new_with_free_func(g_free);
    Conf conf = { g_ptr_array_new_with_free_func(add_module_free), NULL };
    char *file = g_build_filename(g_get_user_config_dir(), "speech-dispatcher", "speechd.conf", NULL);
    guint i, k;

    /* the user's own settings take the place of the system's */
    if (!g_file_test(file, G_FILE_TEST_IS_REGULAR)) {
        g_free(file);
        file = g_strdup("/etc/speech-dispatcher/speechd.conf");
    }
    for (i = 0; i < packages->len && !g_file_test(file, G_FILE_TEST_EXISTS); i++) {
        g_free(file);
        file = g_build_filename(packages->pdata[i], "etc", "speech-dispatcher", "speechd.conf", NULL);
    }
    read_conf(&conf, file, 0);

    add_folder(configs, g_build_filename(g_get_user_config_dir(), "speech-dispatcher", "modules", NULL));
    add_folder(configs, g_strdup("/etc/speech-dispatcher/modules"));
    for (i = 0; i < packages->len; i++)
        add_folder(configs, g_build_filename(packages->pdata[i], "etc", "speech-dispatcher", "modules", NULL));

    for (i = 0; i < conf.modules->len; i++) {
        AddModule *m = conf.modules->pdata[i];
        add_engine(engines, m->name, find_file(folders, m->binary), m->config[0] ? find_file(configs, m->config) : NULL, TRUE);
    }
    if (!conf.modules->len) {
        for (i = 0; i < folders->len; i++) {
            GPtrArray *found = files_like(folders->pdata[i], "sd_", "");
            for (k = 0; k < found->len; k++) {
                const char *name = (const char *)found->pdata[k] + 3;
                char *config = g_strdup_printf("%s.conf", name);
                if (strcmp(name, "generic"))
                    add_engine(engines, name, g_build_filename(folders->pdata[i], found->pdata[k], NULL), find_file(configs, config), FALSE);
                g_free(config);
            }
            g_ptr_array_free(found, TRUE);
        }
        for (i = 0; i < configs->len; i++) {
            GPtrArray *found = files_like(configs->pdata[i], "", "-generic.conf");
            for (k = 0; k < found->len; k++) {
                char *name = g_strndup(found->pdata[k], strlen(found->pdata[k]) - 5);
                add_engine(engines, name, find_file(folders, "sd_generic"), g_build_filename(configs->pdata[i], found->pdata[k], NULL), FALSE);
                g_free(name);
            }
            g_ptr_array_free(found, TRUE);
        }
    }

    *preferred = -1;
    for (i = 0; conf.preferred && i < engines->len; i++)
        if (!g_ascii_strcasecmp(conf.preferred, ((EngineInfo *)engines->pdata[i])->module)) *preferred = (int)i;

    g_ptr_array_free(conf.modules, TRUE);
    g_free(conf.preferred);
    g_free(file);
    g_ptr_array_free(configs, TRUE);
    g_ptr_array_free(folders, TRUE);
    g_ptr_array_free(packages, TRUE);
    return engines;
}
