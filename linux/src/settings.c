/* settings.c - what the program remembers (see settings.h). */
#include <glib/gstdio.h>
#include <string.h>

#include "settings.h"
#include "shared.h"

#define GROUP "Speakalive"

Settings settings;
static GHashTable *names;

static char *path_in(const char *folder, const char *file)
{
    char *dir = g_build_filename(folder, "speakalive", NULL), *path;
    g_mkdir_with_parents(dir, 0700);
    path = g_build_filename(dir, file, NULL);
    g_free(dir);
    return path;
}

char *recovery_path(void)
{
#if GLIB_CHECK_VERSION(2, 72, 0)
    return path_in(g_get_user_state_dir(), "recover.txt");
#else
    return path_in(g_get_user_data_dir(), "recover.txt");
#endif
}

static int number(GKeyFile *f, const char *name, int def, int low, int high)
{
    GError *e = NULL;
    int v = g_key_file_get_integer(f, GROUP, name, &e);
    if (e) { g_error_free(e); return def; }
    return CLAMP(v, low, high);
}

static char *words(GKeyFile *f, const char *name)
{
    char *s = g_key_file_get_string(f, GROUP, name, NULL);
    return s ? s : g_strdup("");
}

void settings_load(void)
{
    GKeyFile *f = g_key_file_new();
    char *path = path_in(g_get_user_config_dir(), "settings.ini"), *data = NULL;
    gsize length = 0;
    settings.loaded = g_key_file_load_from_file(f, path, G_KEY_FILE_NONE, NULL);
    settings.xml            = number(f, "XmlMode", 1, 0, 1);
    settings.highlight      = number(f, "Highlight", 0, 0, 1);
    settings.stereo         = number(f, "Stereo", 0, 0, 1);
    settings.speak_copied   = number(f, "SpeakClipboard", 0, 0, 1);
    settings.dark           = number(f, "Dark", 0, 0, 1);
    settings.follow_desktop = number(f, "FollowOs", 1, 0, 1);
    settings.rate           = number(f, "Rate", 10, 0, 20);
    settings.pitch          = number(f, "Pitch", 10, 0, 20);
    settings.volume         = number(f, "Volume", 100, 0, 100);
    settings.engine         = words(f, "Engine");
    settings.voice          = words(f, "Voice");
    settings.language       = words(f, "Language");
    settings.device         = words(f, "AudioDevice");
    settings.device_id      = words(f, "AudioDeviceId");
    settings.x              = number(f, "WindowX", 0, -32768, 32767);
    settings.y              = number(f, "WindowY", 0, -32768, 32767);
    settings.width          = number(f, "WindowWidth", 0, 0, 32767);
    settings.height         = number(f, "WindowHeight", 0, 0, 32767);
    settings.maximized      = number(f, "WindowMaximized", 0, 0, 1);
    g_key_file_free(f);
    g_free(path);

    names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    path = path_in(g_get_user_config_dir(), "voices.savn");
    if (g_file_get_contents(path, &data, &length, NULL)) shared_names_read(data, length, names);
    g_free(data);
    g_free(path);
}

gboolean settings_save(void)
{
    GKeyFile *f = g_key_file_new();
    char *path = path_in(g_get_user_config_dir(), "settings.ini");
    gboolean good;
    g_key_file_set_integer(f, GROUP, "XmlMode", settings.xml);
    g_key_file_set_integer(f, GROUP, "Highlight", settings.highlight);
    g_key_file_set_integer(f, GROUP, "Stereo", settings.stereo);
    g_key_file_set_integer(f, GROUP, "SpeakClipboard", settings.speak_copied);
    g_key_file_set_integer(f, GROUP, "Dark", settings.dark);
    g_key_file_set_integer(f, GROUP, "FollowOs", settings.follow_desktop);
    g_key_file_set_integer(f, GROUP, "Rate", settings.rate);
    g_key_file_set_integer(f, GROUP, "Pitch", settings.pitch);
    g_key_file_set_integer(f, GROUP, "Volume", settings.volume);
    g_key_file_set_string(f, GROUP, "Engine", settings.engine);
    g_key_file_set_string(f, GROUP, "Voice", settings.voice);
    g_key_file_set_string(f, GROUP, "Language", settings.language);
    g_key_file_set_string(f, GROUP, "AudioDevice", settings.device);
    g_key_file_set_string(f, GROUP, "AudioDeviceId", settings.device_id);
    if (settings.width) {
        g_key_file_set_integer(f, GROUP, "WindowX", settings.x);
        g_key_file_set_integer(f, GROUP, "WindowY", settings.y);
        g_key_file_set_integer(f, GROUP, "WindowWidth", settings.width);
        g_key_file_set_integer(f, GROUP, "WindowHeight", settings.height);
        g_key_file_set_integer(f, GROUP, "WindowMaximized", settings.maximized);
    }
    good = g_key_file_save_to_file(f, path, NULL);
    g_key_file_free(f);
    g_free(path);
    return good;
}

const char *friendly_get(const char *original) { return g_hash_table_lookup(names, original); }

void friendly_set(const char *original, const char *friendly)
{
    if (friendly && friendly[0]) g_hash_table_replace(names, g_strdup(original), g_strdup(friendly));
    else g_hash_table_remove(names, original);
}

GHashTable *friendly_all(void) { return names; }

void friendly_save(void)
{
    char *path = path_in(g_get_user_config_dir(), "voices.savn"), *data;
    int n;
    data = shared_names_write(names, &n);
    g_file_set_contents(path, data, -1, NULL);
    g_free(data);
    g_free(path);
}
