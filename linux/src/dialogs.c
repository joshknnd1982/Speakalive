/* dialogs.c - the messages and the small windows (see dialogs.h). */
#include <string.h>

#include "dark.h"
#include "dialogs.h"

GtkWidget *main_window;

GtkWidget *label_for(const char *text, GtkWidget *control)
{
    GtkWidget *label = gtk_label_new_with_mnemonic(text);
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), control);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    return label;
}

static GtkWidget *plain_label(const char *text)
{
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_line_wrap(GTK_LABEL(label), TRUE);
    return label;
}

static GtkWidget *asking;        /* the window that a question belongs to, when it is not the one that holds the keyboard */

int message(const char *title, GtkMessageType type, Ask ask, const char *text)
{
    GtkWidget *front = asking ? asking : gtk_grab_get_current(), *top = front ? gtk_widget_get_toplevel(front) : NULL;
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(GTK_IS_WINDOW(top) && gtk_widget_is_toplevel(top) && gtk_window_get_window_type(GTK_WINDOW(top)) == GTK_WINDOW_TOPLEVEL ? top : main_window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, type, GTK_BUTTONS_NONE, "%s", text);
    int answer;
    gtk_window_set_title(GTK_WINDOW(d), title);
    atk_object_set_name(gtk_widget_get_accessible(d), title);        /* or it is called only "Warning" */
    if (ask == ASK_OK) gtk_dialog_add_button(GTK_DIALOG(d), "_OK", GTK_RESPONSE_OK);
    else {
        gtk_dialog_add_button(GTK_DIALOG(d), "_Yes", GTK_RESPONSE_YES);
        gtk_dialog_add_button(GTK_DIALOG(d), "_No", GTK_RESPONSE_NO);
        if (ask == ASK_YES_NO_CANCEL) gtk_dialog_add_button(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL);
    }
    gtk_dialog_set_default_response(GTK_DIALOG(d), ask == ASK_OK ? GTK_RESPONSE_OK : GTK_RESPONSE_YES);
    dark_dress(d);
    answer = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    if (answer < 0 && answer != GTK_RESPONSE_YES && answer != GTK_RESPONSE_NO && answer != GTK_RESPONSE_OK)      /* Escape */
        answer = ask == ASK_OK ? GTK_RESPONSE_OK : ask == ASK_YES_NO ? GTK_RESPONSE_NO : ask == ASK_RECOVER ? GTK_RESPONSE_YES : GTK_RESPONSE_CANCEL;
    return answer;
}

static GtkWidget *small_window(const char *title, GtkWidget **box)
{
    GtkWidget *d = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(d), title);
    gtk_window_set_transient_for(GTK_WINDOW(d), GTK_WINDOW(main_window));
    gtk_window_set_modal(GTK_WINDOW(d), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(d), TRUE);
    *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(*box), 10);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), *box, TRUE, TRUE, 0);
    dark_dress(d);
    return d;
}

char *ask_line(const char *title, const char *label, const char *hint, const char *start)
{
    GtkWidget *box, *d = small_window(title, &box), *entry = gtk_entry_new();
    char *out = NULL;
    gtk_entry_set_text(GTK_ENTRY(entry), start ? start : "");
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 50);
    gtk_box_pack_start(GTK_BOX(box), label_for(label, entry), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    if (hint) {
        gtk_box_pack_start(GTK_BOX(box), plain_label(hint), FALSE, FALSE, 0);
        atk_object_set_description(gtk_widget_get_accessible(entry), hint);
    }
    gtk_dialog_add_button(GTK_DIALOG(d), "_OK", GTK_RESPONSE_OK);
    gtk_dialog_add_button(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_widget_grab_focus(entry);        /* with all of it selected */
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) out = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
    gtk_widget_destroy(d);
    return out;
}

/* ---- files -------------------------------------------------------------------------- */

static char *last_folder;

/* Enter in the field for the name.  While one types there, GTK shows a list of
 * the files that begin so, and an Enter right after a quickly typed or a pasted
 * path went to that list and was lost.  So a whole name is taken at once, unless
 * the arrow keys were used to choose in the list.  Everything else, such as the
 * name of a folder, is left to GTK. */
#define RESPONSE_NAMED 1

static char *whole_name(GtkFileChooser *d, const char *typed, gboolean saving)
{
    char *name = typed[0] && !strstr(typed, "://") ? g_filename_from_utf8(typed, -1, NULL, NULL, NULL) : NULL, *path = NULL, *folder;
    gboolean good;
    if (!name) return NULL;
    if (g_path_is_absolute(name)) path = g_strdup(name);
    else if (g_str_has_prefix(name, "~/")) path = g_build_filename(g_get_home_dir(), name + 2, NULL);
    else if (name[0] != '~' && (folder = gtk_file_chooser_get_current_folder(d))) {
        path = g_build_filename(folder, name, NULL);
        g_free(folder);
    }
    g_free(name);
    if (!path) return NULL;
    folder = g_path_get_dirname(path);
    good = !g_str_has_suffix(path, "/") && !g_file_test(path, G_FILE_TEST_IS_DIR)
           && (saving ? g_file_test(folder, G_FILE_TEST_IS_DIR) : g_file_test(path, G_FILE_TEST_EXISTS));
    g_free(folder);
    if (!good) g_clear_pointer(&path, g_free);
    return path;
}

static void close_list(GtkEntry *field)          /* it holds the keyboard while it is there */
{
    GtkEntryCompletion *list = gtk_entry_get_completion(field);
    if (!list) return;
    g_object_ref(list);
    gtk_entry_set_completion(field, NULL);
    gtk_entry_set_completion(field, list);
    g_object_unref(list);
}

static gboolean name_event(GtkWidget *field, GdkEvent *e, gpointer dialog)
{
    char *path;
    if (e->type != GDK_KEY_PRESS) return FALSE;
    if ((e->key.state & gtk_accelerator_get_default_mod_mask()) == GDK_MOD1_MASK && e->key.keyval < 0x100) {
        close_list(GTK_ENTRY(field));        /* the letters with Alt go to the window, also from the list */
        return gtk_window_activate_key(dialog, &e->key);
    }
    switch (e->key.keyval) {
    case GDK_KEY_Return: case GDK_KEY_KP_Enter: case GDK_KEY_ISO_Enter:
        break;
    case GDK_KEY_Up: case GDK_KEY_Down: case GDK_KEY_KP_Up: case GDK_KEY_KP_Down:
    case GDK_KEY_Page_Up: case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Up: case GDK_KEY_KP_Page_Down:
        g_object_set_data(G_OBJECT(field), "in-list", GINT_TO_POINTER(1));
        return FALSE;
    default:
        g_object_set_data(G_OBJECT(field), "in-list", NULL);
        return FALSE;
    }
    if (g_object_get_data(G_OBJECT(field), "in-list")) return FALSE;
    path = whole_name(dialog, gtk_entry_get_text(GTK_ENTRY(field)), gtk_file_chooser_get_action(dialog) == GTK_FILE_CHOOSER_ACTION_SAVE);
    if (!path) return FALSE;
    close_list(GTK_ENTRY(field));
    g_object_set_data_full(G_OBJECT(dialog), "named", path, g_free);
    gtk_dialog_response(dialog, RESPONSE_NAMED);
    return TRUE;
}

/* The field is GTK's own, and in a window that opens a file it comes only when it is needed. */
static void focus_moved(GtkWindow *d, GtkWidget *to, gpointer unused)
{
    (void)unused;
    if (!to || !GTK_IS_ENTRY(to) || strcmp(G_OBJECT_TYPE_NAME(to), "GtkFileChooserEntry") || g_object_get_data(G_OBJECT(to), "known")) return;
    g_object_set_data(G_OBJECT(to), "known", GINT_TO_POINTER(1));
    g_signal_connect(to, "event", G_CALLBACK(name_event), d);
}

/* Runs the window; what was chosen in it, or NULL. */
static char *chosen_file(GtkWidget *d)
{
    int answer = gtk_dialog_run(GTK_DIALOG(d));
    if (answer == RESPONSE_NAMED) return g_strdup(g_object_get_data(G_OBJECT(d), "named"));
    return answer == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
}

static GtkWidget *file_window(const char *title, gboolean save)
{
    GtkWidget *d = gtk_file_chooser_dialog_new(title, GTK_WINDOW(main_window), save ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN,
                                               "_Cancel", GTK_RESPONSE_CANCEL, save ? "_Save" : "_Open", GTK_RESPONSE_ACCEPT, NULL);
    const char *folder = last_folder;
    if (!folder || !g_file_test(folder, G_FILE_TEST_IS_DIR)) folder = g_get_user_special_dir(G_USER_DIRECTORY_DOCUMENTS);
    if (!folder || !g_file_test(folder, G_FILE_TEST_IS_DIR)) folder = g_get_home_dir();
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), folder);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(d), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    g_signal_connect(d, "set-focus", G_CALLBACK(focus_moved), NULL);
    dark_dress(d);
    return d;
}

static GtkFileFilter *filter_for(const char *kind, const char *pattern)
{
    GtkFileFilter *f = gtk_file_filter_new();
    char *big = g_ascii_strup(pattern, -1);
    gtk_file_filter_set_name(f, kind);
    gtk_file_filter_add_pattern(f, pattern);
    if (strcmp(big, pattern)) gtk_file_filter_add_pattern(f, big);
    g_free(big);
    return f;
}

/* The kinds of files that are shown, as a list with a name.  (GTK has one of its
 * own for this, but it has no name that a screen reader could say.) */
typedef struct { const char *const *kinds; const char *const *patterns; } Kinds;

static void kind_chosen(GtkComboBox *list, gpointer dialog)
{
    const Kinds *k = g_object_get_data(G_OBJECT(list), "kinds");
    int n = gtk_combo_box_get_active(list);
    if (n >= 0) gtk_file_chooser_set_filter(GTK_FILE_CHOOSER(dialog), filter_for(k->kinds[n], k->patterns[n]));
}

/* When a name is right, GTK presses the usual button of the window, but if the
 * focus is on a button that could be one itself, as the one inside a list is, it
 * presses that: Alt+S would open the list of the kinds instead of saving. */
static void not_the_usual(GtkWidget *w, gpointer unused)
{
    (void)unused;
    if (GTK_IS_BUTTON(w)) gtk_widget_set_receives_default(w, FALSE);
    else if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), not_the_usual, NULL);
}

static GtkWidget *add_kinds(GtkWidget *d, const char *label, Kinds *k)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *list = gtk_combo_box_text_new();
    int i;
    for (i = 0; k->kinds[i]; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(list), k->kinds[i]);
    g_object_set_data(G_OBJECT(list), "kinds", k);
    g_signal_connect(list, "changed", G_CALLBACK(kind_chosen), d);
    gtk_combo_box_set_active(GTK_COMBO_BOX(list), 0);
    gtk_box_pack_start(GTK_BOX(row), label_for(label, list), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), list, FALSE, FALSE, 0);
    gtk_widget_show_all(row);
    not_the_usual(list, NULL);
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(d), row);
    return list;
}

static gboolean ends_with(const char *path, const char *extension)
{
    gsize n = strlen(path), m = strlen(extension);
    return n > m && !g_ascii_strcasecmp(path + n - m, extension);
}

static gboolean may_replace(const char *path)
{
    char *name, *question;
    gboolean yes;
    if (!g_file_test(path, G_FILE_TEST_EXISTS)) return TRUE;
    name = g_filename_display_basename(path);
    question = g_strdup_printf("%s already exists.\nDo you want to replace it?", name);
    yes = message("Confirm Save As", GTK_MESSAGE_WARNING, ASK_YES_NO, question) == GTK_RESPONSE_YES;
    g_free(name);
    g_free(question);
    return yes;
}

static void remember_folder(const char *path)
{
    g_free(last_folder);
    last_folder = g_path_get_dirname(path);
}

/* 'extensions': one for each of the two kinds, added to a name that has none, or
 * with 'only_these' to a name that has another. */
static char *save_window(const char *title, Kinds *k, const char *const *extensions, gboolean only_these, const char *name)
{
    GtkWidget *d = file_window(title, TRUE), *list = add_kinds(d, "Save as _type:", k);
    char *path;
    if (name) gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), name);
    while ((path = chosen_file(d))) {
        char *base = g_path_get_basename(path);
        gboolean has_one = only_these ? ends_with(path, extensions[0]) || ends_with(path, extensions[1]) : strchr(base, '.') != NULL;
        if (!has_one) {
            char *longer = g_strconcat(path, extensions[gtk_combo_box_get_active(GTK_COMBO_BOX(list)) == 1], NULL);
            g_free(path);
            path = longer;
        }
        g_free(base);
        asking = d;
        if (may_replace(path)) { asking = NULL; break; }
        asking = NULL;
        g_free(path);
    }
    if (path) remember_folder(path);
    gtk_widget_destroy(d);
    return path;
}

char *ask_audio_file(SaveFormat *format)
{
    static const char *const kinds[] = { "Wave audio (*.wav)", "MP3 audio (*.mp3)", NULL };
    static const char *const patterns[] = { "*.wav", "*.mp3", NULL };
    static const char *const extensions[] = { ".wav", ".mp3" };
    static Kinds k = { kinds, patterns };
    char *path = save_window("Save spoken audio", &k, extensions, TRUE, NULL);
    if (path) *format = ends_with(path, ".mp3") ? SAVE_MP3 : SAVE_WAV;        /* what is typed goes before the list */
    return path;
}

char *ask_save_file(const char *title, const char *kind, const char *pattern, const char *extension, const char *name)
{
    const char *kinds[] = { kind, "All files (*.*)", NULL };
    const char *patterns[] = { pattern, "*", NULL };
    const char *extensions[] = { extension, extension };
    Kinds k = { kinds, patterns };
    return save_window(title, &k, extensions, FALSE, name);
}

char *ask_open_file(const char *title, const char *kind, const char *pattern)
{
    const char *kinds[] = { kind, "All files (*.*)", NULL };
    const char *patterns[] = { pattern, "*", NULL };
    Kinds k = { kinds, patterns };
    GtkWidget *d = file_window(title, FALSE);
    char *path;
    add_kinds(d, "Files of _type:", &k);
    path = chosen_file(d);
    if (path) remember_folder(path);
    gtk_widget_destroy(d);
    return path;
}

/* ---- the tags of an engine ---------------------------------------------------------------- */

static void copy_tags(GtkTreeView *view)
{
    GtkTreeModel *model;
    GList *rows = gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(view), &model), *r;
    GString *all = g_string_new(NULL);
    for (r = rows; r; r = r->next) {
        GtkTreeIter i;
        char *tag;
        if (!gtk_tree_model_get_iter(model, &i, r->data)) continue;
        gtk_tree_model_get(model, &i, 0, &tag, -1);
        if (all->len) g_string_append_c(all, '\n');
        g_string_append(all, tag);
        g_free(tag);
    }
    if (rows) gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), all->str, -1);
    g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
    g_string_free(all, TRUE);
}

static gboolean tags_key(GtkWidget *view, GdkEventKey *e, gpointer unused)
{
    guint mods = e->state & gtk_accelerator_get_default_mod_mask();
    (void)unused;
    if (mods == GDK_CONTROL_MASK && (e->keyval == GDK_KEY_c || e->keyval == GDK_KEY_C || e->keyval == GDK_KEY_Insert)) {
        copy_tags(GTK_TREE_VIEW(view));
        return TRUE;
    }
    return FALSE;
}

static void close_tags(GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *column, gpointer dialog)
{
    (void)view; (void)path; (void)column;
    gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CLOSE);
}

/* GTK tells screen readers which row is the current one before it tells them
 * that the list has the focus, and Linda then says only the name of the list.
 * So the row is told once more, as Windows does it too. */
static gboolean tell_row(gpointer view)
{
    AtkObject *a = gtk_widget_get_accessible(view), *cell;
    GtkTreePath *path = NULL;
    if (!gtk_widget_has_focus(view)) return G_SOURCE_REMOVE;
    gtk_tree_view_get_cursor(GTK_TREE_VIEW(view), &path, NULL);
    if (!path) return G_SOURCE_REMOVE;
    cell = atk_table_ref_at(ATK_TABLE(a), gtk_tree_path_get_indices(path)[0], 0);
    gtk_tree_path_free(path);
    if (cell) {
        g_signal_emit_by_name(a, "active-descendant-changed", cell);
        g_object_unref(cell);
    }
    return G_SOURCE_REMOVE;
}

static gboolean tags_focused(GtkWidget *view, GdkEventFocus *e, gpointer unused)
{
    (void)e; (void)unused;
    g_timeout_add_full(G_PRIORITY_DEFAULT, 60, tell_row, g_object_ref(view), g_object_unref);
    return FALSE;
}

void show_tags(const EngineInfo *engine)
{
    char *title = g_strdup_printf("%s markup tags", engine->display);
    GtkWidget *box, *d, *view, *scroll;
    GtkListStore *store;
    GtkTreePath *first;
    GtkTreeViewColumn *column;
    GList *cells;
    const TagInfo *t = engine->kind->tags;
    static const char *const heads[] = { "Tag", "What it does" };
    int i;
    if (!t) {
        message(title, GTK_MESSAGE_INFO, ASK_OK, "This engine does not understand any tags. They would be left out, or read aloud as text.");
        g_free(title);
        return;
    }
    d = small_window(title, &box);
    g_free(title);
    store = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    for (; t->tag; t++) gtk_list_store_insert_with_values(store, NULL, -1, 0, t->tag, 1, t->desc, -1);
    view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    for (i = 0; i < 2; i++) {
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(heads[i], gtk_cell_renderer_text_new(), "text", i, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(view), c);
    }
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(view), FALSE);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(view)), GTK_SELECTION_MULTIPLE);
    g_signal_connect(view, "key-press-event", G_CALLBACK(tags_key), NULL);
    g_signal_connect(view, "focus-in-event", G_CALLBACK(tags_focused), NULL);
    g_signal_connect(view, "row-activated", G_CALLBACK(close_tags), d);
    atk_object_set_name(gtk_widget_get_accessible(view), "Tags");
    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(box), plain_label("Move through the tags with the arrow keys, then press Control + C to copy the selected tag."), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);
    gtk_dialog_add_button(GTK_DIALOG(d), "_Close", GTK_RESPONSE_CLOSE);
    gtk_window_set_default_size(GTK_WINDOW(d), 640, 420);
    first = gtk_tree_path_new_first();
    /* Without a column no row has the focus for a screen reader, and without a
     * cell the first press of an arrow key only goes to the cell. */
    column = gtk_tree_view_get_column(GTK_TREE_VIEW(view), 0);
    cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(column));
    gtk_tree_view_set_cursor_on_cell(GTK_TREE_VIEW(view), first, column, cells->data, FALSE);
    g_list_free(cells);
    gtk_tree_path_free(first);
    gtk_widget_grab_focus(view);
    gtk_widget_show_all(d);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}
