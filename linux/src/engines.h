/* engines.h - which speech engines this computer has, and what is known of each.
 *
 * On Windows an engine is SAPI 4, SAPI 5, OneCore or BestSpeech.  Here it is
 * one of the voices of the system: a module of Speech Dispatcher. */
#ifndef SPEAKALIVE_ENGINES_H
#define SPEAKALIVE_ENGINES_H

#include <glib.h>

typedef struct { const char *tag, *desc; } TagInfo;

typedef enum {
    CODES_NONE,          /* no codes of its own                                      */
    CODES_BRACKET,       /* [r-50]    until the ]                                    */
    CODES_KEYNOTE,       /* [r50]     and as on Windows, ~r50]                       */
    CODES_BRACES,        /* {{rate 300}}  until the }}                               */
    CODES_ANGLES,        /* <<S9 words>>  until the >>, the words inside are spoken  */
    CODES_BACKSLASH,     /* \Spd=250\ until the next backslash                       */
    CODES_ESCAPE,        /* \e[200r   until a letter                                 */
    CODES_BACKQUOTE      /* `vs80     until a blank                                  */
} CodeStyle;

/* What is known of a module by its name. */
typedef struct {
    const char    *module;       /* the module's name                                     */
    const char    *display;      /* the name on the tab                                   */
    const char    *option;       /* its setting that lets its own codes through, or NULL  */
    CodeStyle      codes;
    const TagInfo *tags;         /* ends with a NULL tag; NULL: it understands none       */
} EngineKind;

typedef struct {
    char             *module;    /* as Speech Dispatcher calls it, and as the settings do */
    char             *display;
    char             *program;   /* the module's program                                  */
    char             *config;    /* its settings file, or NULL                            */
    const EngineKind *kind;      /* never NULL                                            */
    gboolean          named;     /* named in speechd.conf; otherwise it must first prove
                                  * that it starts, as with Speech Dispatcher itself      */
} EngineInfo;

/* All modules, in the order of the tabs.  '*preferred' is the one that the
 * system uses when nothing else is said, or -1. */
GPtrArray *engines_find(int *preferred);
const EngineKind *engine_kind(const char *module);
void engine_info_free(gpointer info);

/* The length of the code of the engine's own that starts at 'p', or 0. */
int engine_code_length(CodeStyle style, const char *p);

#endif
