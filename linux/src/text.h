/* text.h - makes what is typed into what a module of Speech Dispatcher takes. */
#ifndef SPEAKALIVE_TEXT_H
#define SPEAKALIVE_TEXT_H

#include <glib.h>

#include "engines.h"

typedef struct { int start, length; } Word;        /* in characters, from the start of the text */

typedef struct {
    char    *ssml;       /* <speak>...</speak>                                   */
    gboolean spoken;     /* there is something in it to say                      */
} Piece;

typedef struct {
    GPtrArray *pieces;   /* of Piece, spoken one after the other                 */
    GArray    *words;    /* of Word: the mark "w3" stands before the fourth word */
} Prepared;

typedef enum {
    TEXT_LITERAL,        /* every character as it stands                         */
    TEXT_MARKUP          /* tags and the engine's own codes are obeyed           */
} TextMode;

/* 'marks': put a mark before each word.  'short_pieces': cut at every sentence,
 * for a module that can only go on from the start of a piece after a pause. */
Prepared *text_prepare(const char *text, TextMode mode, const EngineKind *kind, gboolean marks, gboolean short_pieces);
void      text_free(Prepared *p);

/* The text as the check of the markup should see it: the engine's own codes may
 * hold signs that would be mistakes in a tag. */
char     *text_for_check(const char *text, const EngineKind *kind);

#endif
