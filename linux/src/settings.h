/* settings.h - what the program remembers.  On Windows this is in the registry. */
#ifndef SPEAKALIVE_SETTINGS_H
#define SPEAKALIVE_SETTINGS_H

#include <glib.h>

typedef struct {
    gboolean loaded;             /* there were settings */
    gboolean xml, highlight, stereo, speak_copied, dark, follow_desktop;
    int      rate, pitch, volume;        /* 0 to 20, 0 to 20, 0 to 100, as on Windows */
    char    *engine, *voice, *language;
    char    *device, *device_id;
    int      x, y, width, height;        /* width 0: not known */
    gboolean maximized;
} Settings;

extern Settings settings;

void        settings_load(void);
gboolean    settings_save(void);

/* The user's own names of voices, by the voice's original name. */
const char *friendly_get(const char *original);          /* NULL: it has none */
void        friendly_set(const char *original, const char *friendly);      /* NULL or "": back to the original */
GHashTable *friendly_all(void);
void        friendly_save(void);

char       *recovery_path(void);                         /* its folder exists */

#endif
