/* player.h - plays the sound through PipeWire or PulseAudio.
 *
 * One text at a time.  Everything but player_devices happens in the thread of
 * the main context given at the start. */
#ifndef SPEAKALIVE_PLAYER_H
#define SPEAKALIVE_PLAYER_H

#include <glib.h>

typedef struct { char *id, *name; } Device;      /* the server's name of it, and the one people read */

typedef struct {
    void (*hungry)(void);                /* little is left: more sound is welcome          */
    void (*done)(void);                  /* all of it was heard                            */
    void (*failed)(const char *why);     /* it cannot be played                            */
} PlayerEvents;

void       player_open(GMainContext *context, const PlayerEvents *events);
void       player_close(void);
void       player_set_device(const char *id, const char *name);     /* NULL: the system's choice; for the next text */
void       player_begin(void);           /* a new text; what was playing is silent at once */
void       player_sound(const gint16 *pcm, gsize frames, int channels, int rate);
void       player_silence_at_seam(double seconds);     /* at least so much silence before what follows */
void       player_end(void);             /* that was all of it: 'done' follows             */
void       player_pause(gboolean paused);
void       player_stop(void);
double     player_waiting(void);         /* seconds that are not yet played                */
gint64     player_position(void);        /* the frame of this text that is heard now, or -1 */
gint64     player_written(void);         /* frames taken so far, also those not yet played */

GPtrArray *player_devices(void);         /* of Device, from any thread                     */
void       device_free(gpointer device);

/* Sound of another kind than that of the first piece is made like it. */
typedef struct { int channels, rate; double at; gint16 last[2]; GArray *out; } Conform;
const gint16 *conform(Conform *c, const gint16 *pcm, gsize *frames, int channels, int rate);
void       conform_clear(Conform *c);

#endif
