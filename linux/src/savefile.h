/* savefile.h - writes the speech to a WAV or an MP3 file. */
#ifndef SPEAKALIVE_SAVEFILE_H
#define SPEAKALIVE_SAVEFILE_H

#include <glib.h>

typedef enum { SAVE_WAV, SAVE_MP3 } SaveFormat;
typedef struct SaveFile SaveFile;

/* The file at 'path' is only replaced when all went well. */
SaveFile *savefile_open(const char *path, SaveFormat format, gboolean stereo, char **why);
gboolean  savefile_sound(SaveFile *f, const gint16 *pcm, gsize frames, int channels, int rate);
void      savefile_silence_at_seam(SaveFile *f, double seconds);
gboolean  savefile_close(SaveFile *f, char **why);      /* FALSE: it could not be written */
void      savefile_cancel(SaveFile *f);

#endif
