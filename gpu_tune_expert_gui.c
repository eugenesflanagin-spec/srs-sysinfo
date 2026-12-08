/* gpu_tune_expert_gui.c - the SRS Burner tab's expert pages (SRS 3.0, design 4.9): a second tab row "Expert pages", shown
 * only while Options > Show expert GPU pages is on, with three READ-ONLY pages: Power stages (VRM), Exact clock floor /
 * ceiling, Driver power details. What they read and what they never do: burner_expert.h (no /dev/i2c*, no I2C or SMBus,
 * no module load, no program start, no write, never wakes a card, nothing asked of srs-burnerd).
 *
 * THE VRM PAGE'S WARNING (design 7.t item 2, the owner's decision): each time the VRM page is opened, a large warning
 * dialog with ONE button, OK, comes first; the page's content is drawn only after OK. It is enforced at the page itself,
 * not at the ways in: the page's content is hidden and empty whenever the page is not on screen ("unmap"), and every
 * time it comes on screen ("map") - from the tab row, the menu, --gui-open, coming back from another tab or from the tray -
 * the content stays hidden and the warning is shown first. OK draws the content. Closing the warning any other way
 * (Escape, the window's close button, the window going away) does NOT show the page: the tab goes back to the page it
 * was on before (or to Try a setting). It is never remembered and has no "don't show again". No other page shows it.
 * Its one button, OK, is NOT the default and stays greyed for the first 2 seconds ("OK (in 2 s)"), and it never takes the
 * keyboard focus by itself: a key that is held down, or pressed by accident (Enter, Space), cannot close the warning
 * unread (3.0 phase 12 triple check).
 *
 * The setting is re-read from SRSDEF.ini when the tab comes on screen, on every page switch to an expert page, before the
 * VRM page is drawn, and when the file changes: "burner expert off" in a terminal hides the row in a window that is open.
 *
 * Tests only (SRS_TESTING=1 with a made-up /sys, SRS_TEST_SYSFS_ROOT - absolute, as be_root takes it):
 * SRS_TEST_EXPERT_SCRIPT=FILE drives the row, the pages and the dialogs, SRS_TEST_EXPERT_LOG=FILE gets what they show
 * (tests/burner-expert-gui-test.sh).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_tune_gui.h"
#include "gpu_tune.h"
#include "burner_expert.h"
#include "burner_agree.h"
#include "sec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { XP_VRM, XP_CLK, XP_PWR, XP_N };
static const char *const xp_name[XP_N] = { "vrm", "clock-limits", "power-details" };
static const char *const xp_title[XP_N] = { "Power stages (VRM)", "Clock floor / ceiling", "Driver power details" };
static const char *const xp_tip[XP_N] = {
    "Power stages (VRM): what the kernel shows about the regulator chips that feed the card, detection only. A large warning "
    "comes first, every time. SRS sends nothing to the regulator chips.",
    "Exact clock floor / ceiling: whether the kernel has a patch that adds an exact lowest and highest core clock. It only looks.",
    "Driver power details: which limit holds the card back, the power limits, the temperatures and their limits, and every value "
    "of the firmware's readings. Read only; a sleeping card is not woken." };

typedef struct {
    GtkWidget *stack, *row, *b[XP_N], *switcher;
    GtkWidget *page[XP_N], *tv[XP_N];
    GtkWidget *vrm_body, *vrm_veil;
    int ack;                /* the warning was answered with OK on THIS visit of the VRM page */
    int pending;            /* a warning is queued or open */
    int sync;               /* the row's buttons are being set by code */
    int dead;
    char prev[32], cur[32]; /* the tab's page before this one, and this one */
} ex;

static int g_on = -1;                 /* Options > Show expert GPU pages (cached; -1 = not read yet) */
static GPtrArray *g_ex;               /* every live set of expert pages */
static GPtrArray *g_tracked;          /* widgets shown only while the expert pages are on (the menu entry) */
static int g_warn_n;                  /* warnings shown so far (the tests count them) */
static GtkWidget *g_dlg;              /* the dialog open now: the warning, or the Show expert GPU pages question */
static gint64 g_dlg_t0;               /* when the warning appeared (the tests measure the OK delay) */
static FILE *g_tlog;
static GFileMonitor *g_mon;           /* SRSDEF.ini: "burner expert off" in a terminal is noticed by an open window */
static void script_start(ex *E);
static void show_rows(void);

int gtune_expert_on(void)
{
    if (g_on < 0) g_on = gtune_expert_get(NULL, 0) == BE_EXPERT_VERSION;
    return g_on;
}

/* read the setting again (the command line may have changed it); a change shows or hides the row at once */
static int expert_refresh(void)
{
    int now = gtune_expert_get(NULL, 0) == BE_EXPERT_VERSION;
    if (now != g_on) {
        g_on = now;
        if (g_tlog) { fprintf(g_tlog, "setting: read again, the expert pages are %s now\n", now ? "on" : "off"); fflush(g_tlog); }
        show_rows();
    }
    return g_on;
}
static void on_ini_changed(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev, gpointer d)
{
    (void)m; (void)f; (void)o; (void)ev; (void)d;
    expert_refresh();
}
static void watch_ini(void)
{
    char path[1100];
    GFile *f;
    if (g_mon) return;
    f = g_file_new_for_path(gtune_ini_path(path, sizeof path));
    g_mon = g_file_monitor_file(f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
    g_object_unref(f);
    if (g_mon) g_signal_connect(g_mon, "changed", G_CALLBACK(on_ini_changed), NULL);
}

/* ------------------------------------------------------------------ SRS text into a text view */
typedef struct { GtkTextBuffer *b; GtkTextIter end; int dark; int tabs_set; GtkTextView *tv; } gx;
static const char *const pal_light[C_NCOL] = { "#000000", "#3399FF", "#0000CC", "#9C0FB8", "#009999", "#C25E00", "#008A00", "#E00000", "#000000", "#707070" };
static const char *const pal_dark[C_NCOL] = { "#E6E6E6", "#5CB0FF", "#8FB4FF", "#D88CF0", "#3CD0D0", "#FFA64D", "#5AD65A", "#FF6B6B", "#E6E6E6", "#9A9A9A" };
static void x_text(srs_out *o, int c, int bold, int mono, const char *s)
{
    gx *g = o->ctx;
    char tn[24];
    GtkTextTag *t;
    if (c < 0 || c >= C_NCOL) c = C_DEF;
    snprintf(tn, sizeof tn, "c%d%s%s", c, bold ? "b" : "", mono ? "m" : "");
    if (!(t = gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(g->b), tn))) {
        t = gtk_text_buffer_create_tag(g->b, tn, "foreground", (g->dark ? pal_dark : pal_light)[c], NULL);
        if (bold) g_object_set(t, "weight", PANGO_WEIGHT_BOLD, NULL);
        if (mono) g_object_set(t, "family", "monospace", NULL);
    }
    {   /* kernel text (a DMI name, a sensor label) may hold bytes that are not UTF-8: GTK would drop the piece */
        char *v = g_utf8_make_valid(s, -1);
        gtk_text_buffer_insert_with_tags(g->b, &g->end, v, -1, t, NULL);
        g_free(v);
    }
}
static void x_tab(srs_out *o) { gx *g = o->ctx; gtk_text_buffer_insert(g->b, &g->end, "\t", -1); }
static void x_par(srs_out *o) { gx *g = o->ctx; gtk_text_buffer_insert(g->b, &g->end, "\n", -1); }
static void x_tabs(srs_out *o, const int *px, int n)
{
    gx *g = o->ctx;
    PangoTabArray *ta;
    int i;
    if (g->tabs_set || n <= 0) return;
    g->tabs_set = 1;
    ta = pango_tab_array_new(n, TRUE);
    for (i = 0; i < n; i++) pango_tab_array_set_tab(ta, i, PANGO_TAB_LEFT, px[i]);
    gtk_text_view_set_tabs(g->tv, ta);
    pango_tab_array_free(ta);
}
static void out_begin(GtkWidget *tv, srs_out *o, gx *g)
{
    GtkTextIter a, e;
    GdkRGBA fg;
    GtkStyleContext *sc = gtk_widget_get_style_context(tv);
    memset(g, 0, sizeof *g);
    g->tv = GTK_TEXT_VIEW(tv);
    g->b = gtk_text_view_get_buffer(g->tv);
    gtk_text_buffer_get_bounds(g->b, &a, &e);
    gtk_text_buffer_delete(g->b, &a, &e);
    gtk_text_buffer_get_end_iter(g->b, &g->end);
    gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &fg);
    g->dark = 0.299 * fg.red + 0.587 * fg.green + 0.114 * fg.blue > 0.5;   /* light text = a dark theme */
    memset(o, 0, sizeof *o);
    o->text = x_text; o->tab = x_tab; o->par = x_par; o->tabs = x_tabs;
    o->ctx = g;
    o->gui = 1;
}
static void tv_clear(GtkWidget *tv)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    GtkTextIter a, e;
    gtk_text_buffer_get_bounds(b, &a, &e);
    gtk_text_buffer_delete(b, &a, &e);
}

/* ------------------------------------------------------------------ the pages' content (read when shown) */
static void fill(ex *E, int i)
{
    srs_out o;
    gx g;
    const char *root = be_root();
    out_begin(E->tv[i], &o, &g);
    if (i == XP_VRM) {
        be_vrm *v = g_new0(be_vrm, 1);
        be_vrm_read(root, v);
        be_vrm_render(&o, v);
        g_free(v);
    } else if (i == XP_CLK) {
        be_clk *k = g_new0(be_clk, 1);
        be_clk_read(root, NULL, k);
        be_clk_render(&o, k);
        g_free(k);
    } else {
        be_pwr *p = g_new0(be_pwr, 1);
        be_pwr_read(root, p);
        be_pwr_render(&o, p);
        be_pwr_free(p);
        g_free(p);
    }
}

/* ------------------------------------------------------------------ the VRM warning: large, modal, OK only */
static GtkWidget *wlabel(const char *markup, int wrap)
{
    GtkWidget *l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), markup);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (wrap) { gtk_label_set_line_wrap(GTK_LABEL(l), TRUE); gtk_label_set_max_width_chars(GTK_LABEL(l), 86); }
    return l;
}

/* OK is greyed for the first WARN_OK_DELAY_S seconds and says so; then it can be pressed. Never the default, never focused
   by SRS: a key held down or pressed by accident cannot close the warning unread */
#define WARN_OK_DELAY_S 2
typedef struct { GtkWidget *ok; int left; guint id; } okwait;
static void ok_label(okwait *w)
{
    char b[40];
    if (w->left > 0) snprintf(b, sizeof b, "_OK (in %d s)", w->left); else snprintf(b, sizeof b, "_OK");
    gtk_button_set_label(GTK_BUTTON(w->ok), b);
    gtk_button_set_use_underline(GTK_BUTTON(w->ok), TRUE);
}
static gboolean ok_tick(gpointer d)
{
    okwait *w = d;
    if (--w->left > 0) { ok_label(w); return G_SOURCE_CONTINUE; }
    w->left = 0;
    w->id = 0;
    ok_label(w);
    gtk_widget_set_sensitive(w->ok, TRUE);   /* (the focus stays where it is: OK never takes it by itself) */
    if (g_tlog) { fprintf(g_tlog, "warning: OK can be pressed now (%lld ms after the warning appeared)\n", (long long)((g_get_monotonic_time() - g_dlg_t0) / 1000)); fflush(g_tlog); }
    return G_SOURCE_REMOVE;
}
static void ok_gone(GtkWidget *d, gpointer p)
{
    okwait *w = p;
    (void)d;
    if (w->id) g_source_remove(w->id);
    g_free(w);
}

/* GTK_RESPONSE_OK only when OK was pressed */
static int warn_run(ex *E)
{
    GtkWidget *top = gtk_widget_get_toplevel(E->stack), *d, *dp, *ca, *hb, *icon, *vb, *sw, *pb, *ok, *l;
    const char *h, *t;
    char *mk;
    int i, r, dw = 860, dh = 700, minh = 420;
    okwait *w;
    d = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(d), BE_WARN_TITLE);
    if (GTK_IS_WINDOW(top)) gtk_window_set_transient_for(GTK_WINDOW(d), GTK_WINDOW(top));
    gtk_window_set_modal(GTK_WINDOW(d), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(d), TRUE);
    {   /* a small screen: the dialog fits, its text scrolls, OK stays reachable */
        GdkDisplay *dsp = gtk_widget_get_display(GTK_IS_WINDOW(top) ? top : d);
        GdkMonitor *mo = dsp ? (GTK_IS_WINDOW(top) && gtk_widget_get_window(top) ? gdk_display_get_monitor_at_window(dsp, gtk_widget_get_window(top))
                                                                              : gdk_display_get_primary_monitor(dsp)) : NULL;
        GdkRectangle wa;
        if (!mo && dsp && gdk_display_get_n_monitors(dsp) > 0) mo = gdk_display_get_monitor(dsp, 0);
        if (mo) {
            gdk_monitor_get_workarea(mo, &wa);
            if (wa.width > 0 && wa.width - 40 < dw) dw = MAX(wa.width - 40, 320);
            if (wa.height > 0 && wa.height - 60 < dh) { dh = MAX(wa.height - 60, 300); minh = MAX(dh - 420, 80); }   /* (the rest: about 400 px) */
        }
    }
    gtk_window_set_default_size(GTK_WINDOW(d), dw, dh);
    gtk_widget_set_name(d, "srs-vrm-warning");
    ca = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(ca), 18);
    hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    icon = gtk_image_new_from_icon_name("dialog-warning", GTK_ICON_SIZE_DIALOG);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 96);
    gtk_widget_set_valign(icon, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(hb), icon, FALSE, FALSE, 0);
    vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    mk = g_markup_printf_escaped("<span size=\"xx-large\" weight=\"bold\" foreground=\"#c2560c\">%s</span>", BE_WARN_HEAD);
    l = wlabel(mk, 1);
    g_free(mk);
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), vb, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(ca), hb, FALSE, FALSE, 0);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), minh);
    gtk_widget_set_margin_top(sw, 12);
    pb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_container_set_border_width(GTK_CONTAINER(pb), 6);
    for (i = 0; (t = be_warn_par(i, &h)); i++) {
        mk = g_markup_printf_escaped("<span size=\"large\"><b>%s</b> %s</span>", h, t);
        gtk_box_pack_start(GTK_BOX(pb), wlabel(mk, 1), FALSE, FALSE, 0);
        g_free(mk);
    }
    mk = g_markup_printf_escaped("<span size=\"large\" weight=\"bold\">%s</span>", BE_WARN_LAST);
    gtk_box_pack_start(GTK_BOX(pb), wlabel(mk, 1), FALSE, FALSE, 0);
    g_free(mk);
    gtk_container_add(GTK_CONTAINER(sw), pb);
    gtk_box_pack_start(GTK_BOX(ca), sw, TRUE, TRUE, 0);
    ok = gtk_dialog_add_button(GTK_DIALOG(d), "_OK", GTK_RESPONSE_OK);   /* the ONLY button: not the default, greyed at first */
    gtk_widget_set_size_request(ok, 140, -1);
    gtk_widget_set_can_default(ok, FALSE);
    gtk_widget_set_sensitive(ok, FALSE);
    w = g_new0(okwait, 1);
    w->ok = ok;
    w->left = WARN_OK_DELAY_S;
    ok_label(w);
    g_signal_connect(d, "destroy", G_CALLBACK(ok_gone), w);
    gtk_widget_show_all(d);
    gtk_window_set_focus(GTK_WINDOW(d), NULL);
    g_dlg_t0 = g_get_monotonic_time();
    w->id = g_timeout_add(1000, ok_tick, w);
    g_warn_n++;
    if (g_tlog) { fprintf(g_tlog, "warning: shown (%d)\n", g_warn_n); fflush(g_tlog); }
    g_dlg = d;
    dp = d;
    g_object_add_weak_pointer(G_OBJECT(d), (gpointer *)&dp);
    r = gtk_dialog_run(GTK_DIALOG(d));
    if (g_dlg == d) g_dlg = NULL;
    if (dp) { g_object_remove_weak_pointer(G_OBJECT(dp), (gpointer *)&dp); gtk_widget_destroy(dp); }   /* (gone: destroyed with its window) */
    if (g_tlog) { fprintf(g_tlog, "warning: answered %s\n", r == GTK_RESPONSE_OK ? "OK" : "without OK (closed)"); fflush(g_tlog); }
    return r;
}

static void vrm_hide(ex *E)
{
    gtk_widget_hide(E->vrm_body);
    tv_clear(E->tv[XP_VRM]);
    gtk_widget_show(E->vrm_veil);
}

static gboolean warn_idle(gpointer d)
{
    ex *E = d;
    int r;
    if (E->dead) { g_free(E); return G_SOURCE_REMOVE; }
    if (!gtk_widget_get_mapped(E->page[XP_VRM]) || E->ack) { E->pending = 0; return G_SOURCE_REMOVE; }
    r = warn_run(E);
    E->pending = 0;
    if (E->dead) { g_free(E); return G_SOURCE_REMOVE; }
    if (r == GTK_RESPONSE_OK && gtk_widget_get_mapped(E->page[XP_VRM]) && !expert_refresh()) {
        /* turned off meanwhile (here or in a terminal): nothing is drawn; show_rows has left the page */
        if (gtk_widget_get_mapped(E->page[XP_VRM])) gtk_stack_set_visible_child_name(GTK_STACK(E->stack), "tune");
    } else if (r == GTK_RESPONSE_OK && gtk_widget_get_mapped(E->page[XP_VRM])) {
        E->ack = 1;
        fill(E, XP_VRM);
        gtk_widget_hide(E->vrm_veil);
        gtk_widget_show(E->vrm_body);
    } else if (gtk_widget_get_mapped(E->page[XP_VRM]) && !E->ack) {
        /* closed without OK: the page is not shown; back to where the tab was */
        const char *back = E->prev[0] && strcmp(E->prev, "vrm") ? E->prev : "tune";
        if (!gtk_stack_get_child_by_name(GTK_STACK(E->stack), back)) back = "tune";
        gtk_stack_set_visible_child_name(GTK_STACK(E->stack), back);
    }
    return G_SOURCE_REMOVE;
}

/* every time the VRM page comes on screen: hidden content, the warning first */
static void vrm_map(GtkWidget *w, gpointer d)
{
    ex *E = d;
    (void)w;
    if (E->ack) return;
    vrm_hide(E);
    if (!E->pending) { E->pending = 1; g_idle_add_full(G_PRIORITY_HIGH_IDLE, warn_idle, E, NULL); }
}
/* every time it leaves the screen: the next visit is a new one */
static void vrm_unmap(GtkWidget *w, gpointer d)
{
    ex *E = d;
    (void)w;
    E->ack = 0;
    vrm_hide(E);
}
static void page_map(GtkWidget *w, gpointer d)
{
    ex *E = d;
    int i;
    if (!expert_refresh()) return;   /* off: on_child sends the tab back to Try a setting; nothing is read */
    for (i = XP_CLK; i < XP_N; i++) if (E->page[i] == w) {
        fill(E, i);
        if (g_tlog) { fprintf(g_tlog, "page: %s read and drawn\n", xp_name[i]); fflush(g_tlog); }
    }
}
static void page_unmap(GtkWidget *w, gpointer d)
{
    ex *E = d;
    int i;
    for (i = XP_CLK; i < XP_N; i++) if (E->page[i] == w) tv_clear(E->tv[i]);
}

/* ------------------------------------------------------------------ the row and the stack */
static int is_xp(const char *n) { int i; for (i = 0; n && i < XP_N; i++) if (!strcmp(n, xp_name[i])) return i; return -1; }

static void row_sync(ex *E)
{
    const char *n = gtk_stack_get_visible_child_name(GTK_STACK(E->stack));
    int i, k = is_xp(n);
    E->sync = 1;
    for (i = 0; i < XP_N; i++) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(E->b[i]), i == k);
    E->sync = 0;
}

static void on_child(GObject *o, GParamSpec *ps, gpointer d)
{
    ex *E = d;
    const char *n = gtk_stack_get_visible_child_name(GTK_STACK(E->stack));
    (void)o; (void)ps;
    if (!n) return;
    if (is_xp(n) >= 0 && !expert_refresh()) {   /* off: the expert pages cannot be reached at all */
        gtk_stack_set_visible_child_name(GTK_STACK(E->stack), "tune");
        return;
    }
    if (strcmp(n, E->cur)) {
        snprintf(E->prev, sizeof E->prev, "%s", E->cur);
        snprintf(E->cur, sizeof E->cur, "%s", n);
    }
    row_sync(E);
}

static void on_row(GtkToggleButton *b, gpointer d)
{
    ex *E = d;
    int i;
    if (E->sync) return;
    for (i = 0; i < XP_N; i++) if (GTK_WIDGET(b) == E->b[i]) break;
    if (i == XP_N) return;
    if (!gtk_toggle_button_get_active(b)) { row_sync(E); return; }   /* the page shown now stays chosen */
    gtk_stack_set_visible_child_name(GTK_STACK(E->stack), xp_name[i]);
    row_sync(E);
}

static void show_rows(void)
{
    guint i;
    int on = gtune_expert_on();
    for (i = 0; g_ex && i < g_ex->len; i++) {
        ex *E = g_ptr_array_index(g_ex, i);
        gtk_widget_set_visible(E->row, on);
        if (!on && is_xp(gtk_stack_get_visible_child_name(GTK_STACK(E->stack))) >= 0)
            gtk_stack_set_visible_child_name(GTK_STACK(E->stack), "tune");
    }
    for (i = 0; g_tracked && i < g_tracked->len; i++) gtk_widget_set_visible(g_ptr_array_index(g_tracked, i), on);
}

void gtune_expert_track(GtkWidget *w)
{
    if (!g_tracked) g_tracked = g_ptr_array_new();
    g_ptr_array_add(g_tracked, w);
    gtk_widget_set_no_show_all(w, TRUE);
    gtk_widget_set_visible(w, gtune_expert_on());
    g_signal_connect_swapped(w, "destroy", G_CALLBACK(g_ptr_array_remove), g_tracked);
}

/* the stack (the tab) goes: its "destroy" handlers run before its pages are taken away, so every handler that holds E
   is disconnected first (the stack's page switch, the pages' map / unmap, the row's buttons) - nothing can call into E
   while the tab is taken apart. The row may be taken apart BEFORE the stack (it is packed first): SRS holds its own
   reference on the row and its three buttons (gtune_expert_new), so they are still valid objects here, and lets go of
   them now (3.0 phase 12 triple check: without it, a use-after-free at every close of the tab). E itself is freed now,
   or when its warning has ended */
static void on_destroy(GtkWidget *w, gpointer d)
{
    ex *E = d;
    int i;
    (void)w;
    if (E->dead) return;
    E->dead = 1;
    if (g_ex) g_ptr_array_remove(g_ex, E);
    g_signal_handlers_disconnect_by_data(E->stack, E);
    for (i = 0; i < XP_N; i++) {
        g_signal_handlers_disconnect_by_data(E->page[i], E);
        g_signal_handlers_disconnect_by_data(E->b[i], E);
        g_object_unref(E->b[i]);
        E->b[i] = NULL;
    }
    g_object_unref(E->row);
    E->row = NULL;
    if (g_tlog) { fprintf(g_tlog, "tab: its expert pages are gone\n"); fflush(g_tlog); }
    if (!E->pending) g_free(E);   /* else when its warning has ended */
}

static void stack_map(GtkWidget *w, gpointer d) { (void)w; (void)d; expert_refresh(); }

static GtkWidget *page_new(ex *E, int i)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *sw = gtk_scrolled_window_new(NULL, NULL), *tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 12);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 12);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 10);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_widget_set_vexpand(sw, TRUE);
    E->tv[i] = tv;
    if (i == XP_VRM) {
        GtkWidget *veil = gtk_label_new("The warning about this page comes first. The page is shown after you press OK in it.");
        gtk_widget_set_margin_top(veil, 40);
        gtk_style_context_add_class(gtk_widget_get_style_context(veil), "dim-label");
        gtk_box_pack_start(GTK_BOX(box), veil, FALSE, FALSE, 0);
        gtk_widget_show(veil);
        gtk_widget_show_all(sw);
        gtk_widget_set_no_show_all(sw, TRUE);   /* never shown by the tab's show_all: only after OK */
        gtk_widget_hide(sw);
        gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
        E->vrm_veil = veil;
        E->vrm_body = sw;
        g_signal_connect(box, "map", G_CALLBACK(vrm_map), E);
        g_signal_connect(box, "unmap", G_CALLBACK(vrm_unmap), E);
    } else {
        gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
        g_signal_connect(box, "map", G_CALLBACK(page_map), E);
        g_signal_connect(box, "unmap", G_CALLBACK(page_unmap), E);
    }
    E->page[i] = box;
    return box;
}

GtkWidget *gtune_expert_new(GtkWidget *stack)
{
    ex *E = g_new0(ex, 1);
    GtkWidget *l;
    int i;
    E->stack = stack;
    snprintf(E->cur, sizeof E->cur, "%s", gtk_stack_get_visible_child_name(GTK_STACK(stack)) ? gtk_stack_get_visible_child_name(GTK_STACK(stack)) : "tune");
    for (i = 0; i < XP_N; i++) gtk_stack_add_named(GTK_STACK(stack), page_new(E, i), xp_name[i]);   /* no title: no button on the first row */
    E->row = g_object_ref_sink(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6));   /* SRS's own reference (on_destroy) */
    gtk_widget_set_margin_start(E->row, 8);
    gtk_widget_set_margin_top(E->row, 2);
    gtk_widget_set_margin_bottom(E->row, 2);
    l = gtk_label_new("Expert pages (read only):");
    gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
    gtk_box_pack_start(GTK_BOX(E->row), l, FALSE, FALSE, 4);
    for (i = 0; i < XP_N; i++) {
        E->b[i] = g_object_ref_sink(gtk_toggle_button_new_with_label(xp_title[i]));   /* SRS's own reference (on_destroy) */
        gtk_widget_set_tooltip_text(E->b[i], xp_tip[i]);
        g_signal_connect(E->b[i], "toggled", G_CALLBACK(on_row), E);
        gtk_box_pack_start(GTK_BOX(E->row), E->b[i], FALSE, FALSE, 0);
    }
    gtk_widget_show_all(E->row);
    gtk_widget_set_no_show_all(E->row, TRUE);
    gtk_widget_set_visible(E->row, gtune_expert_on());
    g_signal_connect(stack, "notify::visible-child-name", G_CALLBACK(on_child), E);
    g_signal_connect(stack, "destroy", G_CALLBACK(on_destroy), E);
    g_signal_connect(stack, "map", G_CALLBACK(stack_map), E);   /* the tab comes on screen: read the setting again */
    watch_ini();
    if (!g_ex) g_ex = g_ptr_array_new();
    g_ptr_array_add(g_ex, E);
    script_start(E);
    return E->row;
}

/* the first row (the stack's own switcher) has a button for every page of the stack; the expert pages have no title, and
   their empty buttons must stay hidden - also through the tab's show_all */
void gtune_expert_switcher(GtkWidget *ss)
{
    GList *l = gtk_container_get_children(GTK_CONTAINER(ss)), *i;
    for (i = l; i; i = i->next) {
        GtkWidget *b = i->data, *c = GTK_IS_BIN(b) ? gtk_bin_get_child(GTK_BIN(b)) : NULL;
        if (!c || (GTK_IS_LABEL(c) && !*gtk_label_get_text(GTK_LABEL(c)))) { gtk_widget_hide(b); gtk_widget_set_no_show_all(b, TRUE); }
    }
    g_list_free(l);
    if (g_ex && g_ex->len) ((ex *)g_ptr_array_index(g_ex, g_ex->len - 1))->switcher = ss;
}

static void (*g_menu_hook)(const char *tool);
void gtune_expert_menu_hook(void (*fn)(const char *tool)) { g_menu_hook = fn; }

/* is E's tab the one its notebook shows now (or not in a notebook at all)? */
static int tab_current(ex *E)
{
    GtkWidget *w = E->stack, *p;
    while (w && (p = gtk_widget_get_parent(w)) && !GTK_IS_NOTEBOOK(p)) w = p;
    if (!w || !(p = gtk_widget_get_parent(w))) return 1;
    return gtk_notebook_get_nth_page(GTK_NOTEBOOK(p), gtk_notebook_get_current_page(GTK_NOTEBOOK(p))) == w;
}
int gtune_expert_go_in(GtkWidget *win, const char *page)
{
    ex *E = NULL, *any = NULL;
    guint i;
    if (!expert_refresh() || is_xp(page) < 0 || !g_ex || !g_ex->len) return -1;
    /* the SRS Burner tab the caller just raised: in that window, the tab its notebook shows (else that window's newest);
       without a window, the one on screen (else the newest) */
    for (i = g_ex->len; i-- > 0 && !E; ) {
        ex *x = g_ptr_array_index(g_ex, i);
        if (win && gtk_widget_get_toplevel(x->stack) != win) continue;
        if (!any) any = x;
        if (tab_current(x) && (win || gtk_widget_get_mapped(x->stack))) E = x;
    }
    if (!E) E = any;
    if (!E) return -1;
    gtk_stack_set_visible_child_name(GTK_STACK(E->stack), page);
    if (g_tlog) { guint k = 0; g_ptr_array_find(g_ex, E, &k); fprintf(g_tlog, "go: SRS Burner tab %u of %u to %s\n", k + 1, g_ex->len, page); fflush(g_tlog); }
    return 0;
}
int gtune_expert_go(const char *page) { return gtune_expert_go_in(NULL, page); }

/* ------------------------------------------------------------------ Options > Show expert GPU pages */
typedef struct { GtkWidget *d, *ok, *tick, *entry, *hint; } en_t;
static void en_check(GtkWidget *w, gpointer d)
{
    en_t *u = d;
    (void)w;
    gtk_widget_set_sensitive(u->ok, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->tick)) &&
                                    !strcmp(gtk_entry_get_text(GTK_ENTRY(u->entry)), BURNER_AGREEMENT_WORDS));
}

/* Enter in the I ACCEPT field: Show the expert pages when the tick and the words are right; otherwise it only says what
   is missing (it never cancels: Cancel is the dialog's default only for Enter elsewhere) */
static void en_activate(GtkEntry *e, gpointer d)
{
    en_t *u = d;
    (void)e;
    if (gtk_widget_is_sensitive(u->ok)) gtk_dialog_response(GTK_DIALOG(u->d), GTK_RESPONSE_OK);
    else {
        gtk_label_set_text(GTK_LABEL(u->hint), "Not yet: tick the box above and type " BURNER_AGREEMENT_WORDS " exactly (capital letters), "
                                               "then press Enter or Show the expert pages.");
        gtk_widget_show(u->hint);
        if (g_tlog) { fprintf(g_tlog, "enable: Enter in the field - not yet (nothing cancelled)\n"); fflush(g_tlog); }
    }
}

int gtune_expert_enable(GtkWindow *parent)
{
    GtkWidget *d, *dp, *ca, *sw, *box, *row, *cancel, *l;
    en_t u;
    const char *head, *t;
    char *mk;
    int i, ok;
    if (gtune_expert_on()) return 1;
    d = gtk_dialog_new_with_buttons(BE_EXPERT_TITLE, parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL);
    u.d = d;
    cancel = gtk_dialog_add_button(GTK_DIALOG(d), "_Cancel", GTK_RESPONSE_CANCEL);
    u.ok = gtk_dialog_add_button(GTK_DIALOG(d), "_Show the expert pages", GTK_RESPONSE_OK);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    gtk_widget_set_can_default(cancel, TRUE);
    gtk_widget_grab_default(cancel);
    gtk_window_set_default_size(GTK_WINDOW(d), 760, 700);
    ca = gtk_dialog_get_content_area(GTK_DIALOG(d));
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(sw, TRUE);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 14);
    mk = g_markup_printf_escaped("<span size=\"x-large\" weight=\"bold\" foreground=\"#c2560c\">%s</span>", BURNER_AGREEMENT_TITLE);
    gtk_box_pack_start(GTK_BOX(box), wlabel(mk, 1), FALSE, FALSE, 0);
    g_free(mk);
    for (i = 0; (t = gtune_agreement_par(i, &head)); i++) {
        mk = head[0] ? g_markup_printf_escaped("<b>%s</b> %s", head, t) : g_markup_printf_escaped("%s", t);
        l = wlabel(mk, 1);
        g_free(mk);
        gtk_widget_set_margin_top(l, 6);
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    }
    t = be_expert_par(&head);   /* the one more paragraph (design 4.9) */
    mk = g_markup_printf_escaped("<b>%s</b> %s", head, t);
    l = wlabel(mk, 1);
    g_free(mk);
    gtk_widget_set_margin_top(l, 6);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    u.tick = gtk_check_button_new_with_mnemonic("I have _read this and I accept the risk.");
    u.entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(u.entry), 12);
    gtk_entry_set_activates_default(GTK_ENTRY(u.entry), FALSE);   /* its own Enter: en_activate */
    gtk_widget_set_margin_top(u.tick, 10);
    gtk_box_pack_start(GTK_BOX(box), u.tick, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new("Type " BURNER_AGREEMENT_WORDS " to show the expert pages:"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), u.entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
    u.hint = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(u.hint), 0);
    gtk_label_set_line_wrap(GTK_LABEL(u.hint), TRUE);
    gtk_box_pack_start(GTK_BOX(box), u.hint, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(sw), box);
    gtk_box_pack_start(GTK_BOX(ca), sw, TRUE, TRUE, 0);
    g_signal_connect(u.tick, "toggled", G_CALLBACK(en_check), &u);
    g_signal_connect(u.entry, "changed", G_CALLBACK(en_check), &u);
    g_signal_connect(u.entry, "activate", G_CALLBACK(en_activate), &u);
    en_check(NULL, &u);
    gtk_widget_show_all(d);
    gtk_widget_hide(u.hint);
    g_dlg = d;
    dp = d;
    g_object_add_weak_pointer(G_OBJECT(d), (gpointer *)&dp);
    ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK;
    if (g_dlg == d) g_dlg = NULL;
    if (dp) { g_object_remove_weak_pointer(G_OBJECT(dp), (gpointer *)&dp); gtk_widget_destroy(dp); }   /* (gone: destroyed with its window) */
    if (ok && gtune_expert_set()) {
        GtkWidget *m = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
                                              "SRS could not write its settings file (SRSDEF.ini). The expert pages stay off.");
        gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
        ok = 0;
    }
    g_on = ok ? 1 : gtune_expert_get(NULL, 0) == BE_EXPERT_VERSION;
    show_rows();
    if (g_tlog) { fprintf(g_tlog, "enable: %s\n", g_on ? "on" : "off"); fflush(g_tlog); }
    return g_on;
}

void gtune_expert_disable(void)
{
    gtune_expert_withdraw();
    g_on = gtune_expert_get(NULL, 0) == BE_EXPERT_VERSION;
    show_rows();
}

/* ------------------------------------------------------------------ tests: the script */
static char **g_ts;
static int g_tl, g_tbusy;

static void tdump_w(GtkWidget *w, gpointer d)
{
    FILE *f = d;
    if (!gtk_widget_get_visible(w)) return;
    if (GTK_IS_CHECK_BUTTON(w)) { fprintf(f, "  tick: %s\n", gtk_button_get_label(GTK_BUTTON(w))); return; }
    if (GTK_IS_BUTTON(w)) { fprintf(f, "  button: %s\n", gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : "?"); return; }
    if (GTK_IS_ENTRY(w)) { fprintf(f, "  entry: '%s'\n", gtk_entry_get_text(GTK_ENTRY(w))); return; }
    if (GTK_IS_LABEL(w)) { const char *t = gtk_label_get_text(GTK_LABEL(w)); if (t && *t) fprintf(f, "  text: %s\n", t); return; }
    if (GTK_IS_IMAGE(w)) { fprintf(f, "  image: %d px\n", gtk_image_get_pixel_size(GTK_IMAGE(w))); return; }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), tdump_w, d);
}
static void count_buttons(GtkWidget *w, gpointer d)
{
    if (!gtk_widget_get_visible(w)) return;
    if (GTK_IS_BUTTON(w)) { (*(int *)d)++; return; }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), count_buttons, d);
}
static void nth_w(GtkWidget *w, gpointer d)
{
    void **a = d;
    if (a[2] || !gtk_widget_get_visible(w)) return;
    if (((gboolean (*)(GtkWidget *))a[0])(w)) { if ((*(int *)a[1])-- == 0) { a[2] = w; return; } }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), nth_w, d);
}
static gboolean is_entry(GtkWidget *w) { return GTK_IS_ENTRY(w); }
static gboolean is_tick(GtkWidget *w) { return GTK_IS_CHECK_BUTTON(w); }
static gboolean is_btn(GtkWidget *w) { return GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w); }
static GtkWidget *find_nth(GtkWidget *t, gboolean (*fn)(GtkWidget *), int n)
{
    void *a[3] = { (void *)fn, &n, NULL };
    gtk_container_forall(GTK_CONTAINER(t), nth_w, a);
    return a[2];
}
static void shot(GtkWidget *w, const char *path)
{
    GtkWidget *top = gtk_widget_get_toplevel(w);
    int wd, ht;
    cairo_surface_t *cs;
    cairo_t *cr;
    /* a layout still pending (the page the last step showed is only laid out by the next frame, which the script's next tick
       can beat) is done first: gtk_widget_draw on a widget whose size is not given out yet is a GTK CRITICAL (as gpu_tune_gui.c's shot) */
    if (gtk_widget_is_toplevel(top) && GTK_IS_CONTAINER(top)) gtk_container_check_resize(GTK_CONTAINER(top));
    wd = gtk_widget_get_allocated_width(w);
    ht = gtk_widget_get_allocated_height(w);
    if (wd <= 1 || ht <= 1) { fprintf(g_tlog, "shot: nothing to draw\n"); return; }
    cs = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, wd, ht);
    cr = cairo_create(cs);
    gtk_widget_draw(w, cr);
    cairo_destroy(cr);
    fprintf(g_tlog, cairo_surface_write_to_png(cs, path) == CAIRO_STATUS_SUCCESS ? "shot: %s\n" : "shot: failed %s\n", path);
    cairo_surface_destroy(cs);
}
static void tdump(ex *E)
{
    const char *n = gtk_stack_get_visible_child_name(GTK_STACK(E->stack));
    int i, k = is_xp(n);
    GtkWidget *t = gtk_widget_get_toplevel(E->stack);
    fprintf(g_tlog, "state:\n  visible: %s\n  expert-on: %d\n  row: %s\n", n ? n : "?", gtune_expert_on(), gtk_widget_get_visible(E->row) ? "shown" : "hidden");
    for (i = 0; i < XP_N; i++) fprintf(g_tlog, "  row-button %s: %s%s\n", xp_name[i], gtk_button_get_label(GTK_BUTTON(E->b[i])),
                                       gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(E->b[i])) ? " [chosen]" : "");
    if (E->switcher) {   /* the first row: the buttons shown */
        GList *l = gtk_container_get_children(GTK_CONTAINER(E->switcher)), *j;
        fprintf(g_tlog, "  first-row:");
        for (j = l; j; j = j->next) {
            GtkWidget *b = j->data, *c = GTK_IS_BIN(b) ? gtk_bin_get_child(GTK_BIN(b)) : NULL;
            if (gtk_widget_get_visible(b)) fprintf(g_tlog, " [%s]", c && GTK_IS_LABEL(c) ? gtk_label_get_text(GTK_LABEL(c)) : "");
        }
        fprintf(g_tlog, "\n");
        g_list_free(l);
    }
    {
        guint j;
        fprintf(g_tlog, "  tabs:");
        for (j = 0; g_ex && j < g_ex->len; j++) {
            ex *x = g_ptr_array_index(g_ex, j);
            fprintf(g_tlog, " [%u %s]", j + 1, gtk_stack_get_visible_child_name(GTK_STACK(x->stack)) ? gtk_stack_get_visible_child_name(GTK_STACK(x->stack)) : "?");
        }
        fprintf(g_tlog, "\n");
    }
    fprintf(g_tlog, "  vrm: mapped=%d body=%s veil=%s ack=%d pending=%d\n  warnings: %d\n  dialog: %s\n", gtk_widget_get_mapped(E->page[XP_VRM]),
            gtk_widget_get_visible(E->vrm_body) ? "shown" : "hidden", gtk_widget_get_visible(E->vrm_veil) ? "shown" : "hidden", E->ack, E->pending,
            g_warn_n, g_dlg ? gtk_window_get_title(GTK_WINDOW(g_dlg)) : "none");
    if (GTK_IS_WINDOW(t)) {
        int w = 0, h = 0, mn = 0, nat = 0;
        gtk_window_get_size(GTK_WINDOW(t), &w, &h);
        gtk_widget_get_preferred_width(t, &mn, &nat);
        fprintf(g_tlog, "window width: %d (smallest %d, natural %d)\n", w, mn, nat);
    }
    for (i = 0; i < XP_N; i++) {
        GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(E->tv[i]));
        GtkTextIter a, e;
        char *tx;
        gtk_text_buffer_get_bounds(b, &a, &e);
        tx = gtk_text_buffer_get_text(b, &a, &e, FALSE);
        fprintf(g_tlog, "  text %s: %zu bytes%s\n", xp_name[i], strlen(tx), i == k ? " (the page shown)" : "");
        if (i == k && *tx) fprintf(g_tlog, "text-begin %s\n%s\ntext-end\n", xp_name[i], tx);
        g_free(tx);
    }
    fprintf(g_tlog, "end state\n");
}
static void tdialog(void)
{
    int nb = 0, w = 0, h = 0;
    GtkWidget *def;
    if (!g_dlg) { fprintf(g_tlog, "dialog: none\n"); return; }
    gtk_container_forall(GTK_CONTAINER(gtk_dialog_get_action_area(GTK_DIALOG(g_dlg))), count_buttons, &nb);
    gtk_window_get_size(GTK_WINDOW(g_dlg), &w, &h);
    def = gtk_window_get_default_widget(GTK_WINDOW(g_dlg));
    fprintf(g_tlog, "dialog: %s\n  modal: %d\n  buttons: %d\n  default: %s\n  size: %d x %d\n", gtk_window_get_title(GTK_WINDOW(g_dlg)),
            gtk_window_get_modal(GTK_WINDOW(g_dlg)), nb, def && GTK_IS_BUTTON(def) ? gtk_button_get_label(GTK_BUTTON(def)) : "(none)", w, h);
    {
        GtkWidget *okb = gtk_dialog_get_widget_for_response(GTK_DIALOG(g_dlg), GTK_RESPONSE_OK), *fw = gtk_window_get_focus(GTK_WINDOW(g_dlg));
        GtkAllocation a;
        if (okb) {
            gtk_widget_get_allocation(okb, &a);
            fprintf(g_tlog, "  ok: %s, %s, can-default %d, focus %s, at %d,%d %dx%d (window %d x %d)\n", gtk_button_get_label(GTK_BUTTON(okb)),
                    gtk_widget_is_sensitive(okb) ? "can be pressed" : "greyed", gtk_widget_get_can_default(okb), fw == okb ? "on OK" : fw ? "elsewhere" : "none",
                    a.x, a.y, a.width, a.height, gtk_widget_get_allocated_width(g_dlg), gtk_widget_get_allocated_height(g_dlg));
        }
    }
    gtk_container_forall(GTK_CONTAINER(g_dlg), tdump_w, g_tlog);
    fprintf(g_tlog, "end dialog\n");
}
static gboolean idle_enable(gpointer d) { GtkWidget *t = gtk_widget_get_toplevel(((ex *)d)->stack); g_tbusy = 0; gtune_expert_enable(GTK_IS_WINDOW(t) ? GTK_WINDOW(t) : NULL); return G_SOURCE_REMOVE; }
static gboolean idle_click(gpointer b) { g_tbusy = 0; gtk_button_clicked(GTK_BUTTON(b)); return G_SOURCE_REMOVE; }

static gboolean script_tick(gpointer d)
{
    ex *E;
    char *l, cmd[32] = "", a1[300] = "", a2[300] = "";
    if (!g_ts) return G_SOURCE_CONTINUE;
    E = g_ex && g_ex->len ? g_ptr_array_index(g_ex, g_ex->len - 1) : NULL;   /* NULL: no SRS Burner tab now */
    (void)d;
    if (g_tbusy) return G_SOURCE_CONTINUE;
    if (!(l = g_ts[g_tl])) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); exit(0); }
    g_tl++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %299s %299[^\n]", cmd, a1, a2);
    if (!strcmp(cmd, "wait-dialog")) {   /* the next line runs once a dialog is up (at most 12 s) */
        static int tries;
        if (!g_dlg && tries++ < 40) { g_tl--; return G_SOURCE_CONTINUE; }
        fprintf(g_tlog, "wait-dialog: %s\n", g_dlg ? "up" : "none came");
        tries = 0;
        fflush(g_tlog);
        return G_SOURCE_CONTINUE;
    }
    if (!strcmp(cmd, "wait-ok")) {   /* the next line runs once the warning's OK can be pressed (at most 6 s); not a step of its own */
        static int tries;
        GtkWidget *b = g_dlg ? gtk_dialog_get_widget_for_response(GTK_DIALOG(g_dlg), GTK_RESPONSE_OK) : NULL;
        if (b && !gtk_widget_is_sensitive(b) && tries++ < 20) { g_tl--; return G_SOURCE_CONTINUE; }
        fprintf(g_tlog, "wait-ok: %s (%lld ms after the warning appeared)\n", b && gtk_widget_is_sensitive(b) ? "OK can be pressed" : "OK still greyed",
                (long long)((g_get_monotonic_time() - g_dlg_t0) / 1000));
        tries = 0;
        fflush(g_tlog);
        return G_SOURCE_CONTINUE;
    }
    if (!strcmp(cmd, "pause")) {   /* nothing for a1 ms; not a step of its own */
        static gint64 until;
        if (!until) until = g_get_monotonic_time() + (gint64)atoi(a1) * 1000;
        if (g_get_monotonic_time() < until) { g_tl--; return G_SOURCE_CONTINUE; }
        until = 0;
        return G_SOURCE_CONTINUE;
    }
    fprintf(g_tlog, "> %s\n", l);
    if (!E && strcmp(cmd, "menu-entry") && strcmp(cmd, "dialog") && strcmp(cmd, "press-ok") && strcmp(cmd, "quit") && strcmp(cmd, "menu-items") &&
        strcmp(cmd, "key") && strcmp(cmd, "withdraw-file")) {
        fprintf(g_tlog, "state: no SRS Burner tab\n");
        fflush(g_tlog);
        return G_SOURCE_CONTINUE;
    }
    if (!strcmp(cmd, "dump")) tdump(E);
    else if (!strcmp(cmd, "menu-entry")) {   /* the menu entry itself: the same function its "activate" calls (on_menu_tool) */
        char t[64];
        snprintf(t, sizeof t, "gputune-%s", a1);
        if (!g_menu_hook) fprintf(g_tlog, "menu-entry: no menu\n");
        else { g_menu_hook(t); fprintf(g_tlog, "menu-entry: activated %s\n", t); }
    } else if (!strcmp(cmd, "menu-items")) {   /* the menu entries shown only while the expert pages are on */
        guint i;
        int shown = 0;
        for (i = 0; g_tracked && i < g_tracked->len; i++) shown += gtk_widget_get_visible(g_ptr_array_index(g_tracked, i));
        fprintf(g_tlog, "menu-items: %u, %d shown\n", g_tracked ? g_tracked->len : 0, shown);
    } else if (!strcmp(cmd, "close-tab")) {   /* the tab closed (Ctrl+W does the same: its page destroyed) */
        GtkWidget *w = E->stack;
        while (w && !GTK_IS_NOTEBOOK(gtk_widget_get_parent(w))) w = gtk_widget_get_parent(w);
        if (!w) fprintf(g_tlog, "close-tab: no notebook\n"); else gtk_widget_destroy(w);
    }
    else if (!strcmp(cmd, "dialog")) tdialog();
    else if (!strcmp(cmd, "go")) gtk_stack_set_visible_child_name(GTK_STACK(E->stack), a1);      /* as any code (Find, --gui-open) would */
    else if (!strcmp(cmd, "row")) {                                                               /* a click on the second row */
        int i = is_xp(a1);
        if (i < 0) fprintf(g_tlog, "row: no page %s\n", a1);
        else if (!gtk_widget_is_visible(E->b[i])) fprintf(g_tlog, "row: hidden\n");
        else { g_tbusy = 1; g_idle_add(idle_click, E->b[i]); }
    } else if (!strcmp(cmd, "menu")) fprintf(g_tlog, "menu: %s\n", gtune_expert_go(a1) ? "refused (expert pages off)" : "went");   /* the menu entry's way in */
    else if (!strcmp(cmd, "tab-away") || !strcmp(cmd, "tab-back")) {   /* another tab of the window, and back */
        GtkWidget *w = E->stack, *pg = NULL;
        while (w && !GTK_IS_NOTEBOOK(gtk_widget_get_parent(w))) w = gtk_widget_get_parent(w);
        pg = w;
        if (!pg) fprintf(g_tlog, "%s: no notebook\n", cmd);
        else {
            GtkNotebook *nb = GTK_NOTEBOOK(gtk_widget_get_parent(pg));
            int me = gtk_notebook_page_num(nb, pg), n = gtk_notebook_get_n_pages(nb);
            if (!strcmp(cmd, "tab-back")) gtk_notebook_set_current_page(nb, me);
            else if (n < 2) fprintf(g_tlog, "tab-away: no other tab\n");
            else gtk_notebook_set_current_page(nb, me ? 0 : 1);
        }
    } else if (!strcmp(cmd, "tab-go")) {   /* 3.1.1: the tab whose name begins with the words after tab-go (the window's width with a long name in view) */
        GtkWidget *w = E->stack;
        while (w && !GTK_IS_NOTEBOOK(gtk_widget_get_parent(w))) w = gtk_widget_get_parent(w);
        if (!w) fprintf(g_tlog, "tab-go: no notebook\n");
        else {
            GtkNotebook *nb = GTK_NOTEBOOK(gtk_widget_get_parent(w));
            int j, n = gtk_notebook_get_n_pages(nb), at = -1;
            char want[620];
            snprintf(want, sizeof want, "%s%s%s", a1, *a2 ? " " : "", a2);
            for (j = 0; j < n && at < 0; j++) {
                GtkWidget *eb = gtk_notebook_get_tab_label(nb, gtk_notebook_get_nth_page(nb, j)), *bx = eb && GTK_IS_BIN(eb) ? gtk_bin_get_child(GTK_BIN(eb)) : NULL;
                GList *l = bx && GTK_IS_CONTAINER(bx) ? gtk_container_get_children(GTK_CONTAINER(bx)) : NULL;
                if (l && GTK_IS_LABEL(l->data) && g_str_has_prefix(gtk_label_get_text(GTK_LABEL(l->data)), want)) at = j;
                g_list_free(l);
            }
            if (at < 0) fprintf(g_tlog, "tab-go: no tab %s\n", want);
            else { gtk_notebook_set_current_page(nb, at); fprintf(g_tlog, "tab-go: %s\n", want); }
        }
    } else if (!strcmp(cmd, "hide-window") || !strcmp(cmd, "show-window")) {
        GtkWidget *t = gtk_widget_get_toplevel(E->stack);
        if (!strcmp(cmd, "hide-window")) gtk_widget_hide(t); else gtk_widget_show(t);
    } else if (!strcmp(cmd, "press-ok")) {   /* a click on OK (refused like a real click while it is greyed) */
        GtkWidget *b = g_dlg ? gtk_dialog_get_widget_for_response(GTK_DIALOG(g_dlg), GTK_RESPONSE_OK) : NULL;
        if (!b) fprintf(g_tlog, "press-ok: no OK button\n");
        else if (!gtk_widget_is_sensitive(b)) fprintf(g_tlog, "press-ok: OK is greyed (%lld ms after the warning appeared)\n", (long long)((g_get_monotonic_time() - g_dlg_t0) / 1000));
        else gtk_button_clicked(GTK_BUTTON(b));
    } else if (!strcmp(cmd, "key")) {   /* a key pressed on the dialog (Return, space, KP_Enter, Escape), as the keyboard sends it */
        guint kv = gdk_keyval_from_name(a1);
        if (!g_dlg || !gtk_widget_get_window(g_dlg) || kv == GDK_KEY_VoidSymbol) fprintf(g_tlog, "key: no dialog or no such key\n");
        else {
            GdkKeymapKey *kk = NULL;
            gint nk = 0, j;
            GdkDisplay *dsp = gtk_widget_get_display(g_dlg);
            gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(dsp), kv, &kk, &nk);
            for (j = 0; j < 2; j++) {
                GdkEvent *ev = gdk_event_new(j ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
                ev->key.window = g_object_ref(gtk_widget_get_window(g_dlg));
                ev->key.send_event = TRUE;
                ev->key.time = GDK_CURRENT_TIME;
                ev->key.keyval = kv;
                ev->key.hardware_keycode = nk ? (guint16)kk[0].keycode : 0;
                gdk_event_set_device(ev, gdk_seat_get_keyboard(gdk_display_get_default_seat(dsp)));
                gtk_main_do_event(ev);
                gdk_event_free(ev);
                if (!g_dlg) break;   /* the dialog went */
            }
            g_free(kk);
            fprintf(g_tlog, "key: %s sent - the dialog is %s\n", a1, g_dlg ? "still up" : "gone");
        }
    } else if (!strcmp(cmd, "dialog-focus")) {   /* the keyboard focus into the dialog's a1-th text field */
        GtkWidget *w = g_dlg ? find_nth(g_dlg, is_entry, atoi(a1)) : NULL;
        if (!w) fprintf(g_tlog, "dialog-focus: nothing\n"); else { gtk_widget_grab_focus(w); fprintf(g_tlog, "dialog-focus: the field has the focus\n"); }
    } else if (!strcmp(cmd, "destroy-window")) {   /* the main window goes away (as when it is closed) while a dialog may be up */
        GtkWidget *t = gtk_widget_get_toplevel(E->stack);
        fprintf(g_tlog, "destroy-window: the window goes\n");
        fflush(g_tlog);
        if (GTK_IS_WINDOW(t)) gtk_widget_destroy(t);
    } else if (!strcmp(cmd, "withdraw-file")) {   /* what "burner expert off" in a terminal does: only the file changes */
        fprintf(g_tlog, "withdraw-file: %s\n", gtune_expert_withdraw() ? "not written" : "SRSDEF.ini has no Expert GPU Pages now");
    } else if (!strcmp(cmd, "second-tab")) {   /* tests: a second set of expert pages, in a window of its own */
        GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL), *nb = gtk_notebook_new(), *pg = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *st = gtk_stack_new(), *r;
        gtk_stack_add_named(GTK_STACK(st), gtk_label_new("tune"), "tune");
        r = gtune_expert_new(st);
        gtk_box_pack_start(GTK_BOX(pg), r, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(pg), st, TRUE, TRUE, 0);
        gtk_notebook_append_page(GTK_NOTEBOOK(nb), pg, gtk_label_new("SRS Burner 2"));
        gtk_container_add(GTK_CONTAINER(win), nb);
        gtk_window_set_default_size(GTK_WINDOW(win), 600, 300);
        gtk_widget_show_all(win);
        fprintf(g_tlog, "second-tab: %u sets of expert pages\n", g_ex ? g_ex->len : 0);
    } else if (!strcmp(cmd, "escape")) { if (g_dlg) g_signal_emit_by_name(g_dlg, "close"); else fprintf(g_tlog, "escape: no dialog\n"); }
    else if (!strcmp(cmd, "close-dialog")) {   /* the window manager's close button */
        if (g_dlg) {
            GdkEvent *ev = gdk_event_new(GDK_DELETE);
            ev->any.window = g_object_ref(gtk_widget_get_window(g_dlg));
            ev->any.send_event = TRUE;
            gtk_main_do_event(ev);
            gdk_event_free(ev);
        } else fprintf(g_tlog, "close-dialog: no dialog\n");
    } else if (!strcmp(cmd, "enable")) { g_tbusy = 1; g_idle_add(idle_enable, E); }
    else if (!strcmp(cmd, "disable")) gtune_expert_disable();
    else if (!strcmp(cmd, "dialog-type") || !strcmp(cmd, "dialog-tick")) {
        GtkWidget *w = g_dlg ? find_nth(g_dlg, !strcmp(cmd, "dialog-type") ? is_entry : is_tick, atoi(a1)) : NULL;
        if (!w) fprintf(g_tlog, "%s: nothing\n", cmd);
        else if (GTK_IS_ENTRY(w)) gtk_entry_set_text(GTK_ENTRY(w), a2);
        else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)));
    } else if (!strcmp(cmd, "dialog-press")) {
        int i;
        GtkWidget *w = NULL;
        const char *want = l + strlen("dialog-press ");
        for (i = 0; g_dlg && (w = find_nth(g_dlg, is_btn, i)); i++) {
            char *t = g_strdup(gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : ""), *p, *q;
            int hit;
            for (p = q = t; *p; p++) if (*p != '_') *q++ = *p;
            *q = 0;
            hit = !strncmp(t, want, strlen(want));
            g_free(t);
            if (hit) break;
        }
        if (!w) fprintf(g_tlog, "dialog-press: no such button\n");
        else if (!gtk_widget_is_sensitive(w)) fprintf(g_tlog, "dialog-press: the button is greyed\n");
        else gtk_button_clicked(GTK_BUTTON(w));
    } else if (!strcmp(cmd, "shot")) shot(g_dlg ? g_dlg : gtk_widget_get_toplevel(E->stack), a1);
    else if (!strcmp(cmd, "quit")) { fprintf(g_tlog, "script: quit\n"); fflush(g_tlog); exit(0); }
    else fprintf(g_tlog, "script: unknown command %s\n", cmd);
    fflush(g_tlog);
    return G_SOURCE_CONTINUE;
}

static void script_start(ex *E)
{
    const char *s = getenv("SRS_TEST_EXPERT_SCRIPT"), *lg = getenv("SRS_TEST_EXPERT_LOG"), *t = getenv("SRS_TESTING");
    char *txt = NULL;
    (void)E;
    if (g_ts || !s || !lg || !t || strcmp(t, "1") || !be_root()[0]) return;   /* only in a test, on a made-up /sys (as be_root takes it) */
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_tlog = fopen(lg, "w"))) { g_free(txt); return; }
    g_ts = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(300, script_tick, NULL);
}
