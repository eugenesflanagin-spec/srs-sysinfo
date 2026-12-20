/* cpu_tuning_checks_gui.c - the Checks tab of the CPU Tuning window (SRS 4.0 "see everything", chain C, task 15): a front end
 * for the four CPU checks of cpu_checks.c (Boost by core count, Clock stretch & frequency, V/F picture, Efficiency).
 *
 * The gate is cpk_start's and only its: this file adds no second one. It runs on the GTK thread, as cpk_start asks (the
 * thread that runs the window's other start gates). The only other look at the gate is the grey-out of Start: lg_blocked
 * (LG_CPU_CHECK), polled every 2 s while the tab shows, so the reason is on the page before anybody presses Start. When
 * cpk_start answers CPK_ASK the user is asked "<the other load> ... Start the check anyway?" and a Yes starts it again with
 * asked = 1: an Ask is never turned into a refusal.
 *
 * The check runs in cpk's own threads; this file polls cpk_tick every 250 ms (a cheap copy under cpk's own lock) and draws
 * what it finds, so no result reaches the GUI from another thread and nothing here can block the window. A finished check's
 * rows are copied, so the table stays until the next check of that kind.
 *
 * Fail closed: nothing is green unless it is a measured, complete, clean result with the machine checks watched (only a
 * "no stretching seen" row can be); a wrong result and a machine-check error are red; a stopped run, a step that did not run,
 * a reading that is missing, machine checks that were not watched and an unconfirmed basis are orange, with the reason.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_tuning_gui.h"

#include "cpu_checks.h"
#include "cpu_loads.h"
#include "cpu_topo.h"
#include "load_gate.h"

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CK_N 4
#define CK_TICK_MS 250
#define CK_GATE_MS 2000
#define CK_WAIT_STOP_S 15

static const char *const COL_RED = "#c0392b", *const COL_ORANGE = "#b9770e", *const COL_GREEN = "#1e8449";

typedef struct { int have; cpk_status st; cpk_point *pts; } ck_res;

static struct {
    GtkWidget *page, *radio[CK_N], *desc[CK_N], *start, *stop, *save, *copy, *reason, *status, *warn, *result;
    GtkWidget *tree, *tree_sc, *plot, *cmp_box, *cmp, *hist_lbl, *hist_sc, *hist_tree;
    GtkListStore *store;
    int ncols;
    int sel;                       /* the check shown */
    int started;                   /* a check was started here and its end is not yet taken in (kept when the window closes) */
    int started_kind;
    guint tick_id, gate_id;
    int gate_blocked;
    char gate_why[300];
    gint64 stop_us;                /* when Stop was pressed (0 = not pressed) */
    int stop_ms;                   /* how long the stop took (-1 = none yet), tests */
    int last_npts;
    char last_status[200];
    char saved_note[700];
    char copied_first[160];
    int have_copied;
    cpk_eff_run hist[CPK_HISTORY];
    int nhist;
    cpk_eff_run cmp_runs[CPK_HISTORY];
    int ncmp;
    /* the plot */
    int plot_kind, plot_drawn;
    double bx[CT_MAX_CORES], bavg[CT_MAX_CORES], bmin[CT_MAX_CORES];
    int nb;
    cpk_vf_core *vf;
    int nvf, vf_open;
    ck_res res[CK_N];
} C;

/* tests: scripted answers (SRS_TESTING=1 and a script only) so no dialog is ever opened */
static int g_ans_start = 1, g_ans_ask, g_ans_close;

static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}
static int scripted(void) { return testing() && getenv("SRS_TEST_CTW_SCRIPT"); }

static void cap_first(char *s) { if (s[0] >= 'a' && s[0] <= 'z') s[0] = (char)(s[0] - 'a' + 'A'); }

/* ---------------------------------------------------------------- how long

   the same steps cpk_start builds, times the seconds per step (cpu_cli does the same sum) */
static int step_secs(int kind)
{
    const char *h = getenv("SRS_TEST_CPUSEE_SECS");
    double s = kind == CPK_STRETCH ? CPK_STRETCH_SECS : kind == CPK_VF ? CPK_VF_SECS : kind == CPK_EFF ? CPK_EFF_SECS : CPK_BOOST_SECS;
    if (testing() && h && atof(h) > 0 && atof(h) <= CPK_MAX_SECS) s = atof(h);
    return (int)ceil(s);
}
static int core_count(void)
{
    ct_core *all = calloc(CT_MAX_CORES, sizeof *all);
    int n = all ? ct_cores(all, CT_MAX_CORES) : -1;
    free(all);
    return n > 0 ? n : 1;
}
static double steps_total_s(int kind, int ncores)
{
    const char *h = getenv("SRS_TEST_CPUSEE_SECS");
    double s = kind == CPK_STRETCH ? CPK_STRETCH_SECS : kind == CPK_VF ? CPK_VF_SECS : kind == CPK_EFF ? CPK_EFF_SECS : CPK_BOOST_SECS;
    int steps;
    if (testing() && h && atof(h) > 0 && atof(h) <= CPK_MAX_SECS) s = atof(h);
    steps = kind == CPK_EFF ? 1 : kind == CPK_VF ? 2 + ncores + (cl_available(CL_AVX2) ? ncores : 0) + (cl_available(CL_AVX512) ? 1 : 0) : ncores;
    return steps * s;
}
static int minutes_of(int kind)
{
    int m = (int)ceil(steps_total_s(kind, core_count()) / 60.0);
    return m < 1 ? 1 : m;
}
static const char *plural(int n) { return n == 1 ? "" : "s"; }

static void desc_text(int kind, char *b, size_t n)
{
    int cores = core_count(), m = minutes_of(kind), s = step_secs(kind);
    switch (kind) {
    case CPK_BOOST:
        snprintf(b, n, "Loads 1, 2, 3 ... all %d core%s one after another (best core first), %d s each, and shows how far the clock falls as more cores work. Takes about %d minute%s.",
                 cores, plural(cores), s, m, plural(m));
        break;
    case CPK_STRETCH:
        snprintf(b, n, "Loads one core at a time, best-ranked core first, %d s each, and compares the clock it reaches with the clock it asked for: a gap is clock stretching, often a sign of too little voltage. Takes about %d minute%s.",
                 s, m, plural(m));
        break;
    case CPK_VF:
        snprintf(b, n, "Loads each core with light and heavy work (%d s a step) and plots the voltage the CPU used at each clock it reached: the observed picture, not the SMU's own curve. Takes about %d minute%s.",
                 s, m, plural(m));
        break;
    default:
        snprintf(b, n, "One fixed workload on every core for %d s: how much work it gets done per joule of package power. Runs are kept so you can compare them. Takes about %d minute%s.",
                 s, m, plural(m));
        break;
    }
}

/* ---------------------------------------------------------------- labels and colours */

static const char *sev_color(int sev) { return sev >= 2 ? COL_RED : sev == 1 ? COL_ORANGE : sev < 0 ? COL_GREEN : NULL; }

/* a label's text with a colour (sev: -1 green, 0 plain, 1 orange, 2 red); the text and colour are also kept as widget data for the tests */
static void say(GtkWidget *l, const char *text, int sev)
{
    char *e, *m;
    const char *c = sev_color(sev);
    if (!l) return;
    e = g_markup_escape_text(text, -1);
    m = c ? g_strdup_printf("<span foreground=\"%s\">%s</span>", c, e) : g_strdup(e);
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_object_set_data(G_OBJECT(l), "sev", GINT_TO_POINTER(sev));
    g_object_set_data_full(G_OBJECT(l), "plain", g_strdup(text), g_free);
    gtk_widget_set_visible(l, text[0] != 0);
    g_free(m);
    g_free(e);
}
static const char *word_of(int sev) { return sev >= 2 ? "red" : sev == 1 ? "orange" : sev < 0 ? "green" : "default"; }

/* ---------------------------------------------------------------- the table */
/* (release, owner 2026-12-10: "only ~4 rows in a short box ... the Details column runs off the right edge") the result table takes the
   page's spare height (at least CK_MIN_ROWS rows: 8 cores and the header, measured from the font, never a fixed pixel count), and its
   Details column ends at its own edge ("...") with the whole text as the row's tooltip */
#define CK_MIN_ROWS 8
#define CK_HIST_MIN_ROWS 4
#define CK_DETAILS_MIN_W 220
/* one row's height from the tree's own font: the text, the cell's padding (2 + 2) and the grid line; the header about one row more */
static int tree_row_h(GtkWidget *tree)
{
    PangoLayout *l = gtk_widget_create_pango_layout(tree, "Xg");
    int w = 0, h = 0, vs = 0;
    pango_layout_get_pixel_size(l, &w, &h);
    g_object_unref(l);
    gtk_widget_style_get(tree, "vertical-separator", &vs, NULL);
    return h + 4 + vs + 1;
}
static void tree_min_rows(GtkWidget *tree, GtkWidget *sc, int rows)
{
    int rh = tree_row_h(tree);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sc), rh * (rows + 1) + 10);   /* + the header (a row and its border) */
}

static void table_reset(int n, const char *const *hdr)
{
    GList *cols, *k;
    GType *types = g_new(GType, n + 2);
    int i;
    for (i = 0; i <= n + 1; i++) types[i] = G_TYPE_STRING;
    cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(C.tree));
    for (k = cols; k; k = k->next) gtk_tree_view_remove_column(GTK_TREE_VIEW(C.tree), GTK_TREE_VIEW_COLUMN(k->data));
    g_list_free(cols);
    C.store = gtk_list_store_newv(n + 2, types);   /* the cells, the row's colour (n), the Details tooltip as markup (n + 1) */
    g_free(types);
    gtk_tree_view_set_model(GTK_TREE_VIEW(C.tree), GTK_TREE_MODEL(C.store));
    g_object_unref(C.store);
    for (i = 0; i < n; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(hdr[i], r, "text", i, "foreground", n, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        if (i == n - 1 && !strcmp(hdr[i], "Details")) {   /* (release, owner 2026-12-10) the long Details text ends at the column's edge with "..."
                                                               (one line a row, so 8 cores fit; wrapping made each row several lines tall), and the
                                                               whole text is the row's tooltip */
            g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
            gtk_tree_view_column_set_expand(c, TRUE);
            gtk_tree_view_column_set_min_width(c, CK_DETAILS_MIN_W);
        }
        gtk_tree_view_append_column(GTK_TREE_VIEW(C.tree), c);
    }
    C.ncols = n;
    /* ... and the whole Details text as the row's tooltip (Copy result / Copy report are unchanged) */
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(C.tree), n > 0 && !strcmp(hdr[n - 1], "Details") ? n + 1 : -1);
}
static void table_row(int sev, const char *const *cells)
{
    GtkTreeIter it;
    int i;
    gtk_list_store_append(C.store, &it);
    for (i = 0; i < C.ncols; i++) gtk_list_store_set(C.store, &it, i, cells[i], -1);
    gtk_list_store_set(C.store, &it, C.ncols, sev_color(sev), -1);
    if (C.ncols > 0) {   /* the tooltip column is markup: the text escaped */
        char *m = g_markup_escape_text(cells[C.ncols - 1] ? cells[C.ncols - 1] : "", -1);
        gtk_list_store_set(C.store, &it, C.ncols + 1, m, -1);
        g_free(m);
    }
}

static void cell_num(char *b, size_t n, double v, int d, const char *unit)
{
    if (!(v >= 0)) { snprintf(b, n, "not read"); return; }
    snprintf(b, n, "%.*f%s", d, v, unit);
}

/* ---------------------------------------------------------------- the result in words (never cleaner than what was read) */

/* tests: SRS_TEST_CPUSEE_FAKE_GAP=core:percent puts a made-up gap on one core, so the table's colours and words can be tested on made-up
   hardware (SRS_TESTING=1 only). It is a real stretch: BOTH measures (the effective clock and the timed chain) get it, as the verdict
   needs both since C-2 (else the verdict would hang on this PC's real chain against the made-up request) */
static void fake_gap(cpk_stretch_row *r, int n)
{
    const char *h = getenv("SRS_TEST_CPUSEE_FAKE_GAP");
    int core, i;
    double pct;
    if (!testing() || !h || sscanf(h, "%d:%lf", &core, &pct) != 2 || pct < CPK_TH_MAYBE) return;   /* the seam can only make a row WORSE: never green */
    for (i = 0; i < n; i++)
        if (r[i].core == core && !r[i].did_not_run && !r[i].wrong && !r[i].stopped_early) {
            if (r[i].gap_a < pct) r[i].gap_a = pct;   /* never smaller than it was: the seam only makes a row worse */
            if (r[i].gap_b < pct) r[i].gap_b = pct;
            r[i].verdict = cpk_stretch_verdict(r[i].gap_a, r[i].gap_b);
        }
}

/* the result in words and colour is cpk_result() (cpu_checks.c), the one rule sysreport-search cpu checks' exit status also uses;
   only the test-only made-up gap is applied here, before it judges the rows */
static int check_result(const cpk_status *st, char *msg, size_t mn)
{
    return cpk_result(st, msg, mn, ". ", fake_gap);
}

/* ---------------------------------------------------------------- the plot (cairo) */

static void plot_clear(void)
{
    free(C.vf);
    C.vf = NULL;
    C.nvf = C.nb = C.vf_open = 0;
    C.plot_kind = -1;
}

static void axes_range(double lo, double hi, double *a, double *b)
{
    double pad;
    if (!(hi > lo)) { lo -= 1; hi += 1; }
    pad = (hi - lo) * 0.08;
    *a = lo - pad;
    *b = hi + pad;
}

static gboolean plot_draw(GtkWidget *w, cairo_t *cr, gpointer d)
{
    static const double pal[6][3] = { { 0.12, 0.47, 0.71 }, { 0.84, 0.15, 0.16 }, { 0.17, 0.63, 0.17 }, { 0.58, 0.40, 0.74 }, { 0.55, 0.34, 0.29 }, { 0.09, 0.75, 0.81 } };
    int W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w), i, j, drawn = 0;
    double L = 64, R = 14, T = 24, B = 30, x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300, xa, xb, ya, yb;
    char t[80];
    const char *xl = "", *yl = "", *title = "";
    (void)d;
    cairo_set_source_rgba(cr, 0.5, 0.5, 0.5, 0.08);
    cairo_paint(cr);
    C.plot_drawn = 0;
    if (C.plot_kind == CPK_BOOST) {
        title = "Boost: average and lowest clock of the busy cores";
        xl = "busy cores"; yl = "MHz";
        for (i = 0; i < C.nb; i++) {
            x0 = fmin(x0, C.bx[i]); x1 = fmax(x1, C.bx[i]);
            if (C.bavg[i] > 0) { y0 = fmin(y0, C.bavg[i]); y1 = fmax(y1, C.bavg[i]); }
            if (C.bmin[i] > 0) { y0 = fmin(y0, C.bmin[i]); y1 = fmax(y1, C.bmin[i]); }
        }
    } else if (C.plot_kind == CPK_VF) {
        title = C.vf_open ? "V/F: observed points (not a firm curve: the clock basis is unconfirmed)" : "V/F: observed points (what the PM table reported while a core was loaded)";
        xl = "MHz"; yl = "volt";
        for (i = 0; i < C.nvf; i++)
            for (j = 0; j < C.vf[i].npt && j < 256; j++) {
                x0 = fmin(x0, C.vf[i].mhz[j]); x1 = fmax(x1, C.vf[i].mhz[j]);
                y0 = fmin(y0, C.vf[i].volt[j]); y1 = fmax(y1, C.vf[i].volt[j]);
            }
    } else return FALSE;
    cairo_select_font_face(cr, "sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 11);
    cairo_set_source_rgba(cr, 0.5, 0.5, 0.5, 1);
    cairo_move_to(cr, L, 15);
    cairo_show_text(cr, title);
    if (x0 > x1 || y0 > y1) {   /* nothing to draw: say so */
        cairo_move_to(cr, L, H / 2.0);
        cairo_show_text(cr, "no readings to draw");
        return FALSE;
    }
    axes_range(x0, x1, &xa, &xb);
    axes_range(y0, y1, &ya, &yb);
    cairo_set_line_width(cr, 1);
    cairo_rectangle(cr, L + 0.5, T + 0.5, W - L - R, H - T - B);
    cairo_stroke(cr);
    for (i = 0; i <= 4; i++) {   /* ticks */
        double fy = yb - (yb - ya) * i / 4.0, fx = xa + (xb - xa) * i / 4.0;
        snprintf(t, sizeof t, C.plot_kind == CPK_VF ? "%.3f" : "%.0f", fy);
        cairo_move_to(cr, 4, T + (H - T - B) * i / 4.0 + 4);
        cairo_show_text(cr, t);
        snprintf(t, sizeof t, C.plot_kind == CPK_BOOST ? "%.0f" : "%.0f", fx);
        cairo_move_to(cr, L + (W - L - R) * i / 4.0 - 10, H - B + 14);
        cairo_show_text(cr, t);
    }
    cairo_move_to(cr, W - R - 90, H - 6);
    cairo_show_text(cr, xl);
    cairo_move_to(cr, 4, 15);
    cairo_show_text(cr, yl);
#define PX(v) (L + ((v) - xa) / (xb - xa) * (W - L - R))
#define PY(v) (T + (yb - (v)) / (yb - ya) * (H - T - B))
    if (C.plot_kind == CPK_BOOST) {
        cairo_set_source_rgb(cr, pal[0][0], pal[0][1], pal[0][2]);
        for (i = 0, j = 0; i < C.nb; i++) {
            if (!(C.bavg[i] > 0)) continue;
            if (j) cairo_line_to(cr, PX(C.bx[i]), PY(C.bavg[i])); else cairo_move_to(cr, PX(C.bx[i]), PY(C.bavg[i]));
            j++;
        }
        cairo_stroke(cr);
        for (i = 0; i < C.nb; i++) {
            if (C.bavg[i] > 0) { cairo_arc(cr, PX(C.bx[i]), PY(C.bavg[i]), 3.5, 0, 2 * M_PI); cairo_fill(cr); drawn++; }
        }
        cairo_set_source_rgb(cr, pal[1][0], pal[1][1], pal[1][2]);
        for (i = 0; i < C.nb; i++) {
            if (C.bmin[i] > 0) { cairo_arc(cr, PX(C.bx[i]), PY(C.bmin[i]), 2.5, 0, 2 * M_PI); cairo_fill(cr); drawn++; }
        }
    } else {
        for (i = 0; i < C.nvf; i++) {
            const double *c = pal[i % 6];
            cairo_set_source_rgb(cr, c[0], c[1], c[2]);
            for (j = 0; j < C.vf[i].npt && j < 256; j++) {
                cairo_arc(cr, PX(C.vf[i].mhz[j]), PY(C.vf[i].volt[j]), 2.5, 0, 2 * M_PI);
                cairo_fill(cr);
                drawn++;
            }
            snprintf(t, sizeof t, "Core %d", C.vf[i].core);
            cairo_move_to(cr, L + 8 + 60 * (i % 8), T + 12 + 12 * (i / 8));
            cairo_show_text(cr, t);
        }
    }
#undef PX
#undef PY
    C.plot_drawn = drawn;
    return FALSE;
}

/* ---------------------------------------------------------------- the check's table, per kind */

static const char *lim_word(int lim)
{
    const char *w = cpm_limiter_word(lim);
    if (w && *w) return w;
    return lim == CPM_LIM_NONE ? "none" : "not known";
}

static void render_boost(const cpk_status *st)
{
    static const char *const h[9] = { "Busy cores", "Average MHz", "Lowest MHz", "VCORE", "PPT", "Tctl", "Held back by", "Machine checks", "Note" };
    cpk_boost_row *r = calloc(CT_MAX_CORES, sizeof *r);
    int n = r ? cpk_boost_rows(st->pts, st->npts, r, CT_MAX_CORES) : 0, i;
    table_reset(9, h);
    C.nb = 0;
    for (i = 0; i < n; i++) {
        char busy[16], a[32], m[32], v[32], p[32], t[32], e[48], note[160] = "", *cells[9];
        int sev = 0;
        snprintf(busy, sizeof busy, "%d", r[i].nbusy);
        if (r[i].did_not_run) {
            snprintf(note, sizeof note, "did not run: %s", st->end_why[0] ? st->end_why : "the step could not start");
            snprintf(a, sizeof a, "-"); snprintf(m, sizeof m, "-"); snprintf(v, sizeof v, "-"); snprintf(p, sizeof p, "-"); snprintf(t, sizeof t, "-");
            snprintf(e, sizeof e, "-");
            cells[6] = (char *)"-";
            sev = 1;
        } else {
            cell_num(a, sizeof a, r[i].avg_mhz, 0, "");
            cell_num(m, sizeof m, r[i].min_mhz, 0, "");
            cell_num(v, sizeof v, r[i].vcore, 3, " V");
            cell_num(p, sizeof p, r[i].ppt, 1, " W");
            cell_num(t, sizeof t, r[i].thm, 1, " C");
            if (r[i].mce < 0) snprintf(e, sizeof e, "not watched");
            else if (r[i].mce_missed) snprintf(e, sizeof e, "at least %d", r[i].mce);
            else snprintf(e, sizeof e, "%d", r[i].mce);
            cells[6] = (char *)lim_word(r[i].limiter);
            if (r[i].mce < 0 || r[i].mce_missed || r[i].mce_boundary || !(r[i].avg_mhz > 0)) sev = 1;
            if (r[i].mce_boundary) snprintf(note + strlen(note), sizeof note - strlen(note), "some machine checks around the step boundary. ");
            if (!(r[i].avg_mhz > 0)) snprintf(note + strlen(note), sizeof note - strlen(note), "no core clock could be read. ");
            if (r[i].stopped_early) { snprintf(note + strlen(note), sizeof note - strlen(note), "stopped early (a partial step). "); sev = 1; }
        }
        if (r[i].wrong) { snprintf(note + strlen(note), sizeof note - strlen(note), "WRONG RESULT or not responding. "); sev = 2; }
        if (r[i].mce > 0) sev = 2;
        cells[0] = busy; cells[1] = a; cells[2] = m; cells[3] = v; cells[4] = p; cells[5] = t; cells[7] = e; cells[8] = note;
        table_row(sev, (const char *const *)cells);
        if (C.nb < CT_MAX_CORES) { C.bx[C.nb] = r[i].nbusy; C.bavg[C.nb] = r[i].did_not_run ? -1 : r[i].avg_mhz; C.bmin[C.nb] = r[i].did_not_run ? -1 : r[i].min_mhz; C.nb++; }
    }
    free(r);
    C.plot_kind = CPK_BOOST;
}

/* 4.3 Task 29: the core's interrupt note at the end of its Details (and so in its tooltip, which table_row escapes: the device
   names come from /proc/interrupts). Plain text cells: no markup */
static void add_irq(char *det, size_t n, const cpk_status *st, int core)
{
    const char *t = cpk_irq_note(st, core);
    size_t l = strlen(det);
    if (t[0] && l + 1 < n) snprintf(det + l, n - l, "%sInterrupts: %s", l ? " " : "", t);
}

static void render_stretch(const cpk_status *st)
{
    static const char *const h[8] = { "Core", "Verdict", "Requested MHz", "Effective MHz", "Gap", "Best MHz", "Machine checks", "Details" };
    cpk_stretch_row *r = calloc(CT_MAX_CORES, sizeof *r);
    int n = r ? cpk_stretch_rows(st->pts, st->npts, r, CT_MAX_CORES) : 0, i;
    table_reset(8, h);
    fake_gap(r, n);
    for (i = 0; i < n; i++) {
        char core[16], verdict[120], rq[32], ef[32], gap[32], best[32], e[48], det[700 + 16 + CPK_IRQ_NOTE_LEN], *cells[8];
        int sev = 0;
        double g = cpk_stretch_gap(&r[i]);   /* the gap that decides (the smaller of the two measures, C-2) */
        snprintf(core, sizeof core, "Core %d", r[i].core);
        cell_num(rq, sizeof rq, r[i].req_mhz, 0, "");
        cell_num(ef, sizeof ef, r[i].eff_mhz, 0, "");
        cell_num(best, sizeof best, r[i].best_mhz, 0, "");
        if (g >= 0) snprintf(gap, sizeof gap, "%.1f %%", g); else snprintf(gap, sizeof gap, "not measured");
        if (r[i].mce < 0) snprintf(e, sizeof e, "not watched");
        else if (r[i].mce_missed) snprintf(e, sizeof e, "at least %d", r[i].mce);
        else snprintf(e, sizeof e, "%d", r[i].mce);
        cpk_stretch_words(&r[i], det, 700);
        add_irq(det, sizeof det, st, r[i].core);
        if (r[i].wrong) { snprintf(verdict, sizeof verdict, "wrong result"); sev = 2; }
        else if (r[i].did_not_run) { snprintf(verdict, sizeof verdict, "did not run"); sev = 1; }
        else if (r[i].stopped_early) { snprintf(verdict, sizeof verdict, "stopped (no result)"); sev = 1; }
        else {
            switch (r[i].verdict) {
            case CPK_STRETCH_SEEN: snprintf(verdict, sizeof verdict, "stretching"); sev = 2; break;
            case CPK_MAYBE_STRETCH: snprintf(verdict, sizeof verdict, "possible stretching"); sev = 1; break;
            case CPK_NO_STRETCH:
                if (r[i].mce == 0 && !r[i].mce_missed && !r[i].mce_boundary) { snprintf(verdict, sizeof verdict, "no stretching seen"); sev = -1; }   /* the one green: measured, clean, watched */
                else { snprintf(verdict, sizeof verdict, "no stretching seen (machine checks not fully watched)"); sev = 1; }
                break;
            default: snprintf(verdict, sizeof verdict, "not measured"); sev = 1; break;
            }
            if (r[i].mce > 0) { snprintf(verdict + strlen(verdict), sizeof verdict - strlen(verdict), ", machine check logged"); sev = 2; }
        }
        cells[0] = core; cells[1] = verdict; cells[2] = rq; cells[3] = ef; cells[4] = gap; cells[5] = best; cells[6] = e; cells[7] = det;
        table_row(sev, (const char *const *)cells);
    }
    free(r);
    C.plot_kind = -1;
}

static void render_vf(const cpk_status *st)
{
    static const char *const h[7] = { "Core", "Points", "Highest clock", "At voltage", "Slope (mV per 100 MHz)", "Machine checks", "Details" };
    cpk_vf_core *v = calloc(CT_MAX_CORES, sizeof *v);
    int n = v ? cpk_vf(st->pts, st->npts, v, CT_MAX_CORES) : -1, i;
    table_reset(7, h);
    free(C.vf);
    C.vf = NULL;
    C.nvf = 0;
    if (n < 0) { free(v); C.plot_kind = -1; return; }   /* no per-core voltage: the status says so */
    C.vf = v;
    C.nvf = n;
    C.vf_open = 0;
    for (i = 0; i < n; i++) {
        char core[16], pts[16], top[32], tv[32], sl[32], e[48], det[800 + 16 + CPK_IRQ_NOTE_LEN], *cells[7];
        int sev = 0;
        snprintf(core, sizeof core, "Core %d", v[i].core);
        snprintf(pts, sizeof pts, "%d", v[i].nread);
        if (v[i].basis_open) { snprintf(top, sizeof top, "unconfirmed"); snprintf(tv, sizeof tv, "-"); snprintf(sl, sizeof sl, "-"); sev = 1; C.vf_open = 1; }
        else {
            snprintf(top, sizeof top, "%.0f MHz", v[i].top_mhz);
            snprintf(tv, sizeof tv, "%.3f V", v[i].top_v);
            if (isnan(v[i].slope_mv_per_100mhz)) snprintf(sl, sizeof sl, "no slope"); else snprintf(sl, sizeof sl, "%.1f", v[i].slope_mv_per_100mhz);
        }
        if (v[i].mce_unwatched) snprintf(e, sizeof e, "not watched");
        else snprintf(e, sizeof e, v[i].mce > 0 ? "%d" : "0", v[i].mce);
        if (v[i].incomplete || v[i].mce_unwatched) sev = sev < 1 ? 1 : sev;
        if (v[i].wrong || v[i].mce > 0) sev = 2;
        cpk_vf_words(&v[i], det, 800);
        add_irq(det, sizeof det, st, v[i].core);
        cells[0] = core; cells[1] = pts; cells[2] = top; cells[3] = tv; cells[4] = sl; cells[5] = e; cells[6] = det;
        table_row(sev, (const char *const *)cells);
    }
    C.plot_kind = CPK_VF;
}

static void render_eff(const cpk_status *st)
{
    static const char *const h[8] = { "Passes per joule", "Passes", "Energy", "Average power", "Average clock", "Change", "Machine checks", "Details" };
    char pj[32], ps[32], en[32], pw[32], mh[32], ch[80], e[48], det[500], *cells[8];
    int sev = 0, sel = C.cmp ? gtk_combo_box_get_active(GTK_COMBO_BOX(C.cmp)) : -1;
    const cpk_eff_run *x = &st->eff;
    table_reset(8, h);
    C.plot_kind = -1;
    if (st->eff_rc != 0 || !(x->per_joule > 0)) {   /* no score: never a number */
        snprintf(pj, sizeof pj, "no score");
        snprintf(ps, sizeof ps, "-"); snprintf(en, sizeof en, "-"); snprintf(pw, sizeof pw, "-"); snprintf(mh, sizeof mh, "-"); snprintf(ch, sizeof ch, "-"); snprintf(e, sizeof e, "-");
        snprintf(det, sizeof det, "%s", st->stopped ? "stopped: no score" : st->wrong ? "a wrong result: no score" : x->why[0] ? x->why : cpk_eff_why(st->eff_rc));
        sev = st->wrong ? 2 : 1;
    } else {
        double pct = sel >= 0 && sel < C.ncmp ? cpk_eff_change_pct(x, &C.cmp_runs[sel]) : NAN;
        snprintf(pj, sizeof pj, "%.4g", x->per_joule);
        snprintf(ps, sizeof ps, "%.0f", x->passes);
        snprintf(en, sizeof en, "%.0f J", x->joules);
        snprintf(pw, sizeof pw, "%.1f W", x->avg_w);
        if (x->avg_mhz > 0) snprintf(mh, sizeof mh, "%.0f MHz%s", x->avg_mhz, x->basis_open ? " (unconfirmed basis)" : x->clk_src == CPK_SRC_CPUFREQ ? " (cpufreq)" : "");
        else snprintf(mh, sizeof mh, "not read");
        if (isnan(pct)) snprintf(ch, sizeof ch, "%s", C.ncmp ? "no comparison" : "no earlier run to compare with"); else snprintf(ch, sizeof ch, "%+.1f %%", pct);
        if (x->mce < 0) { snprintf(e, sizeof e, "not watched"); sev = 1; }
        else { snprintf(e, sizeof e, "%d", x->mce); if (x->mce > 0) sev = 2; }
        if (x->basis_open && sev < 1) sev = 1;
        cpk_eff_words(x, det, sizeof det);
    }
    cells[0] = pj; cells[1] = ps; cells[2] = en; cells[3] = pw; cells[4] = mh; cells[5] = ch; cells[6] = e; cells[7] = det;
    table_row(sev, (const char *const *)cells);
}

/* ---------------------------------------------------------------- Efficiency's history and "Compare with" */

static int same_run(const cpk_eff_run *a, const cpk_eff_run *b) { return a->when == b->when; }   /* (the saved file rounds the other numbers) */

static void run_label(const cpk_eff_run *r, char *b, size_t n)
{
    char t[40] = "";
    time_t w = (time_t)r->when;
    struct tm tm;
    if (localtime_r(&w, &tm)) strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", &tm);
    snprintf(b, n, "%s: %.4g passes per joule", t, r->per_joule);
}

static void hist_show(const cpk_eff_run *now)
{
    static const char *const h[5] = { "When", "Passes per joule", "Average power", "Average clock", "Curve Optimizer" };
    GType types[5] = { G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING };
    GtkListStore *ls;
    GList *cols, *k;
    int i, prev = gtk_combo_box_get_active(GTK_COMBO_BOX(C.cmp));
    C.nhist = cpk_eff_history(C.hist, CPK_HISTORY);
    if (C.nhist < 0) C.nhist = 0;
    cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(C.hist_tree));
    for (k = cols; k; k = k->next) gtk_tree_view_remove_column(GTK_TREE_VIEW(C.hist_tree), GTK_TREE_VIEW_COLUMN(k->data));
    g_list_free(cols);
    ls = gtk_list_store_newv(5, types);
    gtk_tree_view_set_model(GTK_TREE_VIEW(C.hist_tree), GTK_TREE_MODEL(ls));
    g_object_unref(ls);
    for (i = 0; i < 5; i++)
        gtk_tree_view_append_column(GTK_TREE_VIEW(C.hist_tree), gtk_tree_view_column_new_with_attributes(h[i], gtk_cell_renderer_text_new(), "text", i, NULL));
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(C.cmp));
    C.ncmp = 0;
    for (i = 0; i < C.nhist; i++) {
        GtkTreeIter it;
        char when[40] = "", a[32], b[32], c[40], l[160];
        time_t w = (time_t)C.hist[i].when;
        struct tm tm;
        if (localtime_r(&w, &tm)) strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
        snprintf(a, sizeof a, "%.4g", C.hist[i].per_joule);
        snprintf(b, sizeof b, "%.1f W", C.hist[i].avg_w);
        if (C.hist[i].avg_mhz > 0) snprintf(c, sizeof c, "%.0f MHz", C.hist[i].avg_mhz); else snprintf(c, sizeof c, "not read");
        gtk_list_store_append(ls, &it);
        gtk_list_store_set(ls, &it, 0, when, 1, a, 2, b, 3, c, 4, C.hist[i].co_line[0] ? C.hist[i].co_line : "not read", -1);
        if (now && same_run(now, &C.hist[i])) continue;   /* the run on screen is not compared with itself */
        C.cmp_runs[C.ncmp++] = C.hist[i];
        run_label(&C.hist[i], l, sizeof l);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(C.cmp), l);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(C.cmp), C.ncmp ? (prev >= 0 && prev < C.ncmp ? prev : 0) : -1);
    gtk_widget_set_sensitive(C.cmp, C.ncmp > 0);
}

/* ---------------------------------------------------------------- showing a result */

static void layout_for(int kind)
{
    gtk_widget_set_visible(C.plot, kind == CPK_BOOST || kind == CPK_VF);
    gtk_widget_set_visible(C.cmp_box, kind == CPK_EFF);
    gtk_widget_set_visible(C.hist_lbl, kind == CPK_EFF);
    gtk_widget_set_visible(C.hist_sc, kind == CPK_EFF);
}

/* (release, owner-approved result style, item 12) the result in plain words, verdict first: one headline, one line per core (or per step)
   with its numbers, then another program's CPU use in plain words. The table, Copy result and Save result stay complete as they were */
static void addf(char *b, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void addf(char *b, size_t n, const char *fmt, ...)
{
    va_list ap;
    size_t l = strlen(b);
    if (l + 1 >= n) return;
    va_start(ap, fmt);
    vsnprintf(b + l, n - l, fmt, ap);
    va_end(ap);
}
static const char *lim_plain(int l)
{
    return l == CPM_LIM_PPT ? "package power (PPT)" : l == CPM_LIM_TDC ? "current (TDC)" : l == CPM_LIM_EDC ? "peak current (EDC)" :
           l == CPM_LIM_THM ? "temperature (Tctl)" : l == CPM_LIM_NONE ? "no limit (the boost curve)" : "not known";
}
/* (review I-1) a wrong result or machine-check errors are THE headline: "FAILED: core 3 gave a wrong result; core 5 logged 2 machine-check
   errors." unit: "core" or "busy cores" (Boost's steps); id: the core or the step's busy count */
static void fail_add(char *f, size_t n, const char *unit, int id, int wrong, int mce)
{
    int core = !strcmp(unit, "core");
    if (!wrong && mce <= 0) return;
    addf(f, n, "%s", f[0] ? "; " : "FAILED: ");
    if (core) {   /* "core 3 gave a wrong result", "core 5 logged 2 machine-check errors", or both */
        addf(f, n, "core %d", id);
        if (wrong) addf(f, n, " gave a wrong result%s", mce > 0 ? " and" : "");
        if (mce > 0) addf(f, n, " logged %d machine-check error%s", mce, mce == 1 ? "" : "s");
    } else {      /* Boost's step: "with 3 busy cores the load gave a wrong result", "with 3 busy cores 2 machine-check errors were logged" */
        addf(f, n, "with %d busy core%s", id, id == 1 ? "" : "s");
        if (wrong) addf(f, n, " the load gave a wrong result%s", mce > 0 ? " and" : "");
        if (mce > 0) addf(f, n, " %d machine-check error%s %s logged", mce, mce == 1 ? "" : "s", mce == 1 ? "was" : "were");
    }
}
static void plain_result(int kind, const cpk_status *st, char *out, size_t n)
{
    char head[400] = "", lines[2400] = "", fail[1200] = "";
    int i;
    out[0] = 0;
    if (kind == CPK_STRETCH) {
        cpk_stretch_row *r = calloc(CT_MAX_CORES, sizeof *r);
        int nr = r ? cpk_stretch_rows(st->pts, st->npts, r, CT_MAX_CORES) : 0, nseen = 0, nmaybe = 0, nnm = 0, nunrun = 0, worst = -1;
        fake_gap(r, nr);
        for (i = 0; i < nr; i++) {
            double g = cpk_stretch_gap(&r[i]);
            fail_add(fail, sizeof fail, "core", r[i].core, r[i].wrong, r[i].mce);
            if (r[i].did_not_run || r[i].stopped_early) nunrun++;
            if (r[i].verdict == CPK_STRETCH_SEEN) nseen++;
            else if (r[i].verdict == CPK_MAYBE_STRETCH) nmaybe++;
            else if (r[i].verdict == CPK_NOT_MEASURED) nnm++;
            if ((r[i].verdict == CPK_STRETCH_SEEN || r[i].verdict == CPK_MAYBE_STRETCH) && (worst < 0 || g > cpk_stretch_gap(&r[worst]))) worst = i;
            addf(lines, sizeof lines, "%sCore %d: ", lines[0] ? "\n" : "", r[i].core);
            if (r[i].did_not_run) { addf(lines, sizeof lines, "did not run."); continue; }
            if (r[i].wrong) { addf(lines, sizeof lines, "its timed load stopped answering (a wrong result)."); continue; }
            if (r[i].req_mhz > 0) addf(lines, sizeof lines, "%.0f MHz asked", r[i].req_mhz);
            if (r[i].work_mhz > 0) addf(lines, sizeof lines, ", %.0f MHz worked (timed chain)", r[i].work_mhz);
            if (r[i].eff_mhz > 0 && !r[i].eff_unusable) addf(lines, sizeof lines, ", %.0f MHz effective", r[i].eff_mhz);
            addf(lines, sizeof lines, " - %s", r[i].verdict == CPK_NO_STRETCH ? "no stretching" : r[i].verdict == CPK_MAYBE_STRETCH ? "possible stretching" :
                 r[i].verdict == CPK_STRETCH_SEEN ? "stretching" : "not measured");
            if ((r[i].verdict == CPK_MAYBE_STRETCH || r[i].verdict == CPK_STRETCH_SEEN) && g >= 0) addf(lines, sizeof lines, " (%.1f %% under)", g);
            if (r[i].eff_unusable) addf(lines, sizeof lines, "; the effective clock read %.1f %% above the asked clock and was not used", r[i].eff_over_pct);
            if (r[i].mce > 0) addf(lines, sizeof lines, "; %d machine-check error%s", r[i].mce, r[i].mce == 1 ? "" : "s");
            addf(lines, sizeof lines, ".");
        }
        if (!nr || nunrun == nr) snprintf(head, sizeof head, "No result: no core finished its step%s.", st->stopped ? " (the check was stopped)" : "");
        else if (worst >= 0) {
            double g = cpk_stretch_gap(&r[worst]);
            snprintf(head, sizeof head, "Core %d: %s (%.1f %% under%s)%s.", r[worst].core, r[worst].verdict == CPK_STRETCH_SEEN ? "stretching" : "possible stretching",
                     g, r[worst].gap_a < 0 && r[worst].gap_b >= 0 ? ", timed chain only" : "",
                     nseen + nmaybe > 1 ? "; see the other cores below" : "");
        } else if (nnm == nr) snprintf(head, sizeof head, "Clock stretching could not be measured on this CPU (its PM table has no confirmed requested clock).");
        else snprintf(head, sizeof head, "No clock stretching on any core.");
        free(r);
    } else if (kind == CPK_BOOST) {
        cpk_boost_row *r = calloc(CT_MAX_CORES, sizeof *r);
        int nr = r ? cpk_boost_rows(st->pts, st->npts, r, CT_MAX_CORES) : 0, first = -1, last = -1;
        for (i = 0; i < nr; i++) {
            if (!r[i].did_not_run && r[i].avg_mhz > 0) { if (first < 0) first = i; last = i; }
            fail_add(fail, sizeof fail, "busy", r[i].nbusy, r[i].wrong, r[i].mce);
            addf(lines, sizeof lines, "%s%d busy core%s: ", lines[0] ? "\n" : "", r[i].nbusy, r[i].nbusy == 1 ? "" : "s");
            if (r[i].did_not_run) { addf(lines, sizeof lines, "did not run."); continue; }
            if (r[i].avg_mhz > 0) addf(lines, sizeof lines, "average %.0f MHz, lowest %.0f MHz", r[i].avg_mhz, r[i].min_mhz);
            else addf(lines, sizeof lines, "clock not read");
            addf(lines, sizeof lines, "; held back by %s%s%s.", lim_plain(r[i].limiter), r[i].wrong ? "; a WRONG RESULT" : "",
                 r[i].mce > 0 ? "; machine-check errors" : "");
        }
        if (first >= 0 && last > first)
            snprintf(head, sizeof head, "The clock falls from %.0f MHz with %d busy core%s to %.0f MHz with %d.", r[first].avg_mhz, r[first].nbusy,
                     r[first].nbusy == 1 ? "" : "s", r[last].avg_mhz, r[last].nbusy);
        else if (first >= 0) snprintf(head, sizeof head, "%.0f MHz with %d busy core%s.", r[first].avg_mhz, r[first].nbusy, r[first].nbusy == 1 ? "" : "s");
        else snprintf(head, sizeof head, "No result: no step finished.");
        free(r);
    } else if (kind == CPK_VF) {
        cpk_vf_core *v = calloc(CT_MAX_CORES, sizeof *v);
        int nv = v ? cpk_vf(st->pts, st->npts, v, CT_MAX_CORES) : -1, best = -1;
        for (i = 0; i < nv; i++) {
            addf(lines, sizeof lines, "%sCore %d: ", lines[0] ? "\n" : "", v[i].core);
            fail_add(fail, sizeof fail, "core", v[i].core, v[i].wrong, v[i].mce);
            if (v[i].wrong) { addf(lines, sizeof lines, "a wrong result."); continue; }
            if (v[i].top_mhz > 0) { addf(lines, sizeof lines, "highest %.0f MHz at %.3f V", v[i].top_mhz, v[i].top_v); if (best < 0 || v[i].top_mhz > v[best].top_mhz) best = i; }
            else addf(lines, sizeof lines, "no highest clock");
            if (!v[i].no_slope && v[i].slope_mv_per_100mhz == v[i].slope_mv_per_100mhz) addf(lines, sizeof lines, ", %.1f mV per 100 MHz", v[i].slope_mv_per_100mhz);
            else addf(lines, sizeof lines, ", no slope (not enough spread in the clocks)");
            addf(lines, sizeof lines, "%s.", v[i].mce > 0 ? "; machine-check errors" : "");
        }
        if (nv < 0) snprintf(head, sizeof head, "No result: the per-core voltage was not read.");
        else if (best >= 0) snprintf(head, sizeof head, "%d core%s observed; the highest clock was %.0f MHz at %.3f V (core %d).", nv, nv == 1 ? "" : "s",
                                     v[best].top_mhz, v[best].top_v, v[best].core);
        else snprintf(head, sizeof head, "No result: no core reached a clock SRS could read.");
        free(v);
    } else if (kind == CPK_EFF) {
        const cpk_eff_run *x = &st->eff;
        if (st->wrong) addf(fail, sizeof fail, "FAILED: the workload gave a wrong result");
        if (x->mce > 0) addf(fail, sizeof fail, "%s%d machine-check error%s %s logged", fail[0] ? "; " : "FAILED: ", x->mce, x->mce == 1 ? "" : "s",
                             x->mce == 1 ? "was" : "were");
        if (st->eff_rc == 0 && x->per_joule > 0) {
            snprintf(head, sizeof head, "%.4g passes per joule.", x->per_joule);
            addf(lines, sizeof lines, "%.0f passes in %.0f s, %.0f J, %.1f W on average", x->passes, x->secs, x->joules, x->avg_w);
            if (x->avg_mhz > 0) addf(lines, sizeof lines, ", %.0f MHz", x->avg_mhz);
            addf(lines, sizeof lines, ".");
        } else snprintf(head, sizeof head, "No score: %s.", st->stopped ? "the run was stopped" : st->wrong ? "a wrong result" : x->why[0] ? x->why : cpk_eff_why(st->eff_rc));
    }
    if (!fail[0]) {   /* (a wrong result or machine checks the rows do not tie to a core or step: still the headline) */
        if (st->wrong) snprintf(fail, sizeof fail, "FAILED: a load gave a wrong result or stopped responding");
        else for (i = 0; i < st->npts; i++)
            if (st->pts[i].mce > 0) { snprintf(fail, sizeof fail, "FAILED: machine-check errors were logged during the check"); break; }
    }
    /* (review I-1) a wrong result or machine checks are THE headline, then the per-core (per-step) lines; the check's own headline
       (stretch / boost / V/F / score) only when there is none */
    if (fail[0]) snprintf(out, n, "%s.%s%s", fail, lines[0] ? "\n" : "", lines);
    else snprintf(out, n, "%s%s%s", head, lines[0] ? "\n" : "", lines);
    {   /* (owner note n5) the run's machine checks in one line: "none during the run" (or not watched); none when some were logged (the headline) */
        const char *ml = cpk_mce_line(st);
        if (ml[0]) addf(out, n, "\n%s", ml);
    }
    {   /* another program's CPU use, in plain words: the total, or else (4.3) one program that kept a core busy. Its name is any
           bytes a program chose (busy.c turns control characters into '?'); say() escapes the markup */
        const char *w = strstr(st->warn, "another program is using ");
        double o;
        if (w && sscanf(w, "another program is using %lf", &o) == 1)
            addf(out, n, "\nAnother program used %.0f %% of the CPU during this check, so these numbers are lower than they should be. Run it again when the PC is idle.", o);
        else if (st->busy_prog[0] && st->busy_core_pct >= 106)   /* a program with several busy threads: cores, not "one core 180 %" (106 % and up prints 1.1 or more) */
            addf(out, n, "\n%.15s kept %.1f cores busy during this check, so these numbers are lower than they should be. Run it again when the PC is idle.",
                 st->busy_prog, st->busy_core_pct / 100.0);
        else if (st->busy_prog[0] && st->busy_core_pct >= BUSY_CORE_WARN_PCT)
            addf(out, n, "\n%.15s kept one core %.0f %% busy during this check, so these numbers are lower than they should be. Run it again when the PC is idle.",
                 st->busy_prog, st->busy_core_pct > 100 ? 100.0 : st->busy_core_pct);
    }
}

static void show_status(const cpk_status *st, int live)
{
    char msg[1500], line[4600];
    int rc, sev;
    say(C.warn, st->warn[0] ? st->warn : "", st->warn[0] ? 1 : 0);
    if (live) {
        say(C.status, st->status[0] ? st->status : "Starting...", 0);
        say(C.result, "Running. Nothing is concluded until the check ends.", 0);
        return;
    }
    say(C.status, st->status, st->wrong ? 2 : 0);
    rc = check_result(st, msg, sizeof msg);
    sev = rc == 1 ? 2 : rc ? 1 : 0;
    if (rc == 130) snprintf(line, sizeof line, "Stopped: the rows so far are kept; nothing is concluded from a partial run.");
    else {   /* (release, item 12) verdict first in plain words; the rule's own reason after it when it found something or is not complete */
        char plain[3000];
        plain_result(st->kind, st, plain, sizeof plain);
        if (rc == 1 || rc == 3) {
            size_t l = strlen(msg);
            while (l && msg[l - 1] == ' ') msg[--l] = 0;
            snprintf(line, sizeof line, "%s\n%s %s", plain, rc == 1 ? "Found:" : "Not complete:", msg);
        } else snprintf(line, sizeof line, "%s", plain);
    }
    say(C.result, line, sev);
}

static void render(int kind, const cpk_status *st, int live)
{
    plot_clear();
    layout_for(kind);
    switch (kind) {
    case CPK_BOOST: render_boost(st); break;
    case CPK_STRETCH: render_stretch(st); break;
    case CPK_VF: render_vf(st); break;
    default: render_eff(st); break;
    }
    show_status(st, live);
    if (C.plot_kind >= 0) gtk_widget_queue_draw(C.plot);
}

static void empty_view(int kind)
{
    static const char *const hb[1] = { "Result" };
    cpk_status z;
    memset(&z, 0, sizeof z);
    plot_clear();
    layout_for(kind);
    table_reset(1, hb);
    say(C.warn, "", 0);
    say(C.status, "No check has been run in this window yet. Pick it and press Start.", 0);
    say(C.result, "", 0);
    if (kind == CPK_EFF) { say(C.status, "No Efficiency run in this window yet. Pick it and press Start; earlier runs are listed below.", 0); }
}

static void show_kind(int kind)
{
    if (C.res[kind].have) {
        cpk_status st = C.res[kind].st;
        st.pts = C.res[kind].pts;
        render(kind, &st, 0);
    } else empty_view(kind);
}

/* ---------------------------------------------------------------- the buttons */

static void update_buttons(void)
{
    int run = cpk_active(), i;
    char t[340] = "";
    if (!C.page) return;
    gtk_widget_set_sensitive(C.start, !run && !C.gate_blocked);
    gtk_widget_set_sensitive(C.stop, run && !C.stop_us);
    gtk_widget_set_sensitive(C.save, !run && C.res[C.sel].have);
    gtk_widget_set_sensitive(C.copy, !run && C.res[C.sel].have);
    for (i = 0; i < CK_N; i++) gtk_widget_set_sensitive(C.radio[i], !run);
    if (!run && C.gate_blocked) { snprintf(t, sizeof t, "%s", C.gate_why); cap_first(t); }
    else if (run) snprintf(t, sizeof t, "A check is running: Stop ends it.");
    gtk_label_set_text(GTK_LABEL(C.reason), t);
    gtk_widget_set_visible(C.reason, t[0] != 0);
}

/* the other-load look at the gate (Start's grey-out only; cpk_start is the gate) */
static void gate_poll(void)
{
    char why[300] = "";
    if (!C.page) return;
    C.gate_blocked = !cpk_active() && lg_blocked(LG_CPU_CHECK, why, sizeof why);
    snprintf(C.gate_why, sizeof C.gate_why, "%s", C.gate_blocked ? why : "");
    update_buttons();
}
static gboolean gate_cb(gpointer d)
{
    (void)d;
    if (!C.page) { C.gate_id = 0; return G_SOURCE_REMOVE; }
    if (gtk_widget_get_mapped(C.page)) gate_poll();
    return G_SOURCE_CONTINUE;
}

static void keep_result(const cpk_status *st)
{
    ck_res *r = &C.res[st->kind];
    free(r->pts);
    r->pts = NULL;
    r->st = *st;
    if (st->npts > 0 && st->pts) {
        r->pts = malloc((size_t)st->npts * sizeof *r->pts);
        if (r->pts) memcpy(r->pts, st->pts, (size_t)st->npts * sizeof *r->pts);
        else r->st.npts = 0;
    }
    r->st.pts = r->pts;
    r->have = 1;
    if (!st->running) cpk_release_points();   /* M-9: one copy of the points, the window's: the engine's is freed */
}

static gboolean tick_cb(gpointer d)
{
    cpk_status st;
    int run;
    (void)d;
    if (!C.page) { C.tick_id = 0; return G_SOURCE_REMOVE; }
    run = cpk_tick(&st);
    if (run) {
        if (st.kind >= 0 && st.kind < CK_N && (st.npts != C.last_npts || strcmp(st.status, C.last_status))) {
            C.last_npts = st.npts;
            snprintf(C.last_status, sizeof C.last_status, "%s", st.status);
            if (C.sel != st.kind) {   /* a check started elsewhere in this process (another window of this tab): follow it */
                C.sel = st.kind;
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(C.radio[st.kind]), TRUE);
            }
            render(st.kind, &st, 1);
        }
        update_buttons();
    } else if (C.started) {   /* a check this window started has ended: keep its rows, show the result */
        C.started = 0;
        if (st.kind >= 0 && st.kind < CK_N && st.nsteps > 0) {
            keep_result(&st);
            if (st.kind == CPK_EFF) hist_show(st.eff_rc == 0 ? &st.eff : NULL);
            if (C.stop_us) { C.stop_ms = (int)((g_get_monotonic_time() - C.stop_us) / 1000); C.stop_us = 0; }
            C.sel = st.kind;
            if (C.radio[st.kind] && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(C.radio[st.kind]))) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(C.radio[st.kind]), TRUE);
            else show_kind(st.kind);
        }
        C.last_npts = -1;
        C.last_status[0] = 0;
        gate_poll();
    }
    return G_SOURCE_CONTINUE;
}

/* a yes / no question: the window's own dialog (scripted answers in a test script) */
static int ask_yes(const char *primary, const char *secondary, const char *no_label, const char *yes_label, int scripted_yes)
{
    GtkWidget *d;
    int r;
    if (scripted()) {
        fprintf(stderr, "SRS-TEST: question: %s%s%s\n", primary, secondary ? " " : "", secondary ? secondary : "");
        return scripted_yes;
    }
    d = gtk_message_dialog_new(GTK_WINDOW(ctw_window()), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", primary);
    if (secondary) gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", secondary);
    gtk_dialog_add_buttons(GTK_DIALOG(d), no_label, GTK_RESPONSE_CANCEL, yes_label, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_OK;
}

static void on_start(GtkButton *b, gpointer d)
{
    cpk_cfg c;
    char why[300], q[400], line[400];
    int rc, m, kind = C.sel;
    (void)b; (void)d;
    if (cpk_active() || C.gate_blocked) return;
    m = minutes_of(kind);
    snprintf(q, sizeof q, "This runs a CPU load for about %d minute%s. Save your work first.", m, plural(m));
    if (!ask_yes(q, NULL, "_Cancel", "_Start", g_ans_start)) { say(C.status, "Not started.", 0); return; }
    memset(&c, 0, sizeof c);
    c.kind = kind;
    if (kind == CPK_EFF) {   /* the history keeps the Curve Optimizer line the Per core page already read (never a new read here) */
        char l[300];
        ctwm_co_line(l, sizeof l);
        if (strncmp(l, "CO: not read yet", 16)) snprintf(c.co_line, sizeof c.co_line, "%s", l);
    }
    why[0] = 0;
    rc = cpk_start(&c, why, sizeof why);
    if (rc == CPK_ASK) {   /* warn, don't refuse: ask, naming the other load */
        char a[360];
        snprintf(a, sizeof a, "%s", why);
        cap_first(a);
        snprintf(q, sizeof q, "%s Start the check anyway?", a);
        if (!ask_yes(q, NULL, "_No", "_Yes, start it", g_ans_ask)) { say(C.status, "Not started.", 0); return; }
        c.asked = 1;
        why[0] = 0;
        rc = cpk_start(&c, why, sizeof why);
    }
    if (rc != 0) {
        snprintf(line, sizeof line, "Not started: %s", why[0] ? why : "the check could not start");
        say(C.warn, "", 0);
        say(C.status, line, 1);
        say(C.result, "", 0);
        gate_poll();
        return;
    }
    C.started = 1;
    C.started_kind = kind;
    C.stop_us = 0;
    C.stop_ms = -1;
    C.last_npts = -1;
    C.last_status[0] = 0;
    C.saved_note[0] = 0;
    gate_poll();
    tick_cb(NULL);
}

static void on_stop(GtkButton *b, gpointer d)
{
    (void)b; (void)d;
    if (!cpk_active()) return;
    C.stop_us = g_get_monotonic_time();
    cpk_stop();
    say(C.result, "Stopping...", 1);
    gtk_widget_set_sensitive(C.stop, FALSE);
}

static void on_radio(GtkToggleButton *t, gpointer d)
{
    int k = GPOINTER_TO_INT(d);
    if (!gtk_toggle_button_get_active(t) || !C.page) return;
    C.sel = k;
    if (!cpk_active()) show_kind(k);
    update_buttons();
}

static void on_save(GtkButton *b, gpointer d)
{
    char path[600], line[700];
    cpk_status st;
    (void)b; (void)d;
    if (!C.res[C.sel].have) return;
    st = C.res[C.sel].st;
    st.pts = C.res[C.sel].pts;
    if (cpk_save(&st, path, sizeof path) == 0) snprintf(line, sizeof line, "Saved to %s", path);
    else snprintf(line, sizeof line, "The table could not be saved to ~/.cache/srs (%s)", strerror(errno));
    snprintf(C.saved_note, sizeof C.saved_note, "%s", line);
    say(C.warn, line, strstr(line, "could not") ? 1 : 0);
}

static void on_copy(GtkButton *b, gpointer d)
{
    char *t;
    cpk_status st;
    (void)b; (void)d;
    if (!C.res[C.sel].have) return;
    st = C.res[C.sel].st;
    st.pts = C.res[C.sel].pts;
    t = cpk_report_text(&st);
    if (!t) { say(C.warn, "The result could not be copied (out of memory).", 1); return; }
    if (ctw_copy_text(t) == 0) {   /* the window's one copy path: Options > Redact masks it, it fails closed without the hook, and on "Copy failed" nothing is recorded */
        snprintf(C.copied_first, sizeof C.copied_first, "%.*s", (int)strcspn(t, "\n"), t);
        C.have_copied = 1;
    }
    free(t);
}

static void on_cmp(GtkComboBox *c, gpointer d)
{
    (void)c; (void)d;
    if (C.page && C.sel == CPK_EFF && !cpk_active()) show_kind(CPK_EFF);
}

/* ---------------------------------------------------------------- the page */

static GtkWidget *scrolled_tree(GtkWidget *tree, int h)
{
    GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sc), h);
    gtk_container_add(GTK_CONTAINER(sc), tree);
    return sc;
}

static GtkWidget *dim_label(const char *t)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 100);
    gtk_label_set_selectable(GTK_LABEL(l), FALSE);
    return l;
}

GtkWidget *ctwc_checks_page(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *hb, *intro, *row;
    GtkRadioButton *grp = NULL;
    int i;
    char t[500];
    C.page = box;
    C.sel = C.started ? C.started_kind : C.sel;
    C.stop_ms = C.stop_ms ? C.stop_ms : -1;
    C.last_npts = -1;
    C.last_status[0] = 0;
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    intro = dim_label("Checks: four timed CPU checks. Each runs a CPU load, so save your work first. One check at a time, and not beside another SRS load. Nothing here changes a setting.");
    gtk_style_context_add_class(gtk_widget_get_style_context(intro), "dim-label");
    gtk_box_pack_start(GTK_BOX(box), intro, FALSE, FALSE, 0);
    /* MNEMONIC-MENU: cpu-tuning-checks, cpu-tuning */
    {
        static const char *const labels[CK_N] = { "_Boost by core count", "Clock _stretch & frequency", "_V/F picture", "_Efficiency" };
        for (i = 0; i < CK_N; i++) {
            row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            C.radio[i] = gtk_radio_button_new_with_mnemonic_from_widget(grp, labels[i]);
            if (!grp) grp = GTK_RADIO_BUTTON(C.radio[i]);
            desc_text(i, t, sizeof t);
            C.desc[i] = dim_label(t);
            gtk_style_context_add_class(gtk_widget_get_style_context(C.desc[i]), "dim-label");
            gtk_widget_set_margin_start(C.desc[i], 26);
            gtk_box_pack_start(GTK_BOX(row), C.radio[i], FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(row), C.desc[i], FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
        }
    }
    hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    C.start = gtk_button_new_with_mnemonic("St_art");
    C.stop = gtk_button_new_with_mnemonic("S_top");
    /* MNEMONIC-END */
    C.save = gtk_button_new_with_label("Save result");
    C.copy = gtk_button_new_with_label("Copy result");
    gtk_widget_set_tooltip_text(C.save, "Save the table as a text file in ~/.cache/srs");
    gtk_widget_set_tooltip_text(C.copy, "Copy the table as text (masked by Options > Redact)");
    gtk_box_pack_start(GTK_BOX(hb), C.start, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), C.stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), C.save, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), C.copy, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), hb, FALSE, FALSE, 0);
    C.reason = dim_label("");
    C.status = dim_label("");
    C.warn = dim_label("");
    C.result = dim_label("");
    gtk_widget_set_no_show_all(C.reason, TRUE);
    gtk_widget_set_no_show_all(C.status, TRUE);
    gtk_widget_set_no_show_all(C.warn, TRUE);
    gtk_widget_set_no_show_all(C.result, TRUE);
    gtk_box_pack_start(GTK_BOX(box), C.reason, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), C.status, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), C.warn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), C.result, FALSE, FALSE, 0);
    /* (release, owner 2026-12-10: "just make the core table on that page expandable") the plot (Boost, V/F) keeps its 220 px and sits above
       the table, so it is on screen at the window's default size; the result table below takes every spare pixel of the window */
    C.plot = gtk_drawing_area_new();
    gtk_widget_set_size_request(C.plot, -1, 220);
    g_signal_connect(C.plot, "draw", G_CALLBACK(plot_draw), NULL);
    gtk_widget_set_no_show_all(C.plot, TRUE);
    gtk_box_pack_start(GTK_BOX(box), C.plot, FALSE, FALSE, 0);
    C.tree = gtk_tree_view_new();
    gtk_tree_view_set_grid_lines(GTK_TREE_VIEW(C.tree), GTK_TREE_VIEW_GRID_LINES_HORIZONTAL);
    C.tree_sc = scrolled_tree(C.tree, 0);
    tree_min_rows(C.tree, C.tree_sc, CK_MIN_ROWS);
    gtk_widget_set_vexpand(C.tree_sc, TRUE);
    gtk_box_pack_start(GTK_BOX(box), C.tree_sc, TRUE, TRUE, 0);   /* the window's spare height */
    C.cmp_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(C.cmp_box), gtk_label_new("Compare with:"), FALSE, FALSE, 0);
    C.cmp = gtk_combo_box_text_new();
    gtk_box_pack_start(GTK_BOX(C.cmp_box), C.cmp, FALSE, FALSE, 0);
    gtk_widget_set_no_show_all(C.cmp_box, TRUE);
    gtk_box_pack_start(GTK_BOX(box), C.cmp_box, FALSE, FALSE, 0);
    C.hist_lbl = dim_label("Earlier Efficiency runs (newest first):");
    gtk_widget_set_no_show_all(C.hist_lbl, TRUE);
    gtk_box_pack_start(GTK_BOX(box), C.hist_lbl, FALSE, FALSE, 0);
    C.hist_tree = gtk_tree_view_new();
    C.hist_sc = scrolled_tree(C.hist_tree, 0);
    tree_min_rows(C.hist_tree, C.hist_sc, CK_HIST_MIN_ROWS);
    gtk_widget_set_no_show_all(C.hist_sc, TRUE);
    gtk_box_pack_start(GTK_BOX(box), C.hist_sc, TRUE, TRUE, 0);   /* shares the spare height with the result table */
    for (i = 0; i < CK_N; i++) g_signal_connect(C.radio[i], "toggled", G_CALLBACK(on_radio), GINT_TO_POINTER(i));
    g_signal_connect(C.start, "clicked", G_CALLBACK(on_start), NULL);
    g_signal_connect(C.stop, "clicked", G_CALLBACK(on_stop), NULL);
    g_signal_connect(C.save, "clicked", G_CALLBACK(on_save), NULL);
    g_signal_connect(C.copy, "clicked", G_CALLBACK(on_copy), NULL);
    g_signal_connect(C.cmp, "changed", G_CALLBACK(on_cmp), NULL);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(C.radio[C.sel]), TRUE);
    hist_show(C.res[CPK_EFF].have && C.res[CPK_EFF].st.eff_rc == 0 ? &C.res[CPK_EFF].st.eff : NULL);
    show_kind(C.sel);
    C.tick_id = g_timeout_add(CK_TICK_MS, tick_cb, NULL);
    C.gate_id = g_timeout_add(CK_GATE_MS, gate_cb, NULL);
    gate_poll();
    return box;
}

void ctwc_shown(void) { gate_poll(); }

/* the window is gone: its widgets and timers go; a running check is asked to stop (a load never runs on with no window to stop it) */
void ctwc_closed(void)
{
    if (C.tick_id) g_source_remove(C.tick_id);
    if (C.gate_id) g_source_remove(C.gate_id);
    C.tick_id = C.gate_id = 0;
    if (cpk_active()) cpk_stop();
    plot_clear();
    C.page = C.start = C.stop = C.save = C.copy = C.reason = C.status = C.warn = C.result = NULL;
    C.tree = C.tree_sc = C.plot = C.cmp_box = C.cmp = C.hist_lbl = C.hist_sc = C.hist_tree = NULL;
    memset(C.radio, 0, sizeof C.radio);
    memset(C.desc, 0, sizeof C.desc);
    C.store = NULL;
    C.ncols = 0;
}

int ctw_checks_busy(void) { return cpk_active(); }

/* ask the check to stop and wait for it to end (SRS closing, a signal): at most CK_WAIT_STOP_S seconds. NOTE: this busy-waits (up to 15 s) ON THE
   GTK THREAD, so the windows freeze meanwhile: acceptable only at exit or in the signal hook, never from a button; the check lets go of its run lock and
   writes its record "stopped" itself */
void ctw_checks_stop(void)
{
    gint64 end;
    if (!cpk_active()) { cpk_tick(NULL); return; }   /* (the tick joins a runner that has ended) */
    if (testing()) fprintf(stderr, "SRS-TEST: cpu check stop asked at exit\n");
    cpk_stop();
    end = g_get_monotonic_time() + (gint64)CK_WAIT_STOP_S * G_USEC_PER_SEC;
    while (cpk_active() && g_get_monotonic_time() < end) g_usleep(20000);
    cpk_tick(NULL);
}

/* closing the window: 1 = stay (Keep running) */
int ctwc_close_guard(void)
{
    if (!cpk_active()) return 0;
    if (!ask_yes("A CPU check is still running.", "Stop it and close the window, or keep it running and stay here?", "_Keep running", "_Stop it", g_ans_close)) return 1;
    cpk_stop();
    return 0;
}

/* the main window closing (or hiding, or Quit) while a check runs: 1 = keep running and stay */
int ctwc_ask_stop(const char *where)
{
    char q[120];
    const char *a = getenv("SRS_TEST_LEAVE_ANSWER");
    if (!cpk_active()) return 0;
    if (testing() && a) {   /* tests: stop / keep without a click, as tool_leave_guard does */
        int stop = !strcmp(a, "stop");
        fprintf(stderr, "SRS-TEST: leave guard: A CPU check is still running -> %s\n", stop ? "stop" : "keep");
        if (stop) cpk_stop();
        return !stop;
    }
    snprintf(q, sizeof q, "Stop it and %s, or keep it running and stay here?", where);
    if (!ask_yes("A CPU check is still running.", q, "_Keep running", "_Stop it", 0)) return 1;
    cpk_stop();
    return 0;
}

/* ---------------------------------------------------------------- tests */

static void dump_label(FILE *f, const char *key, GtkWidget *l)
{
    const char *p = l ? g_object_get_data(G_OBJECT(l), "plain") : NULL;
    int sev = l ? GPOINTER_TO_INT(g_object_get_data(G_OBJECT(l), "sev")) : 0;
    if (l && gtk_label_get_text(GTK_LABEL(l)) && !p) p = gtk_label_get_text(GTK_LABEL(l));
    fprintf(f, "checks %s: ", key);
    for (; p && *p; p++) { if (*p == '\n') fputs(" / ", f); else fputc(*p, f); }   /* (item 12) a several-line result on one dump line */
    fprintf(f, " | color=%s\n", word_of(sev));
}

void ctwc_dump(FILE *f)
{
    GtkTreeIter it;
    GtkTreeModel *m;
    int i, row = 0, ok;
    if (!C.page) return;
    fputs("checks kinds:", f);
    for (i = 0; i < CK_N; i++) {
        char *s = g_strdup(gtk_button_get_label(GTK_BUTTON(C.radio[i]))), *a, *b;
        for (a = b = s; *a; a++) if (*a != '_') *b++ = *a;
        *b = 0;
        fprintf(f, "%s%s", i ? " |" : "", s[0] ? " " : "");
        fputs(s, f);
        g_free(s);
    }
    fputc('\n', f);
    for (i = 0; i < CK_N; i++) fprintf(f, "checks desc %d: %s\n", i, gtk_label_get_text(GTK_LABEL(C.desc[i])));
    fprintf(f, "checks selected: %d\nchecks running: %d\n", C.sel, cpk_active() ? 1 : 0);
    fprintf(f, "checks start: %s\nchecks stop: %s\n", gtk_widget_get_sensitive(C.start) ? "sensitive" : "greyed", gtk_widget_get_sensitive(C.stop) ? "sensitive" : "greyed");
    fprintf(f, "checks reason: %s\n", gtk_widget_get_visible(C.reason) ? gtk_label_get_text(GTK_LABEL(C.reason)) : "");
    dump_label(f, "status", C.status);
    dump_label(f, "warn", C.warn);
    dump_label(f, "result", C.result);
    m = gtk_tree_view_get_model(GTK_TREE_VIEW(C.tree));
    if (m) {
        fputs("checks columns:", f);
        {
            GList *cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(C.tree)), *k;
            for (k = cols; k; k = k->next) fprintf(f, " [%s]", gtk_tree_view_column_get_title(GTK_TREE_VIEW_COLUMN(k->data)));
            g_list_free(cols);
        }
        fputc('\n', f);
        for (ok = gtk_tree_model_get_iter_first(m, &it); ok; ok = gtk_tree_model_iter_next(m, &it), row++) {
            int c;
            char *col = NULL;
            fprintf(f, "checks row %d: ", row);
            for (c = 0; c < C.ncols; c++) {
                char *v = NULL;
                gtk_tree_model_get(m, &it, c, &v, -1);
                fprintf(f, "%s | ", v ? v : "");
                g_free(v);
            }
            gtk_tree_model_get(m, &it, C.ncols, &col, -1);
            fprintf(f, "color=%s\n", !col ? "default" : !strcmp(col, COL_RED) ? "red" : !strcmp(col, COL_ORANGE) ? "orange" : !strcmp(col, COL_GREEN) ? "green" : col);
            g_free(col);
        }
    }
    fprintf(f, "checks plot: %s %d points drawn\n", C.plot_kind == CPK_BOOST ? "boost" : C.plot_kind == CPK_VF ? "vf" : "none", C.plot_drawn);
    fprintf(f, "checks plot visible: %d\n", gtk_widget_get_visible(C.plot) ? 1 : 0);
    if (gtk_widget_get_visible(C.plot)) fprintf(f, "checks plot height: %d\n", gtk_widget_get_allocated_height(C.plot));
    fprintf(f, "checks hist rows: %d\n", C.nhist);
    for (i = 0; i < C.nhist; i++) fprintf(f, "checks hist %d: %.4g | %.1f W\n", i, C.hist[i].per_joule, C.hist[i].avg_w);
    {
        char *a = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(C.cmp));
        fprintf(f, "checks compare: %s\n", a ? a : "(none)");
        g_free(a);
    }
    if (C.tree && C.store) {   /* (release) the result table: its rows, how many are fully inside its own view, its height; the Details tooltip */
        GdkRectangle vis, ra;
        GtkTreeIter ti;
        int n = 0, full = 0;
        gtk_tree_view_get_visible_rect(GTK_TREE_VIEW(C.tree), &vis);
        for (ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(C.store), &ti); ok; ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(C.store), &ti)) {
            GtkTreePath *tp = gtk_tree_model_get_path(GTK_TREE_MODEL(C.store), &ti);
            gtk_tree_view_get_background_area(GTK_TREE_VIEW(C.tree), tp, NULL, &ra);   /* in bin-window coordinates */
            gtk_tree_path_free(tp);
            n++;
            if (ra.height > 0 && ra.y >= 0 && ra.y + ra.height <= vis.height) full++;
        }
        fprintf(f, "checks table: rows %d, fully visible %d, height %d, tooltip column %d\n", n, full, gtk_widget_get_allocated_height(C.tree_sc),
                gtk_tree_view_get_tooltip_column(GTK_TREE_VIEW(C.tree)));
    }
    if (C.stop_ms >= 0) fprintf(f, "checks stop-took-ms: %d\n", C.stop_ms);
    if (C.saved_note[0]) fprintf(f, "checks saved: %s\n", C.saved_note);
    if (C.have_copied) fprintf(f, "checks copied: %s\n", C.copied_first);
}

/* script commands: ck K, ckstart, ckstop, cksave, ckcopy, compare N, startans / askans yes|no, closeans stop|keep, closewin, ckwait SECS,
   winheight PX (the CPU Tuning window resized to that height). 1 = handled */
static gint64 g_ckwait_until;
int ctwc_script(const char *cmd, const char *arg)
{
    if (!testing()) return 0;
    if (!strcmp(cmd, "ck") && C.page) { int k = atoi(arg); if (k >= 0 && k < CK_N) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(C.radio[k]), TRUE); }
    else if (!strcmp(cmd, "ckstart") && C.page) gtk_button_clicked(GTK_BUTTON(C.start));
    else if (!strcmp(cmd, "ckstop") && C.page) gtk_button_clicked(GTK_BUTTON(C.stop));
    else if (!strcmp(cmd, "cksave") && C.page) gtk_button_clicked(GTK_BUTTON(C.save));
    else if (!strcmp(cmd, "ckcopy") && C.page) gtk_button_clicked(GTK_BUTTON(C.copy));
    else if (!strcmp(cmd, "compare") && C.page) gtk_combo_box_set_active(GTK_COMBO_BOX(C.cmp), atoi(arg));
    else if (!strcmp(cmd, "startans")) g_ans_start = !strcmp(arg, "yes");
    else if (!strcmp(cmd, "askans")) g_ans_ask = !strcmp(arg, "yes");
    else if (!strcmp(cmd, "closeans")) g_ans_close = !strcmp(arg, "stop");
    else if (!strcmp(cmd, "closewin")) { GtkWidget *w = ctw_window(); if (w) gtk_window_close(GTK_WINDOW(w)); }
    else if (!strcmp(cmd, "ckwait")) g_ckwait_until = g_get_monotonic_time() + (gint64)atoi(arg) * G_USEC_PER_SEC;
    else if (!strcmp(cmd, "winheight")) { GtkWidget *w = ctw_window(); int wd = 0, ht = 0; if (w) { gtk_window_get_size(GTK_WINDOW(w), &wd, &ht); gtk_window_resize(GTK_WINDOW(w), wd, atoi(arg)); } }
    else return 0;
    return 1;
}

/* 1 = the script goes on waiting (ckwait: until the check has ended, or its limit) */
int ctwc_script_waiting(void)
{
    if (!g_ckwait_until) return 0;
    if (cpk_active() || C.started) {
        if (g_get_monotonic_time() < g_ckwait_until) return 1;
        fprintf(stderr, "SRS-TEST: ckwait gave up: the check is still running\n");
    }
    g_ckwait_until = 0;
    return 0;
}
