/* module.c - one running module of Speech Dispatcher (see module.h). */
#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "module.h"

#define START_SECONDS  30       /* a module that has not answered by then does not work    */
#define ANSWER_SECONDS 60
#define STOP_AGAIN_MS  150      /* a stop may come before the module has begun: say it again */
#define STOP_TIMES     12       /* and after so many the module hangs                      */

typedef enum {
    WAIT_INIT, WAIT_AUDIO, WAIT_AUDIO_SET, WAIT_LOGLEVEL, WAIT_LOGLEVEL_SET, WAIT_VOICES,
    IDLE,
    WAIT_SET, WAIT_SET_DONE, WAIT_SPEAK, WAIT_TEXT, TALKING, DEAD
} Step;

typedef struct { GPid pid; gboolean gone; int users; } Child;

struct Module {
    GMainContext *context;
    const ModuleEvents *events;
    gpointer    owner;
    Child      *child;
    int         in, out;                 /* its standard input and output */
    GSource    *reading, *writing, *answer, *again;
    Step        step;
    GByteArray *read;                    /* read, not yet a whole line */
    gsize       looked;                  /* so much of it has no line end */
    GString    *write;                   /* what its pipe did not take yet */
    GPtrArray  *voices;
    gboolean    gives_sound, own_sound;  /* own_sound: asked to play by itself, after it refused the other */
    gboolean    stopping, held, freed;
    int         stops, depth, early;     /* early: it said the end before the answer */
    char       *settings, *wanted;       /* the last ones it was given, and those for this text */
    char       *text;
    int         bits, channels, rate, big_endian;
    GArray     *pcm;
};

void voice_free(gpointer data)
{
    Voice *v = data;
    g_free(v->name); g_free(v->language); g_free(v->variant);
    g_free(v);
}

gpointer module_owner(const Module *m) { return m->owner; }
gboolean module_is_ready(const Module *m) { return m->step == IDLE; }
gboolean module_gives_sound(const Module *m) { return m->gives_sound; }

GPtrArray *module_take_voices(Module *m)
{
    GPtrArray *v = m->voices;
    m->voices = NULL;
    return v;
}

static void drop(GSource **source)
{
    if (!*source) return;
    g_source_destroy(*source);
    g_source_unref(*source);
    *source = NULL;
}

static GSource *timer(Module *m, guint ms, GSourceFunc call)
{
    GSource *s = g_timeout_source_new(ms);
    g_source_set_callback(s, call, m, NULL);
    g_source_attach(s, m->context);
    return s;
}

static void really_free(Module *m)
{
    if (m->voices) g_ptr_array_free(m->voices, TRUE);
    g_byte_array_free(m->read, TRUE);
    g_string_free(m->write, TRUE);
    g_array_free(m->pcm, TRUE);
    g_free(m->settings); g_free(m->wanted); g_free(m->text);
    g_main_context_unref(m->context);
    g_free(m);
}

static void child_done(Child *c) { if (!--c->users) g_free(c); }

static void reap(GPid pid, int status, gpointer data)
{
    Child *c = data;
    (void)status;
    g_spawn_close_pid(pid);
    c->gone = TRUE;
    child_done(c);
}

static gboolean kill_late(gpointer data)
{
    Child *c = data;
    if (!c->gone) kill(c->pid, SIGKILL);
    child_done(c);
    return G_SOURCE_REMOVE;
}

static void close_down(Module *m, gboolean at_once)
{
    drop(&m->reading); drop(&m->writing); drop(&m->answer); drop(&m->again);
    if (m->in >= 0) {
        if (!at_once && m->step == IDLE && !m->write->len) { if (write(m->in, "QUIT\n", 5) < 0) at_once = TRUE; }
        close(m->in);
    }
    if (m->out >= 0) close(m->out);
    m->in = m->out = -1;
    if (m->child) {
        if (m->step != IDLE || at_once) {
            if (!m->child->gone) kill(m->child->pid, SIGKILL);
            child_done(m->child);
        } else {                          /* it ends by itself when its input is closed */
            GSource *late = g_timeout_source_new_seconds(3);
            g_source_set_callback(late, kill_late, m->child, NULL);
            g_source_attach(late, m->context);
            g_source_unref(late);
        }
        m->child = NULL;
    }
    m->step = DEAD;
}

void module_free(Module *m)
{
    if (!m || m->freed) return;
    if (m->step != DEAD) close_down(m, FALSE);
    m->freed = TRUE;
    if (!m->depth) really_free(m);        /* otherwise when the call that led here returns */
}

static void enter(Module *m) { m->depth++; }
static void leave(Module *m) { if (!--m->depth && m->freed) really_free(m); }

static void die(Module *m, const char *why)
{
    if (m->step == DEAD) return;
    close_down(m, TRUE);
    m->events->ended(m, why);
}

/* ---- to the module ------------------------------------------------------------ */

static gboolean no_answer(gpointer data)
{
    Module *m = data;
    enter(m);
    die(m, "It does not answer.");
    leave(m);
    return G_SOURCE_REMOVE;
}

static void expect(Module *m, Step step)
{
    m->step = step;
    drop(&m->answer);
    if (step != IDLE && step != TALKING) m->answer = timer(m, 1000 * (step < IDLE ? START_SECONDS : ANSWER_SECONDS), no_answer);
}

static gboolean flush(Module *m)                  /* FALSE: the pipe is broken */
{
    while (m->write->len) {
        gssize n = write(m->in, m->write->str, m->write->len);
        if (n < 0) return errno == EAGAIN || errno == EINTR;
        g_string_erase(m->write, 0, n);
    }
    return TRUE;
}

static gboolean can_write(gint fd, GIOCondition condition, gpointer data)
{
    Module *m = data;
    (void)fd; (void)condition;
    if (flush(m) && m->write->len) return G_SOURCE_CONTINUE;
    drop(&m->writing);                    /* a broken pipe also ends the reading, which tells it */
    return G_SOURCE_REMOVE;
}

static void send(Module *m, const char *text)
{
    if (m->in < 0) return;
    g_string_append(m->write, text);
    if (m->writing) return;
    if (flush(m) && m->write->len) {
        m->writing = g_unix_fd_source_new(m->in, G_IO_OUT | G_IO_HUP | G_IO_ERR);
        g_source_set_callback(m->writing, G_SOURCE_FUNC(can_write), m, NULL);
        g_source_attach(m->writing, m->context);
    }
}

/* A text ends with a line that holds only a full stop, so one that begins with
 * a full stop gets another. */
static void send_text(Module *m, const char *text)
{
    GString *s = g_string_sized_new(strlen(text) + 64);
    gboolean start = TRUE;
    for (; *text; text++) {
        if (start && *text == '.') g_string_append_c(s, '.');
        g_string_append_c(s, *text);
        start = *text == '\n';
    }
    g_string_append(s, start ? ".\n" : "\n.\n");
    send(m, s->str);
    g_string_free(s, TRUE);
}

static void ask_for_sound(Module *m)
{
    send(m, "AUDIO\n");
    expect(m, WAIT_AUDIO);
}

static void ask_to_speak(Module *m)
{
    if (g_strcmp0(m->settings, m->wanted)) {
        send(m, "SET\n");
        expect(m, WAIT_SET);
    } else {
        send(m, "SPEAK\n");
        expect(m, WAIT_SPEAK);
    }
}

void module_speak(Module *m, const VoiceSettings *v, const char *ssml)
{
    g_return_if_fail(m->step == IDLE);
    g_free(m->wanted);
    m->wanted = g_strdup_printf("pitch=%d\npitch_range=0\nrate=%d\nvolume=%d\npunctuation_mode=none\nspelling_mode=off\n"
                                "cap_let_recogn=none\nvoice=male1\nlanguage=%s\nsynthesis_voice=%s\n.\n",
                                v->pitch, v->rate, v->volume, v->language && v->language[0] ? v->language : "NULL",
                                v->voice && v->voice[0] ? v->voice : "NULL");
    g_free(m->text);
    m->text = g_strdup(ssml);
    m->stopping = FALSE;
    m->stops = m->early = 0;
    ask_to_speak(m);
}

static gboolean stop_again(gpointer data)
{
    Module *m = data;
    if (++m->stops > STOP_TIMES) {
        enter(m);
        die(m, "It does not stop.");
        leave(m);
        return G_SOURCE_REMOVE;
    }
    if (m->step == TALKING) send(m, "STOP\n");
    return G_SOURCE_CONTINUE;
}

void module_stop(Module *m)
{
    if (m->step <= IDLE || m->step == DEAD || m->stopping) return;
    m->stopping = TRUE;
    if (m->step == TALKING) send(m, "STOP\n");
    drop(&m->again);
    m->again = timer(m, STOP_AGAIN_MS, stop_again);
    module_hold(m, FALSE);                /* what it still has to say about it must get through */
}

/* ---- from the module ------------------------------------------------------------- */

static void finished(Module *m, SpokenHow how)
{
    drop(&m->again);
    expect(m, IDLE);
    if (m->stopping) how = SPOKEN_STOPPED;
    m->stopping = FALSE;
    m->events->spoken(m, how);
}

static void answered(Module *m, int code, GPtrArray *lines)
{
    gboolean good = code >= 200 && code < 300;
    guint i;
    switch (m->step) {
    case WAIT_INIT:
        if (!good) { die(m, lines->len ? lines->pdata[0] : "It did not start."); return; }
        ask_for_sound(m);
        return;
    case WAIT_AUDIO:
        if (!good) { die(m, "It does not take the sound settings."); return; }
        /* the same settings that Speech Dispatcher gives, but its own choice of the system first */
        send(m, m->own_sound ? "audio_output_method=pulse,pipewire,libao,alsa\naudio_oss_device=NULL\naudio_alsa_device=default\n"
                               "audio_nas_server=NULL\naudio_pulse_device=default\naudio_pulse_min_length=10\n.\n"
                             : "audio_output_method=server\n.\n");
        expect(m, WAIT_AUDIO_SET);
        return;
    case WAIT_AUDIO_SET:
        if (!good && m->own_sound) { die(m, "It found no way to play its sound."); return; }
        if (!good) {                      /* it cannot hand its sound over: it plays it itself */
            m->own_sound = TRUE;
            ask_for_sound(m);
            return;
        }
        m->gives_sound = !m->own_sound;
        send(m, "LOGLEVEL\n");
        expect(m, WAIT_LOGLEVEL);
        return;
    case WAIT_LOGLEVEL:
        if (good) {
            send(m, "log_level=1\n.\n");
            expect(m, WAIT_LOGLEVEL_SET);
            return;
        }
        /* fall through */
    case WAIT_LOGLEVEL_SET:
        send(m, "LIST VOICES\n");
        expect(m, WAIT_VOICES);
        return;
    case WAIT_VOICES:
        m->voices = g_ptr_array_new_with_free_func(voice_free);
        for (i = 0; good && i < lines->len; i++) {
            char **w = g_strsplit(lines->pdata[i], "\t", 3);
            if (w[0] && w[0][0]) {
                Voice *v = g_new0(Voice, 1);
                v->name = g_utf8_make_valid(w[0], -1);
                v->language = g_utf8_make_valid(w[1] && strcmp(w[1], "none") ? w[1] : "", -1);
                v->variant = g_utf8_make_valid(w[1] && w[2] ? w[2] : "none", -1);
                g_ptr_array_add(m->voices, v);
            }
            g_strfreev(w);
        }
        expect(m, IDLE);
        m->events->ready(m);
        return;
    case WAIT_SET:
        if (!good) { finished(m, SPOKEN_REFUSED); return; }
        send(m, m->wanted);
        expect(m, WAIT_SET_DONE);
        return;
    case WAIT_SET_DONE:
        if (good) { g_free(m->settings); m->settings = g_strdup(m->wanted); }
        if (m->stopping) { finished(m, SPOKEN_STOPPED); return; }
        send(m, "SPEAK\n");
        expect(m, WAIT_SPEAK);
        return;
    case WAIT_SPEAK:
        if (!good) { finished(m, SPOKEN_REFUSED); return; }
        if (m->stopping) send(m, ".\n");  /* no text at all: it refuses that, and is ready for the next */
        else send_text(m, m->text);
        expect(m, WAIT_TEXT);
        return;
    case WAIT_TEXT:
        if (!good) { finished(m, SPOKEN_REFUSED); return; }
        if (m->early) { finished(m, m->early == 702 ? SPOKEN_TO_END : SPOKEN_STOPPED); return; }
        expect(m, TALKING);
        if (m->stopping) send(m, "STOP\n");
        return;
    default:                              /* nothing was asked */
        return;
    }
}

static void take_sound(Module *m, const guint8 *p, gsize len)
{
    gint16 *out;
    gsize n = 0, i, frames;
    int ch = MAX(m->channels, 1);
    if (m->stopping || !m->gives_sound || (m->bits != 16 && m->bits != 8) || m->rate <= 0) return;
    g_array_set_size(m->pcm, len + 2);
    out = (gint16 *)(gpointer)m->pcm->data;
    {
        guint8 *b = (guint8 *)out;        /* the line end and the sign for it are written in two bytes */
        for (i = 0; i < len; i++) b[n++] = (p[i] == 0x7D && i + 1 < len) ? p[++i] ^ 0x20 : p[i];
        if (m->bits == 8) for (i = n; i-- > 0; ) out[i] = (gint16)((b[i] - 128) * 256);
        else {
            n /= 2;
            for (i = 0; i < n; i++)
                out[i] = m->big_endian ? GINT16_FROM_BE(out[i]) : GINT16_FROM_LE(out[i]);
        }
    }
    frames = n / (gsize)ch;
    if (frames) m->events->sound(m, out, frames, ch, m->rate);
}

static int value(const char *line, const char *name)
{
    gsize n = strlen(name);
    return !strncmp(line, name, n) ? atoi(line + n) : -1;
}

static gboolean three_digits(const guint8 *p, gsize len)
{
    return len >= 4 && g_ascii_isdigit(p[0]) && g_ascii_isdigit(p[1]) && g_ascii_isdigit(p[2]);
}

/* What the module says while it speaks: codes that begin with 70. */
static void event(Module *m, int code, gboolean last, const char *rest)
{
    int v;
    switch (code) {
    case 700:
        if (!last && !m->stopping && m->step >= WAIT_SPEAK) m->events->mark(m, rest);
        return;
    case 702: case 703: case 704:
        if (last && m->step == TALKING) finished(m, code == 702 ? SPOKEN_TO_END : SPOKEN_STOPPED);
        else if (last && m->step == WAIT_TEXT) m->early = code;
        return;
    case 705:
        if ((v = value(rest, "bits=")) >= 0) m->bits = v;
        else if ((v = value(rest, "num_channels=")) >= 0) m->channels = v;
        else if ((v = value(rest, "sample_rate=")) >= 0) m->rate = v;
        else if ((v = value(rest, "big_endian=")) >= 0) m->big_endian = v;
        return;
    default:
        return;
    }
}

static void take_lines(Module *m)
{
    static const char sound[] = "705-AUDIO";                /* and a 0 */
    GPtrArray *lines = NULL;                                /* the lines of one answer */
    gsize start = 0;
    while (m->step != DEAD) {
        guint8 *p = m->read->data + start, *e;
        gsize len;
        int code;
        gboolean last;
        e = memchr(p + m->looked, '\n', m->read->len - start - m->looked);
        if (!e) break;
        len = (gsize)(e - p);
        *e = 0;
        m->looked = 0;
        if (len >= sizeof(sound) && !memcmp(p, sound, sizeof(sound))) {
            take_sound(m, p + sizeof(sound), len - sizeof(sound));
        } else if (three_digits(p, len)) {
            code = atoi((char *)p);
            last = p[3] != '-';
            if (code >= 700 && code < 710) event(m, code, last, (char *)p + 4);
            else if (!last) {
                if (!lines) lines = g_ptr_array_new_with_free_func(g_free);
                g_ptr_array_add(lines, g_strdup((char *)p + 4));
            } else {
                GPtrArray *all = lines ? lines : g_ptr_array_new_with_free_func(g_free);
                lines = NULL;
                answered(m, code, all);
                g_ptr_array_free(all, TRUE);
            }
        }
        start = (gsize)(e + 1 - m->read->data);
        if (lines) {                      /* an answer is only used whole: keep its first lines if more must be read */
            continue;
        }
        if (start > 262144) { g_byte_array_remove_range(m->read, 0, (guint)start); start = 0; }
    }
    if (lines) {                          /* the rest of this answer is still to come: put it together again */
        GByteArray *again = g_byte_array_new();
        guint i;
        for (i = 0; i < lines->len; i++) {
            g_byte_array_append(again, (const guint8 *)"200-", 4);
            g_byte_array_append(again, lines->pdata[i], (guint)strlen(lines->pdata[i]));
            g_byte_array_append(again, (const guint8 *)"\n", 1);
        }
        if (m->read->len > start) g_byte_array_append(again, m->read->data + start, (guint)(m->read->len - start));
        g_byte_array_free(m->read, TRUE);
        m->read = again;
        m->looked = 0;
        g_ptr_array_free(lines, TRUE);
        return;
    }
    if (start) g_byte_array_remove_range(m->read, 0, (guint)MIN(start, m->read->len));
    m->looked = m->read->len;
}

static gboolean can_read(gint fd, GIOCondition condition, gpointer data)
{
    Module *m = data;
    guint8 block[65536];
    gssize n = read(fd, block, sizeof(block));
    gboolean goes_on = TRUE;
    (void)condition;
    enter(m);
    if (n > 0) {
        g_byte_array_append(m->read, block, (guint)n);
        take_lines(m);
    } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) die(m, "It has ended.");
    goes_on = m->reading != NULL && !m->held;
    leave(m);
    return goes_on ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void start_reading(Module *m)
{
    m->reading = g_unix_fd_source_new(m->out, G_IO_IN | G_IO_HUP | G_IO_ERR);
    g_source_set_callback(m->reading, G_SOURCE_FUNC(can_read), m, NULL);
    g_source_attach(m->reading, m->context);
}

void module_hold(Module *m, gboolean hold)
{
    if (m->step == DEAD || m->held == hold) return;
    m->held = hold;
    if (hold) drop(&m->reading);
    else if (!m->reading) start_reading(m);
}

/* ---- start -------------------------------------------------------------------------- */

static gboolean could_not_start(gpointer data) { return no_answer(data); }

Module *module_start(GMainContext *context, const char *program, const char *config, const char *device,
                     const ModuleEvents *events, gpointer owner)
{
    Module *m = g_new0(Module, 1);
    char *argv[3] = { (char *)program, (char *)config, NULL };
    char **environment = g_get_environ();
    GPid pid = 0;
    GSource *watch;
    gboolean started;
    if (device && device[0]) {            /* for a module that plays its sound itself */
        environment = g_environ_setenv(environment, "PULSE_SINK", device, TRUE);
        environment = g_environ_setenv(environment, "PIPEWIRE_NODE", device, TRUE);
    }
    m->context = g_main_context_ref(context);
    m->events = events;
    m->owner = owner;
    m->in = m->out = -1;
    m->read = g_byte_array_new();
    m->write = g_string_new(NULL);
    m->pcm = g_array_new(FALSE, FALSE, sizeof(gint16));
    m->channels = 1;
    m->bits = 16;
    started = g_spawn_async_with_pipes(NULL, argv, environment, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDERR_TO_DEV_NULL,
                                       NULL, NULL, &pid, &m->in, &m->out, NULL, NULL);
    g_strfreev(environment);
    if (!started) {
        m->in = m->out = -1;
        m->step = WAIT_INIT;
        m->answer = timer(m, 0, could_not_start);        /* told as for every other failure, after this returns */
        return m;
    }
    fcntl(m->in, F_SETFL, fcntl(m->in, F_GETFL) | O_NONBLOCK);
    fcntl(m->out, F_SETFL, fcntl(m->out, F_GETFL) | O_NONBLOCK);
    fcntl(m->in, F_SETFD, FD_CLOEXEC);
    fcntl(m->out, F_SETFD, FD_CLOEXEC);
#ifdef F_SETPIPE_SZ
    fcntl(m->out, F_SETPIPE_SZ, 1 << 18);
#endif
    m->child = g_new0(Child, 1);
    m->child->pid = pid;
    m->child->users = 2;                  /* this module, and the one who waits for its end */
    watch = g_child_watch_source_new(pid);
    g_source_set_callback(watch, G_SOURCE_FUNC(reap), m->child, NULL);
    g_source_attach(watch, m->context);
    g_source_unref(watch);
    start_reading(m);
    send(m, "INIT\n");
    expect(m, WAIT_INIT);
    return m;
}
