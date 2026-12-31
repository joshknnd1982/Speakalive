/* speech.h - speaks and saves texts with the engines, in a thread of its own.
 *
 * The window calls the functions below and never waits: what happens is told by
 * the events, which are called in the window's own thread. */
#ifndef SPEAKALIVE_SPEECH_H
#define SPEAKALIVE_SPEECH_H

#include <glib.h>

#include "engines.h"
#include "module.h"
#include "savefile.h"

typedef enum {
    FAILED_ENGINE,       /* the engine did not start or is gone       */
    FAILED_TEXT,         /* it could not speak this text              */
    FAILED_SOUND,        /* the sound could not be played             */
    FAILED_NO_SOUND,     /* it does not hand over its sound to a file */
    FAILED_FILE          /* the file could not be written             */
} FailedWhy;

typedef struct {
    void (*engine_ready)(int engine, GPtrArray *voices);        /* of Voice; the window's to free */
    void (*engine_absent)(int engine);                          /* it was only a guess, and does not start */
    void (*engine_failed)(int engine);
    void (*all_known)(void);                                    /* no guess is left */
    void (*word)(guint job, int start, int length);
    void (*done)(guint job);                                    /* spoken, or saved */
    void (*failed)(guint job, FailedWhy why, const char *detail);
} SpeechEvents;

typedef struct {
    int      engine;
    char    *text;               /* UTF-8                                      */
    gboolean markup;             /* tags and codes are obeyed                  */
    gboolean words;              /* tell each word when it is heard            */
    int      rate, pitch, volume;       /* -100 to 100                         */
    char    *voice, *language;
    char    *save_to;            /* NULL: speak it                             */
    SaveFormat format;
    gboolean stereo;
} SpeechOrder;

void  speech_open(GPtrArray *engines, const SpeechEvents *events);      /* the engines stay the caller's */
void  speech_close(void);
void  speech_prepare(int engine);              /* start it, and list its voices            */
void  speech_find_out(void);                   /* which of the guessed engines start        */
guint speech_order(SpeechOrder *order);        /* takes it over; ends what is being spoken */
void  speech_pause(gboolean paused);
void  speech_stop(void);                       /* also a save: its file is not made        */
void  speech_device(const char *id, const char *name);
void  speech_order_free(SpeechOrder *order);

#endif
