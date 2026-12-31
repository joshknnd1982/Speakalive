/* module.h - one running module of Speech Dispatcher.
 *
 * Speakalive starts the module itself, as Speech Dispatcher does, and speaks
 * the same protocol with it over its standard input and output.  The module is
 * asked to hand over its sound instead of playing it: that is what makes it
 * possible to save it to a file, to pause it at the very spot, and to speak
 * while a screen reader talks through Speech Dispatcher, without the two
 * cutting each other off.
 *
 * Everything here happens in the thread of the main context given at the start. */
#ifndef SPEAKALIVE_MODULE_H
#define SPEAKALIVE_MODULE_H

#include <glib.h>

typedef struct { char *name, *language, *variant; } Voice;

typedef struct {
    int   rate, pitch, volume;          /* -100 to 100 */
    char *voice, *language;             /* NULL: the module's own choice */
} VoiceSettings;

typedef enum { SPOKEN_TO_END, SPOKEN_STOPPED, SPOKEN_REFUSED } SpokenHow;

typedef struct Module Module;

typedef struct {
    void (*ready)(Module *m);                          /* started, and its voices are known          */
    void (*ended)(Module *m, const char *why);         /* did not start, or is gone; free it         */
    void (*spoken)(Module *m, SpokenHow how);          /* one for each module_speak                  */
    void (*sound)(Module *m, const gint16 *pcm, gsize frames, int channels, int rate);
    void (*mark)(Module *m, const char *name);
} ModuleEvents;

/* 'device': where a module that plays its sound itself should play it, or NULL. */
Module    *module_start(GMainContext *context, const char *program, const char *config, const char *device,
                        const ModuleEvents *events, gpointer owner);
void       module_free(Module *m);                     /* ends the program as well */
gpointer   module_owner(const Module *m);
gboolean   module_is_ready(const Module *m);           /* it can be given a text now */
GPtrArray *module_take_voices(Module *m);              /* of Voice, once */
gboolean   module_gives_sound(const Module *m);        /* otherwise it plays its sound itself */
void       module_speak(Module *m, const VoiceSettings *settings, const char *ssml);
void       module_stop(Module *m);                     /* 'spoken' follows, and no sound before it */
void       module_hold(Module *m, gboolean hold);      /* do not take more sound for now */

void       voice_free(gpointer voice);

#endif
