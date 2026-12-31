/* speech.c - speaks and saves texts with the engines (see speech.h). */
#include <string.h>
#include <unistd.h>

#include "player.h"
#include "speech.h"
#include "text.h"

#define ENOUGH_SECONDS  15.0     /* with so much sound waiting, the engine may rest      */
#define WORD_MS         15       /* so often is looked which word is heard               */
#define PIECE_PAUSE     0.3      /* seconds between two pieces of a text, at the normal rate */
#define KEEP_ENGINES    3        /* so many are kept ready                               */

typedef struct {
    const EngineInfo *info;
    int       number;
    Module   *module;
    gboolean  ready;             /* it has started, and its voices were told  */
    gboolean  known;             /* the window has its voices                 */
    gboolean  guess;             /* not named in speechd.conf, not yet started */
    gboolean  wanted;            /* the window waits for it                   */
    char     *own_config;        /* the settings file made for it, or NULL    */
    int       codes;             /* whether its codes are on in it: -1 unknown */
    char     *device;            /* the one it was started with               */
    gint64    used;
} Engine;

typedef struct {
    guint        id;
    SpeechOrder *order;
    Prepared    *text;
    guint        at;             /* the piece that is spoken now, or next     */
    gboolean     asked;          /* the module has it                         */
    gboolean     paused;
    guint        said, refused;
    SaveFile    *file;
    int          again;          /* times the engine was started once more    */
} Job;

typedef struct { gint64 frame; Word word; } Heard;

static GThread      *thread;
static GMainContext *context;
static GMainLoop    *loop;
static SpeechEvents  tell;

static Engine       *engines;
static int           n_engines;
static Job          *job;
static Module       *talking;    /* the module that speaks a piece, also one that is to stop */
static gboolean      stopped;    /* what it speaks is no longer wanted */
static GQueue        words = G_QUEUE_INIT;
static GSource      *word_timer;
static char         *device_id, *device_name;
static gboolean      finding;
static gint          next_id;

/* ---- telling the window --------------------------------------------------------- */

typedef enum { T_READY, T_ABSENT, T_FAILED_ENGINE, T_ALL_KNOWN, T_WORD, T_DONE, T_FAILED } Kind;
typedef struct { Kind kind; int engine; guint job; int a, b; GPtrArray *voices; char *detail; } Told;

static gboolean tell_now(gpointer data)
{
    Told *t = data;
    switch (t->kind) {
    case T_READY:         tell.engine_ready(t->engine, t->voices); break;
    case T_ABSENT:        tell.engine_absent(t->engine); break;
    case T_FAILED_ENGINE: tell.engine_failed(t->engine); break;
    case T_ALL_KNOWN:     tell.all_known(); break;
    case T_WORD:          tell.word(t->job, t->a, t->b); break;
    case T_DONE:          tell.done(t->job); break;
    case T_FAILED:        tell.failed(t->job, (FailedWhy)t->a, t->detail); break;
    }
    g_free(t->detail);
    g_free(t);
    return G_SOURCE_REMOVE;
}

static Told *news(Kind kind)
{
    Told *t = g_new0(Told, 1);
    t->kind = kind;
    return t;
}

static void post(Told *t) { g_idle_add_full(G_PRIORITY_DEFAULT, tell_now, t, NULL); }

/* ---- the job -------------------------------------------------------------------------- */

static void go_on(void);

static void forget_words(void)
{
    g_queue_foreach(&words, (GFunc)(void (*)(void))g_free, NULL);
    g_queue_clear(&words);
    if (word_timer) { g_source_destroy(word_timer); g_source_unref(word_timer); word_timer = NULL; }
}

void speech_order_free(SpeechOrder *o)
{
    if (!o) return;
    g_free(o->text); g_free(o->voice); g_free(o->language); g_free(o->save_to);
    g_free(o);
}

static void end_job(void)
{
    Job *j = job;
    job = NULL;
    if (!j) return;
    if (j->file) savefile_cancel(j->file);
    text_free(j->text);
    speech_order_free(j->order);
    g_free(j);
}

static void silence(void)        /* what is spoken now ends here */
{
    forget_words();
    player_stop();
    if (talking && !stopped) {
        stopped = TRUE;
        module_stop(talking);    /* may tell its end at once: see spoken() */
    }
}

static void job_failed(FailedWhy why, const char *detail)
{
    Told *t = news(T_FAILED);
    t->job = job->id;
    t->a = (int)why;
    t->detail = g_strdup(detail);
    silence();
    end_job();
    post(t);
}

static void job_done(void)
{
    Told *t = news(T_DONE);
    t->job = job->id;
    forget_words();
    end_job();
    post(t);
}

/* ---- the engines -------------------------------------------------------------------------- */

static const ModuleEvents module_events;

/* An engine with codes of its own obeys them only if a setting says so.  The
 * module gets a copy of its settings file with that line; it reads it again
 * before each text, so the menu item takes effect at once.  What the user has
 * set for the engine itself is read after this file, and wins. */
static void write_config(Engine *e, gboolean codes)
{
    char *text = NULL, *all, *folder;
    if (!e->info->kind->option || e->codes == codes) return;
    if (!e->own_config) {
        char *name = g_strdup_printf("%s.conf", e->info->module);
        folder = g_build_filename(g_get_user_runtime_dir(), "speakalive", NULL);
        g_mkdir_with_parents(folder, 0700);
        e->own_config = g_build_filename(folder, name, NULL);
        g_free(folder);
        g_free(name);
    }
    if (e->info->config) g_file_get_contents(e->info->config, &text, NULL, NULL);
    all = g_strdup_printf("%s\n%s %s\n", text ? text : "", e->info->kind->option, codes ? "yes" : "no");
    if (g_file_set_contents(e->own_config, all, -1, NULL)) e->codes = codes;
    else g_clear_pointer(&e->own_config, g_free);
    g_free(all);
    g_free(text);
}

static void start_engine(Engine *e)
{
    if (e->module) return;
    e->codes = -1;
    write_config(e, job && &engines[job->order->engine] == e ? job->order->markup : TRUE);
    e->ready = FALSE;
    g_free(e->device);
    e->device = g_strdup(device_id);
    e->used = g_get_monotonic_time();
    e->module = module_start(context, e->info->program, e->own_config ? e->own_config : e->info->config, device_id, &module_events, e);
}

static void end_engine(Engine *e)
{
    Module *m = e->module;
    if (!m) return;
    if (m == talking) { talking = NULL; stopped = FALSE; }
    e->module = NULL;
    e->ready = FALSE;
    module_free(m);
}

static void tidy_up(void)        /* only the engines used last are kept ready */
{
    for (;;) {
        Engine *oldest = NULL;
        int i, n = 0;
        for (i = 0; i < n_engines; i++) {
            Engine *e = &engines[i];
            if (!e->ready || !e->module) continue;
            n++;
            if (e->module == talking || (job && job->order->engine == i)) continue;
            if (!oldest || e->used < oldest->used) oldest = e;
        }
        if (n <= KEEP_ENGINES || !oldest) return;
        end_engine(oldest);
    }
}

static void look_if_all_known(void)
{
    int i;
    if (!finding) return;
    for (i = 0; i < n_engines; i++) if (engines[i].guess) return;
    finding = FALSE;
    post(news(T_ALL_KNOWN));
}

static void engine_started(Module *m)
{
    Engine *e = module_owner(m);
    GPtrArray *voices = module_take_voices(m);
    Told *t;
    e->ready = TRUE;
    e->guess = FALSE;
    if (e->known) g_ptr_array_free(voices, TRUE);
    else {
        e->known = TRUE;
        t = news(T_READY);
        t->engine = e->number;
        t->voices = voices;
        post(t);
    }
    e->wanted = FALSE;
    look_if_all_known();
    go_on();
    tidy_up();
}

static void engine_ended(Module *m, const char *why)
{
    Engine *e = module_owner(m);
    gboolean was_ready = e->ready, mine = job && job->order->engine == e->number;
    gboolean by_stop = m == talking && stopped;
    Told *t;
    e->module = NULL;
    e->ready = FALSE;
    if (m == talking) { talking = NULL; stopped = FALSE; }
    module_free(m);
    if (e->guess) {
        e->guess = FALSE;
        t = news(T_ABSENT);
        t->engine = e->number;
        post(t);
        look_if_all_known();
    } else if (!was_ready && (e->wanted || mine)) {
        t = news(T_FAILED_ENGINE);
        t->engine = e->number;
        post(t);
        if (mine) end_job();
        e->wanted = FALSE;
        return;
    }
    if (!mine) return;
    /* an engine that ended while it was idle, or that did not want to stop, is started again */
    if (by_stop || (!job->asked && job->again++ < 2)) go_on();
    else job_failed(FAILED_ENGINE, why);
}

/* ---- what the modules tell ------------------------------------------------------------------ */

static void sound(Module *m, const gint16 *pcm, gsize frames, int channels, int rate)
{
    if (!job || m != talking || stopped) return;
    if (job->file) {
        if (!savefile_sound(job->file, pcm, frames, channels, rate)) {
            char *why = NULL;
            SaveFile *f = job->file;
            job->file = NULL;
            savefile_close(f, &why);
            job_failed(FAILED_FILE, why);
            g_free(why);
        }
        return;
    }
    player_sound(pcm, frames, channels, rate);
    if (player_waiting() > ENOUGH_SECONDS) module_hold(m, TRUE);
}

static gboolean look_at_words(gpointer unused)
{
    gint64 at = player_position();
    Heard *h, *last = NULL;
    (void)unused;
    while (job && at >= 0 && (h = g_queue_peek_head(&words)) && h->frame <= at) {
        g_free(last);
        last = g_queue_pop_head(&words);
    }
    if (last) {
        Told *t = news(T_WORD);
        t->job = job->id;
        t->a = last->word.start;
        t->b = last->word.length;
        post(t);
        g_free(last);
    }
    if (job && !g_queue_is_empty(&words)) return G_SOURCE_CONTINUE;
    g_source_unref(word_timer);
    word_timer = NULL;
    return G_SOURCE_REMOVE;
}

static void mark(Module *m, const char *name)
{
    guint n;
    Heard *h;
    if (!job || m != talking || stopped || job->file || name[0] != 'w' || !g_ascii_isdigit(name[1])) return;
    n = (guint)g_ascii_strtoull(name + 1, NULL, 10);
    if (n >= job->text->words->len) return;
    h = g_new0(Heard, 1);
    h->word = g_array_index(job->text->words, Word, n);
    h->frame = module_gives_sound(m) ? player_written() : 0;
    if (!module_gives_sound(m)) {        /* it says the word when it is heard */
        Told *t = news(T_WORD);
        t->job = job->id;
        t->a = h->word.start;
        t->b = h->word.length;
        post(t);
        g_free(h);
        return;
    }
    g_queue_push_tail(&words, h);
    if (!word_timer) {
        word_timer = g_timeout_source_new(WORD_MS);
        g_source_set_callback(word_timer, look_at_words, NULL, NULL);
        g_source_attach(word_timer, context);
    }
}

static void spoken(Module *m, SpokenHow how)
{
    gboolean old = stopped;
    if (m != talking) return;
    talking = NULL;
    stopped = FALSE;
    if (job && !old && job->asked) {
        job->asked = FALSE;
        if (how == SPOKEN_REFUSED) job->refused++; else job->said++;
        job->at++;
    }
    go_on();
}

static const ModuleEvents module_events = { engine_started, engine_ended, spoken, sound, mark };

/* ---- one step after the other ------------------------------------------------------------------ */

static double seam_seconds(void)     /* a quicker voice makes shorter pauses */
{
    return PIECE_PAUSE * (1.0 - 0.6 * CLAMP(job->order->rate, -50, 100) / 100.0);
}

static void all_said(Module *m)
{
    if (!job->said) {
        job_failed(FAILED_TEXT, NULL);
    } else if (job->file) {
        char *why = NULL;
        SaveFile *f = job->file;
        job->file = NULL;
        if (savefile_close(f, &why)) job_done();
        else job_failed(FAILED_FILE, why);
        g_free(why);
    } else if (m && !module_gives_sound(m)) job_done();
    else player_end();               /* finished() follows */
}

/* Does what is next for the job.  It is called after everything that may let it go on. */
static void go_on(void)
{
    Engine *e;
    VoiceSettings v;
    Piece *piece = NULL;
    if (!job || job->asked) return;
    e = &engines[job->order->engine];
    if (talking) return;                 /* another piece must end first */
    if (!e->module) { start_engine(e); return; }
    if (!e->ready || !module_is_ready(e->module)) return;
    e->used = g_get_monotonic_time();
    if (!module_gives_sound(e->module)) {
        if (job->order->save_to) { job_failed(FAILED_NO_SOUND, NULL); return; }
        if (g_strcmp0(e->device, device_id)) { end_engine(e); start_engine(e); return; }
        if (job->paused) return;
    }
    if (!job->text)
        job->text = text_prepare(job->order->text, job->order->markup ? TEXT_MARKUP : TEXT_LITERAL, e->info->kind,
                                 job->order->words, !module_gives_sound(e->module));
    while (job->at < job->text->pieces->len) {
        piece = job->text->pieces->pdata[job->at];
        if (piece->spoken) break;
        piece = NULL;
        job->at++;
    }
    if (!piece) {
        if (!job->said && !job->refused) {                    /* only blanks: there is nothing to say */
            if (job->order->save_to) { job_failed(FAILED_FILE, "There is nothing to say in this text."); return; }
            job->said = 1;                                    /* and that is no fault */
        }
        all_said(e->module);
        return;
    }
    if (job->order->save_to && !job->file) {
        char *why = NULL;
        job->file = savefile_open(job->order->save_to, job->order->format, job->order->stereo, &why);
        if (!job->file) { job_failed(FAILED_FILE, why); g_free(why); return; }
    }
    if (job->said) {
        if (job->file) savefile_silence_at_seam(job->file, seam_seconds());
        else player_silence_at_seam(seam_seconds());
    }
    write_config(e, job->order->markup);
    v.rate = job->order->rate;
    v.pitch = job->order->pitch;
    v.volume = job->order->volume;
    v.voice = job->order->voice;
    v.language = job->order->language;
    job->asked = TRUE;
    talking = e->module;
    stopped = FALSE;
    module_speak(e->module, &v, piece->ssml);
}

/* ---- what the player tells ------------------------------------------------------------------------ */

static void hungry(void) { if (talking) module_hold(talking, FALSE); }
static void finished(void) { if (job) job_done(); }
static void no_sound(const char *why) { if (job) job_failed(FAILED_SOUND, why); }

/* ---- what the window orders ----------------------------------------------------------------------------- */

typedef struct { int what; int number; Job *job; char *a, *b; } Order;
enum { O_JOB, O_PAUSE, O_STOP, O_PREPARE, O_FIND_OUT, O_DEVICE, O_CLOSE };

static void pause_job(gboolean paused)
{
    Engine *e;
    if (!job || job->paused == paused) return;
    job->paused = paused;
    e = &engines[job->order->engine];
    if (e->module && e->ready && !module_gives_sound(e->module)) {
        /* it plays its sound itself, so it can only stop, and begin this piece again */
        if (paused && talking) {
            job->asked = FALSE;
            stopped = TRUE;
            module_stop(talking);
        } else go_on();
        return;
    }
    player_pause(paused);
}

static gboolean obey(gpointer data)
{
    Order *o = data;
    int i;
    switch (o->what) {
    case O_JOB:
        silence();
        end_job();
        job = o->job;
        if (!job->order->save_to) player_begin();
        go_on();
        break;
    case O_PAUSE:
        pause_job(o->number);
        break;
    case O_STOP:
        silence();
        end_job();
        break;
    case O_PREPARE: {
        Engine *e = &engines[o->number];
        e->used = g_get_monotonic_time();
        if (!e->ready) { e->wanted = TRUE; start_engine(e); }
        break;
    }
    case O_FIND_OUT:
        finding = TRUE;
        for (i = 0; i < n_engines; i++) if (engines[i].guess) start_engine(&engines[i]);
        look_if_all_known();
        break;
    case O_DEVICE:
        g_free(device_id);
        g_free(device_name);
        device_id = o->a;
        device_name = o->b;
        player_set_device(device_id, device_name);
        break;
    case O_CLOSE:
        silence();
        end_job();
        for (i = 0; i < n_engines; i++) {
            end_engine(&engines[i]);
            if (engines[i].own_config) unlink(engines[i].own_config);
        }
        player_close();
        g_main_loop_quit(loop);
        break;
    }
    g_free(o);
    return G_SOURCE_REMOVE;
}

static void order(int what, int number, Job *j, const char *a, const char *b)
{
    Order *o = g_new0(Order, 1);
    GSource *s = g_idle_source_new();
    o->what = what;
    o->number = number;
    o->job = j;
    o->a = g_strdup(a);
    o->b = g_strdup(b);
    g_source_set_priority(s, G_PRIORITY_HIGH);
    g_source_set_callback(s, obey, o, NULL);
    g_source_attach(s, context);
    g_source_unref(s);
}

guint speech_order(SpeechOrder *what)
{
    Job *j = g_new0(Job, 1);
    j->id = (guint)++next_id;
    j->order = what;
    order(O_JOB, 0, j, NULL, NULL);
    return j->id;
}

void speech_pause(gboolean paused) { order(O_PAUSE, paused, NULL, NULL, NULL); }
void speech_stop(void) { order(O_STOP, 0, NULL, NULL, NULL); }
void speech_prepare(int engine) { order(O_PREPARE, engine, NULL, NULL, NULL); }
void speech_find_out(void) { order(O_FIND_OUT, 0, NULL, NULL, NULL); }
void speech_device(const char *id, const char *name) { order(O_DEVICE, 0, NULL, id, name); }

static gpointer run(gpointer unused)
{
    static const PlayerEvents events = { hungry, finished, no_sound };
    (void)unused;
    g_main_context_push_thread_default(context);
    player_open(context, &events);
    g_main_loop_run(loop);
    g_main_context_pop_thread_default(context);
    return NULL;
}

void speech_open(GPtrArray *all, const SpeechEvents *events)
{
    int i;
    tell = *events;
    n_engines = (int)all->len;
    engines = g_new0(Engine, all->len + 1);
    for (i = 0; i < n_engines; i++) {
        engines[i].info = all->pdata[i];
        engines[i].number = i;
        engines[i].guess = !engines[i].info->named;
        engines[i].codes = -1;
    }
    context = g_main_context_new();
    loop = g_main_loop_new(context, FALSE);
    thread = g_thread_new("speech", run, NULL);
}

void speech_close(void)
{
    if (!thread) return;
    order(O_CLOSE, 0, NULL, NULL, NULL);
    g_thread_join(thread);
    thread = NULL;
}
