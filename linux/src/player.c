/* player.c - plays the sound through PipeWire or PulseAudio (see player.h).
 *
 * The stream asks for a very short buffer, so that a text is heard at once and
 * stops at once, and it is kept from one text to the next. */
#include <pulse/glib-mainloop.h>
#include <pulse/pulseaudio.h>
#include <string.h>

#include "player.h"

#define BUFFER_MS     50
#define START_MS       8         /* so much must be there before it starts   */
#define ENOUGH_SECONDS 4.0       /* below this, more sound is asked for      */
#define NO_SERVER_MS   4000      /* so long is waited for the sound server   */
#define TRY_AGAIN_MS   400
#define TRY_LATER_MS   5000      /* after some tries                         */
#define DRAIN_GUARD_MS 3000

static GMainContext    *loop;
static PlayerEvents     tell;
static pa_glib_mainloop *mainloop;
static pa_context      *server;
static pa_stream       *stream;
static pa_sample_spec   spec;            /* of the stream */
static char            *stream_device;   /* where it was opened */
static char            *device_id, *device_name;
static GSource         *again, *too_long, *guard;
static int              tries;                       /* to reach the server */

static GQueue           waiting = G_QUEUE_INIT;      /* of GBytes */
static gsize            offset;                      /* taken from the first of them */
static gint64           waiting_bytes, given;        /* given: bytes of this text the server has */
static gint64           taken;                       /* frames of this text */
static gboolean         active, paused, ended, draining, hungry_told;
static gint64           quiet;                       /* frames of silence at the end of what was taken */
static Conform          like;
static unsigned         turn;                        /* counts the texts, for answers that come late */

static GMutex           lock;
static GPtrArray       *devices;

void device_free(gpointer data)
{
    Device *d = data;
    g_free(d->id); g_free(d->name);
    g_free(d);
}

/* ---- sound of another kind --------------------------------------------------- */

void conform_clear(Conform *c)
{
    if (c->out) g_array_free(c->out, TRUE);
    memset(c, 0, sizeof(*c));
}

const gint16 *conform(Conform *c, const gint16 *pcm, gsize *frames, int channels, int rate)
{
    gsize n = *frames, i;
    double step, at;
    int k;
    if (!c->channels) { c->channels = MIN(channels, 2); c->rate = rate; }
    if (channels == c->channels && rate == c->rate) return pcm;
    if (!c->out) c->out = g_array_new(FALSE, FALSE, sizeof(gint16));
    g_array_set_size(c->out, 0);
    step = (double)rate / c->rate;
    for (at = c->at; at < (double)n; at += step) {
        double part;
        i = (gsize)at;
        part = at - (double)i;
        for (k = 0; k < c->channels; k++) {
            int from = MIN(k, channels - 1);
            double a = i ? pcm[(i - 1) * (gsize)channels + (gsize)from] : c->last[k], b = pcm[i * (gsize)channels + (gsize)from];
            gint16 v = (gint16)(a + (b - a) * part);
            g_array_append_val(c->out, v);
        }
    }
    c->at = at - (double)n;
    for (k = 0; k < c->channels && n; k++) c->last[k] = pcm[(n - 1) * (gsize)channels + (gsize)MIN(k, channels - 1)];
    *frames = c->out->len / (guint)c->channels;
    return (const gint16 *)(gpointer)c->out->data;
}

/* ---- help ------------------------------------------------------------------------ */

static void drop(GSource **source)
{
    if (!*source) return;
    g_source_destroy(*source);
    g_source_unref(*source);
    *source = NULL;
}

static GSource *timer(guint ms, GSourceFunc call)
{
    GSource *s = g_timeout_source_new(ms);
    g_source_set_callback(s, call, NULL, NULL);
    g_source_attach(s, loop);
    return s;
}

static void unref(pa_operation *o) { if (o) pa_operation_unref(o); }

static void throw_away(void)
{
    GBytes *b;
    while ((b = g_queue_pop_head(&waiting))) g_bytes_unref(b);
    offset = 0;
    waiting_bytes = 0;
}

static gboolean stream_ready(void) { return stream && pa_stream_get_state(stream) == PA_STREAM_READY; }

static void close_stream(void)
{
    pa_stream *s = stream;
    if (!s) return;
    stream = NULL;
    pa_stream_set_state_callback(s, NULL, NULL);
    pa_stream_set_write_callback(s, NULL, NULL);
    pa_stream_disconnect(s);
    pa_stream_unref(s);
    g_clear_pointer(&stream_device, g_free);
}

static void fail(const char *why)
{
    drop(&too_long);
    if (!active) return;
    active = FALSE;
    throw_away();
    close_stream();
    tell.failed(why);
}

static gboolean waited_too_long(gpointer unused)
{
    (void)unused;
    fail("There is no sound: no sound server (PipeWire or PulseAudio) answers.");
    return G_SOURCE_REMOVE;
}

/* The server should say when the last sound was heard.  If it does not: */
static gboolean not_drained(gpointer unused)
{
    (void)unused;
    if (paused && active) return G_SOURCE_CONTINUE;
    drop(&guard);
    if (active && draining) {
        active = draining = FALSE;
        close_stream();
        tell.done();
    }
    return G_SOURCE_REMOVE;
}

/* ---- the stream -------------------------------------------------------------------- */

static void drained(pa_stream *s, int success, void *of_turn)
{
    if (s != stream || !active || !draining || GPOINTER_TO_UINT(of_turn) != turn) return;
    drop(&guard);
    if (!success || waiting_bytes) { draining = FALSE; return; }
    active = draining = FALSE;
    unref(pa_stream_cork(stream, 1, NULL, NULL));
    tell.done();
}

static void feed(void)
{
    gsize room;
    if (!stream_ready() || !active) return;
    room = pa_stream_writable_size(stream);
    if (room == (gsize)-1) return;
    while (room && waiting_bytes) {
        GBytes *b = g_queue_peek_head(&waiting);
        gsize size, n;
        const char *data = g_bytes_get_data(b, &size);
        n = MIN(size - offset, room);
        n -= n % pa_frame_size(&spec);
        if (!n) break;
        if (pa_stream_write(stream, data + offset, n, NULL, 0, PA_SEEK_RELATIVE) < 0) { fail("The sound server does not take the sound."); return; }
        room -= n;
        offset += n;
        given += (gint64)n;
        waiting_bytes -= (gint64)n;
        if (offset >= size) {
            g_bytes_unref(g_queue_pop_head(&waiting));
            offset = 0;
        }
    }
    if (ended && !waiting_bytes && !draining) {
        draining = TRUE;
        drop(&guard);
        guard = timer(DRAIN_GUARD_MS, not_drained);
        unref(pa_stream_drain(stream, drained, GUINT_TO_POINTER(turn)));
    }
    if (!ended && !hungry_told && player_waiting() < ENOUGH_SECONDS) {
        hungry_told = TRUE;              /* until more comes */
        tell.hungry();
    }
}

static void more(pa_stream *s, size_t n, void *unused) { (void)n; (void)unused; if (s == stream) feed(); }

static void set_corked(void)
{
    int want = !active || paused;
    if (stream_ready() && pa_stream_is_corked(stream) != want) unref(pa_stream_cork(stream, want, NULL, NULL));
}

static void stream_changed(pa_stream *s, void *unused)
{
    (void)unused;
    if (s != stream) return;
    switch (pa_stream_get_state(s)) {
    case PA_STREAM_READY:
        drop(&too_long);
        feed();
        set_corked();
        break;
    case PA_STREAM_FAILED:
        close_stream();
        if (server && pa_context_get_state(server) == PA_CONTEXT_READY) fail("The sound server does not open an output.");
        break;                           /* else the server is gone: see server_changed */
    default:
        break;
    }
}

/* The device the user chose, if it is there now; NULL: the system's choice. */
static char *device_now(void)
{
    char *found = NULL;
    guint i;
    if (!device_id && !device_name) return NULL;
    g_mutex_lock(&lock);
    for (i = 0; devices && !found && i < devices->len; i++) {
        Device *d = devices->pdata[i];
        if (device_id && !strcmp(d->id, device_id)) found = g_strdup(d->id);
    }
    for (i = 0; devices && !found && i < devices->len; i++) {
        Device *d = devices->pdata[i];
        if (device_name && !strcmp(d->name, device_name)) found = g_strdup(d->id);
    }
    g_mutex_unlock(&lock);
    return found;
}

static void connect_server(void);

static void open_stream(void)
{
    static const pa_stream_flags_t flags = PA_STREAM_START_CORKED | PA_STREAM_ADJUST_LATENCY | PA_STREAM_AUTO_TIMING_UPDATE | PA_STREAM_INTERPOLATE_TIMING;
    pa_sample_spec want;
    pa_buffer_attr buffer;
    pa_proplist *about;
    char *device;
    if (!active || !like.channels) return;
    if (!server || pa_context_get_state(server) != PA_CONTEXT_READY) {
        if (!too_long) too_long = timer(NO_SERVER_MS, waited_too_long);
        if (again) { drop(&again); tries = 0; connect_server(); }
        return;
    }
    if ((device_id || device_name) && !devices) return;      /* one_sink comes here again */
    want.format = PA_SAMPLE_S16NE;
    want.rate = (guint32)like.rate;
    want.channels = (guint8)like.channels;
    device = device_now();
    if (stream && pa_sample_spec_equal(&want, &spec) && !g_strcmp0(device, stream_device)) {
        g_free(device);
        feed();
        set_corked();
        return;
    }
    close_stream();
    spec = want;
    stream_device = device;
    about = pa_proplist_new();
    pa_proplist_sets(about, PA_PROP_MEDIA_NAME, "Speech");
    stream = pa_stream_new_with_proplist(server, "Speech", &spec, NULL, about);
    pa_proplist_free(about);
    if (!stream) { fail("The sound server does not take this kind of sound."); return; }
    pa_stream_set_state_callback(stream, stream_changed, NULL);
    pa_stream_set_write_callback(stream, more, NULL);
    buffer.maxlength = buffer.fragsize = (guint32)-1;
    buffer.tlength = (guint32)pa_usec_to_bytes(BUFFER_MS * PA_USEC_PER_MSEC, &spec);
    buffer.prebuf = (guint32)pa_usec_to_bytes(START_MS * PA_USEC_PER_MSEC, &spec);
    buffer.minreq = (guint32)pa_usec_to_bytes(BUFFER_MS / 4 * PA_USEC_PER_MSEC, &spec);
    if (pa_stream_connect_playback(stream, stream_device, &buffer, flags, NULL, NULL) < 0) fail("The sound server does not open an output.");
}

/* ---- the server ------------------------------------------------------------------------ */

static GPtrArray *listing;

static void one_sink(pa_context *c, const pa_sink_info *i, int end, void *unused)
{
    GPtrArray *old;
    (void)c; (void)unused;
    if (i && !end) {
        Device *d = g_new0(Device, 1);
        d->id = g_strdup(i->name);
        d->name = g_utf8_make_valid(i->description && i->description[0] ? i->description : i->name, -1);
        if (listing) g_ptr_array_add(listing, d); else device_free(d);
        return;
    }
    if (!listing) return;
    g_mutex_lock(&lock);
    old = devices;
    devices = listing;
    listing = NULL;
    g_mutex_unlock(&lock);
    if (old) g_ptr_array_free(old, TRUE);
    if (!stream) open_stream();          /* a text may wait for the list, to know whether its device is there */
}

static void ask_devices(void)
{
    if (listing) g_ptr_array_free(listing, TRUE);
    listing = g_ptr_array_new_with_free_func(device_free);
    unref(pa_context_get_sink_info_list(server, one_sink, NULL));
}

static void something_changed(pa_context *c, pa_subscription_event_type_t t, uint32_t index, void *unused)
{
    (void)index; (void)unused;
    if (c == server && (t & PA_SUBSCRIPTION_EVENT_TYPE_MASK) != PA_SUBSCRIPTION_EVENT_CHANGE) ask_devices();
}

static gboolean try_again(gpointer unused) { (void)unused; drop(&again); connect_server(); return G_SOURCE_REMOVE; }

static void lost_server(void)
{
    pa_context *c = server;
    server = NULL;
    close_stream();
    if (c) {
        pa_context_set_state_callback(c, NULL, NULL);
        pa_context_set_subscribe_callback(c, NULL, NULL);
        pa_context_disconnect(c);
        pa_context_unref(c);
    }
    if (active) {
        draining = FALSE;
        if (!too_long) too_long = timer(NO_SERVER_MS, waited_too_long);
    }
    if (!again) again = timer(tries++ < 10 ? TRY_AGAIN_MS : TRY_LATER_MS, try_again);
}

static void server_changed(pa_context *c, void *unused)
{
    (void)unused;
    if (c != server) return;
    switch (pa_context_get_state(c)) {
    case PA_CONTEXT_READY:
        tries = 0;
        pa_context_set_subscribe_callback(c, something_changed, NULL);
        unref(pa_context_subscribe(c, PA_SUBSCRIPTION_MASK_SINK, NULL, NULL));
        ask_devices();
        if (!device_id && !device_name) open_stream();
        break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
        lost_server();
        break;
    default:
        break;
    }
}

static void connect_server(void)
{
    pa_proplist *about = pa_proplist_new();
    pa_proplist_sets(about, PA_PROP_APPLICATION_NAME, "Speakalive");
    pa_proplist_sets(about, PA_PROP_APPLICATION_ID, "io.github.seedy60.Speakalive");
    pa_proplist_sets(about, PA_PROP_APPLICATION_ICON_NAME, "speakalive");
    server = pa_context_new_with_proplist(pa_glib_mainloop_get_api(mainloop), "Speakalive", about);
    pa_proplist_free(about);
    pa_context_set_state_callback(server, server_changed, NULL);
    if (pa_context_connect(server, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) lost_server();
}

/* ---- for the others --------------------------------------------------------------------- */

void player_open(GMainContext *context, const PlayerEvents *events)
{
    loop = context;
    tell = *events;
    mainloop = pa_glib_mainloop_new(context);
    connect_server();
}

void player_close(void)
{
    active = FALSE;
    throw_away();
    lost_server();
    drop(&again);
    drop(&too_long);
    drop(&guard);
    pa_glib_mainloop_free(mainloop);
    mainloop = NULL;
}

void player_set_device(const char *id, const char *name)
{
    g_free(device_id);
    g_free(device_name);
    device_id = g_strdup(id && id[0] ? id : NULL);
    device_name = g_strdup(name && name[0] ? name : NULL);
}

void player_stop(void)
{
    turn++;
    throw_away();
    drop(&too_long);
    drop(&guard);
    if (active && stream_ready()) {
        unref(pa_stream_cork(stream, 1, NULL, NULL));
        unref(pa_stream_flush(stream, NULL, NULL));
    } else if (active) close_stream();
    active = paused = ended = draining = FALSE;
}

void player_begin(void)
{
    player_stop();
    conform_clear(&like);
    active = TRUE;
    given = taken = quiet = 0;
    hungry_told = FALSE;
}

static void take(const gint16 *pcm, gsize frames)
{
    gsize bytes = frames * (gsize)like.channels * sizeof(gint16);
    g_queue_push_tail(&waiting, g_bytes_new(pcm, bytes));
    waiting_bytes += (gint64)bytes;
    taken += (gint64)frames;
}

void player_sound(const gint16 *pcm, gsize frames, int channels, int rate)
{
    gboolean first = !like.channels;
    gsize i, all;
    if (!active) return;
    pcm = conform(&like, pcm, &frames, channels, rate);
    all = frames * (gsize)like.channels;
    for (i = all; i > 0 && ABS((int)pcm[i - 1]) < 60; i--) ;
    if (i) quiet = (gint64)((all - i) / (gsize)like.channels);
    else quiet += (gint64)frames;
    take(pcm, frames);
    hungry_told = FALSE;
    if (first || !stream) open_stream(); else feed();
}

void player_silence_at_seam(double seconds)
{
    gint64 missing;
    if (!active || !like.channels || taken == quiet) return;
    missing = (gint64)(seconds * like.rate) - quiet;
    if (missing > 0) {
        gint16 *none = g_new0(gint16, (gsize)missing * (gsize)like.channels);
        take(none, (gsize)missing);
        quiet += missing;
        g_free(none);
        feed();
    }
}

void player_end(void)
{
    if (!active) return;
    ended = TRUE;
    if (!like.channels) {                /* there was no sound at all */
        active = FALSE;
        tell.done();
        return;
    }
    feed();
}

void player_pause(gboolean pause)
{
    paused = pause;
    if (!pause && guard) {               /* what is left is heard only now */
        drop(&guard);
        guard = timer(DRAIN_GUARD_MS, not_drained);
    }
    if (active) set_corked();
}

double player_waiting(void)
{
    return like.channels ? (double)waiting_bytes / ((double)like.rate * like.channels * (double)sizeof(gint16)) : 0;
}

gint64 player_written(void) { return taken; }

gint64 player_position(void)
{
    pa_usec_t late;
    int negative = 0;
    gint64 at;
    if (!active || !stream_ready() || pa_stream_get_latency(stream, &late, &negative) < 0) return -1;
    at = given / (gint64)pa_frame_size(&spec) - (negative ? 0 : (gint64)late * (gint64)spec.rate / (gint64)PA_USEC_PER_SEC);
    return MAX(at, 0);
}

GPtrArray *player_devices(void)
{
    GPtrArray *copy = g_ptr_array_new_with_free_func(device_free);
    guint i;
    g_mutex_lock(&lock);
    for (i = 0; devices && i < devices->len; i++) {
        Device *d = g_new0(Device, 1);
        d->id = g_strdup(((Device *)devices->pdata[i])->id);
        d->name = g_strdup(((Device *)devices->pdata[i])->name);
        g_ptr_array_add(copy, d);
    }
    g_mutex_unlock(&lock);
    return copy;
}
