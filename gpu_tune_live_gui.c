/* gpu_tune_live_gui.c - the SRS Burner tab's live strip (SRS 3.0, design 4.2 "Now: 3105 MHz 958 mV 78 C hotspot 331 W
 * 1840 RPM limited by: power"), under every page of the tab, and its fold: the voltage / clock chart (live samples,
 * compared with a sample set kept earlier), Keep these samples as..., Export CSV....
 *
 * READ ONLY: it reads the card's files once a second while the tab is on screen (burner_live.c: never a card that is
 * asleep - it is not woken), never asks SRS's GPU service to change anything, and writes only the user's own new files
 * (a CSV the user names, a sample set under ~/.local/share/srs/burner-samples). The reads are a few small sysfs files:
 * they do not hold up the window (the tuning session's heartbeat runs on the same loop).
 * 3.0 phase 10 triple check: only the selected card is read, and only its sensors (no OverDrive table, no other card).
 * Every sensor read keeps an awake card from sleeping for its autosuspend delay, so a card that may sleep (power
 * control "auto", no screen on it - the Big Top's rule) is read only every autosuspend delay + 1 s, and the strip says
 * "paused so the card can sleep" in between; once it sleeps it is not read at all. Nothing is read while the tab is not
 * on screen or the window is minimised (where the desktop says so: X11 does; Wayland does not tell a program).
 *
 * The chart: one dot per sample, the core clock (MHz, across) against the GPU voltage (mV, up), the samples of this
 * window in blue and a kept set in orange. On AMD cards the driver shows no voltage / clock curve, so the chart is the
 * card's own behaviour under whatever load it had: compare two sets taken under the same load (for example before and
 * after an undervolt).
 *
 * A card that cannot be read for a moment (a GPU reset, a re-enumeration) is said so and read again on the next ticks,
 * at the same pace; the strip does not give it up (RTM review L61).
 *
 * Tests (tests/burner-comfort-gui-test.sh): SRS_TEST_LIVE_SCRIPT=FILE drives it and SRS_TEST_LIVE_LOG=FILE gets what it
 * shows; only with SRS_TESTING=1 and a made-up /sys (an absolute SRS_TEST_SYSFS_ROOT: gpu_tune_gui_dlg.h).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "gpu_tune_gui.h"
#include "burner_live.h"
#include "gpu_tune.h"
#include "gpu_tune_gui_dlg.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    GtkWidget *box, *now, *fold, *chart, *cmp, *b_keep, *b_csv, *note;
    char pci[16];
    bl_sample *s;                   /* the samples of this window (a ring of BL_MAXS) */
    int ns, head;
    bl_set *set;                    /* the kept set shown beside them (NULL = none) */
    char set_name[BL_SET_NAME + 1];
    guint timer;
    struct timespec t0;
    int filling, dead;
    int hold;                       /* dialogs running now: the strip's memory is kept until they are closed (M7 / M14) */
    int unread;                     /* the card at pci could not be read the last time (L61: tried again, not given up) */
    long long last_ms;              /* when the card was last read (monotonic ms; 0 = not yet) */
    int gap_ms;                     /* > 0: the card may sleep, readings this far apart (bl_sleep_gap_ms) */
} lgui;

static FILE *g_llog;
static char **g_lscript;
static int g_lline, g_lclick, g_lwait;
static GtkWidget *g_ldlg;           /* (tests) the dialog that is open now */

static const char *samples_dir(char *b, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME");
    if (x && x[0] == '/') snprintf(b, n, "%s/srs/burner-samples", x);
    else snprintf(b, n, "%s/.local/share/srs/burner-samples", g_get_home_dir());
    return b;
}

static const bl_sample *sample_at(const lgui *L, int i)   /* 0 = the oldest kept */
{
    int k = L->ns < BL_MAXS ? i : (L->head + i) % BL_MAXS;
    return &L->s[k];
}

static void now_text(lgui *L, const bl_sample *s)
{
    char t[600];
    size_t o = 0;
#define ADD(...) do { if (o < sizeof t) o += (size_t)snprintf(t + o, sizeof t - o, __VA_ARGS__); } while (0)
    if (!L->pci[0]) ADD("Now: no graphics card");
    else if (L->unread) ADD("Now: the card cannot be read at the moment (PCI %s) - SRS tries again", L->pci);
    else if (s->asleep) ADD("Now: the card is asleep (powered down to save energy) - not read, not woken");
    else if (L->gap_ms && s->t_s < 0) ADD("Now: paused so the card can sleep (no screen on it): read once every %.0f s", L->gap_ms / 1000.0);
    else {
        ADD("Now:");
        if (s->clock_mhz >= 0) ADD("  %.0f MHz", s->clock_mhz);
        if (s->vddgfx_mv >= 0) ADD("  %.0f mV", s->vddgfx_mv);
        if (s->junction_c >= 0) ADD("  %.0f C hotspot", s->junction_c); else if (s->edge_c >= 0) ADD("  %.0f C edge", s->edge_c);
        if (s->mem_c >= 0) ADD("  %.0f C memory", s->mem_c);
        if (s->power_w >= 0) ADD("  %.0f W", s->power_w);
        if (s->fan_rpm >= 0) ADD("  %.0f RPM", s->fan_rpm);
        if (s->fan_pct >= 0) ADD("  fan %d %%", s->fan_pct);
        ADD("   limited by: %s", s->limited);
    }
#undef ADD
    gtk_label_set_text(GTK_LABEL(L->now), t);
    if (L->pci[0] && L->unread) {   /* (L61) */
        gtk_widget_set_tooltip_text(L->now, "SRS reads the card at this PCI address again every second. A card that comes back at a different "
                                            "address (on a PC with several cards): close the SRS Burner tab and open it again.");
        return;
    }
    gtk_widget_set_tooltip_text(L->now, s->reasons[0] ? s->reasons : "\"Limited by\" is what the card's firmware says holds it back now (its gpu_metrics): "
                                                                     "power, current, temperature, other, nothing - or not reported. Read only.");
}

static void take(lgui *L)
{
    bl_sample s;
    struct timespec n;
    long long now_ms;
    if (!L->pci[0]) { memset(&s, 0, sizeof s); now_text(L, &s); return; }
    clock_gettime(CLOCK_MONOTONIC, &n);
    now_ms = (long long)n.tv_sec * 1000 + n.tv_nsec / 1000000;
    L->gap_ms = bl_sleep_gap_ms(gtune_test_root(), L->pci);
    if (L->gap_ms && L->last_ms && now_ms - L->last_ms < L->gap_ms) {   /* let a card that may sleep fall asleep */
        if (!L->ns || strncmp(gtk_label_get_text(GTK_LABEL(L->now)), "Now: paused", 11)) {
            memset(&s, 0, sizeof s);
            s.t_s = -1;
            now_text(L, &s);
        }
        return;
    }
    L->last_ms = now_ms;
    s.t_s = (double)(n.tv_sec - L->t0.tv_sec) + (n.tv_nsec - L->t0.tv_nsec) / 1e9;
    if (bl_read(gtune_test_root(), L->pci, &s)) {   /* (L61: the card is kept and read again on the next ticks) */
        L->unread = 1;
        memset(&s, 0, sizeof s);
        now_text(L, &s);
        return;
    }
    L->unread = 0;
    now_text(L, &s);
    if (s.asleep) return;
    if (L->ns < BL_MAXS) L->s[L->ns++] = s;
    else { L->s[L->head] = s; L->head = (L->head + 1) % BL_MAXS; }
    if (gtk_expander_get_expanded(GTK_EXPANDER(L->fold))) gtk_widget_queue_draw(L->chart);
}

/* is the strip off screen: its tab not shown, the window hidden or minimised (GDK says so on X11; on Wayland a program is
   not told that it is minimised) */
static int off_screen(const lgui *L)
{
    GtkWidget *t = gtk_widget_get_toplevel(L->box);
    GdkWindow *gw;
    if (!gtk_widget_get_mapped(L->box) || !gtk_widget_is_visible(L->box)) return 1;
    if (GTK_IS_WINDOW(t) && (gw = gtk_widget_get_window(t)) && (gdk_window_get_state(gw) & (GDK_WINDOW_STATE_ICONIFIED | GDK_WINDOW_STATE_WITHDRAWN))) return 1;
    return 0;
}

static gboolean tick(gpointer d)
{
    lgui *L = d;
    if (L->dead) return G_SOURCE_REMOVE;
    if (off_screen(L)) return G_SOURCE_CONTINUE;   /* only while the tab is on screen */
    take(L);
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ the chart */
static gboolean draw(GtkWidget *w, cairo_t *cr, gpointer d)
{
    lgui *L = d;
    int W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w), i, n = 0;
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    const double ml = 60, mr = 16, mt = 14, mb = 34;
    GtkStyleContext *sc = gtk_widget_get_style_context(w);
    GdkRGBA fg;
    char t[80];
    gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &fg);
    for (i = 0; i < L->ns; i++) {
        const bl_sample *s = sample_at(L, i);
        if (s->clock_mhz <= 0 || s->vddgfx_mv <= 0) continue;
        if (s->clock_mhz < x0) x0 = s->clock_mhz;
        if (s->clock_mhz > x1) x1 = s->clock_mhz;
        if (s->vddgfx_mv < y0) y0 = s->vddgfx_mv;
        if (s->vddgfx_mv > y1) y1 = s->vddgfx_mv;
        n++;
    }
    for (i = 0; L->set && i < L->set->n; i++) {
        if (L->set->mhz[i] < x0) x0 = L->set->mhz[i];
        if (L->set->mhz[i] > x1) x1 = L->set->mhz[i];
        if (L->set->mv[i] < y0) y0 = L->set->mv[i];
        if (L->set->mv[i] > y1) y1 = L->set->mv[i];
        n++;
    }
    cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, 0.8);
    cairo_set_line_width(cr, 1);
    cairo_move_to(cr, ml, mt); cairo_line_to(cr, ml, H - mb); cairo_line_to(cr, W - mr, H - mb); cairo_stroke(cr);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11);
    if (!n) {
        cairo_move_to(cr, ml + 10, H / 2.0);
        cairo_show_text(cr, "No samples yet (the card's clock and voltage, once a second while this tab is open).");
        return FALSE;
    }
    if (x1 - x0 < 50) { x0 -= 25; x1 += 25; }
    if (y1 - y0 < 20) { y0 -= 10; y1 += 10; }
    snprintf(t, sizeof t, "%.0f", x0); cairo_move_to(cr, ml, H - mb + 14); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.0f MHz (core clock)", x1); cairo_move_to(cr, W - mr - 130, H - mb + 14); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.0f", y1); cairo_move_to(cr, 4, mt + 10); cairo_show_text(cr, t);
    snprintf(t, sizeof t, "%.0f mV", y0); cairo_move_to(cr, 4, H - mb); cairo_show_text(cr, t);
    cairo_move_to(cr, ml, H - 6);
    cairo_show_text(cr, L->set ? "blue: this window's samples   orange: the kept set" : "blue: this window's samples (voltage against clock)");
#define PX(v) (ml + ((v) - x0) / (x1 - x0) * (W - ml - mr))
#define PY(v) (H - mb - ((v) - y0) / (y1 - y0) * (H - mt - mb))
    cairo_set_source_rgba(cr, 0.2, 0.45, 0.9, 0.85);
    for (i = 0; i < L->ns; i++) {
        const bl_sample *s = sample_at(L, i);
        if (s->clock_mhz <= 0 || s->vddgfx_mv <= 0) continue;
        cairo_arc(cr, PX(s->clock_mhz), PY(s->vddgfx_mv), 2.2, 0, 2 * M_PI);
        cairo_fill(cr);
    }
    if (L->set) {   /* the kept set on top: where it holds the same samples as this window, it is still seen */
        cairo_set_source_rgba(cr, 0.95, 0.55, 0.1, 0.9);
        for (i = 0; i < L->set->n; i++) { cairo_arc(cr, PX(L->set->mhz[i]), PY(L->set->mv[i]), 2.6, 0, 2 * M_PI); cairo_fill(cr); }
    }
#undef PX
#undef PY
    return FALSE;
}

/* ------------------------------------------------------------------ keep, compare, export */
static void sets_fill(lgui *L)
{
    char dir[600], names[64][BL_SET_NAME + 1];
    int n, i;
    L->filling = 1;
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(L->cmp));
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(L->cmp), "(none)");
    n = bl_set_list(samples_dir(dir, sizeof dir), names, 64);
    for (i = 0; i < n; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(L->cmp), names[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(L->cmp), 0);
    for (i = 0; i < n; i++) if (L->set && !strcmp(names[i], L->set_name)) gtk_combo_box_set_active(GTK_COMBO_BOX(L->cmp), i + 1);
    L->filling = 0;
}

static void say(lgui *L, const char *t)
{
    gtk_label_set_text(GTK_LABEL(L->note), t);
    if (g_llog) { fprintf(g_llog, "note: %s\n", t); fflush(g_llog); }
}

static void compare_name(lgui *L, const char *name)
{
    char dir[600], path[700], why[400];
    g_free(L->set);
    L->set = NULL;
    L->set_name[0] = 0;
    if (name && strcmp(name, "(none)") && bl_name_ok(name)) {
        L->set = g_new0(bl_set, 1);
        snprintf(path, sizeof path, "%s/%s.csv", samples_dir(dir, sizeof dir), name);
        if (bl_set_load(path, L->set, why, sizeof why)) { say(L, why); g_free(L->set); L->set = NULL; }
        else {
            char *t = g_strdup_printf("Shown beside the live samples: \"%s\" (%d samples).", name, L->set->n);
            snprintf(L->set_name, sizeof L->set_name, "%s", name);
            say(L, t);
            g_free(t);
        }
    }
    gtk_widget_queue_draw(L->chart);
}

static void on_cmp(GtkComboBox *c, gpointer d)
{
    lgui *L = d;
    char *t;
    if (L->filling) return;
    t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(c));
    compare_name(L, t);
    g_free(t);
}

static void keep_as(lgui *L, const char *name)
{
    char dir[600], path[700], why[400], *t;
    bl_sample *v = g_new(bl_sample, L->ns > 0 ? L->ns : 1);
    int i;
    for (i = 0; i < L->ns; i++) v[i] = *sample_at(L, i);
    if (bl_set_save(samples_dir(dir, sizeof dir), name, v, L->ns, path, sizeof path, why, sizeof why)) t = g_strdup_printf("Not kept: %s.", why);
    else t = g_strdup_printf("Kept %d samples as \"%s\" (%s).", L->ns, name, path);
    g_free(v);
    say(L, t);
    g_free(t);
    sets_fill(L);
}

static GtkWindow *top(lgui *L) { GtkWidget *t = gtk_widget_get_toplevel(L->box); return GTK_IS_WINDOW(t) ? GTK_WINDOW(t) : NULL; }

static void on_keep(GtkButton *b, gpointer d)
{
    lgui *L = d;
    GtkWidget *dl = gtk_dialog_new_with_buttons("Keep these samples", top(L), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, "_Cancel",
                                                GTK_RESPONSE_CANCEL, "_Keep", GTK_RESPONSE_OK, NULL);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6), *e = gtk_entry_new(), *l;
    char name[64];
    time_t now = time(NULL);
    struct tm tm;
    (void)b;
    localtime_r(&now, &tm);
    strftime(name, sizeof name, "samples %Y-%m-%d %H.%M", &tm);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    l = gtk_label_new("A name for this set (letters, digits, spaces and - _ . + ( )). It is kept as a file of your own, so the chart can show it "
                      "beside later samples - for example before and after an undervolt, under the same load. Nothing is sent to the card.");
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 70);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    gtk_entry_set_text(GTK_ENTRY(e), name);
    gtk_entry_set_max_length(GTK_ENTRY(e), BL_SET_NAME);
    gtk_box_pack_start(GTK_BOX(box), e, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dl))), box, TRUE, TRUE, 0);
    gtk_dialog_set_default_response(GTK_DIALOG(dl), GTK_RESPONSE_CANCEL);
    if (gtd_run(&dl, &L->hold, &g_ldlg) == GTK_RESPONSE_OK && !L->dead) {   /* (M7 / M14: gone with its window = Cancel) */
        char *n = g_strdup(gtk_entry_get_text(GTK_ENTRY(e)));
        gtd_end(&dl);
        keep_as(L, n);
        g_free(n);
        return;
    }
    gtd_end(&dl);
    if (L->dead && g_llog) { fprintf(g_llog, "keep: closed with the window, nothing kept\n"); fflush(g_llog); }
}

static void export_to(lgui *L, const char *path)
{
    FILE *f = bl_create(path);
    char *t;
    int i;
    if (!f) t = g_strdup_printf("Not exported: %s cannot be made (%s; an existing file is never written over).", path, strerror(errno));
    else {
        bl_csv_header(f);
        for (i = 0; i < L->ns; i++) bl_csv_row(f, sample_at(L, i));
        if (fclose(f)) t = g_strdup_printf("Not exported: %s could not be written whole.", path);
        else t = g_strdup_printf("Exported %d samples to %s.", L->ns, path);
    }
    say(L, t);
    g_free(t);
}

static void on_csv(GtkButton *b, gpointer d)
{
    lgui *L = d;
    GtkWidget *dl = gtk_file_chooser_dialog_new("Export the live values as CSV", top(L), GTK_FILE_CHOOSER_ACTION_SAVE, "_Cancel", GTK_RESPONSE_CANCEL,
                                                "_Export", GTK_RESPONSE_ACCEPT, NULL);
    char name[80];
    time_t now = time(NULL);
    struct tm tm;
    (void)b;
    localtime_r(&now, &tm);
    strftime(name, sizeof name, "srs-live-%Y%m%d-%H%M%S.csv", &tm);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dl), name);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dl), g_get_home_dir());
    gtk_window_set_modal(GTK_WINDOW(dl), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dl), TRUE);   /* (M7 / M14: it goes with its window, and so it answers Cancel) */
    if (gtd_run(&dl, &L->hold, &g_ldlg) == GTK_RESPONSE_ACCEPT && !L->dead) {
        char *p = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dl));
        gtd_end(&dl);
        if (p) export_to(L, p);
        g_free(p);
        return;
    }
    gtd_end(&dl);
    if (L->dead && g_llog) { fprintf(g_llog, "csv: closed with the window, nothing exported\n"); fflush(g_llog); }
}

/* ------------------------------------------------------------------ tests */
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
    if (wd <= 1 || ht <= 1) { fprintf(g_llog, "shot: nothing to draw\n"); return; }
    cs = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, wd, ht);
    cr = cairo_create(cs);
    gtk_widget_draw(w, cr);
    cairo_destroy(cr);
    fprintf(g_llog, cairo_surface_write_to_png(cs, path) == CAIRO_STATUS_SUCCESS ? "shot: %s\n" : "shot: failed %s\n", path);
    cairo_surface_destroy(cs);
}

static void on_map(GtkWidget *w, gpointer d)
{
    lgui *L = d;
    (void)w;
    if (!L->dead && !L->ns && !L->last_ms) take(L);
}

static gboolean show_again(gpointer t) { gtk_widget_show(t); return G_SOURCE_REMOVE; }
static gboolean idle_click(gpointer b) { g_lclick = 0; gtk_button_clicked(GTK_BUTTON(b)); return G_SOURCE_REMOVE; }

static gboolean script_tick(gpointer d)
{
    lgui *L = d;
    char *l, cmd[32] = "", a1[300] = "";
    if (!g_lscript || L->dead) return G_SOURCE_REMOVE;
    if (!gtk_widget_get_mapped(L->box) || g_lclick) return G_SOURCE_CONTINUE;
    if (g_lwait && !g_ldlg && ++g_lwait < 100) return G_SOURCE_CONTINUE;   /* wait-dialog: a dialog is up (30 s at most) */
    g_lwait = 0;
    if (!(l = g_lscript[g_lline])) { fprintf(g_llog, "script: end\n"); fflush(g_llog); exit(0); }
    if (!strncmp(l, "wait-file ", 10) && access(l + 10, F_OK)) return G_SOURCE_CONTINUE;   /* the test made a change of its own yet? */
    g_lline++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %299[^\n]", cmd, a1);
    fprintf(g_llog, "> %s\n", l);
    if (!strcmp(cmd, "dump")) {
        GtkWidget *t = gtk_widget_get_toplevel(L->box);
        int w = 0, h = 0, mn = 0, nat = 0;
        if (GTK_IS_WINDOW(t)) { gtk_window_get_size(GTK_WINDOW(t), &w, &h); gtk_widget_get_preferred_width(t, &mn, &nat); }
        fprintf(g_llog, "now: %s\nsamples: %d\nfold: %s\ncompare: %s\nwindow width: %d (smallest %d, natural %d)\n", gtk_label_get_text(GTK_LABEL(L->now)), L->ns,
                gtk_expander_get_expanded(GTK_EXPANDER(L->fold)) ? "open" : "closed", L->set ? L->set_name : "(none)", w, mn, nat);

    } else if (!strcmp(cmd, "sample")) take(L);   /* one sample now (the timer takes one a second too) */
    else if (!strcmp(cmd, "open")) gtk_expander_set_expanded(GTK_EXPANDER(L->fold), TRUE);
    else if (!strcmp(cmd, "keep")) keep_as(L, a1);
    else if (!strcmp(cmd, "compare")) { compare_name(L, a1); sets_fill(L); }
    else if (!strcmp(cmd, "export")) export_to(L, a1);
    else if (!strcmp(cmd, "show-tab")) {   /* a1 = the SRS Burner tab's page name (tune, search, ...) */
        GtkWidget *p = gtk_widget_get_parent(L->box);
        GList *k = p && GTK_IS_CONTAINER(p) ? gtk_container_get_children(GTK_CONTAINER(p)) : NULL, *it;
        for (it = k; it; it = it->next) if (GTK_IS_STACK(it->data)) {
            GtkWidget *c = gtk_stack_get_child_by_name(GTK_STACK(it->data), a1);
            if (c) gtk_stack_set_visible_child(GTK_STACK(it->data), c);
        }
        g_list_free(k);
    }
    else if (!strcmp(cmd, "hide-for")) {   /* (3.0 phase 10 triple check) the window hidden for a1 ms: nothing is read meanwhile */
        GtkWidget *t = gtk_widget_get_toplevel(L->box);
        fprintf(g_llog, "samples before: %d\n", L->ns);
        gtk_widget_hide(t);
        g_timeout_add((guint)atoi(a1), show_again, t);
    }
    else if (!strcmp(cmd, "click")) {   /* (M7 / M14) keep | csv: the button, from its own source (its dialog runs while the script goes on) */
        GtkWidget *b = !strcmp(a1, "keep") ? L->b_keep : !strcmp(a1, "csv") ? L->b_csv : NULL;
        if (!b) fprintf(g_llog, "click: no button %s\n", a1);
        else { g_lclick = 1; g_idle_add(idle_click, b); }
    }
    else if (!strcmp(cmd, "wait-dialog")) g_lwait = 1;
    else if (!strcmp(cmd, "wait-file")) fprintf(g_llog, "wait-file: there\n");
    else if (!strcmp(cmd, "dialog")) fprintf(g_llog, "dialog: %s\n", g_ldlg ? gtk_window_get_title(GTK_WINDOW(g_ldlg)) : "none");
    else if (!strcmp(cmd, "destroy-window")) {   /* the main window goes (as the tray's Quit SRS does it) while a dialog may be up */
        GtkWidget *t = gtk_widget_get_toplevel(L->box);
        fprintf(g_llog, "destroy-window: the window goes\n");
        fflush(g_llog);
        if (GTK_IS_WINDOW(t)) gtk_widget_destroy(t);
        return G_SOURCE_REMOVE;
    }
    else if (!strcmp(cmd, "shot")) shot(gtk_widget_get_toplevel(L->box), a1);
    else if (!strcmp(cmd, "shot-strip")) shot(L->box, a1);
    else if (!strcmp(cmd, "quit")) { fprintf(g_llog, "script: quit\n"); fflush(g_llog); exit(0); }
    else fprintf(g_llog, "script: unknown command %s\n", cmd);
    fflush(g_llog);
    return G_SOURCE_CONTINUE;
}

/* the strip's memory goes when no dialog of it runs any more (M7 / M14: a dialog may still be up when the window goes) */
static gboolean free_idle(gpointer d)
{
    lgui *L = d;
    if (L->hold) return G_SOURCE_CONTINUE;
    g_free(L->s);
    g_free(L->set);
    g_free(L);
    return G_SOURCE_REMOVE;
}
static void on_destroy(GtkWidget *w, gpointer d)
{
    lgui *L = d;
    (void)w;
    L->dead = 1;
    g_lscript = NULL;   /* (tests) the script's timer stops */
    if (L->timer) { g_source_remove(L->timer); L->timer = 0; }
    g_timeout_add(200, free_idle, L);
}

GtkWidget *gtune_live_new(void)
{
    lgui *L = g_new0(lgui, 1);
    GtkWidget *h, *v;
    gtune_status *st = g_new0(gtune_status, 1);
    int idx;
    L->s = g_new0(bl_sample, BL_MAXS);
    clock_gettime(CLOCK_MONOTONIC, &L->t0);
    gtune_read(st, 0);
    idx = gtune_pick(st);
    if (idx >= 0) snprintf(L->pci, sizeof L->pci, "%s", st->gpu[idx].pci);
    g_free(st);
    L->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_container_set_border_width(GTK_CONTAINER(L->box), 6);
    gtk_box_pack_start(GTK_BOX(L->box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    L->now = gtk_label_new("Now: -");
    gtk_label_set_xalign(GTK_LABEL(L->now), 0);
    gtk_label_set_ellipsize(GTK_LABEL(L->now), PANGO_ELLIPSIZE_END);
    gtk_label_set_selectable(GTK_LABEL(L->now), TRUE);
    gtk_box_pack_start(GTK_BOX(L->box), L->now, FALSE, FALSE, 0);
    L->fold = gtk_expander_new("Voltage and clock chart, keep and compare samples, export CSV (read only)");
    v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    L->chart = gtk_drawing_area_new();
    gtk_widget_set_size_request(L->chart, 600, 220);
    gtk_widget_set_tooltip_text(L->chart, "One dot per second: the core clock against the GPU voltage, as the card reports them. The driver shows no "
                                          "voltage / clock curve of AMD cards, so this is the card's own behaviour under the load it had: compare "
                                          "two sets taken under the same load.");
    g_signal_connect(L->chart, "draw", G_CALLBACK(draw), L);
    gtk_box_pack_start(GTK_BOX(v), L->chart, FALSE, FALSE, 0);
    h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(h), gtk_label_new("Compare with:"), FALSE, FALSE, 0);
    L->cmp = gtk_combo_box_text_new();
    gtk_widget_set_tooltip_text(L->cmp, "A sample set kept earlier (Keep these samples as...), drawn in orange beside the live samples.");
    g_signal_connect(L->cmp, "changed", G_CALLBACK(on_cmp), L);
    gtk_box_pack_start(GTK_BOX(h), L->cmp, FALSE, FALSE, 0);
    L->b_keep = gtk_button_new_with_label("Keep these samples as...");
    gtk_widget_set_tooltip_text(L->b_keep, "Keep this window's samples under a name (a new file of your own), to compare with later.");
    g_signal_connect(L->b_keep, "clicked", G_CALLBACK(on_keep), L);
    gtk_box_pack_start(GTK_BOX(h), L->b_keep, FALSE, FALSE, 0);
    L->b_csv = gtk_button_new_with_label("Export CSV...");
    gtk_widget_set_tooltip_text(L->b_csv, "This window's samples (clock, voltage, temperatures, power, fan, limited by) as CSV, into a new file. "
                                          "A search's steps: burner csv RUN on the command line.");
    g_signal_connect(L->b_csv, "clicked", G_CALLBACK(on_csv), L);
    gtk_box_pack_start(GTK_BOX(h), L->b_csv, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
    L->note = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(L->note), 0);
    gtk_label_set_ellipsize(GTK_LABEL(L->note), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_pack_start(GTK_BOX(v), L->note, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(L->fold), v);
    gtk_box_pack_start(GTK_BOX(L->box), L->fold, FALSE, FALSE, 0);
    sets_fill(L);
    g_signal_connect(L->box, "destroy", G_CALLBACK(on_destroy), L);
    g_signal_connect(L->box, "map", G_CALLBACK(on_map), L);   /* (3.0 phase 10 triple check: a first reading when it comes on screen, not "Now: -") */
    L->timer = g_timeout_add_seconds(1, tick, L);
    {
        const char *s = getenv("SRS_TEST_LIVE_SCRIPT"), *lg = getenv("SRS_TEST_LIVE_LOG"), *t = getenv("SRS_TESTING");
        char *txt = NULL;
        if (s && lg && t && !strcmp(t, "1") && gtd_test_hooks_ok(0) && g_file_get_contents(s, &txt, NULL, NULL) && (g_llog = fopen(lg, "w"))) {
            g_lscript = g_strsplit(txt, "\n", -1);
            g_timeout_add(300, script_tick, L);
        }
        g_free(txt);
    }
    gtk_widget_show_all(L->box);
    return L->box;
}
