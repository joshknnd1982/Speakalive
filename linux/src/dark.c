/* dark.c - the dark theme, and whether the desktop has one (see dark.h).
 *
 * The desktop is asked in two ways: by the setting that newer desktops share
 * (org.freedesktop.appearance, through the desktop portal), and by the colours
 * of its theme, which is how MATE, the desktop of Sona Linux, is made dark. */
#include <string.h>

#include "dark.h"

/* The same colours as on Windows (DARK_BG and so on in src/main.c). */
static const char css[] =
    "window.speakalive-dark, .speakalive-dark dialog, .speakalive-dark box, .speakalive-dark grid, .speakalive-dark statusbar"
    " { background-color: #202020; color: #f0f0f0; }"
    ".speakalive-dark label { color: #f0f0f0; }"
    ".speakalive-dark label:disabled { color: #808080; }"
    ".speakalive-dark textview text, .speakalive-dark entry, .speakalive-dark treeview.view"
    " { background-color: #2d2d2d; background-image: none; color: #f0f0f0; caret-color: #f0f0f0; }"
    ".speakalive-dark textview text selection, .speakalive-dark entry selection, .speakalive-dark treeview.view:selected"
    " { background-color: #26609c; color: #ffffff; }"
    ".speakalive-dark treeview.view header button, .speakalive-dark button"
    " { background-color: #3c3c3c; background-image: none; border-color: #646464; color: #f0f0f0; text-shadow: none; box-shadow: none; }"
    ".speakalive-dark button:active { background-color: #2d2d2d; }"
    ".speakalive-dark button:disabled, .speakalive-dark button:disabled label { color: #808080; }"
    ".speakalive-dark button:focus, .speakalive-dark scale:focus, .speakalive-dark entry:focus { outline-color: #f0f0f0; }"
    ".speakalive-dark scale trough, .speakalive-dark progressbar trough { background-color: #2d2d2d; background-image: none; border-color: #646464; }"
    ".speakalive-dark scale highlight, .speakalive-dark progressbar progress { background-color: #26a0da; background-image: none; }"
    ".speakalive-dark scale value { color: #f0f0f0; }"
    ".speakalive-dark scale:disabled value { color: #808080; }";

static void     (*changed)(void);
static gboolean  is_dark, theme_prefer, theme_dark;
static int       portal = -1;            /* the shared setting: 1 dark, 2 light, 0 no preference, -1 not told */

/* The colour of the theme's own windows, without what this program asks of it. */
static void look_at_theme(void)
{
    GtkSettings *gtk = gtk_settings_get_default();
    GtkStyleContext *c = gtk_style_context_new();
    GtkWidgetPath *path = gtk_widget_path_new();
    GdkRGBA colour;
    char *name = NULL;
    g_object_set(gtk, "gtk-application-prefer-dark-theme", theme_prefer, NULL);
    gtk_widget_path_append_type(path, GTK_TYPE_WINDOW);
    gtk_style_context_set_path(c, path);
    if (gtk_style_context_lookup_color(c, "theme_bg_color", &colour))
        theme_dark = 0.299 * colour.red + 0.587 * colour.green + 0.114 * colour.blue < 0.5;
    else {
        char *low;
        g_object_get(gtk, "gtk-theme-name", &name, NULL);
        low = g_ascii_strdown(name ? name : "", -1);
        theme_dark = strstr(low, "dark") || strstr(low, "black") || strstr(low, "inverse");
        g_free(low);
        g_free(name);
    }
    gtk_widget_path_unref(path);
    g_object_unref(c);
}

gboolean dark_desktop(void)
{
    return portal == 1 || (portal != 2 && theme_dark);
}

void dark_dress(GtkWidget *window)
{
    GtkStyleContext *c = gtk_widget_get_style_context(window);
    /* a dark theme of the desktop's own stays as it is: it may be one with high contrast */
    if (is_dark && !theme_dark) gtk_style_context_add_class(c, "speakalive-dark");
    else gtk_style_context_remove_class(c, "speakalive-dark");
}

void dark_set(gboolean on)
{
    GList *all = gtk_window_list_toplevels(), *w;
    is_dark = on;
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", on || theme_prefer, NULL);
    for (w = all; w; w = w->next)
        if (gtk_window_get_window_type(w->data) == GTK_WINDOW_TOPLEVEL) dark_dress(w->data);
    g_list_free(all);
}

static void theme_changed(GObject *o, GParamSpec *p, gpointer unused)
{
    (void)o; (void)p; (void)unused;
    look_at_theme();
    dark_set(is_dark);
    changed();
}

static void take_portal(GVariant *v)             /* one that may be wrapped once or twice */
{
    GVariant *inner;
    while (g_variant_is_of_type(v, G_VARIANT_TYPE_VARIANT)) {
        inner = g_variant_get_variant(v);
        g_variant_unref(v);
        v = inner;
    }
    if (g_variant_is_of_type(v, G_VARIANT_TYPE_UINT32)) {
        int now = (int)g_variant_get_uint32(v);
        if (now != portal) { portal = now; changed(); }
    }
    g_variant_unref(v);
}

static void portal_read(GObject *bus, GAsyncResult *r, gpointer unused)
{
    GVariant *v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), r, NULL);
    (void)unused;
    if (!v) return;                              /* no portal: the theme's colours decide */
    take_portal(g_variant_get_child_value(v, 0));
    g_variant_unref(v);
}

static void portal_changed(GDBusConnection *bus, const char *sender, const char *path, const char *interface, const char *signal,
                           GVariant *v, gpointer unused)
{
    const char *space, *key;
    (void)bus; (void)sender; (void)path; (void)interface; (void)signal; (void)unused;
    if (!g_variant_is_of_type(v, G_VARIANT_TYPE("(ssv)"))) return;
    g_variant_get_child(v, 0, "&s", &space);
    g_variant_get_child(v, 1, "&s", &key);
    if (!strcmp(space, "org.freedesktop.appearance") && !strcmp(key, "color-scheme")) take_portal(g_variant_get_child_value(v, 2));
}

static void have_bus(GObject *o, GAsyncResult *r, gpointer unused)
{
    GDBusConnection *bus = g_bus_get_finish(r, NULL);
    (void)o; (void)unused;
    if (!bus) return;
    g_dbus_connection_signal_subscribe(bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Settings", "SettingChanged",
                                       "/org/freedesktop/portal/desktop", NULL, G_DBUS_SIGNAL_FLAGS_NONE, portal_changed, NULL, NULL);
    g_dbus_connection_call(bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "Read",
                           g_variant_new("(ss)", "org.freedesktop.appearance", "color-scheme"), NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
                           portal_read, NULL);
    /* the connection stays open for the signal */
}

void dark_open(void (*desktop_changed)(void))
{
    GtkCssProvider *p = gtk_css_provider_new();
    GtkSettings *gtk = gtk_settings_get_default();
    changed = desktop_changed;
    gtk_css_provider_load_from_data(p, css, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
    g_object_get(gtk, "gtk-application-prefer-dark-theme", &theme_prefer, NULL);
    look_at_theme();
    g_signal_connect(gtk, "notify::gtk-theme-name", G_CALLBACK(theme_changed), NULL);
    g_bus_get(G_BUS_TYPE_SESSION, NULL, have_bus, NULL);
}
