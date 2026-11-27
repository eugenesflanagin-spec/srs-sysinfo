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
 *
 * Tests only (SRS_TESTING=1 with a made-up /sys, SRS_TEST_SYSFS_ROOT): SRS_TEST_EXPERT_SCRIPT=FILE drives the row, the
 * pages and the dialogs, SRS_TEST_EXPERT_LOG=FILE gets what they show (tests/burner-expert-gui-test.sh).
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
static FILE *g_tlog;
static void script_start(ex *E);

int gtune_expert_on(void)
{
    if (g_on < 0) g_on = gtune_expert_get(NULL, 0) == BE_EXPERT_VERSION;
    return g_on;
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
    gtk_text_buffer_insert_with_tags(g->b, &g->end, s, -1, t, NULL);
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

/* GTK_RESPONSE_OK only when OK was pressed */
static int warn_run(ex *E)
{
    GtkWidget *top = gtk_widget_get_toplevel(E->stack), *d, *ca, *hb, *icon, *vb, *sw, *pb, *ok, *l;
    const char *h, *t;
    char *mk;
    int i, r;
    d = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(d), BE_WARN_TITLE);
    if (GTK_IS_WINDOW(top)) gtk_window_set_transient_for(GTK_WINDOW(d), GTK_WINDOW(top));
    gtk_window_set_modal(GTK_WINDOW(d), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(d), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(d), 860, 700);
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
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 420);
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
    ok = gtk_dialog_add_button(GTK_DIALOG(d), "_OK", GTK_RESPONSE_OK);   /* the ONLY button */
    gtk_widget_set_size_request(ok, 140, -1);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_widget_show_all(d);
    gtk_widget_grab_focus(ok);
    g_warn_n++;
    if (g_tlog) { fprintf(g_tlog, "warning: shown (%d)\n", g_warn_n); fflush(g_tlog); }
    g_dlg = d;
    r = gtk_dialog_run(GTK_DIALOG(d));
    if (g_dlg == d) g_dlg = NULL;
    if (r != GTK_RESPONSE_NONE) gtk_widget_destroy(d);   /* (NONE: it was destroyed with its window already) */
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
    if (r == GTK_RESPONSE_OK && gtk_widget_get_mapped(E->page[XP_VRM])) {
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
    for (i = XP_CLK; i < XP_N; i++) if (E->page[i] == w) fill(E, i);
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
    if (is_xp(n) >= 0 && !gtune_expert_on()) {   /* off: the expert pages cannot be reached at all */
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
   while the tab is taken apart. E itself is freed now, or when its warning has ended */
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
    }
    if (g_tlog) { fprintf(g_tlog, "tab: its expert pages are gone\n"); fflush(g_tlog); }
    if (!E->pending) g_free(E);   /* else when its warning has ended */
}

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
    E->row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(E->row, 8);
    gtk_widget_set_margin_top(E->row, 2);
    gtk_widget_set_margin_bottom(E->row, 2);
    l = gtk_label_new("Expert pages (read only):");
    gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
    gtk_box_pack_start(GTK_BOX(E->row), l, FALSE, FALSE, 4);
    for (i = 0; i < XP_N; i++) {
        E->b[i] = gtk_toggle_button_new_with_label(xp_title[i]);
        gtk_widget_set_tooltip_text(E->b[i], xp_tip[i]);
        g_signal_connect(E->b[i], "toggled", G_CALLBACK(on_row), E);
        gtk_box_pack_start(GTK_BOX(E->row), E->b[i], FALSE, FALSE, 0);
    }
    gtk_widget_show_all(E->row);
    gtk_widget_set_no_show_all(E->row, TRUE);
    gtk_widget_set_visible(E->row, gtune_expert_on());
    g_signal_connect(stack, "notify::visible-child-name", G_CALLBACK(on_child), E);
    g_signal_connect(stack, "destroy", G_CALLBACK(on_destroy), E);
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

int gtune_expert_go(const char *page)
{
    ex *E;
    if (!gtune_expert_on() || is_xp(page) < 0 || !g_ex || !g_ex->len) return -1;
    E = g_ptr_array_index(g_ex, g_ex->len - 1);   /* the newest SRS Burner tab */
    gtk_stack_set_visible_child_name(GTK_STACK(E->stack), page);
    return 0;
}

/* ------------------------------------------------------------------ Options > Show expert GPU pages */
typedef struct { GtkWidget *ok, *tick, *entry; } en_t;
static void en_check(GtkWidget *w, gpointer d)
{
    en_t *u = d;
    (void)w;
    gtk_widget_set_sensitive(u->ok, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->tick)) &&
                                    !strcmp(gtk_entry_get_text(GTK_ENTRY(u->entry)), BURNER_AGREEMENT_WORDS));
}

int gtune_expert_enable(GtkWindow *parent)
{
    GtkWidget *d, *ca, *sw, *box, *row, *cancel, *l;
    en_t u;
    const char *head, *t;
    char *mk;
    int i, ok;
    if (gtune_expert_on()) return 1;
    d = gtk_dialog_new_with_buttons(BE_EXPERT_TITLE, parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL);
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
    gtk_entry_set_activates_default(GTK_ENTRY(u.entry), TRUE);
    gtk_widget_set_margin_top(u.tick, 10);
    gtk_box_pack_start(GTK_BOX(box), u.tick, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new("Type " BURNER_AGREEMENT_WORDS " to show the expert pages:"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), u.entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
    gtk_container_add(GTK_CONTAINER(sw), box);
    gtk_box_pack_start(GTK_BOX(ca), sw, TRUE, TRUE, 0);
    g_signal_connect(u.tick, "toggled", G_CALLBACK(en_check), &u);
    g_signal_connect(u.entry, "changed", G_CALLBACK(en_check), &u);
    en_check(NULL, &u);
    gtk_widget_show_all(d);
    g_dlg = d;
    ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK;
    if (g_dlg == d) g_dlg = NULL;
    gtk_widget_destroy(d);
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
    int wd = gtk_widget_get_allocated_width(w), ht = gtk_widget_get_allocated_height(w);
    cairo_surface_t *cs;
    cairo_t *cr;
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
    fprintf(g_tlog, "> %s\n", l);
    if (!E && strcmp(cmd, "menu-entry") && strcmp(cmd, "dialog") && strcmp(cmd, "press-ok") && strcmp(cmd, "quit") && strcmp(cmd, "menu-items")) {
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
    } else if (!strcmp(cmd, "hide-window") || !strcmp(cmd, "show-window")) {
        GtkWidget *t = gtk_widget_get_toplevel(E->stack);
        if (!strcmp(cmd, "hide-window")) gtk_widget_hide(t); else gtk_widget_show(t);
    } else if (!strcmp(cmd, "press-ok")) {
        GtkWidget *b = g_dlg ? gtk_dialog_get_widget_for_response(GTK_DIALOG(g_dlg), GTK_RESPONSE_OK) : NULL;
        if (!b) fprintf(g_tlog, "press-ok: no OK button\n"); else gtk_button_clicked(GTK_BUTTON(b));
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
    if (g_ts || !s || !lg || !t || strcmp(t, "1") || !getenv("SRS_TEST_SYSFS_ROOT")) return;   /* only in a test, on a made-up /sys */
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_tlog = fopen(lg, "w"))) { g_free(txt); return; }
    g_ts = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(300, script_tick, NULL);
}
