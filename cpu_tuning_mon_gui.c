/* cpu_tuning_mon_gui.c - the Monitor and Per core pages of the CPU Tuning window (SRS 4.0 "see everything", chain C, task 13).
 *
 * Monitor: the limits band (PPT, TDC, EDC, THM with their use, VCORE, SoC, FCLK / UCLK / MCLK, eCLK, "Held back by"), the chart of
 * the last 600 samples (PPT in W and the average effective clock of the active cores in MHz, drawn with cairo) and the
 * machine-check strip. Per core: one sortable row per core (tblsort). All numbers come from the sample the sampler thread
 * posted (cpu_tuning_gui.c); nothing here reads hardware except the CO, which has a thread of its own (gtune_cpu_co, at most once
 * a minute, never while another SMU program runs).
 *
 * Never shown as clean or green: an unread PM table, a provisional row ("not read (waits for a check on a real CPU)"), a field not
 * checked on a real CPU yet (grey), a kernel log that was not read, lost, wrapped or trimmed. The PM requested clock is on a 100 MHz
 * basis (checked on a Ryzen 7 7800X3D, C-1) and is multiplied by the measured eCLK ratio; the PM effective clock is already real MHz
 * (release fix C11: cpmc_per_100).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_tuning_gui.h"

#include "cpu_smu.h"
#include "gpu_tune.h"
#include "sec.h"
#include "tblsort.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define S_NOT_READ "not read (waits for a check on a real CPU)"
#define S_UNCHECKED "(not checked on a real CPU yet)"
#define S_UNMAPPED "not mapped"
#define S_RANGE "out of range"
#define NHIST 600                 /* the chart: the last 600 samples, 10 minutes at one a second */
#define GREY "#8a8a8a"
#define C_OK "#2e9d4f"
#define C_WARN "#d9822b"
#define C_BAD "#d64545"

enum { T_PPT, T_TDC, T_EDC, T_THM, T_VCORE, T_SOC, T_FAB, T_ECLK, T_N };
static const char *const tile_cap[T_N] = { "Package power (PPT)", "Current (TDC)", "Peak current (EDC)", "Temperature (k10temp Tctl, THM limit)", "Core voltage (VCORE)",
                                           "SoC voltage", "FCLK / UCLK / MCLK", "Base clock (eCLK)" };
static const char *const tile_key[T_N] = { "PPT", "TDC", "EDC", "THM", "VCORE", "SoC", "FCLK/UCLK/MCLK", "eCLK" };

enum { PC_CORE, PC_EFF, PC_REQ, PC_VOLT, PC_TEMP, PC_POWER, PC_C0, PC_CO, PC_RANK, PC_THR, PC_N };
#define PC_CAPTION "Grey = not checked on a real CPU yet. \xE2\x98\x85 = the preferred core (the highest CPPC rank). Click a heading to sort."
static const char *const pc_title[PC_N] = { "Core", "Effective clock", "Requested clock", "Voltage", "Temperature", "Power", "C0 %", "CO", "CPPC rank", "Threads" };

typedef struct { cs_read r; char writer[64]; ctw_thr *thr; } co_job;

/* the CO answer and its once-a-minute limit belong to the process, not to a window: closing and opening the window again neither
   asks the CPU again within the minute nor forgets what was read (fix round 1, review I1 / m1) */
static struct { cs_read co; char note[200]; int busy, asked, init; gint64 last; } CO;

static struct {
    /* Monitor */
    GtkWidget *reason, *tile[T_N], *held, *status, *chart, *strip, *strip_events, *pause;
    char tile_txt[T_N][200], held_txt[300], strip_txt[500], strip_txt_shown[600], strip_col[12], reason_txt[400];
    int strip_nev;
    /* freshness (review I-3): what the band shows is live only while the sampler runs and keeps up */
    int tile_grey[T_N], dim, paused, resuming;
    const char *held_col, *strip_colr;
    gint64 last_us, mapped_us;
    char status_txt[260], live_txt[260], paused_at[16];
    guint tick;
    double ppt[NHIST], clk[NHIST];
    int hn, hhead, clk_src;                    /* history length, next slot; clk_src: 1 = SMU effective clock, 2 = cpufreq */
    double ppt_limit;
    /* the newest sample */
    cpm_sample s;
    int have, have_k;
    mcm_counts k;
    int ncpus[CT_MAX_CORES], cpus[CT_MAX_CORES][CT_MAX_SMT];
    /* Per core */
    GtkListStore *store;
    GtkWidget *view, *co_btn, *co_line, *caption;
    GtkTreeViewColumn *pcol[PC_N];             /* (n2) Requested, Power and C0 are shown only while a core has a value for them */
    cs_read co;
    char co_note[200];
    int co_busy, co_asked;
    gint64 co_last;
    int nrows;
} M;


/* ---------------------------------------------------------------- small helpers */

static GtkWidget *lbl(const char *t, const char *cls)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (cls) gtk_style_context_add_class(gtk_widget_get_style_context(l), cls);
    return l;
}

static void set_markup(GtkWidget *l, const char *text, const char *color, int bold)
{
    char *e = g_markup_escape_text(text, -1), *m;
    m = g_strdup_printf("<span%s%s%s%s>%s</span>", color ? " foreground=\"" : "", color ? color : "", color ? "\"" : "", bold ? " weight=\"bold\"" : "", e);
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_free(m);
    g_free(e);
}

static const cpm_field *fld(const cpm_sample *s, int id)
{
    int i, n;
    const cpm_field *f = cpm_fields(s->pm.version, &n);
    for (i = 0; f && i < n; i++) if (f[i].id == id) return &f[i];
    return NULL;
}

static const cpm_cfield *cfld(const cpm_sample *s, int id)
{
    int i, n;
    const cpm_cfield *f = cpm_cfields(s->pm.version, &n);
    for (i = 0; f && i < n; i++) if (f[i].id == id) return &f[i];
    return NULL;
}

/* the sentence that says why the SMU numbers are not there and what to do (never a number, never 0) */
static void pm_reason(const cpm_sample *s, char *b, size_t n)
{
    const char *w = s->pm_why;
    if (s->pm_ok) { b[0] = 0; return; }
    if (strstr(w, "needs the ryzen_smu driver"))
        snprintf(b, n, "The SMU readings (limits, voltages, clocks per core) need the ryzen_smu driver. Install it (for example the ryzen_smu-dkms package) "
                       "and load it, then open this window again. Until then the numbers that come from it are not read.");
    else if (strstr(w, "test mode"))
        snprintf(b, n, "The SMU readings are not read: %s.", w);
    else snprintf(b, n, "The SMU readings are not read: %s.", w[0] ? w : "no reason was given");
}

/* ---------------------------------------------------------------- the limits band */

/* a PM field's state; unchecked = 1 when the row is not yet checked on a real CPU (it is then shown grey with its mark) */
static int pm_state(const cpm_sample *s, int id, double *v, int *unchecked)
{
    const cpm_field *f;
    int st;
    if (!s->pm_ok) return CPM_NOT_READ;
    st = cpm_get(&s->pm, id, v);
    f = fld(s, id);
    if (f && !f->checked && unchecked) *unchecked = 1;
    return st;
}

static const char *st_word(int st)
{
    switch (st) {
    case CPM_OUT_OF_RANGE: return S_RANGE;
    case CPM_NOT_READ: return S_NOT_READ;
    default: return S_UNMAPPED;
    }
}

/* the four limit tiles: "55.5 W of 140 W (40 %)" only when both the value and the limit are read; else why not */
static void limit_text(const cpm_sample *s, int i, char *b, size_t n, int *grey)
{
    static const int lf[4] = { CPMF_PPT, CPMF_TDC, CPMF_EDC, -1 }, ll[4] = { CPMF_PPT_LIMIT, CPMF_TDC_LIMIT, CPMF_EDC_LIMIT, CPMF_THM_LIMIT };
    static const char *const unit[4] = { "W", "A", "A", "\xC2\xB0" "C" };
    double v;
    int stl, stv = CPM_OK, unchecked = 0;
    *grey = 1;
    if (!s->pm_ok) { snprintf(b, n, "not read"); return; }
    stl = pm_state(s, ll[i], &v, &unchecked);
    if (lf[i] >= 0) stv = pm_state(s, lf[i], &v, &unchecked);
    else if (s->tctl < 0) stv = CPM_NOT_MAPPED;
    if (stl == CPM_NOT_READ || stv == CPM_NOT_READ) snprintf(b, n, "%s", S_NOT_READ);
    else if (stl == CPM_OUT_OF_RANGE || stv == CPM_OUT_OF_RANGE) snprintf(b, n, "%s", S_RANGE);
    else if (stl != CPM_OK || stv != CPM_OK) snprintf(b, n, "%s", i == CPM_USE_THM && s->tctl < 0 ? "not read (no k10temp Tctl found)" : S_UNMAPPED);
    else if (s->use[i] < 0) snprintf(b, n, "not known");
    else {
        snprintf(b, n, "%.1f %s of %.0f %s (%.0f %%)", s->limit_value[i], unit[i], s->limit_limit[i], unit[i], s->use[i]);
        if (unchecked) { size_t l = strlen(b); snprintf(b + l, n - l, " %s", S_UNCHECKED); }
        else *grey = 0;
    }
}

/* the limit alone ("140 W"), as a profile would hold it: only when it was read; else why not (the same words as limit_text) */
static void limit_value_text(const cpm_sample *s, int i, char *b, size_t n)
{
    static const int ll[4] = { CPMF_PPT_LIMIT, CPMF_TDC_LIMIT, CPMF_EDC_LIMIT, CPMF_THM_LIMIT };
    static const char *const unit[4] = { "W", "A", "A", "\xC2\xB0" "C" };
    double v;
    int st, unchecked = 0;
    if (!s->pm_ok) { snprintf(b, n, "not read"); return; }
    st = pm_state(s, ll[i], &v, &unchecked);
    if (st == CPM_OK) snprintf(b, n, "%.0f %s%s%s", v, unit[i], unchecked ? " " : "", unchecked ? S_UNCHECKED : "");
    else snprintf(b, n, "%s", st_word(st));
}

/* what the Limits and Profiles tabs (cpu_tuning_gui.c) show: the same decode as the Monitor, never a second rule */
void ctwm_limit_text(const cpm_sample *s, int i, char *b, size_t n) { int g; limit_text(s, i, b, n, &g); }
void ctwm_limit_value_text(const cpm_sample *s, int i, char *b, size_t n) { limit_value_text(s, i, b, n); }

static void volt_text(const cpm_sample *s, int id, char *b, size_t n, int *grey)
{
    double v;
    int unchecked = 0, st = pm_state(s, id, &v, &unchecked);
    *grey = 1;
    if (!s->pm_ok) snprintf(b, n, "not read");
    else if (st == CPM_OK) {
        snprintf(b, n, "%.3f V", v);
        if (unchecked) { size_t l = strlen(b); snprintf(b + l, n - l, " %s", S_UNCHECKED); } else *grey = 0;
    } else snprintf(b, n, "%s", st_word(st));
}

static void fab_text(const cpm_sample *s, char *b, size_t n, int *grey)
{
    static const int id[3] = { CPMF_FCLK, CPMF_UCLK, CPMF_MCLK };
    static const char *const nm[3] = { "FCLK", "UCLK", "MCLK" };
    double v[3];
    int st[3], i, ok = 0, unchecked = 0;
    *grey = 1;
    if (!s->pm_ok) { snprintf(b, n, "not read"); return; }
    for (i = 0; i < 3; i++) { st[i] = pm_state(s, id[i], &v[i], &unchecked); ok += st[i] == CPM_OK; }
    if (ok == 3) {
        snprintf(b, n, "%.0f / %.0f / %.0f MHz", v[0], v[1], v[2]);
        if (unchecked) { size_t l = strlen(b); snprintf(b + l, n - l, " %s", S_UNCHECKED); } else *grey = 0;
        return;
    }
    b[0] = 0;
    for (i = 0; i < 3; i++) {
        char t[80];
        if (st[i] == CPM_OK) snprintf(t, sizeof t, "%s %.0f MHz", nm[i], v[i]); else snprintf(t, sizeof t, "%s %s", nm[i], st_word(st[i]));
        snprintf(b + strlen(b), n - strlen(b), "%s%s", i ? ", " : "", t);
    }
}

/* "Held back by": cpu_mon.c's one rule (cpm_held_back: green only with all four limits read and checked) */
static void held_text(const cpm_sample *s, char *b, size_t n, const char **col)
{
    switch (cpm_held_back(s, b, n)) {
    case CPM_HELD_CLEAN: *col = C_OK; break;
    case CPM_HELD_NAMED: *col = C_WARN; break;
    default: *col = GREY; break;
    }
}

/* the band and the strip as they should look now: dim = not live (paused, waiting for the first reading after a pause, or no reading
   for 3 s): every tile, "Held back by" and the strip are grey, and the strip says it is not watching */
static void render_state(void)
{
    int i;
    for (i = 0; i < T_N; i++) set_markup(M.tile[i], M.tile_txt[i], (M.dim || M.tile_grey[i]) ? GREY : NULL, 0);
    set_markup(M.held, M.held_txt, M.dim ? GREY : M.held_col, !M.dim && strcmp(M.held_col, GREY) != 0);
    if (M.strip) {
        char t[600];
        const char *col = M.dim ? GREY : M.strip_colr;
        snprintf(t, sizeof t, "%s%s", M.strip_txt, M.dim ? (M.paused ? " (paused: not watching)" : " (no new reading: not watching)") : "");
        set_markup(gtk_expander_get_label_widget(GTK_EXPANDER(M.strip)), t, col, strcmp(col, GREY) != 0);
        snprintf(M.strip_col, sizeof M.strip_col, "%s", !strcmp(col, C_OK) ? "green" : !strcmp(col, C_BAD) ? "red" : !strcmp(col, C_WARN) ? "orange" : "grey");
        snprintf(M.strip_txt_shown, sizeof M.strip_txt_shown, "%s", t);
    }
}

static void status_set(const char *t)
{
    snprintf(M.status_txt, sizeof M.status_txt, "%s", t);
    gtk_label_set_text(GTK_LABEL(M.status), t);
}

/* paused, resuming or stale: decided from the clock, once a second and whenever something changes */
static void freshness(void)
{
    gint64 now = g_get_monotonic_time(), from = M.last_us > M.mapped_us ? M.last_us : M.mapped_us;
    int dim, secs = from ? (int)((now - from) / G_USEC_PER_SEC) : 0;
    char t[260];
    if (!M.status) return;
    if (M.paused) {
        snprintf(t, sizeof t, "Paused at %s: the numbers below are not updating (nothing is being read).", M.paused_at);
        dim = 1;
    } else if (M.resuming) {
        snprintf(t, sizeof t, "Reading again...");
        dim = 1;
    } else if (M.have && secs >= 3 && gtk_widget_get_mapped(M.chart)) {
        snprintf(t, sizeof t, "No new reading for %d s: the numbers below are old.", secs);
        dim = 1;
    } else { dim = 0; snprintf(t, sizeof t, "%s", M.live_txt); }
    M.dim = dim;
    status_set(t);
    render_state();
}

static gboolean fresh_tick(gpointer d) { (void)d; if (M.status) freshness(); return M.status ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE; }

void ctwm_paused(int paused)
{
    if (!M.status) return;
    if (paused && !M.paused) {
        GDateTime *n = g_date_time_new_now_local();
        char *f = g_date_time_format(n, "%H:%M:%S");
        snprintf(M.paused_at, sizeof M.paused_at, "%s", f ? f : "");
        g_free(f);
        g_date_time_unref(n);
    }
    M.paused = paused;
    M.resuming = !paused;   /* the old numbers stay grey until the first new reading */
    freshness();
}

static void band_update(const cpm_sample *s)
{
    int i;
    char b[300];
    const char *col;
    for (i = 0; i < 4; i++) limit_text(s, i, M.tile_txt[i], sizeof M.tile_txt[i], &M.tile_grey[i]);
    volt_text(s, CPMF_VCORE, M.tile_txt[T_VCORE], sizeof M.tile_txt[T_VCORE], &M.tile_grey[T_VCORE]);
    volt_text(s, CPMF_VDDCR_SOC, M.tile_txt[T_SOC], sizeof M.tile_txt[T_SOC], &M.tile_grey[T_SOC]);
    fab_text(s, M.tile_txt[T_FAB], sizeof M.tile_txt[T_FAB], &M.tile_grey[T_FAB]);
    if (s->base_mhz > 0) { snprintf(M.tile_txt[T_ECLK], sizeof M.tile_txt[T_ECLK], "%.1f MHz (x %.3f of 100 MHz)", s->base_mhz, s->ratio); M.tile_grey[T_ECLK] = 0; }
    else { snprintf(M.tile_txt[T_ECLK], sizeof M.tile_txt[T_ECLK], "not measured (needs an invariant TSC and ACPI CPPC nominal_freq)"); M.tile_grey[T_ECLK] = 1; }
    held_text(s, M.held_txt, sizeof M.held_txt, &col);
    M.held_col = col;
    pm_reason(s, M.reason_txt, sizeof M.reason_txt);
    gtk_label_set_text(GTK_LABEL(M.reason), M.reason_txt);
    gtk_widget_set_visible(M.reason, M.reason_txt[0] != 0);
    if (s->pm_ok) snprintf(b, sizeof b, "SMU PM table: %s%s. Updated once a second.", s->pm_why[0] ? s->pm_why : "read",
                           s->pm_age_s > 0.05 ? " (the limiter's copy from a moment ago)" : "");
    else snprintf(b, sizeof b, "Updated once a second.");
    snprintf(M.live_txt, sizeof M.live_txt, "%s", b);
    freshness();
}

/* ---------------------------------------------------------------- the machine-check strip */

static void strip_update(const mcm_counts *k, int have_k)
{
    char t[500], ev[2400] = "";
    const char *col;
    int i, bad, shown;
    if (!have_k) { snprintf(t, sizeof t, "Machine checks: reading the kernel log..."); col = GREY; }
    else if (!k->checked) { snprintf(t, sizeof t, "Machine checks: not checked - %s", k->why[0] ? k->why : "the kernel log was not read"); col = C_WARN; }
    else {
        const char *since = k->wrapped && k->journal_pending ? "since the oldest kept line, for now (reading the journal...)" :
                            k->wrapped ? "since the oldest kept line" : k->trimmed ? "(newest lines only)" :
                            k->journal ? "since boot (kernel log and journal)" : "since boot";   /* (n4) which source was read */
        int nd = k->total.undecoded, sev = k->total.uncorr_or_deferred + k->total.uncorrected + k->total.deferred;
        if (k->total.uncorrected || k->total.deferred)
            snprintf(t, sizeof t, "Machine checks %s: %d corrected, %d uncorrected, %d deferred", since, k->total.corrected, k->total.uncorrected, k->total.deferred);
        else snprintf(t, sizeof t, "Machine checks %s: %d corrected, %d uncorrected or deferred", since, k->total.corrected, k->total.uncorr_or_deferred);
        if (nd) snprintf(t + strlen(t), sizeof t - strlen(t), ", %d logged but not decoded", nd);
        if (k->lost) snprintf(t + strlen(t), sizeof t - strlen(t), " - some kernel lines were lost: errors may have been missed");
        col = (sev || nd) ? C_BAD : k->total.corrected ? C_WARN : (k->lost || k->wrapped || k->trimmed || k->why[0]) ? C_WARN : C_OK;
    }
    snprintf(M.strip_txt, sizeof M.strip_txt, "%s", t);
    M.strip_colr = col;
    render_state();
    bad = have_k && k->checked ? k->total.corrected + k->total.uncorr_or_deferred + k->total.uncorrected + k->total.deferred + k->total.undecoded : 0;
    shown = have_k && k->checked ? k->nlast : 0;
    M.strip_nev = shown;
    /* (n4, fix round 1 I-1) first what the journal did with a wrapped log (before the list, so a long list cannot cut it off),
       then one of: not read / no reports / the newest reports */
    if (have_k && k->checked && k->wrapped && k->journal_pending)
        snprintf(ev, sizeof ev, "The kernel log has wrapped; this boot's older lines are being read from the systemd journal.\n");
    else if (have_k && k->checked && k->wrapped && k->journal_why[0])
        snprintf(ev, sizeof ev, "The kernel log has wrapped and %s.\n", k->journal_why);
    if (!have_k || !k->checked) snprintf(ev, sizeof ev, "%s", have_k ? "The kernel log was not read, so SRS cannot say whether there were machine-check errors." : "");
    else if (!shown) snprintf(ev + strlen(ev), sizeof ev - strlen(ev), "No machine-check reports in the kernel log lines that were read%s.", k->journal ? " (and the systemd journal's older ones)" : "");
    else {
        snprintf(ev + strlen(ev), sizeof ev - strlen(ev), "Newest first%s:\n", bad > shown ? " (the newest ones shown)" : "");
        for (i = 0; i < shown && strlen(ev) < sizeof ev - 420; i++) {
            char one[400];
            mcm_line(&k->last[i], one, sizeof one);
            snprintf(ev + strlen(ev), sizeof ev - strlen(ev), "%s\n", one);
        }
    }
    gtk_label_set_text(GTK_LABEL(M.strip_events), ev);
}

/* ---------------------------------------------------------------- the chart */

static void push_history(const cpm_sample *s)
{
    double v, sum = 0;
    int i, n = 0, m = s->ncore < CPM_MAXC ? s->ncore : CPM_MAXC;
    M.ppt[M.hhead] = (s->pm_ok && cpm_get(&s->pm, CPMF_PPT, &v) == CPM_OK) ? v : NAN;
    M.ppt_limit = (s->pm_ok && cpm_get(&s->pm, CPMF_PPT_LIMIT, &v) == CPM_OK) ? v : NAN;
    M.clk_src = 0;
    if (s->pm_ok) {   /* the cores that were not resting, as the table gives the clock */
        for (i = 0; i < m; i++) { double c = cpm_core_mhz(s, CPMC_CLK_EFF, i); if (c >= 0) { sum += c; n++; } }
        if (n) M.clk_src = 1;
    }
    if (!n) {   /* no table: the measured cpufreq clock of the cores that report one */
        sum = 0;
        for (i = 0; i < s->ncore; i++) if (s->cur_mhz[i] > 0) { sum += s->cur_mhz[i]; n++; }
        if (n) M.clk_src = 2;
    }
    M.clk[M.hhead] = n ? sum / n : NAN;
    M.hhead = (M.hhead + 1) % NHIST;
    if (M.hn < NHIST) M.hn++;
}

static double nice_ceil(double v, double step) { return v <= 0 ? step : ceil(v / step) * step; }

static void txt(cairo_t *cr, PangoLayout *l, double x, double y, double align, const char *s, double r, double g, double b)
{
    int w = 0, h = 0;
    pango_layout_set_text(l, s, -1);
    pango_layout_get_pixel_size(l, &w, &h);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_move_to(cr, x - align * w, y);
    pango_cairo_show_layout(cr, l);
}

static void line_series(cairo_t *cr, const double *v, double x0, double pw, double y0, double ph, double ymax)
{
    int i, started = 0;
    for (i = 0; i < M.hn; i++) {
        double val = v[(M.hhead - M.hn + i + NHIST) % NHIST], x, y;
        if (isnan(val)) { started = 0; continue; }
        x = x0 + pw * (1.0 - (double)(M.hn - 1 - i) / (NHIST - 1));
        y = y0 + ph * (1.0 - fmin(val, ymax) / ymax);
        if (!started) { cairo_move_to(cr, x, y); started = 1; } else cairo_line_to(cr, x, y);
    }
    cairo_stroke(cr);
}

static gboolean chart_draw(GtkWidget *w, cairo_t *cr, gpointer d)
{
    const double L = 52, R = 62, T = 30, B = 24;
    double W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w), pw = W - L - R, ph = H - T - B, pmax = 0, cmax = 0;
    PangoLayout *l = gtk_widget_create_pango_layout(w, NULL);
    char t[200];
    int i, np = 0, nc = 0;
    (void)d;
    cairo_set_source_rgb(cr, 0.067, 0.082, 0.102);
    cairo_rectangle(cr, 0, 0, W, H);
    cairo_fill(cr);
    if (pw < 60 || ph < 40) { g_object_unref(l); return FALSE; }
    for (i = 0; i < M.hn; i++) {
        double p = M.ppt[(M.hhead - M.hn + i + NHIST) % NHIST], c = M.clk[(M.hhead - M.hn + i + NHIST) % NHIST];
        if (!isnan(p)) { np++; if (p > pmax) pmax = p; }
        if (!isnan(c)) { nc++; if (c > cmax) cmax = c; }
    }
    if (!isnan(M.ppt_limit) && np && M.ppt_limit > pmax) pmax = M.ppt_limit;
    pmax = nice_ceil(pmax, 25);
    cmax = nice_ceil(cmax < 1000 ? 1000 : cmax, 500);
    cairo_set_line_width(cr, 1);
    for (i = 0; i <= 4; i++) {   /* the grid, and the two axes: PPT on the left, the clock on the right */
        double y = floor(T + ph * i / 4.0) + 0.5;
        cairo_set_source_rgba(cr, 1, 1, 1, 0.12);
        cairo_move_to(cr, L, y); cairo_line_to(cr, L + pw, y); cairo_stroke(cr);
        snprintf(t, sizeof t, "%.0f", pmax * (4 - i) / 4.0);
        txt(cr, l, L - 6, y - 7, 1, t, 0.91, 0.57, 0.18);
        snprintf(t, sizeof t, "%.0f", cmax * (4 - i) / 4.0);
        txt(cr, l, L + pw + 6, y - 7, 0, t, 0.17, 0.70, 0.64);
    }
    txt(cr, l, L, H - 18, 0, "-10 min", 0.6, 0.65, 0.7);
    txt(cr, l, L + pw, H - 18, 1, "now", 0.6, 0.65, 0.7);
    txt(cr, l, L - 6, 4, 1, "W", 0.91, 0.57, 0.18);
    txt(cr, l, L + pw + 6, 4, 0, "MHz", 0.17, 0.70, 0.64);
    cairo_save(cr);
    cairo_rectangle(cr, L, T, pw, ph);
    cairo_clip(cr);
    cairo_set_line_width(cr, 2);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_source_rgb(cr, 0.91, 0.57, 0.18);
    line_series(cr, M.ppt, L, pw, T, ph, pmax);
    cairo_set_source_rgb(cr, 0.17, 0.70, 0.64);
    line_series(cr, M.clk, L, pw, T, ph, cmax);
    cairo_restore(cr);
    if (np) {
        double last = M.ppt[(M.hhead - 1 + NHIST) % NHIST];
        if (isnan(last)) snprintf(t, sizeof t, "Power (PPT): not read now");
        else snprintf(t, sizeof t, "Power (PPT): %.1f W", last);
    } else snprintf(t, sizeof t, "Power (PPT): not read");
    txt(cr, l, L + 8, 6, 0, t, np ? 0.91 : 0.55, np ? 0.57 : 0.58, np ? 0.18 : 0.6);
    if (nc) {
        double last = M.clk[(M.hhead - 1 + NHIST) % NHIST];
        if (isnan(last)) snprintf(t, sizeof t, "Clock: not read now");
        else snprintf(t, sizeof t, "Clock (average of active cores, %s): %.0f MHz", M.clk_src == 1 ? "SMU" : "cpufreq", last);
    } else snprintf(t, sizeof t, "Clock: not read");
    txt(cr, l, L + 260, 6, 0, t, nc ? 0.17 : 0.55, nc ? 0.70 : 0.58, nc ? 0.64 : 0.6);
    if (!M.hn) txt(cr, l, L + pw / 2, T + ph / 2 - 8, 0.5, "Waiting for the first reading...", 0.6, 0.65, 0.7);
    g_object_unref(l);
    return FALSE;
}

/* ---------------------------------------------------------------- Monitor page */

static void on_pause(GtkToggleButton *b, gpointer d)
{
    (void)d;
    ctw_sampler_pause(gtk_toggle_button_get_active(b));
}

static void on_chart_map(GtkWidget *w, gpointer d) { (void)w; (void)d; M.mapped_us = g_get_monotonic_time(); }   /* shown again: a grace second for the next reading */

GtkWidget *ctwm_monitor_page(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *grid, *cap, *bar;
    int i;
    memset(&M.tile, 0, sizeof M.tile);
    M.hn = M.hhead = 0;
    M.have = M.have_k = 0;
    M.ppt_limit = NAN;
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    M.reason = lbl("", NULL);
    gtk_label_set_line_wrap(GTK_LABEL(M.reason), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(M.reason), 90);
    gtk_widget_set_no_show_all(M.reason, TRUE);
    gtk_box_pack_start(GTK_BOX(box), M.reason, FALSE, FALSE, 0);
    /* MNEMONIC-MENU: cpu-tuning-monitor, cpu-tuning */
    bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    cap = lbl("What holds the CPU back", "srs-val");
    gtk_box_pack_start(GTK_BOX(bar), cap, FALSE, FALSE, 0);
    M.pause = gtk_toggle_button_new_with_mnemonic("Pa_use");
    gtk_widget_set_tooltip_text(M.pause, "Stop reading and keep the numbers and the chart as they are (nothing is read while paused)");
    g_signal_connect(M.pause, "toggled", G_CALLBACK(on_pause), NULL);
    gtk_box_pack_end(GTK_BOX(bar), M.pause, FALSE, FALSE, 0);
    /* MNEMONIC-END */
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);
    grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    for (i = 0; i < T_N; i++) {
        int r = i / 2, c = (i % 2) * 2;
        GtkWidget *cl = lbl(tile_cap[i], "dim-label");
        M.tile[i] = lbl("reading...", NULL);
        gtk_label_set_line_wrap(GTK_LABEL(M.tile[i]), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(M.tile[i]), 46);
        gtk_widget_set_hexpand(M.tile[i], TRUE);
        gtk_grid_attach(GTK_GRID(grid), cl, c, r, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), M.tile[i], c + 1, r, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(box), grid, FALSE, FALSE, 0);
    {
        GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_pack_start(GTK_BOX(hb), lbl("Held back by:", "srs-val"), FALSE, FALSE, 0);
        M.held = lbl("reading...", NULL);
        gtk_label_set_line_wrap(GTK_LABEL(M.held), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(M.held), 90);
        gtk_box_pack_start(GTK_BOX(hb), M.held, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), hb, FALSE, FALSE, 0);
    }
    M.status = lbl("", "dim-label");
    gtk_label_set_line_wrap(GTK_LABEL(M.status), TRUE);
    gtk_box_pack_start(GTK_BOX(box), M.status, FALSE, FALSE, 0);
    M.chart = gtk_drawing_area_new();
    gtk_widget_set_size_request(M.chart, 320, 220);
    gtk_widget_set_vexpand(M.chart, TRUE);
    g_signal_connect(M.chart, "draw", G_CALLBACK(chart_draw), NULL);
    gtk_box_pack_start(GTK_BOX(box), M.chart, TRUE, TRUE, 0);
    cap = lbl("The last 600 readings (10 minutes). Power is the package power (PPT) in watts; the clock is the average of the cores that were not resting, "
              "the effective clock as the SMU table measures it (already real MHz, whatever the base clock). "
              "Without the SMU table the cpufreq clock is drawn instead.", "dim-label");
    gtk_label_set_line_wrap(GTK_LABEL(cap), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(cap), 100);
    gtk_box_pack_start(GTK_BOX(box), cap, FALSE, FALSE, 0);
    M.strip = gtk_expander_new(NULL);
    {
        GtkWidget *sl = lbl("Machine checks: reading the kernel log...", NULL);
        gtk_label_set_line_wrap(GTK_LABEL(sl), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(sl), 100);
        gtk_expander_set_label_widget(GTK_EXPANDER(M.strip), sl);
    }
    M.strip_events = lbl("", "dim-label");
    gtk_label_set_line_wrap(GTK_LABEL(M.strip_events), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(M.strip_events), 110);
    gtk_label_set_selectable(GTK_LABEL(M.strip_events), TRUE);
    gtk_container_add(GTK_CONTAINER(M.strip), M.strip_events);
    gtk_widget_set_tooltip_text(M.strip, "Click to list the machine-check reports (newest first)");
    gtk_box_pack_start(GTK_BOX(box), M.strip, FALSE, FALSE, 0);
    snprintf(M.strip_txt, sizeof M.strip_txt, "Machine checks: reading the kernel log...");
    snprintf(M.strip_col, sizeof M.strip_col, "grey");
    M.strip_colr = GREY;
    M.held_col = GREY;
    M.mapped_us = g_get_monotonic_time();
    g_signal_connect(M.chart, "map", G_CALLBACK(on_chart_map), NULL);
    M.tick = g_timeout_add(1000, fresh_tick, NULL);
    return box;
}

/* ---------------------------------------------------------------- Per core page */

static int sort_cmp(GtkTreeModel *m, GtkTreeIter *a, GtkTreeIter *b, gpointer d)
{
    int col = GPOINTER_TO_INT(d), sid, mx, my;
    GtkSortType ord;
    char *x = NULL, *y = NULL;
    int r;
    gtk_tree_model_get(m, a, col, &x, -1);
    gtk_tree_model_get(m, b, col, &y, -1);
    gtk_tree_sortable_get_sort_column_id(GTK_TREE_SORTABLE(m), &sid, &ord);
    mx = ts_missing(x ? x : "");
    my = ts_missing(y ? y : "");
    if (mx || my) {   /* empty and "-" always sort last (GTK flips the answer for a descending sort, so flip it first) */
        r = mx && my ? 0 : mx ? 1 : -1;
        if (ord == GTK_SORT_DESCENDING) r = -r;
    } else r = ts_cmp(x ? x : "", y ? y : "");
    g_free(x);
    g_free(y);
    return r;
}

static gboolean pc_tooltip(GtkWidget *w, gint x, gint y, gboolean kb, GtkTooltip *tip, gpointer d)
{
    GtkTreePath *p = NULL;
    GtkTreeViewColumn *c = NULL;
    GtkTreeModel *m;
    GtkTreeIter it;
    gint bx, by;
    int col;
    char *v = NULL;
    gboolean ok = FALSE;
    (void)d; (void)kb;
    gtk_tree_view_convert_widget_to_bin_window_coords(GTK_TREE_VIEW(w), x, y, &bx, &by);
    if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), bx, by, &p, &c, NULL, NULL) || !c) return FALSE;
    col = (int)(long)g_object_get_data(G_OBJECT(c), "pc-col");
    m = gtk_tree_view_get_model(GTK_TREE_VIEW(w));
    if (gtk_tree_model_get_iter(m, &it, p)) {
        gtk_tree_model_get(m, &it, col, &v, -1);
        if (v && !strcmp(v, "-") && col == PC_REQ) { gtk_tooltip_set_text(tip, "not read for this core in this reading"); ok = TRUE; }
        else if (v && !strcmp(v, "-") && (col == PC_POWER || col == PC_C0)) { gtk_tooltip_set_text(tip, "not mapped for this PM table"); ok = TRUE; }
        else if (col == PC_CO) {
            char line[300];
            cs_line(&CO.co, line, sizeof line);
            if (CO.note[0]) snprintf(line, sizeof line, "%s", CO.note);
            gtk_tooltip_set_text(tip, line);
            ok = TRUE;
        } else if (col == PC_RANK) { gtk_tooltip_set_text(tip, "CPPC rank: the starred core is the preferred core (the highest rank): the scheduler tries it first"); ok = TRUE; }
    }
    g_free(v);
    gtk_tree_path_free(p);
    return ok;
}

static void co_request(int force);
static void on_co_btn(GtkButton *b, gpointer d) { (void)b; (void)d; co_request(1); }

/* the CO sentence above the table (cs_line), or the note when another SMU program runs, or "not read yet" */
void ctwm_co_line(char *t, size_t n)
{
    if (CO.note[0]) snprintf(t, n, "%s", CO.note);
    else if (!CO.asked) snprintf(t, n, "CO: not read yet");
    else cs_line(&CO.co, t, n);
}

/* one core's CO as its cell shows it: a number, "reading...", or the state word (never 0 for a core that was not read); 1 = a number */
int ctwm_co_cell(int core, char *b, size_t n)
{
    int v;
    if (CO.note[0]) { snprintf(b, n, "not read (another SMU program runs)"); return 0; }
    if (!CO.asked || CO.co.state == COS_UNREAD) { snprintf(b, n, "reading..."); return 0; }
    if (CO.co.state == COS_OK) {
        if (cs_co_of(&CO.co, core, &v)) { snprintf(b, n, "%d", v); return 1; }
        snprintf(b, n, "-");
        return 0;
    }
    snprintf(b, n, "%s", cs_short(CO.co.state));
    return 0;
}

static void co_line_show(void)
{
    char t[320];
    if (!M.co_line) return;
    ctwm_co_line(t, sizeof t);
    gtk_label_set_text(GTK_LABEL(M.co_line), t);
}

GtkWidget *ctwm_percore_page(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *sc, *hb;
    GType types[PC_N * 2 + 1];
    int i;
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    for (i = 0; i < PC_N * 2; i++) types[i] = G_TYPE_STRING;
    types[PC_N * 2] = G_TYPE_INT;   /* the core's place in the sample: the view may be sorted, the rows are found by this */
    M.store = gtk_list_store_newv(PC_N * 2 + 1, types);
    M.view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(M.store));
    for (i = 0; i < PC_N; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(pc_title[i], r, "text", i, "foreground", PC_N + i, NULL);
        g_object_set_data(G_OBJECT(c), "pc-col", (gpointer)(long)i);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_column_set_sort_column_id(c, i);
        gtk_tree_view_append_column(GTK_TREE_VIEW(M.view), c);
        M.pcol[i] = c;
        if (i == PC_REQ || i == PC_POWER || i == PC_C0) gtk_tree_view_column_set_visible(c, FALSE);   /* until a reading has a value for them */
        gtk_tree_sortable_set_sort_func(GTK_TREE_SORTABLE(M.store), i, sort_cmp, GINT_TO_POINTER(i), NULL);
    }
    gtk_widget_set_has_tooltip(M.view, TRUE);
    g_signal_connect(M.view, "query-tooltip", G_CALLBACK(pc_tooltip), NULL);
    sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(sc), M.view);
    gtk_widget_set_vexpand(sc, TRUE);
    gtk_widget_set_size_request(sc, 300, 200);
    gtk_box_pack_start(GTK_BOX(box), sc, TRUE, TRUE, 0);
    M.caption = lbl(PC_CAPTION, "dim-label");
    gtk_label_set_line_wrap(GTK_LABEL(M.caption), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(M.caption), 100);
    gtk_box_pack_start(GTK_BOX(box), M.caption, FALSE, FALSE, 0);
    hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    /* MNEMONIC-MENU: cpu-tuning-percore, cpu-tuning */
    M.co_btn = gtk_button_new_with_mnemonic("Re_fresh CO");
    gtk_widget_set_tooltip_text(M.co_btn, "Read each core's Curve Optimizer value from the CPU again (read only; at most once every 10 seconds)");
    g_signal_connect(M.co_btn, "clicked", G_CALLBACK(on_co_btn), NULL);
    /* MNEMONIC-END */
    gtk_box_pack_start(GTK_BOX(hb), M.co_btn, FALSE, FALSE, 0);
    M.co_line = lbl("", "dim-label");
    gtk_label_set_line_wrap(GTK_LABEL(M.co_line), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(M.co_line), 90);
    gtk_box_pack_start(GTK_BOX(hb), M.co_line, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), hb, FALSE, FALSE, 0);
    if (!CO.init) { CO.init = 1; CO.co.state = COS_UNREAD; CO.co.codename = -1; }
    M.nrows = 0;
    co_line_show();
    return box;
}

/* (n2) Requested, Power and C0 only while a core has a value for them (cpu_mon.c's one rule, cpm_percore_shown), and the caption says
   which are left out and why */
static void percore_columns(const cpm_sample *s)
{
    char hid[300], cap[600];
    if (M.pcol[PC_REQ]) gtk_tree_view_column_set_visible(M.pcol[PC_REQ], cpm_percore_shown(s, CPM_PCOL_REQ));
    if (M.pcol[PC_POWER]) gtk_tree_view_column_set_visible(M.pcol[PC_POWER], cpm_percore_shown(s, CPM_PCOL_POWER));
    if (M.pcol[PC_C0]) gtk_tree_view_column_set_visible(M.pcol[PC_C0], cpm_percore_shown(s, CPM_PCOL_C0));
    cpm_percore_hidden(s, hid, sizeof hid);
    snprintf(cap, sizeof cap, "%s%s%s", hid, hid[0] ? " " : "", PC_CAPTION);
    if (M.caption) gtk_label_set_text(GTK_LABEL(M.caption), cap);
}

static void core_cells(const cpm_sample *s, int i, char t[PC_N][120], const char *g[PC_N])
{
    int j, best = -1, worst = -1, ok = s->pm_ok && i < CPM_MAXC;
    const cpm_cfield *cv = cfld(s, CPMC_VOLT), *ct = cfld(s, CPMC_TEMP), *cc = cfld(s, CPMC_CLK_EFF);
    for (j = 0; j < PC_N; j++) { t[j][0] = 0; g[j] = NULL; }
    snprintf(t[PC_CORE], 120, "Core %d", s->core[i]);
    if (ok && s->pm.chave[CPMC_CLK_EFF][i] == CPM_OK) {
        double m = cpm_core_mhz(s, CPMC_CLK_EFF, i);
        if (m < 0) snprintf(t[PC_EFF], 120, "resting"); else snprintf(t[PC_EFF], 120, "%.0f MHz", m);
        if (cc && !cc->checked) g[PC_EFF] = GREY;
    } else if (s->cur_mhz[i] >= 0) snprintf(t[PC_EFF], 120, "%d MHz (cpufreq)", s->cur_mhz[i]);
    else snprintf(t[PC_EFF], 120, "-");
    if (ok && s->pm.chave[CPMC_CLK_REQ][i] == CPM_OK) {   /* clk_req = 317+i, confirmed at C-1 (the busy / requested-side clock) */
        const cpm_cfield *cr = cfld(s, CPMC_CLK_REQ);
        double m = cpm_core_mhz(s, CPMC_CLK_REQ, i);
        if (m < 0) snprintf(t[PC_REQ], 120, "resting"); else snprintf(t[PC_REQ], 120, "%.0f MHz", m);
        if (cr && !cr->checked) g[PC_REQ] = GREY;
    } else { snprintf(t[PC_REQ], 120, "-"); g[PC_REQ] = GREY; }   /* a table without the row: not mapped (the caption and the tooltip say so) */
    if (ok && s->pm.chave[CPMC_VOLT][i] == CPM_OK) { snprintf(t[PC_VOLT], 120, "%.3f V", s->pm.c[CPMC_VOLT][i]); if (cv && !cv->checked) g[PC_VOLT] = GREY; }
    else snprintf(t[PC_VOLT], 120, "-");
    if (ok && s->pm.chave[CPMC_TEMP][i] == CPM_OK) { snprintf(t[PC_TEMP], 120, "%.1f \xC2\xB0" "C", s->pm.c[CPMC_TEMP][i]); if (ct && !ct->checked) g[PC_TEMP] = GREY; }
    else snprintf(t[PC_TEMP], 120, "-");
    snprintf(t[PC_POWER], 120, "-"); g[PC_POWER] = GREY;
    snprintf(t[PC_C0], 120, "-"); g[PC_C0] = GREY;
    ctwm_co_cell(s->core[i], t[PC_CO], 120);
    if (!CO.note[0] && CO.asked && CO.co.state != COS_UNREAD && CO.co.state != COS_OK) g[PC_CO] = GREY;
    for (j = 0; j < s->ncore; j++) {
        if (s->rank[j] < 0) continue;
        if (best < 0 || s->rank[j] > s->rank[best]) best = j;
        if (worst < 0 || s->rank[j] < s->rank[worst]) worst = j;
    }
    if (s->rank[i] < 0) snprintf(t[PC_RANK], 120, "-");
    else if (best >= 0 && s->rank[best] > s->rank[worst] && s->rank[i] == s->rank[best]) snprintf(t[PC_RANK], 120, "\xE2\x98\x85 %d", s->rank[i]);
    else snprintf(t[PC_RANK], 120, "%d", s->rank[i]);
    for (j = 0; j < CT_MAX_SMT && M.cpus[i][j] >= 0 && (M.ncpus[i] > j); j++) snprintf(t[PC_THR] + strlen(t[PC_THR]), 120 - strlen(t[PC_THR]), "%s%d", j ? "," : "", M.cpus[i][j]);
    if (!t[PC_THR][0]) snprintf(t[PC_THR], 120, "%d", s->cpu0[i]);
}

static void percore_update(const cpm_sample *s)
{
    GtkTreeIter it;
    int i, j;
    if (!M.store) return;
    percore_columns(s);
    if (M.nrows != s->ncore) {   /* the core count changed (first sample): rebuild */
        gtk_list_store_clear(M.store);
        for (i = 0; i < s->ncore; i++) { gtk_list_store_append(M.store, &it); gtk_list_store_set(M.store, &it, PC_N * 2, i, -1); }
        M.nrows = s->ncore;
    }
    if (gtk_tree_model_get_iter_first(GTK_TREE_MODEL(M.store), &it)) {
        do {
            char t[PC_N][120];
            const char *g[PC_N];
            int idx = -1;
            gtk_tree_model_get(GTK_TREE_MODEL(M.store), &it, PC_N * 2, &idx, -1);
            if (idx < 0 || idx >= s->ncore) continue;
            core_cells(s, idx, t, g);
            for (j = 0; j < PC_N; j++) gtk_list_store_set(M.store, &it, j, t[j], PC_N + j, g[j], -1);
        } while (gtk_tree_model_iter_next(GTK_TREE_MODEL(M.store), &it));
    }
    co_line_show();
}

/* ---------------------------------------------------------------- the CO read (a thread of its own) */

static gboolean co_done(gpointer p)
{
    co_job *j = p;
    CO.busy = 0;
    if (j->writer[0]) snprintf(CO.note, sizeof CO.note, "CO: not read while %s runs (it shares the SMU buffer); read when it has stopped", j->writer);
    else { CO.co = j->r; CO.note[0] = 0; }
    CO.last = g_get_monotonic_time();
    if (M.store) {
        if (M.co_btn) gtk_widget_set_sensitive(M.co_btn, TRUE);
        if (M.have) percore_update(&M.s); else co_line_show();
        ctw_ro_refresh();   /* the Curve Optimizer and Profiles tabs show the same answer */
    }
    g_free(j);
    return G_SOURCE_REMOVE;
}

static gpointer co_main(gpointer p)
{
    co_job *j = p;
    ctw_thr *t = j->thr;   /* j belongs to co_done once it is queued */
    if (gtune_cpu_co_writer(j->writer, sizeof j->writer)) g_idle_add(co_done, j);   /* warn, don't refuse: not while another SMU program runs */
    else {
        gtune_cpu_co(&j->r);
        g_idle_add(co_done, j);
    }
    ctw_worker_done(t, "CO worker");   /* the very last thing: SRS joins this thread at exit (ctw_shutdown) */
    return NULL;
}

/* at most once a minute on its own, once every 10 s when asked for */
static void co_request(int force)
{
    gint64 now = g_get_monotonic_time();
    co_job *j;
    if (CO.busy || !M.store) return;
    if (CO.last && now - CO.last < (force ? 10 : 60) * G_USEC_PER_SEC) return;
    j = g_new0(co_job, 1);
    CO.busy = 1;
    CO.asked = 1;
    if (M.co_btn) gtk_widget_set_sensitive(M.co_btn, FALSE);
    if (!ctw_worker_start("srs-ctw-co", co_main, j, &j->thr)) {
        memset(&j->r, 0, sizeof j->r);
        j->r.codename = -1;
        j->r.state = COS_FAILED;
        snprintf(j->r.why, sizeof j->r.why, "SRS could not start a thread to read it");
        co_done(j);
    }
}

void ctwm_co_wanted(void) { co_request(0); }

/* ---------------------------------------------------------------- the window's calls */

void ctwm_update(const cpm_sample *s, const mcm_counts *k, int have_k, const int (*cpus)[CT_MAX_SMT], const int *ncpus)
{
    int i, j;
    if (!M.tile[0]) return;   /* the window is gone */
    M.s = *s;
    M.have = 1;
    M.last_us = g_get_monotonic_time();
    M.resuming = 0;
    if (!M.paused && M.dim) { M.dim = 0; }
    if (have_k) { M.k = *k; M.have_k = 1; }
    for (i = 0; i < CT_MAX_CORES && i < s->ncore; i++) {
        M.ncpus[i] = ncpus[i];
        for (j = 0; j < CT_MAX_SMT; j++) M.cpus[i][j] = cpus[i][j];
    }
    push_history(s);
    band_update(s);
    strip_update(&M.k, M.have_k);
    gtk_widget_queue_draw(M.chart);
    percore_update(s);
}

void ctwm_closed(void)
{
    if (M.tick) g_source_remove(M.tick);
    memset(&M, 0, sizeof M);
}

char *ctwm_report_text(void)
{
    char *buf = NULL, *r, *body;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    srs_out o;
    if (!f) return NULL;
    fprintf(f, "[cpu-monitor]  [hardware]\n\n");
    if (M.have) {
        char *bb = NULL;
        size_t bl = 0;
        FILE *g = open_memstream(&bb, &bl);
        if (g) {
            so_text_init(&o, g);
            cpm_render_monitor(&o, &M.s, CO.co.state == COS_OK ? &CO.co : NULL);
            if (o.col) fputc('\n', g);
            fclose(g);
            body = bb ? bb : (char *)"";
            if (!strncmp(body, "srs-gui - ", 10)) {   /* the page's first line names this PC: a copied report leaves it out */
                char *nl = strchr(body, '\n');
                body = nl ? nl + 1 : body + strlen(body);
                while (*body == '\n') body++;
            }
            fputs(body, f);
            free(bb);
        }
    } else fprintf(f, "No reading yet.\n");
    fprintf(f, "\n\n[machine-checks]  [hardware]\n\n");
    if (M.have_k) {
        char *bb = NULL;
        size_t bl = 0;
        FILE *g = open_memstream(&bb, &bl);
        if (g) {
            so_text_init(&o, g);
            mcm_render(&o, &M.k);
            if (o.col) fputc('\n', g);
            fclose(g);
            fputs(bb ? bb : "", f);
            free(bb);
        }
    } else fprintf(f, "Not read yet.\n");
    fputs("\n", f);
    fclose(f);
    r = g_strdup(buf ? buf : "");
    free(buf);
    return r;
}

/* ---------------------------------------------------------------- tests */

void ctwm_dump(FILE *f)
{
    GtkTreeIter it;
    int i, j, n = 0;
    fprintf(f, "reason: %s\n", M.reason_txt);
    for (i = 0; i < T_N; i++) fprintf(f, "tile %s: %s\n", tile_key[i], M.tile_txt[i]);
    fprintf(f, "held-back: %s\n", M.held_txt);
    { int i, g = 0; for (i = 0; i < T_N; i++) g += M.dim || M.tile_grey[i]; fprintf(f, "status: %s\ndim: %d\ntiles-grey: %d\n", M.status_txt, M.dim, g); }
    fprintf(f, "mce: %s\nmce-color: %s\nmce-events: %d\nmce-expanded: %d\n", M.strip_txt_shown, M.strip_col, M.strip_nev,
            M.strip ? gtk_expander_get_expanded(GTK_EXPANDER(M.strip)) : 0);
    {   /* (fix round 1, I-1) the text under the strip, its line breaks as " / " */
        const char *e = M.strip_events ? gtk_label_get_text(GTK_LABEL(M.strip_events)) : "";
        fputs("mce-events-text: ", f);
        for (; e && *e; e++) { if (*e == '\n') { if (e[1]) fputs(" / ", f); } else fputc(*e, f); }
        fputc('\n', f);
    }
    fprintf(f, "chart: n=%d ppt=%.1f clk=%.0f src=%d\n", M.hn, M.hn ? M.ppt[(M.hhead - 1 + NHIST) % NHIST] : -1.0, M.hn ? M.clk[(M.hhead - 1 + NHIST) % NHIST] : -1.0, M.clk_src);
    if (!M.store) { fprintf(f, "rows: 0\n"); return; }
    n = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(M.store), NULL);
    fprintf(f, "rows: %d\ncolumns:", n);
    for (i = 0; i < PC_N; i++) if (!M.pcol[i] || gtk_tree_view_column_get_visible(M.pcol[i])) fprintf(f, " [%s]", pc_title[i]);   /* (n2) the columns shown */
    fprintf(f, "\n");
    for (i = 0; i < n && gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(M.store), &it, NULL, i); i++) {
        int first = 1;
        fprintf(f, "row %d:", i);
        for (j = 0; j < PC_N; j++) {
            char *v = NULL, *g = NULL;
            if (M.pcol[j] && !gtk_tree_view_column_get_visible(M.pcol[j])) continue;   /* a hidden column's cells are not on screen */
            gtk_tree_model_get(GTK_TREE_MODEL(M.store), &it, j, &v, PC_N + j, &g, -1);
            fprintf(f, "%s %s%s", first ? "" : " |", v ? v : "", g ? "~" : "");
            first = 0;
            g_free(v);
            g_free(g);
        }
        fprintf(f, "\n");
    }
    fprintf(f, "co: %s\ncaption: %s\n", M.co_line ? gtk_label_get_text(GTK_LABEL(M.co_line)) : "", M.caption ? gtk_label_get_text(GTK_LABEL(M.caption)) : "");
}
