/* main.c - the window of Speakalive on Linux.
 *
 * The same window as on Windows (src/main.c), made with GTK 3: the same menus,
 * keys, controls and messages.  What the engines do is in speech.c. */
#include <gdk/gdk.h>
#include <gdk/gdkkeysyms.h>
#include <glib-unix.h>
#include <gtk/gtk.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#endif

#include "dark.h"
#include "dialogs.h"
#include "engines.h"
#include "languages.h"
#include "player.h"
#include "settings.h"
#include "shared.h"
#include "speech.h"
#include "text.h"
#include "web.h"

#ifndef SA_VERSION
#define SA_VERSION "dev"
#endif

#define AUTOSAVE_MS  10000
#define PROGRESS_MS  90
#define SHOW_MS      500         /* the window waits so long for the first voices */
#define WEB_MS       25000       /* watchdog: give up on a stuck web fetch */
#define CLIP_MS      150         /* some programs fill the clipboard a little later */
#define TYPE_MS      1000        /* letters typed in a list belong together for so long */

typedef struct { char *code, *name; int voice; } Language;       /* voice: the one chosen last, or -1 */

/* What the window knows of an engine. */
typedef struct {
    const EngineInfo *info;
    GtkWidget *page;             /* its tab, or NULL */
    GPtrArray *voices;           /* of Voice; NULL: not told yet */
    GPtrArray *languages;        /* of Language */
    int        language, voice;  /* the chosen ones, or -1 */
} Tab;

static GtkApplication *app;
static GPtrArray *engines;
static Tab       *tabs;
static int        preferred, current = -1;

static GtkWidget *notebook, *language_label, *language_list, *voice_label, *voice_list, *text_view;
static GtkWidget *rate_scale, *pitch_scale, *volume_scale, *speak_button, *pause_button, *stop_button, *status_bar;
static GtkWidget *item_xml, *item_copied, *item_highlight, *item_stereo, *item_dark, *item_follow, *item_device;
static GtkTextBuffer *buffer;

static gboolean filling;         /* a list or a menu is being filled: its signals mean nothing */
static gboolean dirty;           /* text changed since the last autosave */
static gboolean modified;        /* text changed since the last text-file save */
static gboolean speaking, paused;
static gboolean quiet_job;       /* the date, the time or copied text: no messages about it */
static guint    show_timer;
static gboolean show_window(gpointer by_timer);
static guint    job;             /* what is spoken or saved now, or 0 */
static gboolean leaving;

static struct {
    gboolean   on, cancelled;
    char      *path;
    SaveFormat format;
    GtkWidget *window, *label, *bar, *cancel;
    guint      timer;
    gint64     start;
} saving;

/* ---- the status bar --------------------------------------------------------------- */

/* Has the screen reader say something.  It is only used for what makes no sound
 * itself: a message about speech would be spoken into that speech. */
static void announce(const char *text)
{
    AtkObject *a = main_window ? gtk_widget_get_accessible(main_window) : NULL;
    if (!a) return;
#if ATK_CHECK_VERSION(2, 50, 0)
    if (atk_get_minor_version() >= 50 || atk_get_major_version() > 2) {
        g_signal_emit_by_name(a, "notification", text, ATK_LIVE_POLITE);
        return;
    }
#endif
#if ATK_CHECK_VERSION(2, 46, 0)
    if (atk_get_minor_version() >= 46 || atk_get_major_version() > 2) g_signal_emit_by_name(a, "announcement", text);
#endif
}

static void status_quiet(const char *text)
{
    gtk_statusbar_remove_all(GTK_STATUSBAR(status_bar), 0);
    gtk_statusbar_push(GTK_STATUSBAR(status_bar), 0, text);
}

static void status(const char *text)
{
    status_quiet(text);
    announce(text);
}

static void beep(void) { gtk_widget_error_bell(main_window); }

/* ---- the text ------------------------------------------------------------------------- */

static char *get_text(void)
{
    GtkTextIter a, b;
    gtk_text_buffer_get_bounds(buffer, &a, &b);
    return gtk_text_buffer_get_text(buffer, &a, &b, FALSE);
}

static gboolean has_text(void) { return gtk_text_buffer_get_char_count(buffer) > 0; }

static void set_text(const char *text)
{
    GtkTextIter start;
    gtk_text_buffer_set_text(buffer, text, -1);
    gtk_text_buffer_get_start_iter(buffer, &start);
    gtk_text_buffer_place_cursor(buffer, &start);
}

static void text_changed(GtkTextBuffer *b, gpointer unused)
{
    (void)b; (void)unused;
    dirty = modified = TRUE;
}

/* ---- languages and voices ----------------------------------------------------------------- */

static Tab *tab_now(void) { return current >= 0 ? &tabs[current] : NULL; }

static const Voice *voice_now(void)
{
    Tab *t = tab_now();
    return t && t->voices && t->voice >= 0 ? t->voices->pdata[t->voice] : NULL;
}

static int row_by_name(GtkTreeModel *m, GtkTreeIter *a, GtkTreeIter *b, gpointer unused)
{
    char *x, *y, *fx, *fy;
    int d;
    (void)unused;
    gtk_tree_model_get(m, a, 0, &x, -1);
    gtk_tree_model_get(m, b, 0, &y, -1);
    fx = g_utf8_casefold(x, -1);
    fy = g_utf8_casefold(y, -1);
    d = g_utf8_collate(fx, fy);
    if (!d) d = strcmp(x, y);
    g_free(x); g_free(y); g_free(fx); g_free(fy);
    return d;
}

static GtkListStore *new_rows(void) { return gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_INT); }

static void show_rows(GtkWidget *list, GtkListStore *rows)
{
    gtk_tree_sortable_set_sort_func(GTK_TREE_SORTABLE(rows), 0, row_by_name, NULL, NULL);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(rows), 0, GTK_SORT_ASCENDING);
    gtk_combo_box_set_model(GTK_COMBO_BOX(list), GTK_TREE_MODEL(rows));
    g_object_unref(rows);
}

/* Orca goes to a list and reads it as soon as another entry is chosen in it, so
 * only choices of the user may be told as such, not a list that is filled anew
 * because the engine changed.  GTK's own notice of the change is off meanwhile. */
static void quiet_choice(GtkWidget *list, gboolean on)
{
    guint changed = g_signal_lookup("changed", GTK_TYPE_COMBO_BOX);
    if (on) g_signal_handlers_block_matched(list, G_SIGNAL_MATCH_ID, changed, 0, NULL, NULL, NULL);
    else g_signal_handlers_unblock_matched(list, G_SIGNAL_MATCH_ID, changed, 0, NULL, NULL, NULL);
}

/* The user chose.  GTK tells it only if this row is not the one it told last. */
static void user_chose(GtkWidget *list)
{
    int row = gtk_combo_box_get_active(GTK_COMBO_BOX(list));
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(list), "told")) == row + 1) {
        AtkObject *a = gtk_widget_get_accessible(list);
        g_object_notify(G_OBJECT(a), "accessible-name");
        g_signal_emit_by_name(a, "selection-changed");
    }
    g_object_set_data(G_OBJECT(list), "told", GINT_TO_POINTER(row + 1));
}

/* To a screen reader the name of a list is what is chosen in it.  GTK keeps the
 * old one when the list is empty, and says nothing when another list has its
 * choice in the same row. */
static void tell_choice(GtkWidget *list)
{
    AtkObject *a = gtk_widget_get_accessible(list);
    ATK_OBJECT_GET_CLASS(a)->set_name(a, gtk_combo_box_get_active(GTK_COMBO_BOX(list)) < 0 ? "" : NULL);
    g_object_notify(G_OBJECT(a), "accessible-name");
}

static int row_number(GtkWidget *list)           /* what the chosen row stands for, or -1 */
{
    GtkTreeIter i;
    int n = -1;
    if (gtk_combo_box_get_active_iter(GTK_COMBO_BOX(list), &i))
        gtk_tree_model_get(gtk_combo_box_get_model(GTK_COMBO_BOX(list)), &i, 1, &n, -1);
    return n;
}

static gboolean choose_row(GtkWidget *list, int number)
{
    GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(list));
    GtkTreeIter i;
    gboolean more;
    for (more = m && gtk_tree_model_get_iter_first(m, &i); more; more = gtk_tree_model_iter_next(m, &i)) {
        int n;
        gtk_tree_model_get(m, &i, 1, &n, -1);
        if (n == number) { gtk_combo_box_set_active_iter(GTK_COMBO_BOX(list), &i); return TRUE; }
    }
    return FALSE;
}

/* The voices of the chosen language, sorted by the names that are shown. */
static void populate_voices(void)
{
    Tab *t = tab_now();
    GtkListStore *rows = new_rows();
    guint i, n = 0;
    filling = TRUE;
    if (t && t->voices) {
        const Language *l = t->language >= 0 ? t->languages->pdata[t->language] : NULL;
        for (i = 0; i < t->voices->len; i++) {
            const Voice *v = t->voices->pdata[i];
            const char *friendly = friendly_get(v->name);
            if (l && strcmp(l->code, v->language)) continue;
            gtk_list_store_insert_with_values(rows, NULL, -1, 0, friendly ? friendly : v->name, 1, (int)i, -1);
            n++;
        }
    }
    quiet_choice(voice_list, TRUE);
    show_rows(voice_list, rows);
    if (n && (t->voice < 0 || !choose_row(voice_list, t->voice))) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(voice_list), 0);
        t->voice = row_number(voice_list);
    }
    quiet_choice(voice_list, FALSE);
    tell_choice(voice_list);
    gtk_widget_set_sensitive(voice_list, n > 0);
    gtk_widget_set_sensitive(voice_label, n > 0);
    filling = FALSE;
}

static void populate_languages(void)
{
    Tab *t = tab_now();
    GtkListStore *rows = new_rows();
    gboolean several = t && t->languages && t->languages->len > 1;
    guint i;
    filling = TRUE;
    for (i = 0; several && i < t->languages->len; i++)
        gtk_list_store_insert_with_values(rows, NULL, -1, 0, ((Language *)t->languages->pdata[i])->name, 1, (int)i, -1);
    quiet_choice(language_list, TRUE);
    show_rows(language_list, rows);
    if (several) choose_row(language_list, t->language);
    quiet_choice(language_list, FALSE);
    tell_choice(language_list);
    /* most engines speak one language, and then there is nothing to choose, as on Windows */
    if (!several && gtk_widget_has_focus(language_list)) gtk_widget_grab_focus(voice_list);
    gtk_widget_set_visible(language_list, several);
    gtk_widget_set_visible(language_label, several);
    filling = FALSE;
    populate_voices();
}

static gboolean chose;           /* an engine, a language or a voice, in this session */

static void language_chosen(GtkComboBox *list, gpointer unused)
{
    Tab *t = tab_now();
    int n = row_number(GTK_WIDGET(list));
    (void)unused;
    if (filling || !t || n < 0) return;
    user_chose(GTK_WIDGET(list));
    chose = TRUE;
    t->language = n;
    t->voice = ((Language *)t->languages->pdata[n])->voice;
    populate_voices();
    if (t->voice >= 0) ((Language *)t->languages->pdata[n])->voice = t->voice;
}

static void voice_chosen(GtkComboBox *list, gpointer unused)
{
    Tab *t = tab_now();
    int n = row_number(GTK_WIDGET(list));
    (void)unused;
    if (filling || !t || n < 0) return;
    user_chose(GTK_WIDGET(list));
    chose = TRUE;
    t->voice = n;
    if (t->language >= 0) ((Language *)t->languages->pdata[t->language])->voice = n;
}

static void language_free(gpointer data)
{
    Language *l = data;
    g_free(l->code); g_free(l->name);
    g_free(l);
}

/* The engine told its voices: sorts them by language, and chooses the ones to start with. */
static void take_voices(Tab *t, GPtrArray *voices)
{
    const char *const *system = g_get_language_names();
    int best = -1;
    guint i, k;
    t->voices = voices;
    t->languages = g_ptr_array_new_with_free_func(language_free);
    t->language = t->voice = -1;
    for (i = 0; i < voices->len; i++) {
        const Voice *v = voices->pdata[i];
        Language *l;
        for (k = 0; k < t->languages->len; k++)
            if (!strcmp(((Language *)t->languages->pdata[k])->code, v->language)) break;
        if (k < t->languages->len) continue;
        l = g_new0(Language, 1);
        l->code = g_strdup(v->language);
        l->name = language_name(v->language);
        l->voice = -1;
        g_ptr_array_add(t->languages, l);
    }
    /* first the voice of the last session, then one for the language of the system */
    if (!strcmp(settings.engine, t->info->module)) {
        for (i = 0; i < voices->len; i++) {
            const Voice *v = voices->pdata[i];
            if (!strcmp(v->name, settings.voice) && !strcmp(v->language, settings.language)) t->voice = (int)i;
        }
    }
    for (k = 0; k < t->languages->len; k++) {
        const Language *l = t->languages->pdata[k];
        int fits = 10 * language_fits(l->code, system[0]) + language_fits(l->code, "en_US");
        if (t->voice >= 0 && !strcmp(l->code, ((Voice *)voices->pdata[t->voice])->language)) { t->language = (int)k; break; }
        if (fits > best) { t->language = (int)k; best = fits; }
    }
    if (t->voice >= 0) ((Language *)t->languages->pdata[t->language])->voice = t->voice;
}

/* Letters in a list jump to the next entry that begins with them, as in the lists of Windows. */
static gboolean list_key(GtkWidget *list, GdkEventKey *e, gpointer unused)
{
    static GString *typed;
    static guint32 last;
    static GtkWidget *where;
    GtkTreeModel *m = gtk_combo_box_get_model(GTK_COMBO_BOX(list));
    int n = m ? gtk_tree_model_iter_n_children(m, NULL) : 0, at = gtk_combo_box_get_active(GTK_COMBO_BOX(list)), i, from;
    gunichar u = gdk_keyval_to_unicode(e->keyval);
    char *want;
    gboolean same;
    (void)unused;
    if (!typed) typed = g_string_new(NULL);
    if (where != list || e->time - last > TYPE_MS) g_string_truncate(typed, 0);
    if (!n || !u || !g_unichar_isgraph(u) || (e->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK))) {
        if (u != ' ' || !typed->len || (e->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK))) return FALSE;      /* a blank in a name */
    }
    where = list;
    last = e->time;
    same = typed->len > 0;
    {
        char one[8];
        const char *p;
        one[g_unichar_to_utf8(g_unichar_tolower(u), one)] = 0;
        for (p = typed->str; *p; p = g_utf8_next_char(p)) if (g_utf8_get_char(p) != g_unichar_tolower(u)) same = FALSE;
        if (!same) g_string_append(typed, one);       /* the same letter again: the next entry with it */
    }
    want = g_utf8_casefold(typed->str, -1);
    from = (typed->len && g_utf8_strlen(typed->str, -1) == 1) ? at + 1 : MAX(at, 0);
    for (i = 0; i < n; i++) {
        GtkTreeIter row;
        char *name, *low;
        gboolean found;
        int k = (from + i) % n;
        if (!gtk_tree_model_iter_nth_child(m, &row, NULL, k)) continue;
        gtk_tree_model_get(m, &row, 0, &name, -1);
        low = g_utf8_casefold(name, -1);
        found = g_str_has_prefix(low, want);
        g_free(low);
        g_free(name);
        if (found) { gtk_combo_box_set_active(GTK_COMBO_BOX(list), k); break; }
    }
    g_free(want);
    return TRUE;
}

/* ---- speaking ---------------------------------------------------------------------------------- */

static SpeechOrder *new_order(char *text, gboolean markup)      /* takes the text */
{
    SpeechOrder *o = g_new0(SpeechOrder, 1);
    const Voice *v = voice_now();
    o->engine = current;
    o->text = text;
    o->markup = markup;
    o->rate = (int)gtk_range_get_value(GTK_RANGE(rate_scale)) * 10;
    o->pitch = (int)gtk_range_get_value(GTK_RANGE(pitch_scale)) * 10;
    o->volume = (int)gtk_range_get_value(GTK_RANGE(volume_scale)) * 2 - 100;
    o->voice = g_strdup(v ? v->name : NULL);
    o->language = g_strdup(v ? v->language : NULL);
    return o;
}

static void start_speaking(SpeechOrder *o, gboolean quiet)
{
    quiet_job = quiet;
    job = speech_order(o);
    speaking = TRUE;
    paused = FALSE;
    status_quiet("Speaking");
}

static void do_speak(void)
{
    SpeechOrder *o;
    char *text;
    if (saving.on) return;
    if (current < 0) { beep(); return; }
    if (!has_text()) {
        status("Nothing to speak - type some text first");
        beep();
        return;
    }
    text = get_text();
    if (settings.xml) {
        char *seen = text_for_check(text, tabs[current].info->kind), *wrong = shared_check_markup(seen);
        g_free(seen);
        if (wrong) {
            status_quiet("Markup error");
            message("Speakalive - markup error", GTK_MESSAGE_WARNING, ASK_OK, wrong);
            g_free(wrong);
            g_free(text);
            return;
        }
    }
    o = new_order(text, settings.xml);
    o->words = settings.highlight;
    start_speaking(o, FALSE);
}

static void do_play_pause(void)
{
    if (saving.on || current < 0) return;
    if (!speaking) { do_speak(); return; }
    paused = !paused;
    speech_pause(paused);
    status_quiet(paused ? "Paused" : "Speaking");
}

static void stop_speaking(void)
{
    speech_stop();
    speaking = paused = FALSE;
    job = 0;
}

static void do_stop(void)
{
    if (saving.on) return;
    stop_speaking();
    status_quiet("Stopped");
}

static void do_reset(void)
{
    if (saving.on) return;
    gtk_range_set_value(GTK_RANGE(rate_scale), 0);
    gtk_range_set_value(GTK_RANGE(pitch_scale), 0);
    gtk_range_set_value(GTK_RANGE(volume_scale), 100);
    status("Sliders reset to default");
}

/* The date, the time or copied text: never as markup, and without messages. */
static void speak_directly(const char *text)
{
    if (saving.on || !text || !text[0] || current < 0) return;
    start_speaking(new_order(g_strdup(text), FALSE), TRUE);
}

static void do_date(void)
{
    GDateTime *now = g_date_time_new_now_local();
    char *s = shared_date(g_date_time_get_day_of_week(now) % 7, g_date_time_get_day_of_month(now), g_date_time_get_month(now), g_date_time_get_year(now));
    status_quiet(s);
    speak_directly(s);
    g_free(s);
    g_date_time_unref(now);
}

static void do_time(void)
{
    GDateTime *now = g_date_time_new_now_local();
    char *s = shared_time(g_date_time_get_hour(now), g_date_time_get_minute(now));
    status_quiet(s);
    speak_directly(s);
    g_free(s);
    g_date_time_unref(now);
}

/* ---- the engines and their tabs --------------------------------------------------------------------- */

static int engine_of(GtkWidget *page) { return page ? GPOINTER_TO_INT(g_object_get_data(G_OBJECT(page), "engine")) : -1; }

static void switch_engine(int number)
{
    Tab *t = &tabs[number];
    char *s;
    if (speaking) stop_speaking();
    current = number;
    populate_languages();
    speech_prepare(number);                      /* so that the first text is heard at once; its voices follow: see engine_ready */
    s = g_strdup_printf("Engine: %s", t->info->display);
    if (gtk_widget_has_focus(notebook)) status_quiet(s); else status(s);      /* on the tabs the tab itself is read */
    g_free(s);
}

static void page_switched(GtkNotebook *book, GtkWidget *page, guint n, gpointer unused)
{
    (void)n; (void)unused;
    if (filling || leaving) return;
    if (saving.on) {             /* the engine is busy with the file */
        g_signal_stop_emission_by_name(book, "switch-page");
        status("Please wait - saving audio");
        beep();
        return;
    }
    if (engine_of(page) != current) { chose = TRUE; switch_engine(engine_of(page)); }
}

/* When a notebook turns to another page, GTK 3 tells screen readers that the tab
 * has the focus, wherever it really is (GNOME bug 693586, mended only in its
 * newest sources).  A person would go on typing in the text, and the screen
 * reader would be at the tab and say nothing.  GTK tells it a moment later, so
 * it can still be taken back, as it takes it back itself when the window loses
 * the focus.  And if another message about the focus was still on its way, it is
 * sent again. */
static gconstpointer focus_they_know;            /* only to compare */

static gboolean focus_told(GSignalInvocationHint *hint, guint n, const GValue *v, gpointer unused)
{
    (void)hint; (void)n; (void)unused;
    if (g_value_get_boolean(&v[2])) focus_they_know = g_value_get_object(&v[0]);
    return TRUE;
}

static void watch_focus(void)
{
    g_type_class_unref(g_type_class_ref(ATK_TYPE_OBJECT));
    g_signal_add_emission_hook(g_signal_lookup("state-change", ATK_TYPE_OBJECT), g_quark_from_static_string("focused"), focus_told, NULL, NULL);
}

static void keep_focus(void)                     /* after every change of the page by the program */
{
    GtkWidget *w = gtk_window_get_focus(GTK_WINDOW(main_window)), *list;
    GdkWindow *window = gtk_widget_get_window(main_window);
    GdkEvent *e;
    gboolean known;
    if (!w || !window || w == notebook) return;
    list = gtk_widget_get_ancestor(w, GTK_TYPE_COMBO_BOX);
    known = !gtk_window_is_active(GTK_WINDOW(main_window)) || focus_they_know == gtk_widget_get_accessible(list ? list : w);
    e = gdk_event_new(GDK_FOCUS_CHANGE);
    e->focus_change.window = g_object_ref(window);
    e->focus_change.in = !known;
    g_signal_emit_by_name(known ? main_window : w, "event-after", e);
    gdk_event_free(e);
}

static void show_engine(int number)              /* turns to its tab, which switches the engine */
{
    int page = gtk_notebook_page_num(GTK_NOTEBOOK(notebook), tabs[number].page);
    if (gtk_notebook_get_current_page(GTK_NOTEBOOK(notebook)) == page) switch_engine(number);
    else {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(notebook), page);
        keep_focus();
    }
}

static void cycle_engine(int by)
{
    int n = gtk_notebook_get_n_pages(GTK_NOTEBOOK(notebook)), at = gtk_notebook_get_current_page(GTK_NOTEBOOK(notebook));
    if (saving.on || n <= 1) return;
    gtk_notebook_set_current_page(GTK_NOTEBOOK(notebook), (at + by + n) % n);
    keep_focus();
}

static void add_tab(int number)
{
    Tab *t = &tabs[number];
    int at = 0, i;
    if (t->page) return;
    for (i = 0; i < number; i++) if (tabs[i].page) at++;
    /* the controls are the same for all engines and stand below, so the page itself is empty */
    t->page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    g_object_set_data(G_OBJECT(t->page), "engine", GINT_TO_POINTER(number));
    gtk_widget_show(t->page);
    filling = TRUE;
    gtk_notebook_insert_page(GTK_NOTEBOOK(notebook), t->page, gtk_label_new(t->info->display), at);
    if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(notebook)) == 1) keep_focus();
    filling = FALSE;
}

static void can_speak(gboolean can)
{
    gtk_widget_set_sensitive(speak_button, can);
    gtk_widget_set_sensitive(pause_button, can);
    gtk_widget_set_sensitive(stop_button, can);
}

/* The engine to start with: the one of the last session, the one the system prefers, the first. */
static int first_choice(void)
{
    guint i;
    int first = -1;
    for (i = 0; i < engines->len; i++) if (tabs[i].page && !strcmp(tabs[i].info->module, settings.engine)) return (int)i;
    if (preferred >= 0 && tabs[preferred].page) return preferred;
    for (i = engines->len; i-- > 0; ) if (tabs[i].page) first = (int)i;
    return first;
}

static gboolean tell_no_engines(gpointer unused)
{
    (void)unused;
    message(APP_TITLE, GTK_MESSAGE_WARNING, ASK_OK, "Speakalive could not find any speech engines on this computer, so it cannot speak.\n\n"
            "Install a voice for Speech Dispatcher, such as eSpeak NG, and restart Speakalive.");
    return G_SOURCE_REMOVE;
}

static void no_engines(void)
{
    status_quiet("No speech engines found on this system");
    can_speak(FALSE);
    g_idle_add(tell_no_engines, NULL);
}

static void engine_ready(int number, GPtrArray *voices)
{
    gboolean new_tab = !tabs[number].page;
    if (leaving) return;
    take_voices(&tabs[number], voices);
    add_tab(number);
    if (new_tab && current < 0 && (settings.engine[0] ? !strcmp(tabs[number].info->module, settings.engine) : number == preferred)) show_engine(number);
    else if (number == current) populate_languages();
    if (number == current) show_window(NULL);
}

static void all_known(void)
{
    int first = first_choice();
    if (leaving || current >= 0) return;
    if (first < 0) no_engines();
    else { can_speak(TRUE); show_engine(first); }
}

static void save_ended(gboolean good, FailedWhy why, const char *detail);

static void engine_absent(int number) { (void)number; }

static void engine_failed(int number)
{
    if (leaving || number != current) return;
    show_window(NULL);
    if (saving.on) { save_ended(FALSE, FAILED_ENGINE, NULL); return; }
    speaking = paused = FALSE;
    job = 0;
    status_quiet("Engine failed to initialise");
    message(APP_TITLE, GTK_MESSAGE_WARNING, ASK_OK, "That speech engine could not be started.\n\n"
            "It may not be installed correctly, or another program may be using it.");
}

/* ---- saving the sound ---------------------------------------------------------------------------------- */

static void save_window_close(void)
{
    if (saving.timer) g_source_remove(saving.timer);
    saving.timer = 0;
    gtk_widget_destroy(saving.window);
    saving.window = NULL;
    saving.on = FALSE;
    gtk_widget_grab_focus(text_view);
}

static void notified(GObject *bus, GAsyncResult *r, gpointer text)
{
    GVariant *v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), r, NULL);
    if (v) g_variant_unref(v);
    else announce(text);         /* nobody shows notifications here */
    g_free(text);
}

static void notify_saved(const char *path)
{
    GDBusConnection *bus = g_application_get_dbus_connection(G_APPLICATION(app));
    char *name = g_filename_display_basename(path), *text = g_strdup_printf("Audio saved: %s", name), *escaped = g_markup_escape_text(text, -1);
    GVariantBuilder hints;
    if (!bus) announce(text);
    else {
        g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("speakalive"));
        g_dbus_connection_call(bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
                               g_variant_new("(susssasa{sv}i)", APP_TITLE, 0u, "speakalive", APP_TITLE, escaped, NULL, &hints, -1),
                               G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, notified, g_strdup(text));
    }
    g_free(name);
    g_free(text);
    g_free(escaped);
}

static void save_ended(gboolean good, FailedWhy why, const char *detail)
{
    char *path = saving.path, *text;
    save_window_close();
    saving.path = NULL;
    job = 0;
    if (saving.cancelled) status("Save cancelled");
    else if (good) {
        status_quiet("Audio saved");             /* the notification says it */
        notify_saved(path);
    } else {
        status_quiet("Save failed");
        if (why == FAILED_NO_SOUND)
            text = g_strdup("Saving to a file is not supported for this engine.\n\nIt plays its sound itself and does not hand it over. "
                            "Choose another engine to save this text.");
        else if (why == FAILED_TEXT) text = g_strdup("Could not save the audio file.\n\nThe selected voice was unable to handle this text.");
        else if (why == FAILED_ENGINE) text = g_strdup("Could not save the audio file.\n\nThe speech engine has stopped working.");
        else text = g_strdup_printf("Could not save the %s file.%s%s", saving.format == SAVE_MP3 ? "MP3" : "audio", detail ? "\n\n" : "", detail ? detail : "");
        message(APP_TITLE, GTK_MESSAGE_ERROR, ASK_OK, text);
        g_free(text);
    }
    g_free(path);
}

/* The time a file takes is not known before, so the bar goes by the clock: to 90
 * percent in 10 seconds, and then slowly on, so that it never stands still. */
static gboolean progress(gpointer unused)
{
    gint64 ms = (g_get_monotonic_time() - saving.start) / 1000;
    int at = ms < 10000 ? (int)(ms * 90 / 10000) : (int)MIN(90 + (ms - 10000) / 2000, 98);
    (void)unused;
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(saving.bar), at / 100.0);
    return G_SOURCE_CONTINUE;
}

static void cancel_save(void)
{
    if (saving.cancelled) return;
    saving.cancelled = TRUE;
    gtk_label_set_text(GTK_LABEL(saving.label), "Cancelling, please wait...");
    gtk_widget_set_sensitive(saving.cancel, FALSE);
    speech_stop();               /* the file is not made */
    save_ended(FALSE, FAILED_FILE, NULL);
}

static gboolean save_key(GtkWidget *w, GdkEventKey *e, gpointer unused)
{
    (void)w; (void)unused;
    if (e->keyval == GDK_KEY_Escape) { cancel_save(); return TRUE; }
    /* Enter does nothing, so that one held a little long in the window before cannot cancel */
    return e->keyval == GDK_KEY_Return || e->keyval == GDK_KEY_KP_Enter || e->keyval == GDK_KEY_ISO_Enter;
}

static gboolean save_closed(GtkWidget *w, GdkEvent *e, gpointer unused) { (void)w; (void)e; (void)unused; cancel_save(); return TRUE; }

static void do_save(void)
{
    SpeechOrder *o;
    SaveFormat format;
    GtkWidget *box, *row;
    char *path, *text, *name, *label;
    if (saving.on) return;
    if (current < 0) {
        message(APP_TITLE, GTK_MESSAGE_INFO, ASK_OK, "Saving to a file is not supported for this engine.");
        return;
    }
    if (!has_text()) {
        message(APP_TITLE, GTK_MESSAGE_INFO, ASK_OK, "Type some text to save first.");
        return;
    }
    path = ask_audio_file(&format);
    if (!path || current < 0) { g_free(path); return; }
    if (speaking) stop_speaking();               /* the engine is needed for the file */

    text = get_text();
    o = new_order(text, settings.xml);
    o->save_to = g_strdup(path);
    o->format = format;
    o->stereo = settings.stereo;

    saving.on = TRUE;
    saving.cancelled = FALSE;
    saving.path = path;
    saving.format = format;
    saving.start = g_get_monotonic_time();
    status_quiet("Saving audio...");

    saving.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(saving.window), "Saving Audio");
    gtk_window_set_transient_for(GTK_WINDOW(saving.window), GTK_WINDOW(main_window));
    gtk_window_set_type_hint(GTK_WINDOW(saving.window), GDK_WINDOW_TYPE_HINT_DIALOG);
    gtk_window_set_position(GTK_WINDOW(saving.window), GTK_WIN_POS_CENTER_ON_PARENT);
    gtk_window_set_resizable(GTK_WINDOW(saving.window), FALSE);
    atk_object_set_role(gtk_widget_get_accessible(saving.window), ATK_ROLE_DIALOG);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_container_add(GTK_CONTAINER(saving.window), box);
    name = g_filename_display_basename(path);
    label = g_strdup_printf("Saving audio to %s", name);
    saving.label = gtk_label_new(label);
    saving.bar = gtk_progress_bar_new();
    atk_object_set_name(gtk_widget_get_accessible(saving.bar), "Progress");
    gtk_widget_set_size_request(saving.bar, 360, -1);
    saving.cancel = gtk_button_new_with_mnemonic("_Cancel");
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_set_center_widget(GTK_BOX(row), saving.cancel);
    gtk_box_pack_start(GTK_BOX(box), saving.label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), saving.bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    g_free(name);
    g_free(label);
    g_signal_connect(saving.cancel, "clicked", G_CALLBACK(cancel_save), NULL);
    g_signal_connect(saving.window, "key-press-event", G_CALLBACK(save_key), NULL);
    g_signal_connect(saving.window, "delete-event", G_CALLBACK(save_closed), NULL);
    dark_dress(saving.window);
    gtk_widget_grab_focus(saving.cancel);
    gtk_widget_show_all(saving.window);
    saving.timer = g_timeout_add(PROGRESS_MS, progress, NULL);

    job = speech_order(o);
}

static gboolean do_save_text(void)
{
    char *path, *text;
    if (saving.on) return FALSE;
    path = ask_save_file("Save text", "Text files (*.txt)", "*.txt", ".txt", NULL);
    if (!path) return FALSE;
    text = get_text();
    if (g_file_set_contents(path, text, -1, NULL)) {
        status("Text saved");
        modified = FALSE;
    } else {
        status_quiet("Could not save text");
        message(APP_TITLE, GTK_MESSAGE_ERROR, ASK_OK, "Could not save the text file.");
    }
    g_free(text);
    g_free(path);
    return TRUE;
}

/* ---- what the engines tell -------------------------------------------------------------------------------- */

static void word(guint of, int start, int length)
{
    GtkTextIter a, b;
    if (of != job || !speaking || !settings.highlight || start + length > gtk_text_buffer_get_char_count(buffer)) return;
    gtk_text_buffer_get_iter_at_offset(buffer, &a, start);
    gtk_text_buffer_get_iter_at_offset(buffer, &b, start + length);
    gtk_text_buffer_select_range(buffer, &b, &a);        /* the cursor behind the word, as on Windows */
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(text_view), gtk_text_buffer_get_insert(buffer));
}

static void done(guint of)
{
    if (of != job || leaving) return;
    if (saving.on) { save_ended(TRUE, FAILED_FILE, NULL); return; }
    speaking = paused = FALSE;
    job = 0;
    status_quiet("Ready");
}

static void failed(guint of, FailedWhy why, const char *detail)
{
    char *text = NULL;
    if (of != job || leaving) return;
    if (saving.on) { save_ended(FALSE, why, detail); return; }
    speaking = paused = FALSE;
    job = 0;
    status_quiet("Speech failed");
    if (why == FAILED_SOUND) text = g_strdup_printf("The speech could not be heard.\n\n%s", detail);
    else if (why == FAILED_ENGINE) text = g_strdup("The speech engine has stopped working. It is started again the next time you speak.");
    else if (!quiet_job) {
        char *all = get_text();
        text = g_strdup(settings.xml && shared_has_markup(all)
            ? "The text could not be spoken. The markup is well-formed, but a tag or value may not be supported by the selected voice."
            : "The text could not be spoken. The selected voice was unable to handle this text.");
        g_free(all);
    }
    if (text && !quiet_job) message(APP_TITLE, GTK_MESSAGE_WARNING, ASK_OK, text);
    g_free(text);
}

/* ---- names of voices ------------------------------------------------------------------------------------------ */

static void do_rename(void)
{
    const Voice *v;
    char *title, *name;
    if (saving.on) return;
    if (current < 0) { beep(); return; }
    v = voice_now();
    if (!v) { status("Select a voice to rename first"); beep(); return; }
    title = g_strdup_printf("Rename voice: %s", v->name);
    name = ask_line(title, "Friendly _name:", "Leave blank to use the voice's original name.", friendly_get(v->name));
    g_free(title);
    if (!name) return;
    g_strdelimit(name, "\t\r\n", ' ');           /* these separate the names in the file */
    friendly_set(v->name, name);
    friendly_save();
    populate_voices();
    status(name[0] ? "Voice renamed" : "Voice name reset to original");
    g_free(name);
}

static void do_backup_names(void)
{
    char *path, *data, *text;
    gboolean good;
    int n;
    if (!g_hash_table_size(friendly_all())) {
        status_quiet("No custom voice names to back up");
        message(APP_TITLE, GTK_MESSAGE_INFO, ASK_OK, "There are no custom voice names to back up yet. Rename a voice first (Speech then Rename Voice).");
        return;
    }
    path = ask_save_file("Back up voice names", "Speakalive voice names (*.savn)", "*.savn", ".savn", "Speakalive voice names.savn");
    if (!path) return;
    data = shared_names_write(friendly_all(), &n);
    good = g_file_set_contents(path, data, -1, NULL);
    g_free(data);
    g_free(path);
    if (!good) {
        status_quiet("Could not save the backup");
        message(APP_TITLE, GTK_MESSAGE_ERROR, ASK_OK, "Could not write the backup file.");
        return;
    }
    status_quiet("Voice names backed up");
    text = g_strdup_printf("Backed up %d voice name%s.", n, n == 1 ? "" : "s");
    message(APP_TITLE, GTK_MESSAGE_INFO, ASK_OK, text);
    g_free(text);
}

static void do_restore_names(void)
{
    char *path = ask_open_file("Restore voice names", "Speakalive voice names (*.savn)", "*.savn"), *data = NULL, *text;
    gsize length = 0;
    gboolean good;
    int n;
    if (!path) return;
    good = g_file_get_contents(path, &data, &length, NULL);
    g_free(path);
    if (!good) {
        status_quiet("Could not open the backup");
        message(APP_TITLE, GTK_MESSAGE_ERROR, ASK_OK, "Could not open the backup file.");
        return;
    }
    if (!length || length > 0x100000) {          /* 1 MB cap */
        g_free(data);
        status_quiet("Not a valid backup file");
        message(APP_TITLE, GTK_MESSAGE_WARNING, ASK_OK, "That file is empty or too large to be a voice-names backup.");
        return;
    }
    n = shared_names_read(data, length, friendly_all());
    g_free(data);
    if (n < 0) {
        status_quiet("Not a Speakalive voice-names backup");
        message(APP_TITLE, GTK_MESSAGE_WARNING, ASK_OK, "That file is not a Speakalive voice-names backup.");
        return;
    }
    friendly_save();
    populate_voices();
    if (!n) {
        status_quiet("No voice names in that file");
        message(APP_TITLE, GTK_MESSAGE_WARNING, ASK_OK, "That backup did not contain any voice names.");
        return;
    }
    status_quiet("Voice names restored");
    text = g_strdup_printf("Restored %d voice name%s. Names for voices that are not installed here are kept for when they are.", n, n == 1 ? "" : "s");
    message(APP_TITLE, GTK_MESSAGE_INFO, ASK_OK, text);
    g_free(text);
}

/* ---- a web page ------------------------------------------------------------------------------------------------- */

static guint web_number, web_timer;              /* the page that is loaded now, or 0 */

static gboolean web_gave_up(gpointer unused)
{
    (void)unused;
    web_number = web_timer = 0;
    status_quiet("Web page timed out");
    message(APP_TITLE, GTK_MESSAGE_WARNING, ASK_OK, "The web page took too long to respond and was given up.\n\nCheck the address and your internet connection.");
    return G_SOURCE_REMOVE;
}

static void web_done(WebPage *p)
{
    char *text;
    if (p->number != web_number || leaving) { web_page_free(p); return; }      /* it came too late */
    if (web_timer) g_source_remove(web_timer);
    web_number = web_timer = 0;
    if (p->text && p->text[0]) {
        set_text(p->text);
        status("Web page loaded - press F5 to speak");
        gtk_widget_grab_focus(text_view);
        web_page_free(p);
        return;
    }
    if (p->text) text = g_strdup_printf("The page was reached and %lu bytes were downloaded, but no readable text was found in it.", (unsigned long)p->bytes);
    else if (p->bytes) text = g_strdup_printf("The page downloaded (%lu bytes) but its text could not be read.", (unsigned long)p->bytes);
    else text = g_strdup_printf("Could not load that web page (network error %d%s%s).\n\nCheck the address and your internet connection.",
                                p->error, p->error_text ? ": " : "", p->error_text ? p->error_text : "");
    web_page_free(p);
    status_quiet("Could not load the web page");
    message(APP_TITLE, GTK_MESSAGE_ERROR, ASK_OK, text);
    g_free(text);
}

static void do_web_page(void)
{
    char *line, *url;
    if (web_number) { beep(); return; }
    line = ask_line("Open Web Page", "Web page _address (URL):", NULL, NULL);
    if (line && g_strstrip(line)[0]) {
        url = strstr(line, "://") ? g_strdup(line) : g_strconcat("http://", line, NULL);
        status("Loading web page...");
        web_number = web_fetch(url, web_done);
        web_timer = g_timeout_add(WEB_MS, web_gave_up, NULL);
        g_free(url);
    }
    g_free(line);
}

/* ---- copied text ---------------------------------------------------------------------------------------------------- */

static guint clip_timer;

static void clip_text(GtkClipboard *c, const char *text, gpointer unused)
{
    (void)c; (void)unused;
    if (settings.speak_copied && !leaving) speak_directly(text);
}

static gboolean clip_read(gpointer unused)
{
    (void)unused;
    clip_timer = 0;
    gtk_clipboard_request_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), clip_text, NULL);
    return G_SOURCE_REMOVE;
}

static void clip_changed(GtkClipboard *c, GdkEvent *e, gpointer unused)
{
    (void)c; (void)unused;
    if (!settings.speak_copied || (e && e->owner_change.reason != GDK_OWNER_CHANGE_NEW_OWNER)) return;
    if (clip_timer) g_source_remove(clip_timer);
    clip_timer = g_timeout_add(CLIP_MS, clip_read, NULL);
}

/* On Wayland a program is only told of the clipboard while its window is active.
 * KDE's Klipper tells it to all, and hands the text out. */
static void klipper_text(GObject *bus, GAsyncResult *r, gpointer unused)
{
    GVariant *v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), r, NULL);
    const char *text;
    (void)unused;
    if (!v) return;
    g_variant_get(v, "(&s)", &text);
    clip_text(NULL, text, NULL);
    g_variant_unref(v);
}

static void klipper_changed(GDBusConnection *bus, const char *sender, const char *path, const char *interface, const char *signal, GVariant *v, gpointer unused)
{
    (void)sender; (void)path; (void)interface; (void)signal; (void)v; (void)unused;
    if (settings.speak_copied && !gtk_window_is_active(GTK_WINDOW(main_window)))
        g_dbus_connection_call(bus, "org.kde.klipper", "/klipper", "org.kde.klipper.klipper", "getClipboardContents", NULL,
                               G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 2000, NULL, klipper_text, NULL);
}

static void watch_clipboard(void)
{
    GDBusConnection *bus = g_application_get_dbus_connection(G_APPLICATION(app));
    gboolean x11 = FALSE;
    g_signal_connect(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), "owner-change", G_CALLBACK(clip_changed), NULL);
#ifdef GDK_WINDOWING_X11
    x11 = GDK_IS_X11_DISPLAY(gdk_display_get_default());
#endif
    if (bus && !x11)
        g_dbus_connection_signal_subscribe(bus, "org.kde.klipper", "org.kde.klipper.klipper", "clipboardHistoryUpdated", "/klipper", NULL,
                                           G_DBUS_SIGNAL_FLAGS_NONE, klipper_changed, NULL, NULL);
}

/* ---- the output device ------------------------------------------------------------------------------------------------ */

static void device_chosen(GtkCheckMenuItem *item, gpointer unused)
{
    const Device *d = g_object_get_data(G_OBJECT(item), "device");
    char *s;
    (void)unused;
    if (filling || !gtk_check_menu_item_get_active(item)) return;
    g_free(settings.device);
    g_free(settings.device_id);
    settings.device = g_strdup(d ? d->name : "");
    settings.device_id = g_strdup(d ? d->id : "");
    settings_save();
    speech_device(settings.device_id, settings.device);
    s = d ? g_strdup_printf("Audio output: %s", d->name) : g_strdup("Audio output: default device");
    status(s);
    g_free(s);
}

/* Fills the submenu with the devices there are now.  The dot is on the one in use:
 * on the default while the chosen one is away. */
static void device_menu(GtkWidget *menu, gpointer unused)
{
    GtkWidget *list = gtk_menu_item_get_submenu(GTK_MENU_ITEM(item_device)), *item, *first;
    GList *old = gtk_container_get_children(GTK_CONTAINER(list)), *o;
    GPtrArray *all = player_devices();
    int now = -1;
    guint i;
    (void)menu; (void)unused;
    filling = TRUE;
    for (o = old; o; o = o->next) gtk_widget_destroy(o->data);
    g_list_free(old);
    for (i = 0; i < all->len; i++) if (settings.device_id[0] && !strcmp(((Device *)all->pdata[i])->id, settings.device_id)) now = (int)i;
    for (i = 0; now < 0 && i < all->len; i++) if (settings.device[0] && !strcmp(((Device *)all->pdata[i])->name, settings.device)) now = (int)i;
    first = gtk_radio_menu_item_new_with_mnemonic(NULL, "_Default (system's choice)");
    gtk_menu_shell_append(GTK_MENU_SHELL(list), first);
    g_signal_connect(first, "toggled", G_CALLBACK(device_chosen), NULL);
    for (i = 0; i < all->len; i++) {
        const Device *d = all->pdata[i];
        Device *own = g_new0(Device, 1);
        own->id = g_strdup(d->id);
        own->name = g_strdup(d->name);
        item = gtk_radio_menu_item_new_with_label_from_widget(GTK_RADIO_MENU_ITEM(first), d->name);
        g_object_set_data_full(G_OBJECT(item), "device", own, device_free);
        if ((int)i == now) gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), TRUE);
        g_signal_connect(item, "toggled", G_CALLBACK(device_chosen), NULL);
        gtk_menu_shell_append(GTK_MENU_SHELL(list), item);
    }
    if (now < 0) gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(first), TRUE);
    gtk_widget_show_all(list);
    g_ptr_array_free(all, TRUE);
    filling = FALSE;
}

/* ---- the other menu items ------------------------------------------------------------------------------------------------- */

static void do_tags(void)
{
    if (current < 0) { beep(); return; }
    show_tags(tabs[current].info);
}

static void do_about(void)
{
    message("About " APP_TITLE, GTK_MESSAGE_INFO, ASK_OK,
            APP_TITLE " version " SA_VERSION "\n"
            "By Seediffusion.\n"
            "At the speed of light and with the spirit of the community, the Speakonia phoenix flies again.");
}

static gboolean is_on(GtkWidget *item) { return gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(item)); }

static void set_on(GtkWidget *item, gboolean on)         /* without the item doing anything */
{
    gboolean before = filling;
    filling = TRUE;
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), on);
    filling = before;
}

static void set_dark(gboolean on)
{
    settings.dark = on;
    dark_set(on);
    set_on(item_dark, on);
}

static void desktop_changed(void) { if (settings.follow_desktop && item_dark) set_dark(dark_desktop()); }

static void toggled(GtkWidget *item, gpointer unused)
{
    gboolean on = is_on(item);
    (void)unused;
    if (filling) return;
    if (item == item_xml) {
        settings.xml = on;
        status(on ? "XML / SSML markup enabled" : "XML / SSML markup disabled");
    } else if (item == item_highlight) {
        settings.highlight = on;
        status(on ? "Spoken word highlighting on" : "Spoken word highlighting off");
    } else if (item == item_stereo) {
        settings.stereo = on;
        status(on ? "Audio will be saved in stereo" : "Audio will be saved in mono");
    } else if (item == item_copied) {
        settings.speak_copied = on;
        status(on ? "Now speaking text you copy" : "No longer speaking copied text");
    } else if (item == item_dark) {              /* by hand: no longer by the desktop */
        settings.follow_desktop = FALSE;
        set_on(item_follow, FALSE);
        set_dark(on);
        status(on ? "Dark mode on" : "Dark mode off");
    } else if (item == item_follow) {
        settings.follow_desktop = on;
        if (on) set_dark(dark_desktop());
        status(on ? "Following OS dark mode" : "No longer following OS dark mode");
    }
}

/* ---- autosave and the end --------------------------------------------------------------------------------------------------------- */

static void autosave(void)
{
    char *path = recovery_path(), *text = get_text();
    if (!text[0]) unlink(path);
    else g_file_set_contents(path, text, -1, NULL);
    g_free(text);
    g_free(path);
    dirty = FALSE;
}

static gboolean autosave_tick(gpointer unused) { (void)unused; if (dirty) autosave(); return G_SOURCE_CONTINUE; }

static void check_recovery(void)
{
    char *path = recovery_path(), *data = NULL;
    gsize length = 0;
    if (g_file_get_contents(path, &data, &length, NULL)) {
        if (!length) unlink(path);
        else if (message(APP_TITLE, GTK_MESSAGE_QUESTION, ASK_RECOVER, "Speakalive did not close properly last time.\n\n"
                         "Recover the text you were working on?\n\nNo deletes it.") == GTK_RESPONSE_YES) {
            char *text = g_utf8_validate(data, (gssize)length, NULL) ? g_strdup(data) : shared_from_windows(data, (gssize)length);
            set_text(text);
            g_free(text);
            status("Recovered text from the last session");
        } else unlink(path);
    }
    g_free(data);
    g_free(path);
}

static gboolean confirm_exit(void)
{
    int answer;
    if (!modified || !has_text()) return TRUE;
    answer = message(APP_TITLE, GTK_MESSAGE_WARNING, ASK_YES_NO_CANCEL, "You have unsaved text.\n\nSave it before exiting?");
    if (answer == GTK_RESPONSE_YES) {
        do_save_text();
        return !modified;                        /* the save was cancelled: stay */
    }
    return answer == GTK_RESPONSE_NO;
}

static void remember(void)
{
    const Voice *v = voice_now();
    /* When the engine or the voice of the last session is missing today, another one speaks: that is no choice, and isn't kept. */
    gboolean keep = !chose && settings.engine[0];
    settings.rate = (int)gtk_range_get_value(GTK_RANGE(rate_scale)) + 10;
    settings.pitch = (int)gtk_range_get_value(GTK_RANGE(pitch_scale)) + 10;
    settings.volume = (int)gtk_range_get_value(GTK_RANGE(volume_scale));
    if (current >= 0 && !keep) {
        g_free(settings.engine);
        settings.engine = g_strdup(tabs[current].info->module);
    }
    if (v && !keep) {
        g_free(settings.voice);
        g_free(settings.language);
        settings.voice = g_strdup(v->name);
        settings.language = g_strdup(v->language);
    }
    settings.maximized = gtk_window_is_maximized(GTK_WINDOW(main_window));
    if (!settings.maximized) {
        gtk_window_get_size(GTK_WINDOW(main_window), &settings.width, &settings.height);
        gtk_window_get_position(GTK_WINDOW(main_window), &settings.x, &settings.y);
    }
    settings_save();
}

static gboolean do_exit(void)
{
    char *path;
    if (leaving) return TRUE;
    if (saving.on) {
        status("Please wait - finish saving audio before exiting");
        beep();
        return FALSE;
    }
    if (!confirm_exit()) return FALSE;
    remember();
    leaving = TRUE;
    path = recovery_path();                      /* a clean exit: there is nothing to recover next time */
    unlink(path);
    g_free(path);
    speech_close();
    gtk_widget_destroy(main_window);
    main_window = NULL;
    return TRUE;
}

static gboolean window_closed(GtkWidget *w, GdkEvent *e, gpointer unused)
{
    (void)w; (void)e; (void)unused;
    do_exit();
    return TRUE;                                 /* it is destroyed by do_exit, or stays */
}

/* The session ends, or somebody ends the program: the text is offered at the next start. */
static gboolean end_by_signal(gpointer unused)
{
    char *path = recovery_path();
    (void)unused;
    if (modified && has_text()) autosave(); else unlink(path);
    g_free(path);
    remember();
    leaving = TRUE;
    if (saving.on) { saving.cancelled = TRUE; speech_stop(); }
    speech_close();
    exit(0);
    return G_SOURCE_REMOVE;
}

/* ---- keys ---------------------------------------------------------------------------------------------------------------------------- */

static gboolean window_key(GtkWidget *w, GdkEventKey *e, gpointer unused)
{
    guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    (void)w; (void)unused;
    if ((e->keyval == GDK_KEY_Tab || e->keyval == GDK_KEY_ISO_Left_Tab || e->keyval == GDK_KEY_KP_Tab)
        && (mods & GDK_CONTROL_MASK) && !(mods & ~(guint)(GDK_CONTROL_MASK | GDK_SHIFT_MASK))) {
        cycle_engine(mods & GDK_SHIFT_MASK ? -1 : +1);
        return TRUE;
    }
    if (mods == GDK_MOD1_MASK && e->keyval == GDK_KEY_F4) {      /* where the desktop does not do it */
        do_exit();
        return TRUE;
    }
    /* As on Windows, these letters belong to the controls before they belong to the menus Speech and View. */
    if (mods == GDK_MOD1_MASK && (e->keyval == GDK_KEY_s || e->keyval == GDK_KEY_S)) {
        gtk_widget_grab_focus(text_view);
        return TRUE;
    }
    if (mods == GDK_MOD1_MASK && (e->keyval == GDK_KEY_v || e->keyval == GDK_KEY_V)) {
        if (gtk_widget_get_sensitive(voice_list)) gtk_widget_grab_focus(voice_list);
        return TRUE;
    }
    return FALSE;
}

/* ---- the window ------------------------------------------------------------------------------------------------------------------------- */

static GtkAccelGroup *keys;

static void show_key(GtkWidget *item, guint key, GdkModifierType mods)       /* only shows it */
{
    gtk_accel_label_set_accel(GTK_ACCEL_LABEL(gtk_bin_get_child(GTK_BIN(item))), key, mods);
}

static GtkWidget *add_item(GtkWidget *menu, const char *text, GCallback call, guint key, GdkModifierType mods)
{
    GtkWidget *item = gtk_menu_item_new_with_mnemonic(text);
    if (call) g_signal_connect_swapped(item, "activate", call, NULL);
    if (key) gtk_widget_add_accelerator(item, "activate", keys, key, mods, GTK_ACCEL_VISIBLE);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    return item;
}

static GtkWidget *add_check(GtkWidget *menu, const char *text, gboolean on)
{
    GtkWidget *item = gtk_check_menu_item_new_with_mnemonic(text);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), on);
    g_signal_connect(item, "toggled", G_CALLBACK(toggled), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    return item;
}

static void add_line(GtkWidget *menu) { gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new()); }

static GtkWidget *add_menu(GtkWidget *bar, const char *text)
{
    GtkWidget *menu = gtk_menu_new(), *item = gtk_menu_item_new_with_mnemonic(text);
    gtk_menu_set_accel_group(GTK_MENU(menu), keys);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(item), menu);
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), item);
    return menu;
}

static void next_engine(void) { cycle_engine(+1); }
static void previous_engine(void) { cycle_engine(-1); }

static GtkWidget *make_menus(void)
{
    GtkWidget *bar = gtk_menu_bar_new(), *m;

    m = add_menu(bar, "_File");
    add_item(m, "Open _Web Page...", G_CALLBACK(do_web_page), GDK_KEY_w, GDK_CONTROL_MASK);
    add_line(m);
    add_item(m, "_Save Text...", G_CALLBACK(do_save_text), GDK_KEY_s, GDK_CONTROL_MASK);
    add_item(m, "Save to _Audio File...", G_CALLBACK(do_save), GDK_KEY_s, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
    item_stereo = add_check(m, "Save Audio in S_tereo", settings.stereo);
    add_line(m);
    show_key(add_item(m, "E_xit", G_CALLBACK(do_exit), 0, 0), GDK_KEY_F4, GDK_MOD1_MASK);

    m = add_menu(bar, "_Speech");
    add_item(m, "_Speak", G_CALLBACK(do_speak), GDK_KEY_F5, 0);
    add_item(m, "Play/_Pause", G_CALLBACK(do_play_pause), GDK_KEY_F6, 0);
    add_item(m, "S_top", G_CALLBACK(do_stop), GDK_KEY_F7, 0);
    add_line(m);
    add_item(m, "Speak _Date", G_CALLBACK(do_date), 0, 0);
    add_item(m, "Speak Ti_me", G_CALLBACK(do_time), 0, 0);
    add_line(m);
    show_key(add_item(m, "Ne_xt Engine", G_CALLBACK(next_engine), 0, 0), GDK_KEY_Tab, GDK_CONTROL_MASK);
    show_key(add_item(m, "Pre_vious Engine", G_CALLBACK(previous_engine), 0, 0), GDK_KEY_Tab, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
    add_item(m, "Re_name Voice...", G_CALLBACK(do_rename), GDK_KEY_r, GDK_CONTROL_MASK);
    add_item(m, "_Back Up Voice Names...", G_CALLBACK(do_backup_names), 0, 0);
    add_item(m, "_Restore Voice Names...", G_CALLBACK(do_restore_names), 0, 0);
    add_line(m);
    item_xml = add_check(m, "Speak as _XML / SSML", settings.xml);
    item_copied = add_check(m, "Speak _Copied Text", settings.speak_copied);
    add_item(m, "_Available Tags...", G_CALLBACK(do_tags), 0, 0);
    item_device = add_item(m, "Audio _Output Device", NULL, 0, 0);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(item_device), gtk_menu_new());
    g_signal_connect(m, "show", G_CALLBACK(device_menu), NULL);
    item_highlight = add_check(m, "_Highlight Spoken Word", settings.highlight);
    add_item(m, "R_eset Sliders", G_CALLBACK(do_reset), 0, 0);

    m = add_menu(bar, "_View");
    item_dark = add_check(m, "_Dark Mode", FALSE);
    item_follow = add_check(m, "_Follow OS Dark Mode", settings.follow_desktop);

    m = add_menu(bar, "_Help");
    add_item(m, "_About Speakalive...", G_CALLBACK(do_about), 0, 0);
    return bar;
}

static char *signed_value(GtkScale *s, double v, gpointer unused) { (void)s; (void)unused; return shared_signed((int)v); }
static char *percent_value(GtkScale *s, double v, gpointer unused) { (void)s; (void)unused; return g_strdup_printf("%d%%", (int)v); }

static GtkWidget *add_scale(GtkWidget *grid, int row, const char *label, double low, double high, double page, double value, GCallback format)
{
    GtkWidget *s = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, low, high, 1);
    gtk_scale_set_digits(GTK_SCALE(s), 0);
    gtk_scale_set_value_pos(GTK_SCALE(s), GTK_POS_RIGHT);
    gtk_range_set_increments(GTK_RANGE(s), 1, page);
    gtk_range_set_value(GTK_RANGE(s), value);
    g_signal_connect(s, "format-value", format, NULL);
    gtk_widget_set_hexpand(s, TRUE);
    gtk_grid_attach(GTK_GRID(grid), label_for(label, s), 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), s, 1, row, 1, 1);
    return s;
}

static GtkWidget *add_list(GtkWidget *grid, int row, const char *text, GtkWidget **label, GCallback call)
{
    GtkWidget *list = gtk_combo_box_new();
    GtkCellRenderer *cell = gtk_cell_renderer_text_new();
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(list), cell, TRUE);
    gtk_cell_layout_set_attributes(GTK_CELL_LAYOUT(list), cell, "text", 0, NULL);
    gtk_widget_set_hexpand(list, TRUE);
    *label = label_for(text, list);
    gtk_grid_attach(GTK_GRID(grid), *label, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), list, 1, row, 1, 1);
    g_signal_connect(list, "changed", call, NULL);
    g_signal_connect(list, "key-press-event", G_CALLBACK(list_key), NULL);
    return list;
}

/* A button of GTK that is pressed by a key looks pressed for a quarter of a
 * second before it acts.  Speak and Stop must act at once. */
typedef GtkButton QuickButton;
typedef GtkButtonClass QuickButtonClass;
G_DEFINE_TYPE(QuickButton, quick_button, GTK_TYPE_BUTTON)
static void quick_button_act(GtkButton *b) { gtk_button_clicked(b); }
static void quick_button_class_init(QuickButtonClass *c) { c->activate = quick_button_act; }
static void quick_button_init(QuickButton *b) { (void)b; }

static GtkWidget *add_button(GtkWidget *row, const char *text, GCallback call, gboolean at_end)
{
    GtkWidget *b = g_object_new(quick_button_get_type(), "label", text, "use-underline", TRUE, NULL);
    g_signal_connect_swapped(b, "clicked", call, NULL);
    if (at_end) gtk_box_pack_end(GTK_BOX(row), b, FALSE, FALSE, 0);
    else gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
    return b;
}

/* A grid lists what it holds from the last to the first, and so a screen reader
 * would walk through it.  This turns the list round; the places stay. */
static void in_order(GtkWidget *grid)
{
    GList *all = gtk_container_get_children(GTK_CONTAINER(grid)), *c;
    for (c = all; c; c = c->next) {
        int left, top, width, height;
        gtk_container_child_get(GTK_CONTAINER(grid), c->data, "left-attach", &left, "top-attach", &top, "width", &width, "height", &height, NULL);
        g_object_ref(c->data);
        gtk_container_remove(GTK_CONTAINER(grid), c->data);
        gtk_grid_attach(GTK_GRID(grid), c->data, left, top, width, height);
        g_object_unref(c->data);
    }
    g_list_free(all);
}

static void make_window(void)
{
    GtkWidget *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *lists = gtk_grid_new(), *scales = gtk_grid_new(), *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *scroll;

    watch_focus();
    main_window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(main_window), APP_TITLE);
    gtk_window_set_icon_name(GTK_WINDOW(main_window), "speakalive");
    gtk_widget_set_size_request(main_window, 520, 440);
    gtk_window_set_default_size(GTK_WINDOW(main_window), settings.width ? settings.width : 660, settings.width ? settings.height : 540);
    if (settings.width) gtk_window_move(GTK_WINDOW(main_window), settings.x, settings.y);
    if (settings.maximized) gtk_window_maximize(GTK_WINDOW(main_window));
    gtk_container_add(GTK_CONTAINER(main_window), all);

    keys = gtk_accel_group_new();
    gtk_window_add_accel_group(GTK_WINDOW(main_window), keys);
    gtk_box_pack_start(GTK_BOX(all), make_menus(), FALSE, FALSE, 0);

    gtk_container_set_border_width(GTK_CONTAINER(body), 8);
    gtk_box_pack_start(GTK_BOX(all), body, TRUE, TRUE, 0);

    notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(notebook), TRUE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(notebook), FALSE);
    atk_object_set_name(gtk_widget_get_accessible(notebook), "Speech engines");
    g_signal_connect(notebook, "switch-page", G_CALLBACK(page_switched), NULL);
    gtk_box_pack_start(GTK_BOX(body), notebook, FALSE, FALSE, 0);

    gtk_grid_set_column_spacing(GTK_GRID(lists), 6);
    gtk_grid_set_row_spacing(GTK_GRID(lists), 6);
    language_list = add_list(lists, 0, "_Language:", &language_label, G_CALLBACK(language_chosen));
    voice_list = add_list(lists, 1, "_Voice:", &voice_label, G_CALLBACK(voice_chosen));
    in_order(lists);
    gtk_box_pack_start(GTK_BOX(body), lists, FALSE, FALSE, 0);

    text_view = gtk_text_view_new();
    buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(text_view));
    gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(text_view), FALSE);          /* Tab goes on to the next control */
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text_view), GTK_WRAP_WORD_CHAR);
    g_signal_connect(buffer, "changed", G_CALLBACK(text_changed), NULL);
    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), text_view);
    gtk_box_pack_start(GTK_BOX(body), label_for("Text to _speak:", text_view), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(body), scroll, TRUE, TRUE, 0);

    gtk_grid_set_column_spacing(GTK_GRID(scales), 6);
    rate_scale = add_scale(scales, 0, "_Rate:", -10, 10, 4, settings.rate - 10, G_CALLBACK(signed_value));
    pitch_scale = add_scale(scales, 1, "_Pitch:", -10, 10, 4, settings.pitch - 10, G_CALLBACK(signed_value));
    volume_scale = add_scale(scales, 2, "Vol_ume:", 0, 100, 20, settings.volume, G_CALLBACK(percent_value));
    in_order(scales);
    gtk_box_pack_start(GTK_BOX(body), scales, FALSE, FALSE, 0);

    add_button(row, "R_eset Sliders", G_CALLBACK(do_reset), FALSE);
    stop_button = add_button(row, "S_top (F7)", G_CALLBACK(do_stop), TRUE);
    pause_button = add_button(row, "Pla_y/Pause (F6)", G_CALLBACK(do_play_pause), TRUE);
    speak_button = add_button(row, "Spea_k (F5)", G_CALLBACK(do_speak), TRUE);
    gtk_box_pack_start(GTK_BOX(body), row, FALSE, FALSE, 0);
    {
        /* Tab goes from left to right, as the buttons stand */
        GList *order = NULL;
        order = g_list_append(order, gtk_container_get_children(GTK_CONTAINER(row))->data);
        order = g_list_append(order, speak_button);
        order = g_list_append(order, pause_button);
        order = g_list_append(order, stop_button);
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        gtk_container_set_focus_chain(GTK_CONTAINER(row), order);
        G_GNUC_END_IGNORE_DEPRECATIONS
        g_list_free(order);
    }

    status_bar = gtk_statusbar_new();
    gtk_box_pack_start(GTK_BOX(all), status_bar, FALSE, FALSE, 0);

    g_signal_connect(main_window, "key-press-event", G_CALLBACK(window_key), NULL);
    g_signal_connect(main_window, "delete-event", G_CALLBACK(window_closed), NULL);
    gtk_widget_show_all(all);
    gtk_widget_hide(language_list);
    gtk_widget_hide(language_label);
}

/* ---- start --------------------------------------------------------------------------------------------------------------------------------- */

static gboolean started(gpointer unused)
{
    (void)unused;
    check_recovery();
    return G_SOURCE_REMOVE;
}

/* The window comes when its lists are filled, which takes the engine a tenth of
 * a second, or without them if it takes longer.  Lists that fill themselves
 * right after the window came would draw a screen reader away from the text. */
static gboolean show_window(gpointer by_timer)
{
    static gboolean shown;
    if (shown || leaving) return G_SOURCE_REMOVE;
    shown = TRUE;
    if (show_timer && !by_timer) g_source_remove(show_timer);
    show_timer = 0;
    gtk_widget_grab_focus(text_view);
    gtk_widget_show(main_window);
    dirty = modified = FALSE;
    g_idle_add_full(G_PRIORITY_LOW, started, NULL, NULL);
    return G_SOURCE_REMOVE;
}

static void bring_to_front(void)
{
    guint32 when = GDK_CURRENT_TIME;
#ifdef GDK_WINDOWING_X11
    GdkWindow *w = gtk_widget_get_window(main_window);
    if (w && GDK_IS_X11_WINDOW(w)) when = gdk_x11_get_server_time(w);
#endif
    gtk_window_present_with_time(GTK_WINDOW(main_window), when);
}

static void activate(GtkApplication *a, gpointer unused)
{
    static const SpeechEvents events = { engine_ready, engine_absent, engine_failed, all_known, word, done, failed };
    guint i;
    int first;
    (void)a; (void)unused;
    if (main_window) {                           /* it already runs: this was a second start */
        show_window(NULL);
        bring_to_front();
        return;
    }
    settings_load();
    dark_open(desktop_changed);
    engines = engines_find(&preferred);
    tabs = g_new0(Tab, engines->len + 1);
    speech_open(engines, &events);
    speech_device(settings.device_id, settings.device);

    make_window();
    for (i = 0; i < engines->len; i++) {
        tabs[i].info = engines->pdata[i];
        tabs[i].language = tabs[i].voice = -1;
        if (tabs[i].info->named) add_tab((int)i);
    }
    set_dark(settings.follow_desktop ? dark_desktop() : settings.dark);
    first = first_choice();
    populate_languages();
    if (first >= 0) show_engine(first);
    status_quiet("");
    if (first >= 0) {
        char *s = g_strdup_printf("Engine: %s", tabs[first].info->display);
        status_quiet(s);
        g_free(s);
    }
    speech_find_out();
    g_timeout_add(AUTOSAVE_MS, autosave_tick, NULL);
    g_unix_signal_add(SIGTERM, end_by_signal, NULL);
    g_unix_signal_add(SIGINT, end_by_signal, NULL);
    g_unix_signal_add(SIGHUP, end_by_signal, NULL);
    watch_clipboard();

    if (first >= 0) show_timer = g_timeout_add(SHOW_MS, show_window, GINT_TO_POINTER(1)); else show_window(NULL);
}

int main(int argc, char **argv)
{
    int result;
    signal(SIGPIPE, SIG_IGN);                    /* an engine that ends is noticed by its silence */
    g_set_prgname("speakalive");
    g_set_application_name(APP_TITLE);
    if (argc > 1 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-V"))) {
        puts(APP_TITLE " " SA_VERSION);
        return 0;
    }
    app = gtk_application_new("io.github.seedy60.Speakalive", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    result = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return result;
}
