/* savefile.c - writes the speech to a WAV or an MP3 file (see savefile.h).
 *
 * The WAV file is the same as on Windows: 16 bits, at the engine's own rate, and
 * in stereo both sides are alike.  The MP3 file has 128 kilobits, as there; LAME
 * is built in, so nothing has to be placed beside the program. */
#include <errno.h>
#include <lame/lame.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "player.h"
#include "savefile.h"

struct SaveFile {
    char      *path, *part;              /* part: written there first */
    FILE      *file;
    SaveFormat format;
    int        channels;                 /* of the file */
    Conform    like;
    lame_t     lame;
    GByteArray *out;
    gint64     bytes, frames, quiet;
    gboolean   broken;
    char      *why;
};

static void broken(SaveFile *f, const char *why)
{
    if (!f->broken) f->why = g_strdup(why);
    f->broken = TRUE;
}

static void put(SaveFile *f, const void *data, gsize n)
{
    if (f->broken || !n) return;
    if (fwrite(data, 1, n, f->file) != n) broken(f, g_strerror(errno));
    f->bytes += (gint64)n;
}

static void put32(guint8 *p, guint32 v) { p[0] = (guint8)v; p[1] = (guint8)(v >> 8); p[2] = (guint8)(v >> 16); p[3] = (guint8)(v >> 24); }
static void put16(guint8 *p, guint v) { p[0] = (guint8)v; p[1] = (guint8)(v >> 8); }

static void wav_header(SaveFile *f, guint32 length)
{
    guint8 h[44];
    guint32 rate = (guint32)f->like.rate, align = (guint32)f->channels * 2;
    memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + length);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);                    /* PCM */
    put16(h + 22, (guint)f->channels);
    put32(h + 24, rate);
    put32(h + 28, rate * align);
    put16(h + 32, align);
    put16(h + 34, 16);
    memcpy(h + 36, "data", 4);
    put32(h + 40, length);
    put(f, h, sizeof(h));
}

static void start_lame(SaveFile *f)
{
    f->lame = lame_init();
    if (!f->lame) { broken(f, "LAME does not start."); return; }
    lame_set_in_samplerate(f->lame, f->like.rate);
    lame_set_num_channels(f->lame, f->channels);
    lame_set_mode(f->lame, f->channels == 1 ? MONO : JOINT_STEREO);
    lame_set_brate(f->lame, 128);        /* or the most there is for a low rate */
    lame_set_quality(f->lame, 3);
    lame_set_bWriteVbrTag(f->lame, 0);
    if (lame_init_params(f->lame) < 0) broken(f, "LAME does not take this kind of sound.");
}

SaveFile *savefile_open(const char *path, SaveFormat format, gboolean stereo, char **why)
{
    SaveFile *f = g_new0(SaveFile, 1);
    f->path = g_strdup(path);
    f->part = g_strdup_printf("%s.part", path);
    f->format = format;
    f->channels = stereo ? 2 : 1;
    f->out = g_byte_array_new();
    f->file = fopen(f->part, "wbe");
    if (!f->file) {                      /* a folder that takes no new files may hold one that can be written */
        g_free(f->part);
        f->part = NULL;
        f->file = fopen(path, "wbe");
    }
    if (!f->file) {
        *why = g_strdup(g_strerror(errno));
        savefile_cancel(f);
        return NULL;
    }
    return f;
}

static void encode(SaveFile *f, const gint16 *pcm, gsize frames)      /* like.channels of them */
{
    GArray *both = NULL;
    if (f->channels == 2 && f->like.channels == 1) {
        gsize i;
        both = g_array_sized_new(FALSE, FALSE, sizeof(gint16), (guint)(2 * frames));
        for (i = 0; i < frames; i++) { g_array_append_val(both, pcm[i]); g_array_append_val(both, pcm[i]); }
        pcm = (const gint16 *)(gpointer)both->data;
    }
    if (f->format == SAVE_WAV) {
        gsize n = frames * (gsize)f->channels, i;
        g_byte_array_set_size(f->out, (guint)(2 * n));
        for (i = 0; i < n; i++) put16(f->out->data + 2 * i, (guint16)pcm[i]);
        put(f, f->out->data, 2 * n);
    } else if (f->lame) {
        int n;
        g_byte_array_set_size(f->out, (guint)(frames + frames / 4 + 7200));
        n = f->channels == 2 ? lame_encode_buffer_interleaved(f->lame, (short *)pcm, (int)frames, f->out->data, (int)f->out->len)
                             : lame_encode_buffer(f->lame, pcm, pcm, (int)frames, f->out->data, (int)f->out->len);
        if (n < 0) broken(f, "LAME reports a fault."); else put(f, f->out->data, (gsize)n);
    }
    f->frames += (gint64)frames;
    if (both) g_array_free(both, TRUE);
}

gboolean savefile_sound(SaveFile *f, const gint16 *pcm, gsize frames, int channels, int rate)
{
    gsize i, all;
    if (!f->like.channels) {
        if (f->channels == 1 && channels > 1) {       /* a file in mono: the first side is enough, both are alike */
            f->like.channels = 1;
            f->like.rate = rate;
        }
        pcm = conform(&f->like, pcm, &frames, channels, rate);
        if (f->format == SAVE_WAV) wav_header(f, 0); else start_lame(f);
    } else pcm = conform(&f->like, pcm, &frames, channels, rate);
    all = frames * (gsize)f->like.channels;
    for (i = all; i > 0 && ABS((int)pcm[i - 1]) < 60; i--) ;
    if (i) f->quiet = (gint64)((all - i) / (gsize)f->like.channels); else f->quiet += (gint64)frames;
    encode(f, pcm, frames);
    return !f->broken;
}

void savefile_silence_at_seam(SaveFile *f, double seconds)
{
    gint64 missing;
    if (!f->like.channels || f->quiet == f->frames) return;
    missing = (gint64)(seconds * f->like.rate) - f->quiet;
    if (missing > 0) {
        gint16 *none = g_new0(gint16, (gsize)missing * (gsize)f->like.channels);
        encode(f, none, (gsize)missing);
        f->quiet += missing;
        g_free(none);
    }
}

static void clean(SaveFile *f)
{
    if (f->lame) lame_close(f->lame);
    conform_clear(&f->like);
    g_byte_array_free(f->out, TRUE);
    g_free(f->path); g_free(f->part); g_free(f->why);
    g_free(f);
}

gboolean savefile_close(SaveFile *f, char **why)
{
    gboolean good;
    if (!f->like.channels) broken(f, "The engine made no sound for this text.");
    if (!f->broken && f->format == SAVE_MP3) {
        int n;
        g_byte_array_set_size(f->out, 7200);
        n = lame_encode_flush(f->lame, f->out->data, (int)f->out->len);
        if (n > 0) put(f, f->out->data, (gsize)n);
    }
    if (!f->broken && f->format == SAVE_WAV) {
        guint32 length = (guint32)(f->bytes - 44);
        if (fseek(f->file, 0, SEEK_SET)) broken(f, g_strerror(errno));
        wav_header(f, length);
    }
    if (fclose(f->file) && !f->broken) broken(f, g_strerror(errno));
    f->file = NULL;
    if (!f->broken && f->part && rename(f->part, f->path)) broken(f, g_strerror(errno));
    good = !f->broken;
    if (!good) {
        *why = g_strdup(f->why);
        unlink(f->part ? f->part : f->path);
    }
    clean(f);
    return good;
}

void savefile_cancel(SaveFile *f)
{
    if (!f) return;
    if (f->file) {
        fclose(f->file);
        unlink(f->part ? f->part : f->path);
    }
    clean(f);
}
