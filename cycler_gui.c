/* cycler_gui.c - the Core Cycler tab (SRS 3.2); see cycler_gui.h. It only drives the engine (cycler.h): every number and
 * every sentence about a run comes from cc_tick / cc_record_get / cc_render.
 *
 * Threads: all cc_* calls come from the GTK main thread, except cc_stop, which runs in a thread of its own (it waits for
 * the workers, 1-3 s). While that thread runs, the main thread calls only cc_active(); the thread's end is handled in an
 * idle callback on the main thread (or by cycler_tab_shutdown when the main loop has already ended).
 * 3.2 (design 13): each core's CO is read when the tab is shown (its "map": not when the window builds it; at most once a
 * minute; not while a Core Cycler run is going anywhere; not while a known SMU writer such as ZenTune runs - then the line
 * says so and Start reads it), at Start and at Resume (always, with the shared-buffer warning when such a program runs),
 * in a thread of its own
 * (gpu_tune.c gtune_cpu_co asks SRS's GPU service, up to ~3 s); its end comes back in an idle callback, which shows the
 * line above the table and, for Start / Resume, hands the reading to the engine (cc_co_reading) and starts the run.
 *
 * Tests (SRS_TESTING=1 only): SRS_TEST_CYCLER_AUTOSTART=1 starts a run once the tab is built (core 0, the Integer load;
 * only with SRS_TEST_CYCLER_SECS and a made-up SRS_TEST_SYSFS_ROOT, so it can never start a real Quick run);
 * SRS_TEST_CYCLER_SCRIPT=FILE + SRS_TEST_CYCLER_LOG=FILE drive the tab and write what it shows (commands: dump, press
 * NAME, force-start, wait-running S, wait-idle S, wait-result ROW TEXT S, pause MS, gpu-gate, menu-copy, co-reread (3.2: the tab's own
 * CO read again, as when it is shown after a minute), close-tab, close-window, quit); SRS_TEST_CONFIRM_ANSWER=yes|no answers the question before Start / Resume (said on standard error).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cycler_gui.h"
#include "cycler.h"
#include "load_gate.h"   /* 4.0: lg_blocked(LG_CYCLER) - the CO search, Memory Test, a CPU check */
#include "cpu_loads.h"
#include "cpu_topo.h"
#include "cpu_smu.h"
#include "gpu_tune.h"       /* gtune_cpu_co: the CO read through SRS's GPU service (3.2) */
#include "gpu_tune_gui.h"   /* tests: gtune_search_begin (the gate on SRS Burner's searches) */
#include "gpu_tune_run.h"   /* gtr_running: Start waits for an SRS Burner search (here or in another SRS) */
#include "sec.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { COL_CORE, COL_CPUS, COL_CO, COL_RESULT, COL_FAILED, COL_MCE, COL_CLOCK, COL_TEMP, COL_COLOR, COL_TIP, COL_N };   /* COL_TIP: markup, NULL = none */
static const char *const col_title[8] = { "Core", "CPUs", "CO", "Result", "Failed load / after", "Errors (MCE)", "Top clock", "Max temp" };
static const char *const load_tip[CL_N] = {
    "Whole-number arithmetic with answers known in advance, checked on every sweep",
    "Decimal-number (floating-point) arithmetic that checks its own results",
    "256-bit vector multiply-add (AVX2 and FMA), checked",
    "512-bit vector multiply-add (AVX-512), checked",
    "SHA-256 hashing with answers known in advance, checked on every digest",
    "Short bursts of work with idle gaps in between: the clock jumps up and down, where some cores fail that pass a steady load",
};

static struct {
    GtkWidget *page, *cpu, *co, *radio[4], *spin, *est, *load[CL_N], *threads;
    GtkWidget *b_start, *b_stop, *b_skip, *b_copy, *b_guide;
    GtkWidget *banner, *ban_text, *b_resume, *b_over, *b_dismiss;
    GtkWidget *view, *status, *verdict;
    GtkListStore *store;
    guint timer;
    int mine;                     /* a run started or resumed in this tab is going (until its final cc_tick) */
    GThread *sth;                 /* the Stop thread (cc_stop), NULL = none */
    int have;                     /* st / cfg hold a run (this one, or the last one from its record) */
    cc_status st;                 /* what the table shows */
    cc_cfg cfg;                   /* its settings */
    char saved[1100];             /* the finished run's summary file */
    char note[400];               /* "Not started - ...": shown instead of the status until the next run */
    char *copied;                 /* the last Copy report text (tests read it) */
    int ncores;
    ct_core all[CT_MAX_CORES];    /* the cores (read once, when the tab is built: no sysfs reads on every tick) */
    int building;                 /* the controls are being set from a record: no estimate updates meanwhile */
    cs_read co_now;               /* the latest CO reading (3.2): the line above the table */
    int co_busy;                  /* a CO reading is under way (1 the tab's, 2 Start / Resume wait for it) */
    char co_note[220];            /* the line instead of co_now's when the tab's own read was skipped ("" = none) */
    gint64 co_last;               /* when the tab last read it by itself (monotonic, us; 0 = never): at most once a minute */
    int verdict_color;            /* C_* of the verdict line shown (tests read it) */
    int co_tip_raw;               /* the CO line's tooltip shows raw answer words (tests read it) */
} G;
static cycler_hooks H;

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

void cycler_tab_hooks(const cycler_hooks *h) { if (h) H = *h; }

/* ---- the settings ---- */
static void fmt_est(double s, char *b, size_t n)
{
    if (s < 90) snprintf(b, n, "%.0f s", s);
    else if (s < 90 * 60) snprintf(b, n, "%.0f min", s / 60);
    else {
        snprintf(b, n, "%.1f h", s / 3600);
        if (strlen(b) > 4 && !strcmp(b + strlen(b) - 4, ".0 h")) memmove(b + strlen(b) - 4, " h", 3);
    }
}
static int nloads(const cc_cfg *c)
{
    int l, n = 0;
    for (l = 0; l < CL_N; l++) if ((c->loads & (1u << l)) && cl_available(l)) n++;
    return n;
}
/* seconds one core takes (one round of Overnight) */
static double core_seconds(const cc_cfg *c)
{
    int n = nloads(c);
    return (double)cc_step_seconds(c, n) * n * (c->threads == CC_T_CYCLE ? 3 : 1);
}
static void cfg_from_ui(cc_cfg *c)
{
    int i;
    cc_cfg_default(c);
    for (i = 0; i < 4; i++) if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.radio[i]))) c->preset = i;
    gtk_spin_button_update(GTK_SPIN_BUTTON(G.spin));
    c->minutes = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(G.spin));
    c->loads = 0;
    for (i = 0; i < CL_N; i++) if (cl_available(i) && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.load[i]))) c->loads |= 1u << i;
    i = gtk_combo_box_get_active(GTK_COMBO_BOX(G.threads));
    c->threads = i == 1 ? CC_T_BOTH : i == 2 ? CC_T_CYCLE : CC_T_ONE;
    c->ncores = 0;
}
static void est_update(void)
{
    static const char *const name[2] = { "Quick", "Standard" };
    cc_cfg c, p;
    char a[40], b[40], t[400];
    int i, n;
    double per;
    if (G.building || !G.page) return;
    cfg_from_ui(&c);
    n = G.ncores > 0 ? G.ncores : 1;
    for (i = 0; i < 2; i++) {   /* the radio labels follow the loads and Threads chosen */
        p = c;
        p.preset = i;
        fmt_est(core_seconds(&p) * n, a, sizeof a);
        snprintf(t, sizeof t, "%s (~%s)", name[i], a);
        gtk_button_set_label(GTK_BUTTON(G.radio[i]), t);
    }
    gtk_widget_set_sensitive(G.spin, c.preset == CC_CUSTOM);
    per = core_seconds(&c);
    if (!nloads(&c)) snprintf(t, sizeof t, "Choose at least one load.");
    else {
        fmt_est(per, a, sizeof a);
        fmt_est(per * n, b, sizeof b);
        if (c.preset == CC_OVERNIGHT)
            snprintf(t, sizeof t, "One round: about %s for %d core%s (%s per core); rounds repeat until you press Stop.", b, n, n == 1 ? "" : "s", a);
        else
            snprintf(t, sizeof t, "About %s in all for %d core%s (%s per core), then up to 5 min waiting for errors the kernel reports late.",
                     b, n, n == 1 ? "" : "s", a);
    }
    gtk_label_set_text(GTK_LABEL(G.est), t);
}
static void cfg_to_ui(const cc_cfg *c)
{
    int i;
    G.building = 1;
    if (c->preset >= CC_QUICK && c->preset <= CC_CUSTOM) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G.radio[c->preset]), TRUE);
    if (c->minutes >= 1 && c->minutes <= 120) gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.spin), c->minutes);
    for (i = 0; i < CL_N; i++) if (cl_available(i)) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G.load[i]), (c->loads & (1u << i)) != 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(G.threads), c->threads == CC_T_BOTH ? 1 : c->threads == CC_T_CYCLE ? 2 : 0);
    G.building = 0;
    est_update();
}
static void on_setting(GtkWidget *w, gpointer d) { (void)w; (void)d; est_update(); }

/* ---- the table, the status and the verdict ---- */
static const char *const col_pass = "#26a269", *const col_fail = "#c01c28", *const col_run = "#d9730d", *const col_dim = "#77767b";

static void row_cells(const cc_row *r, char cc[8][160], const char **color)
{
    const ct_core *all = G.all;
    int k, j, n = G.ncores;
    const char *ln = G.st.cur_load >= 0 && G.st.cur_load < CL_N ? cl_name[G.st.cur_load] : "-";
    snprintf(cc[0], sizeof cc[0], "%d", r->core);
    cc[1][0] = 0;
    for (k = 0; k < n; k++)
        if (all[k].index == r->core)
            for (j = 0; j < all[k].ncpu; j++) snprintf(cc[1] + strlen(cc[1]), sizeof cc[1] - strlen(cc[1]), "%s%d", j ? "," : "", all[k].cpu[j]);
    if (!cc[1][0]) snprintf(cc[1], sizeof cc[1], "-");
    if (r->co != CS_CO_NONE) snprintf(cc[2], sizeof cc[2], r->co > 0 ? "+%d" : "%d", r->co);   /* the CO when the run started */
    else snprintf(cc[2], sizeof cc[2], "%s", cs_short(G.st.co_state));
    snprintf(cc[4], sizeof cc[4], "-");
    switch (r->state) {
    case CC_PASS: snprintf(cc[3], sizeof cc[3], "Pass"); *color = col_pass; break;
    case CC_FAIL: {
        const char *fl = r->failed_load >= 0 && r->failed_load < CL_N ? cl_name[r->failed_load] : NULL;
        snprintf(cc[3], sizeof cc[3], "FAIL");
        *color = col_fail;
        if (fl && r->failed_after_s >= 0) {
            int t = (int)(r->failed_after_s + 0.5);
            if (t >= 60) snprintf(cc[4], sizeof cc[4], "%s / %d m %d s - %s", fl, t / 60, t % 60, r->why);
            else snprintf(cc[4], sizeof cc[4], "%s / %d s - %s", fl, t, r->why);
        } else if (fl) snprintf(cc[4], sizeof cc[4], "%s - %s", fl, r->why);
        else snprintf(cc[4], sizeof cc[4], "%s", r->why);
        break;
    }
    case CC_SKIP: snprintf(cc[3], sizeof cc[3], "Skipped"); *color = col_dim; snprintf(cc[4], sizeof cc[4], "%s", r->why); break;
    case CC_RUN: {
        static const char *const step[3] = { "first thread, ", "second thread, ", "both threads, " };
        int ts = G.st.cur_thread_step;
        if (!G.st.running && G.st.rec_kind == CC_REC_LIVE) {   /* the record of a run still going (another SRS window) */
            snprintf(cc[3], sizeof cc[3], "%s", G.st.rec_own ? "testing..." : "testing (another SRS window)");
            *color = col_run;
            snprintf(cc[4], sizeof cc[4], "%s", ln);
            break;
        }
        if (!G.st.running) {   /* a record cut short (crash, SRS ended without Stop): the core it was on, as the banner says */
            snprintf(cc[3], sizeof cc[3], "interrupted");
            *color = G.st.rec_kind == CC_REC_CRASH ? col_fail : col_dim;
            snprintf(cc[4], sizeof cc[4], "%s - the run ended while this core was tested", ln);
            break;
        }
        snprintf(cc[3], sizeof cc[3], "testing...");
        *color = col_run;
        snprintf(cc[4], sizeof cc[4], "%s, %s%.0f s left", ln, G.cfg.threads == CC_T_CYCLE && ts >= 0 && ts <= 2 ? step[ts] : "", G.st.step_left_s);
        break;
    }
    default:
        snprintf(cc[3], sizeof cc[3], "%s", G.st.running || G.st.rec_kind == CC_REC_LIVE ? "waiting" : "not tested");
        *color = col_dim;
        if (r->why[0]) snprintf(cc[4], sizeof cc[4], "%s", r->why);
        break;
    }
    if (!G.st.errors_checked) snprintf(cc[5], sizeof cc[5], "not checked");
    else snprintf(cc[5], sizeof cc[5], "%d%s", r->mce, r->late ? " (late)" : "");
    if (r->top_mhz > 0) snprintf(cc[6], sizeof cc[6], "%d MHz", r->top_mhz); else snprintf(cc[6], sizeof cc[6], "-");
    if (r->max_temp_c >= 0) snprintf(cc[7], sizeof cc[7], "%d\xC2\xB0" "C", r->max_temp_c); else snprintf(cc[7], sizeof cc[7], "-");
}

/* the whole report as text (cc_render; what Copy report gives and the saved summary holds); g_free it */
static char *report_text(void)
{
    char *buf = NULL, *r;
    size_t len = 0;
    FILE *f;
    srs_out o;
    if (!G.have || !(f = open_memstream(&buf, &len))) return NULL;
    so_text_init(&o, f);
    cc_render(&o, &G.st, &G.cfg);
    if (o.col) fputc('\n', f);
    fclose(f);
    r = g_strdup(buf ? buf : "");
    free(buf);
    return r;
}

static void table_fill(void)
{
    GtkTreeModel *m = GTK_TREE_MODEL(G.store);
    GtkTreeIter it;
    int i, n = gtk_tree_model_iter_n_children(m, NULL), same = n == (G.have ? G.st.nrows : 0);
    char *rep, *v;
    if (!same) gtk_list_store_clear(G.store);
    for (i = 0; G.have && i < G.st.nrows; i++) {
        char cc[8][160];
        const char *color = NULL;
        /* 4.3: the row's interrupt note as its tooltip (device names come from /proc/interrupts: escaped for the markup);
           a row without one shows the table's own tooltip */
        char *tip = G.st.row[i].irq_note[0] ? g_markup_printf_escaped("Interrupts: %s", G.st.row[i].irq_note) : NULL;
        row_cells(&G.st.row[i], cc, &color);
        if (same) gtk_tree_model_iter_nth_child(m, &it, NULL, i); else gtk_list_store_append(G.store, &it);
        gtk_list_store_set(G.store, &it, COL_CORE, cc[0], COL_CPUS, cc[1], COL_CO, cc[2], COL_RESULT, cc[3], COL_FAILED, cc[4],
                           COL_MCE, cc[5], COL_CLOCK, cc[6], COL_TEMP, cc[7], COL_COLOR, color, COL_TIP, tip, -1);
        g_free(tip);
    }
    /* the verdict line is cc_render's own: one wording for the tab, Copy report, the summary file and the command line
       (not drawn while the run goes: the status line says what is going on, and the cores stay undisturbed) */
    if (G.st.running) { gtk_widget_hide(G.verdict); return; }
    rep = report_text();
    v = rep ? strstr(rep, "Verdict") : NULL;
    if (v) { char *e = strchr(v, '\n'); if (e) *e = 0; }
    gtk_label_set_text(GTK_LABEL(G.verdict), v ? v : "");
    gtk_widget_set_visible(G.verdict, v != NULL);
    g_free(rep);
    {   /* its colour as the report draws it (green only for a pass nothing makes less certain) */
        int vc = cc_verdict_color(&G.st, &G.cfg);
        const char *hex = vc == C_GREEN ? col_pass : vc == C_RED ? col_fail : vc == C_ORANGE ? col_run : NULL;
        PangoAttrList *a = pango_attr_list_new();
        pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        if (hex) {
            GdkRGBA rgba;
            if (gdk_rgba_parse(&rgba, hex))
                pango_attr_list_insert(a, pango_attr_foreground_new((guint16)(rgba.red * 65535), (guint16)(rgba.green * 65535), (guint16)(rgba.blue * 65535)));
        }
        gtk_label_set_attributes(GTK_LABEL(G.verdict), a);
        pango_attr_list_unref(a);
        G.verdict_color = vc;
    }
}

static void status_update(void)
{
    char t[1600];
    if (G.sth) snprintf(t, sizeof t, "Stopping... (the load ends and the run record is written; this takes a few seconds)");
    else if (G.co_busy == 2) snprintf(t, sizeof t, "Reading each core's CO from the CPU, then the run starts...");
    else if (G.note[0]) snprintf(t, sizeof t, "%s", G.note);
    else if (!G.have) snprintf(t, sizeof t, "Not run yet. Choose the time and the loads, then press Start. Nothing runs until you press Start.");
    else if (!G.mine && G.saved[0]) snprintf(t, sizeof t, "%s Summary saved to %s", G.st.status, G.saved);
    else snprintf(t, sizeof t, "%s", G.st.status);
    if (G.have && G.st.errors_checked && G.st.log_lost && !G.sth && !G.note[0])
        snprintf(t + strlen(t), sizeof t - strlen(t), " Some kernel log lines were lost - errors may have been missed.");
    gtk_label_set_text(GTK_LABEL(G.status), t);
}

/* why Start cannot start now (a load in this window, an SRS Burner search, a Core Cycler run in another SRS window); NULL = it can.
   Start, Resume and Start over are greyed with this as their tooltip; may_start still refuses with a plain line when one
   of them begins between the tick and the click */
static const char *blocked(char *tip, size_t n)
{
    const char *other = H.other_load ? H.other_load() : NULL;
    if (other) snprintf(tip, n, "%s is running - wait for it or press Stop on its page", other);
    else if (gtr_running(NULL, NULL, 0)) snprintf(tip, n, "An SRS Burner search is running - wait for it or press Stop on its page");
    else if (cc_running_anywhere()) snprintf(tip, n, "A Core Cycler run is going in another SRS window - stop it there first (one run per PC)");
    else if (lg_blocked(LG_CYCLER, tip, n)) {   /* 4.0 (Task 10): a CO search, Memory Test, a CPU check (this or another SRS window) */
        if (n) tip[0] = (char)toupper((unsigned char)tip[0]);
    } else return NULL;
    return tip;
}

static void sens(void)
{
    int stopping = G.sth != NULL, running = G.mine, idle = !running && !stopping && G.co_busy != 2, i;
    char tip[300];
    const char *other = idle ? blocked(tip, sizeof tip) : NULL;
    gtk_widget_set_sensitive(G.b_start, idle && !other);
    gtk_widget_set_tooltip_text(G.b_start, other ? tip : "Start testing the cores one at a time with these settings (asks first)");
    gtk_widget_set_tooltip_text(G.b_resume, other ? tip : "Go on with that run: the cores it finished keep their results (asks first)");
    gtk_widget_set_tooltip_text(G.b_over, other ? tip : "Forget that run and start a new one with the settings above (asks first)");
    gtk_widget_set_sensitive(G.b_stop, running && !stopping);
    gtk_widget_set_sensitive(G.b_skip, running && !stopping && G.st.phase == 1);
    gtk_widget_set_sensitive(G.b_copy, G.have);
    gtk_widget_set_sensitive(G.b_resume, idle && !other);
    gtk_widget_set_sensitive(G.b_over, idle && !other);
    for (i = 0; i < 4; i++) gtk_widget_set_sensitive(G.radio[i], idle);
    for (i = 0; i < CL_N; i++) gtk_widget_set_sensitive(G.load[i], idle);
    gtk_widget_set_sensitive(G.threads, idle);
    if (!idle) gtk_widget_set_sensitive(G.spin, FALSE);
    else gtk_widget_set_sensitive(G.spin, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.radio[CC_CUSTOM])));
}

static void refresh(void)
{
    if (!G.page) return;
    table_fill();
    status_update();
    sens();
}

static void banner_show(const char *text, int crash)
{
    gtk_label_set_text(GTK_LABEL(G.ban_text), text);
    gtk_widget_set_visible(G.b_resume, crash);
    gtk_widget_set_visible(G.b_over, crash);
    gtk_widget_show(G.banner);
}

/* ---- a run ends ---- */
/* the run is over (by itself, or Stop's thread has been joined): the final status, the summary file, the other pages */
static void finish_run(int gui)
{
    if (!G.mine) return;
    cc_tick(&G.st);   /* running is 0: the final record has been written */
    G.mine = 0;
    G.have = 1;
    {   /* the summary is a file the user may share: masked when Options > Redact is on, like Copy report (the flag is
           set around the call and put back, as the window's Copy does; main thread only) */
        int was = srs_redact;
        srs_redact = H.redact ? H.redact() : 0;
        if (cc_save_summary(&G.st, &G.cfg, G.saved, sizeof G.saved)) G.saved[0] = 0;
        srs_redact = was;
    }
    if (gui && H.changed) H.changed(0);
    if (gui) refresh();
}
static gpointer stop_main(gpointer d);
static gboolean stop_done(gpointer d)
{
    (void)d;
    if (!G.sth) return G_SOURCE_REMOVE;   /* cycler_tab_shutdown got there first */
    g_thread_join(G.sth);
    G.sth = NULL;
    finish_run(1);
    return G_SOURCE_REMOVE;
}
static gpointer stop_main(gpointer d)
{
    (void)d;
    cc_stop();   /* waits for the workers; the record then says "stopped" */
    g_idle_add(stop_done, NULL);
    return NULL;
}

void cycler_tab_stop(void)
{
    if (!G.mine || G.sth) return;   /* nothing going, or a Stop already under way */
    G.sth = g_thread_new("srs-cc-stop", stop_main, NULL);
    if (G.page) { status_update(); sens(); }
}
int cycler_tab_busy(void) { return G.mine && !G.sth; }
int cycler_tab_running(void) { return G.mine || G.sth != NULL; }
void cycler_tab_shutdown(void)
{
    if (G.sth) { g_thread_join(G.sth); G.sth = NULL; finish_run(0); }
    else if (G.mine) { cc_stop(); finish_run(0); }   /* the main loop has ended: nothing on screen to keep answering */
}

static gboolean tick(gpointer d)
{
    (void)d;
    if (!G.page) { G.timer = 0; return G_SOURCE_REMOVE; }
    if (G.sth) { status_update(); sens(); return G_SOURCE_CONTINUE; }   /* only cc_active() while cc_stop runs */
    if (G.mine) {
        if (!cc_tick(&G.st)) finish_run(1);
        else refresh();
    } else if (gtk_widget_get_mapped(G.page)) sens();   /* (on screen: on_page_shown does it otherwise) another page's load may have started or ended */
    return G_SOURCE_CONTINUE;
}

/* ---- Start, Resume ---- */
static int confirm(const cc_cfg *c, int resume)
{
    GtkWidget *top = gtk_widget_get_toplevel(G.page), *d;
    char a[40], msg[1200];
    const char *title = resume ? "Resume the Core Cycler?" : "Start the Core Cycler?", *ans = testing() ? getenv("SRS_TEST_CONFIRM_ANSWER") : NULL;
    int n = G.ncores > 0 ? G.ncores : 1, ok;
    if (ans) {   /* tests only: the question's answer, said on standard error */
        fprintf(stderr, "SRS-TEST: confirm: %s -> %s\n", title, ans);
        return !strcmp(ans, "yes");
    }
    if (testing() && getenv("SRS_TEST_NOCONFIRM")) return 1;   /* tests only */
    fmt_est(core_seconds(c) * n, a, sizeof a);
    if (resume)
        snprintf(msg, sizeof msg, "It goes on with the run that was cut short: one CPU core at a time, the cores it finished keep their "
                 "results. ");
    else if (c->preset == CC_OVERNIGHT)
        snprintf(msg, sizeof msg, "It tests one CPU core at a time, %d core%s, round after round until you press Stop (one round: about %s). ",
                 n, n == 1 ? "" : "s", a);
    else snprintf(msg, sizeof msg, "It tests one CPU core at a time, %d core%s, for about %s in all. ", n, n == 1 ? "" : "s", a);
    snprintf(msg + strlen(msg), sizeof msg - strlen(msg),
             "The other cores stay idle. A core that is not stable at its setting can freeze or restart the PC: save your work and "
             "close other programs first. If the PC does restart, open the Core Cycler again - it says which core it was and can "
             "resume.\n\n%s", resume ? "Resume now?" : "Start now?");
    d = gtk_message_dialog_new(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK_CANCEL, "%s", msg);
    gtk_window_set_title(GTK_WINDOW(d), title);
    ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK;
    gtk_widget_destroy(d);
    return ok;
}

/* ---- the CO (3.2, design 13): read in a thread; the line above the table; Start / Resume go on once it is read ---- */
typedef struct { cs_read r; GtkWidget *page; int go; cc_cfg cfg; char writer[64]; } co_job;   /* go: 0 = the tab, 1 = Start, 2 = Resume */
static void co_show(void)
{
    static const char *const base = "Curve Optimizer (CO): the BIOS setting that moves each core's voltage curve (PBO). SRS reads it "
        "from the CPU's SMU through the ryzen_smu driver and SRS's GPU service, read only - it never changes it. Read when the tab is "
        "shown (at most once a minute, not while a Core Cycler run is going, and not while another SMU program runs), at Start and "
        "at Resume. It is the value in effect: a tool that sets the CO at boot (ZenSMU, ZenTune, ryzenadj) can make it differ from "
        "the BIOS's.";
    char t[300], tip[2000], raw[1100];
    if (!G.co) return;
    if (G.co_note[0]) {   /* the tab's read was left out: say why, and nothing of an older reading (re-review e) */
        gtk_label_set_text(GTK_LABEL(G.co), G.co_note);
        snprintf(tip, sizeof tip, "%s\nNot read now: %s", base, G.co_note);
        gtk_widget_set_tooltip_text(G.co, tip);
        G.co_tip_raw = 0;
        return;
    }
    cs_line(&G.co_now, t, sizeof t);
    gtk_label_set_text(GTK_LABEL(G.co), t);
    cs_raw_text(&G.co_now, raw, sizeof raw);
    snprintf(tip, sizeof tip, "%s%s%s%s%s%s", base,
             G.co_now.busy[0] ? "\nWarning: " : "", G.co_now.busy[0] ? G.co_now.busy : "",
             G.co_now.busy[0] ? " runs and shares the ryzen_smu driver's one command buffer with SRS: a reading is believed only when "
                                "two passes agree." : "",
             G.co_now.why[0] ? "\n" : "", G.co_now.why);
    if (raw[0]) snprintf(tip + strlen(tip), sizeof tip - strlen(tip), "\nRaw answers (each core's 32-bit word; 0xFFFFFFE7 = -25): %s", raw);
    G.co_tip_raw = raw[0] != 0;
    gtk_widget_set_tooltip_text(G.co, tip);
}
static void finish_start(int resume, const cc_cfg *c);
static gboolean co_done(gpointer d)
{
    co_job *j = d;
    if (G.page && j->page == G.page) {
        if (j->go || G.co_busy != 2) G.co_busy = 0;   /* the tab-open reading never ends the wait of a Start */
        if (!j->go && j->writer[0]) {   /* warn, don't refuse: no automatic read while another SMU writer runs */
            snprintf(G.co_note, sizeof G.co_note, "CO: not read automatically while %s runs (it shares the SMU buffer) - read at Start", j->writer);
        } else {
            G.co_now = j->r;
            G.co_note[0] = 0;
        }
        if (!j->go) G.co_last = g_get_monotonic_time();
        co_show();
        if (j->go) {
            cc_co_reading(&j->r);
            finish_start(j->go == 2, &j->cfg);
        }
        if (G.page) refresh();
    }
    g_free(j);
    return G_SOURCE_REMOVE;
}
static gpointer co_main(gpointer d)
{
    co_job *j = d;
    if (!j->go && gtune_cpu_co_writer(j->writer, sizeof j->writer)) {   /* the tab's own read waits for Start */
        g_idle_add(co_done, j);
        return NULL;
    }
    gtune_cpu_co(&j->r);
    g_idle_add(co_done, j);
    return NULL;
}
static void co_read(int go, const cc_cfg *c)
{
    co_job *j = g_new0(co_job, 1);
    GThread *th;
    j->page = G.page;
    j->go = go;
    if (c) j->cfg = *c;
    G.co_busy = go ? 2 : 1;
    if (!go && !G.co_note[0] && G.co_now.state == COS_UNREAD) co_show();
    th = g_thread_try_new("srs-cc-co", co_main, j, NULL);
    if (th) g_thread_unref(th);
    else {   /* no thread: say so, and Start / Resume go on without a CO reading */
        memset(&j->r, 0, sizeof j->r);
        j->r.codename = -1;
        j->r.state = COS_FAILED;
        snprintf(j->r.why, sizeof j->r.why, "SRS could not start a thread to read it");
        co_done(j);
    }
}

/* resume = continue the run in the record; else start with want (NULL = the settings shown); ask = the question first.
   The CO is read first (in a thread); finish_start then starts the run */
static void do_start(int resume, const cc_cfg *want, int ask)
{
    GtkWidget *top;
    char why[300];
    cc_cfg c;
    if (!G.page || G.mine || G.sth || G.co_busy == 2) return;
    top = gtk_widget_get_toplevel(G.page);
    G.note[0] = 0;
    if (H.may_start && !H.may_start(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, why, sizeof why)) {
        snprintf(G.note, sizeof G.note, "Not started - %s", why);
        status_update();
        return;
    }
    if (resume) {
        cc_status old;
        int crashed = 0;
        if (!cc_record_get(&old, &c, &crashed) || !crashed) {
            snprintf(G.note, sizeof G.note, "Not started - there is no interrupted Core Cycler run to resume.");
            gtk_widget_hide(G.banner);
            status_update();
            return;
        }
        if (ask && !confirm(&c, 1)) return;   /* right after a crash too: save your work first */
    } else {
        if (want) c = *want; else cfg_from_ui(&c);
        if (ask && !confirm(&c, 0)) return;
    }
    co_read(resume ? 2 : 1, &c);
    status_update();
    sens();
}
static void finish_start(int resume, const cc_cfg *want)
{
    char why[300];
    cc_cfg c = *want;
    int rc;
    if (!G.page || G.mine || G.sth) { cc_co_reading(NULL); return; }   /* the reading belonged to this start only (review 6) */
    rc = resume ? cc_resume(why, sizeof why) : cc_start(&c, why, sizeof why);
    if (rc) {
        snprintf(G.note, sizeof G.note, "Not started - %s", why);
        status_update();
        return;
    }
    G.cfg = c;
    G.mine = G.have = 1;
    G.saved[0] = 0;
    gtk_widget_hide(G.banner);
    if (resume) cfg_to_ui(&c);
    if (H.changed) H.changed(1);
    cc_tick(&G.st);
    refresh();
}
static void on_start(GtkWidget *b, gpointer d) { (void)b; (void)d; do_start(0, NULL, 1); }
static void on_resume(GtkWidget *b, gpointer d) { (void)b; (void)d; do_start(1, NULL, 1); }
static void on_stop(GtkWidget *b, gpointer d) { (void)b; (void)d; cycler_tab_stop(); }
static void on_skip(GtkWidget *b, gpointer d) { (void)b; (void)d; if (G.mine && !G.sth) cc_skip_late_wait(); }
static void on_dismiss(GtkWidget *b, gpointer d) { (void)b; (void)d; gtk_widget_hide(G.banner); }
static void on_guide(GtkWidget *b, gpointer d) { (void)b; (void)d; if (H.guide) H.guide(); }
void cycler_tab_copy(void)
{
    char *t = G.page ? report_text() : NULL;
    if (!t) return;
    if (H.copy_text) H.copy_text(t);   /* the window's own Copy: Options > Redact masking, kept after SRS quits */
    else {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), t, -1);
        gtk_clipboard_store(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
    }
    g_free(G.copied);
    G.copied = t;
}
static void on_copy(GtkWidget *b, gpointer d) { (void)b; (void)d; cycler_tab_copy(); }

/* ---- the last run, when the tab opens ---- */
static void record_show(void)
{
    cc_status st;
    cc_cfg c;
    int crashed = 0;
    memset(&st, 0, sizeof st);
    if (!cc_record_get(&st, &c, &crashed)) return;
    G.st = st;
    G.cfg = c;
    G.have = 1;
    cfg_to_ui(&c);
    if (st.rec_kind == CC_REC_LIVE) {
        char t[400];
        snprintf(t, sizeof t, "%s Stop it there first: one Core Cycler run at a time per PC.", st.status);
        banner_show(t, 0);
    } else if (crashed) banner_show(st.status, 1);   /* the engine's own words: the core, the load, what Resume does */
}

/* ---- tests ---- */
static void on_page_map(GtkWidget *w, gpointer d);
static void on_page_shown(GtkWidget *w, gpointer d) { (void)d; if (w == G.page && !G.mine && !G.sth) sens(); }   /* the idle tick leaves the buttons alone while the tab is not on screen */
static FILE *g_tlog;
static char **g_ts;
static int g_tl;

static GtkWidget *first_label(GtkWidget *w)
{
    GList *l, *k;
    GtkWidget *r = NULL;
    if (!w) return NULL;
    if (GTK_IS_LABEL(w)) return w;
    if (!GTK_IS_CONTAINER(w)) return NULL;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k && !r; k = k->next) r = first_label(k->data);
    g_list_free(l);
    return r;
}
/* the notebook page that holds the tab, and its notebook */
static GtkWidget *nb_page(GtkNotebook **nb)
{
    GtkWidget *w = G.page;
    while (w && gtk_widget_get_parent(w) && !GTK_IS_NOTEBOOK(gtk_widget_get_parent(w))) w = gtk_widget_get_parent(w);
    if (!w || !gtk_widget_get_parent(w)) return NULL;
    *nb = GTK_NOTEBOOK(gtk_widget_get_parent(w));
    return w;
}
static const char *tab_name(GtkNotebook *nb, GtkWidget *pg)
{
    GtkWidget *l = pg ? first_label(gtk_notebook_get_tab_label(nb, pg)) : NULL;
    return l ? gtk_label_get_text(GTK_LABEL(l)) : "?";
}
/* the Start / Run buttons of the other tabs (other loads in this window) */
static void count_starts(GtkWidget *w, gpointer d)
{
    int *n = d;
    if (GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w))) {
        const char *t = gtk_button_get_label(GTK_BUTTON(w));
        if (!strcmp(t, "_Run") || !strcmp(t, "S_tart")) { n[0]++; n[1] += gtk_widget_is_sensitive(w); }
    }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), count_starts, d);
}
/* tests: a widget under w - the stack child named name, or the button with that test target */
static GtkWidget *find_under(GtkWidget *w, const char *stack_child, const char *target)
{
    GList *l, *k;
    GtkWidget *r = NULL;
    if (!w) return NULL;
    if (stack_child && GTK_IS_STACK(w) && (r = gtk_stack_get_child_by_name(GTK_STACK(w), stack_child))) return r;
    if (target && GTK_IS_BUTTON(w) && g_object_get_data(G_OBJECT(w), "target") && !strcmp(g_object_get_data(G_OBJECT(w), "target"), target)) return w;
    if (!GTK_IS_CONTAINER(w)) return NULL;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k && !r; k = k->next) r = find_under(k->data, stack_child, target);
    g_list_free(l);
    return r;
}
static void find_label(GtkWidget *w, gpointer d)
{
    const char **hit = d;
    if (*hit) return;
    if (GTK_IS_LABEL(w) && gtk_widget_get_visible(w) && g_str_has_prefix(gtk_label_get_text(GTK_LABEL(w)), "Not started - ")) *hit = gtk_label_get_text(GTK_LABEL(w));
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), find_label, d);
}
/* tests: SRS Burner's Find / Test while a run goes - Quick tune's way in (gtune_search_begin) and the search page's Start */
static void gpu_gate(void)
{
    GtkNotebook *nb = NULL;
    GtkWidget *me = nb_page(&nb), *sp = NULL, *b;
    int i;
    char run[64], why[300];
    const char *said = NULL;
    for (i = 0; nb && i < gtk_notebook_get_n_pages(nb) && !sp; i++) {
        GtkWidget *pg = gtk_notebook_get_nth_page(nb, i);
        if (pg != me && g_str_has_prefix(tab_name(nb, pg), "SRS Burner")) sp = find_under(pg, "search", NULL);
    }
    if (!sp) { fprintf(g_tlog, "gpu-gate: no SRS Burner search page\n"); return; }
    fprintf(g_tlog, "gpu-gate: quick tune: rc=%d, %s\n", gtune_search_begin(sp, 0, 0, 1, 0, 1, 0, "test", run, sizeof run, why, sizeof why), why);
    if (!(b = find_under(sp, NULL, "!search-start"))) { fprintf(g_tlog, "gpu-gate: no Start button\n"); return; }
    gtk_button_clicked(GTK_BUTTON(b));
    find_label(sp, &said);
    fprintf(g_tlog, "gpu-gate: search Start: %s\n", said ? said : "(no \"Not started\" line)");
}
static void tdump(void)
{
    GtkNotebook *nb = NULL;
    GtkWidget *pg = nb_page(&nb), *top = gtk_widget_get_toplevel(G.page);
    GtkTreeModel *m = GTK_TREE_MODEL(G.store);
    GtkTreeIter it;
    int i, at, n = gtk_tree_model_iter_n_children(m, NULL), cnt[2] = { 0, 0 };
    fprintf(g_tlog, "tab: %s\n", pg ? tab_name(nb, pg) : "?");
    at = pg ? gtk_notebook_page_num(nb, pg) : -1;
    fprintf(g_tlog, "before: %s\n", at > 0 ? tab_name(nb, gtk_notebook_get_nth_page(nb, at - 1)) : "-");
    fprintf(g_tlog, "in view: %d\n", pg && gtk_notebook_get_current_page(nb) == at);
    fprintf(g_tlog, "cpu: %s\n", gtk_label_get_text(GTK_LABEL(G.cpu)));
    fprintf(g_tlog, "co-line: %s\n", gtk_label_get_text(GTK_LABEL(G.co)));
    {
        char *tip = gtk_widget_get_tooltip_text(G.co);
        const char *nl = tip ? strrchr(tip, '\n') : NULL;
        fprintf(g_tlog, "co-tip-last: %s\n", nl ? nl + 1 : "-");
        g_free(tip);
    }
    for (i = 0; i < 4; i++) fprintf(g_tlog, "time %d: %s%s\n", i, gtk_button_get_label(GTK_BUTTON(G.radio[i])),
                                    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.radio[i])) ? " (chosen)" : "");
    fprintf(g_tlog, "estimate: %s\n", gtk_label_get_text(GTK_LABEL(G.est)));
    fprintf(g_tlog, "loads:");
    for (i = 0; i < CL_N; i++)
        if (gtk_widget_get_visible(G.load[i])) fprintf(g_tlog, " [%s%s]", cl_name[i], gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(G.load[i])) ? " x" : "");
    fprintf(g_tlog, "\n");
    {
        char *t = gtk_combo_box_text_get_active_text(GTK_COMBO_BOX_TEXT(G.threads));
        fprintf(g_tlog, "threads-choice: %s\n", t ? t : "-");
        g_free(t);
    }
    fprintf(g_tlog, "buttons: start=%d stop=%d skip=%d copy=%d\n", gtk_widget_is_sensitive(G.b_start), gtk_widget_is_sensitive(G.b_stop),
            gtk_widget_is_sensitive(G.b_skip), gtk_widget_is_sensitive(G.b_copy));
    {
        char *tip = gtk_widget_get_tooltip_text(G.b_start);
        fprintf(g_tlog, "start-tip: %s\n", tip ? tip : "-");
        g_free(tip);
    }
    fprintf(g_tlog, "banner: %s\n", gtk_widget_get_visible(G.banner) ? "shown" : "hidden");
    if (gtk_widget_get_visible(G.banner))
        fprintf(g_tlog, "banner-text: %s\nbanner-buttons: resume=%s start-over=%s dismiss=%s\n", gtk_label_get_text(GTK_LABEL(G.ban_text)),
                gtk_widget_get_visible(G.b_resume) ? "shown" : "hidden", gtk_widget_get_visible(G.b_over) ? "shown" : "hidden",
                gtk_widget_get_visible(G.b_dismiss) ? "shown" : "hidden");
    fprintf(g_tlog, "status: %s\nverdict: %s\nrows: %d\n", gtk_label_get_text(GTK_LABEL(G.status)),
            gtk_widget_get_visible(G.verdict) ? gtk_label_get_text(GTK_LABEL(G.verdict)) : "-", n);
    if (gtk_widget_get_visible(G.verdict))
        fprintf(g_tlog, "verdict-color: %s\n", G.verdict_color == C_GREEN ? "green" : G.verdict_color == C_ORANGE ? "orange" :
                                               G.verdict_color == C_RED ? "red" : "black");
    for (i = 0; i < n && gtk_tree_model_iter_nth_child(m, &it, NULL, i); i++) {
        int c;
        fprintf(g_tlog, "row %d:", i);
        for (c = 0; c < 8; c++) {
            char *v = NULL;
            gtk_tree_model_get(m, &it, c, &v, -1);
            fprintf(g_tlog, "%s %s", c ? " |" : "", v ? v : "");
            g_free(v);
        }
        fprintf(g_tlog, "\n");
        {   /* its tooltip (the interrupt note), and whether Pango takes it as markup */
            char *v = NULL;
            gtk_tree_model_get(m, &it, COL_TIP, &v, -1);
            if (v) fprintf(g_tlog, "row %d tip: %s (%s)\n", i, v, pango_parse_markup(v, -1, 0, NULL, NULL, NULL, NULL) ? "markup ok" : "BAD MARKUP");
            else fprintf(g_tlog, "row %d tip: none\n", i);
            g_free(v);
        }
    }
    fprintf(g_tlog, "columns:");
    for (i = 0; i < 8; i++) {
        GtkTreeViewColumn *col = gtk_tree_view_get_column(GTK_TREE_VIEW(G.view), i);
        fprintf(g_tlog, " [%s]", col ? gtk_tree_view_column_get_title(col) : "?");
    }
    fprintf(g_tlog, "\n");
    for (i = 0; nb && i < gtk_notebook_get_n_pages(nb); i++)
        if (gtk_notebook_get_nth_page(nb, i) != pg) count_starts(gtk_notebook_get_nth_page(nb, i), cnt);
    fprintf(g_tlog, "others: %d start buttons, %d can be pressed\n", cnt[0], cnt[1]);
    fprintf(g_tlog, "copied: %zu bytes%s\n", G.copied ? strlen(G.copied) : (size_t)0, G.copied && strstr(G.copied, "Verdict") ? " (with the verdict)" : "");
    if (G.copied && strstr(G.copied, "Verdict")) {
        const char *v = strstr(G.copied, "Verdict");
        fprintf(g_tlog, "copied-verdict: %.*s\n", (int)strcspn(v, "\n"), v);
    }
    if (G.copied) {
        char *c = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        fprintf(g_tlog, "clipboard: %zu bytes%s\n", c ? strlen(c) : (size_t)0, c && strstr(c, "Core Cycler") && strstr(c, "Verdict") ? " (the Core Cycler report)" : "");
        {   /* (4.3 final review X2) the clipboard's interrupt notes, as Options > Redact left them */
            const char *q = c;
            while (q && (q = strstr(q, "Interrupts: "))) { fprintf(g_tlog, "clipboard-note: %.*s\n", (int)strcspn(q, "\n"), q); q += 12; }
        }
        g_free(c);
    }
    if (GTK_IS_WINDOW(top)) {
        int w = 0, h = 0, mn = 0, nat = 0;
        gtk_window_get_size(GTK_WINDOW(top), &w, &h);
        gtk_widget_get_preferred_width(top, &mn, &nat);
        fprintf(g_tlog, "window width: %d (smallest %d, natural %d)\n", w, mn, nat);
        gtk_widget_get_preferred_width(G.page, &mn, &nat);
        fprintf(g_tlog, "tab width: smallest %d, natural %d\n", mn, nat);
    }
    fprintf(g_tlog, "end dump\n");
}
static gboolean script_tick(gpointer d)
{
    char *l, cmd[32] = "", a1[200] = "", a2[200] = "", a3[200] = "";
    static int tries;
    static gint64 until;
    (void)d;
    if (!(l = g_ts[g_tl])) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); exit(0); }
    g_tl++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %199s %199s %199s", cmd, a1, a2, a3);
    if (!strcmp(cmd, "pause")) {   /* not a step of its own */
        if (!until) until = g_get_monotonic_time() + (gint64)atoi(a1) * 1000;
        if (g_get_monotonic_time() < until) { g_tl--; return G_SOURCE_CONTINUE; }
        until = 0;
        return G_SOURCE_CONTINUE;
    }
    if (!strcmp(cmd, "wait-running") || !strcmp(cmd, "wait-idle") || !strcmp(cmd, "wait-result")) {   /* at most a1 (a3) seconds */
        int secs = atoi(!strcmp(cmd, "wait-result") ? a3 : a1), done;
        if (!strcmp(cmd, "wait-running")) done = G.mine && !G.sth && G.st.cur_core >= 0 && G.st.cur_load >= 0;
        else if (!strcmp(cmd, "wait-idle")) done = !G.mine && !G.sth && G.co_busy != 2;   /* (3.2: a Start that still reads the CO is not idle) */
        else if (!G.page) done = 0;
        else {
            GtkTreeIter it;
            char *v = NULL;
            done = 0;
            if (gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(G.store), &it, NULL, atoi(a1))) {
                gtk_tree_model_get(GTK_TREE_MODEL(G.store), &it, COL_RESULT, &v, -1);
                done = v && !strcmp(v, a2);
                g_free(v);
            }
        }
        if (!done && tries++ < secs * 5) { g_tl--; return G_SOURCE_CONTINUE; }
        fprintf(g_tlog, "%s: %s after %.1f s\n", l, done ? "yes" : "NO (timed out)", tries / 5.0);
        tries = 0;
        fflush(g_tlog);
        return G_SOURCE_CONTINUE;
    }
    fprintf(g_tlog, "> %s\n", l);
    if (!G.page && strcmp(cmd, "quit")) fprintf(g_tlog, "%s: the tab is gone\n", cmd);   /* after close-tab: wait-idle, pause, quit */
    else if (!strcmp(cmd, "dump")) tdump();
    else if (!strcmp(cmd, "press")) {
        static const char *const nm[] = { "start", "stop", "skip", "copy", "resume", "start-over", "dismiss" };
        GtkWidget *bt[] = { G.b_start, G.b_stop, G.b_skip, G.b_copy, G.b_resume, G.b_over, G.b_dismiss };
        size_t i;
        for (i = 0; i < sizeof nm / sizeof nm[0] && strcmp(nm[i], a1); i++) ;
        if (i == sizeof nm / sizeof nm[0]) fprintf(g_tlog, "press: no button %s\n", a1);
        else if (!gtk_widget_is_visible(bt[i])) fprintf(g_tlog, "press %s: hidden\n", a1);
        else if (!gtk_widget_is_sensitive(bt[i])) fprintf(g_tlog, "press %s: greyed\n", a1);
        else { gtk_button_clicked(GTK_BUTTON(bt[i])); fprintf(g_tlog, "press %s: pressed\n", a1); }
    } else if (!strcmp(cmd, "force-start")) {   /* Start as if it were not greyed: a load that began between the tick and the click */
        do_start(0, NULL, 1);
        fprintf(g_tlog, "force-start: done\n");
    } else if (!strcmp(cmd, "menu-copy")) {   /* Menu > Copy This Tab while this tab is in view */
        g_free(G.copied);
        G.copied = NULL;
        fprintf(g_tlog, "menu-copy: %s\n", H.menu_copy && H.menu_copy() ? "activated" : "no Copy This Tab entry");
    } else if (!strcmp(cmd, "co-reread")) {   /* the tab shown again after a minute: its own CO read (or why it is left out) */
        G.co_last = 0;
        on_page_map(G.page, NULL);
        fprintf(g_tlog, "co-reread: %s\n", G.co_busy ? "reading" : "not started");
    } else if (!strcmp(cmd, "gpu-gate")) gpu_gate();
    else if (!strcmp(cmd, "close-tab")) {   /* the tab closed as Ctrl+W, its x and the tab menu's Close do: its page destroyed */
        GtkNotebook *nb = NULL;
        GtkWidget *pg = nb_page(&nb);
        fprintf(g_tlog, "close-tab: %s\n", pg ? "closed" : "no notebook");
        if (pg) gtk_widget_destroy(pg);
    } else if (!strcmp(cmd, "close-window")) {   /* the window's close button: the main window's own way out (its leave guard) */
        GtkWidget *top = gtk_widget_get_toplevel(G.page);
        fprintf(g_tlog, "close-window: sent\n");
        fflush(g_tlog);
        if (GTK_IS_WINDOW(top) && gtk_widget_get_window(top)) {
            GdkEvent *ev = gdk_event_new(GDK_DELETE);
            ev->any.window = g_object_ref(gtk_widget_get_window(top));
            ev->any.send_event = TRUE;
            gtk_main_do_event(ev);
            gdk_event_free(ev);
        }
        return G_SOURCE_CONTINUE;
    } else if (!strcmp(cmd, "quit")) { fprintf(g_tlog, "script: quit\n"); fflush(g_tlog); exit(0); }
    else fprintf(g_tlog, "script: unknown command %s\n", cmd);
    fflush(g_tlog);
    return G_SOURCE_CONTINUE;
}
static void script_start(void)
{
    const char *s = getenv("SRS_TEST_CYCLER_SCRIPT"), *lg = getenv("SRS_TEST_CYCLER_LOG");
    char *txt = NULL;
    if (g_ts || !s || !lg || !testing()) return;
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_tlog = fopen(lg, "w"))) { g_free(txt); return; }
    g_ts = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(200, script_tick, NULL);
}
/* SRS_TEST_CYCLER_AUTOSTART=1: core 0, the Integer load, no question - only on made-up cores with the test's seconds per load */
static gboolean autostart(gpointer d)
{
    const char *root = getenv("SRS_TEST_SYSFS_ROOT");
    cc_cfg c;
    int i;
    (void)d;
    if (!G.page || !testing() || !getenv("SRS_TEST_CYCLER_SECS") || atoi(getenv("SRS_TEST_CYCLER_SECS")) < 1 || !root || !*root || !strcmp(root, "/"))
        return G_SOURCE_REMOVE;
    for (i = 0; i < CL_N; i++) if (cl_available(i)) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G.load[i]), i == CL_INT);
    cfg_from_ui(&c);
    c.ncores = 1;
    c.cores[0] = 0;
    do_start(0, &c, 0);
    return G_SOURCE_REMOVE;
}

/* ---- the tab ---- */
/* the tab is shown (opened, or switched to): read the CO again - not during a run, nor while a reading is under way */
static void on_page_map(GtkWidget *w, gpointer d)
{
    gint64 now = g_get_monotonic_time();
    (void)d;
    if (w != G.page || G.co_busy || G.mine || G.sth) return;
    if (cc_running_anywhere()) {   /* a run is going (here or in another SRS): no SMU traffic beside it */
        if (G.co_now.state == COS_UNREAD && !G.co_note[0]) {
            snprintf(G.co_note, sizeof G.co_note, "CO: not read while a Core Cycler run is going - read at Start");
            co_show();
        }
        return;
    }
    if (G.co_last && now - G.co_last < 60 * G_USEC_PER_SEC) return;   /* at most once a minute */
    co_read(0, NULL);
}
static void on_page_destroy(GtkWidget *w, gpointer d)
{
    (void)d;
    if (w != G.page) return;   /* an older tab (the newer one owns the state) */
    G.co = NULL;
    G.co_busy = 0;   /* a reading under way is dropped when it ends (its page is gone) */
    if (G.timer) g_source_remove(G.timer);
    G.timer = 0;
    G.page = NULL;
    if (G.store) g_object_unref(G.store);
    G.store = NULL;
    cycler_tab_stop();   /* closing the tab ends its run, as Stop does */
}

static GtkWidget *lbl(const char *t, const char *cls)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (cls) gtk_style_context_add_class(gtk_widget_get_style_context(l), cls);
    return l;
}
static GtkWidget *wrap_lbl(const char *t, const char *cls)
{
    GtkWidget *l = lbl(t, cls);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 140);
    gtk_label_set_width_chars(GTK_LABEL(l), 30);
    return l;
}
static GtkWidget *btn(const char *label, const char *tip, GCallback cb)
{
    GtkWidget *b = gtk_button_new_with_mnemonic(label);
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, NULL);
    return b;
}

GtkWidget *cycler_tab_build(void)
{
    static const char *const thr[3] = { "One thread", "Both threads", "Cycle A -> B -> both" };
    GtkWidget *page, *ctl, *sc, *row, *hb, *tv, *sw;
    char t[400];
    const char *cpu = sys_cpu_name();
    int i, nthr = 0;
    if (G.page && G.timer) { g_source_remove(G.timer); G.timer = 0; }
    if (G.store) { g_object_unref(G.store); G.store = NULL; }
    G.ncores = ct_cores(G.all, CT_MAX_CORES);
    for (i = 0; i < G.ncores; i++) nthr += G.all[i].ncpu;
    page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(page), 4);
    G.page = page;
    ctl = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);   /* the controls scroll sideways in a narrow window instead of widening it */

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    if (G.ncores > 0)
        snprintf(t, sizeof t, "%s - %d core%s, %d thread%s", cpu && *cpu ? cpu : "CPU", G.ncores, G.ncores == 1 ? "" : "s", nthr, nthr == 1 ? "" : "s");
    else snprintf(t, sizeof t, "%s - the cores cannot be read", cpu && *cpu ? cpu : "CPU");
    G.cpu = lbl(t, NULL);
    gtk_label_set_ellipsize(GTK_LABEL(G.cpu), PANGO_ELLIPSIZE_END);
    {
        PangoAttrList *a = pango_attr_list_new();
        pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        gtk_label_set_attributes(GTK_LABEL(G.cpu), a);
        pango_attr_list_unref(a);
    }
    gtk_widget_set_tooltip_text(G.cpu, "Each core is tested on its own under checked loads while the rest of the CPU idles. A wrong result, "
                                       "a load that stops responding, a machine-check error the kernel logs, or a crash fails that core.");
    gtk_box_pack_start(GTK_BOX(row), G.cpu, FALSE, FALSE, 0);
    G.co = lbl("CO: reading...", "dim-label");   /* 3.2: filled by co_read (the tab opens) */
    gtk_label_set_ellipsize(GTK_LABEL(G.co), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(row), G.co, FALSE, FALSE, 0);
    if (G.co_now.state != COS_UNREAD || G.co_note[0]) co_show();   /* a reading from before (the tab rebuilt within the minute) */
    gtk_box_pack_start(GTK_BOX(ctl), row, FALSE, FALSE, 0);

    /* MNEMONIC-MENU: core-cycler, benchmarks-page (the page's launchers and SRS Burner share the window and take every letter
       of these buttons' names: they have no Alt+letter rather than one that would only move the focus) */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), lbl("Time:", NULL), FALSE, FALSE, 0);
    G.radio[CC_QUICK] = gtk_radio_button_new_with_label(NULL, "Quick");
    G.radio[CC_STANDARD] = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(G.radio[CC_QUICK]), "Standard");
    G.radio[CC_OVERNIGHT] = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(G.radio[CC_QUICK]), "Overnight (until Stop)");
    G.radio[CC_CUSTOM] = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(G.radio[CC_QUICK]), "Custom:");
    gtk_widget_set_tooltip_text(G.radio[CC_QUICK], "About 2 minutes per core, split over the loads chosen: a first check");
    gtk_widget_set_tooltip_text(G.radio[CC_STANDARD], "About 6 minutes per core, split over the loads chosen: the usual test");
    gtk_widget_set_tooltip_text(G.radio[CC_OVERNIGHT], "Standard's time per core, then every core again, round after round until you press Stop");
    gtk_widget_set_tooltip_text(G.radio[CC_CUSTOM], "Your own time per core (1 to 120 minutes), split evenly over the loads chosen");
    for (i = 0; i < 4; i++) {
        g_signal_connect(G.radio[i], "toggled", G_CALLBACK(on_setting), NULL);
        gtk_box_pack_start(GTK_BOX(row), G.radio[i], FALSE, FALSE, 0);
    }
    G.spin = gtk_spin_button_new_with_range(1, 120, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(G.spin), 10);
    gtk_widget_set_tooltip_text(G.spin, "Minutes per core, 1 to 120");
    g_signal_connect(G.spin, "value-changed", G_CALLBACK(on_setting), NULL);
    gtk_box_pack_start(GTK_BOX(row), G.spin, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), lbl("minutes per core", NULL), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctl), row, FALSE, FALSE, 0);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), lbl("Loads:", NULL), FALSE, FALSE, 0);
    for (i = 0; i < CL_N; i++) {
        G.load[i] = gtk_check_button_new_with_label(cl_name[i]);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(G.load[i]), cl_available(i));
        gtk_widget_set_tooltip_text(G.load[i], load_tip[i]);
        g_signal_connect(G.load[i], "toggled", G_CALLBACK(on_setting), NULL);
        gtk_widget_set_no_show_all(G.load[i], !cl_available(i));   /* AVX2 / AVX-512 only where the CPU has them */
        if (cl_available(i)) gtk_widget_show(G.load[i]);
        gtk_box_pack_start(GTK_BOX(row), G.load[i], FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(ctl), row, FALSE, FALSE, 0);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), lbl("Threads:", NULL), FALSE, FALSE, 0);
    G.threads = gtk_combo_box_text_new();
    for (i = 0; i < 3; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(G.threads), thr[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(G.threads), 0);
    gtk_widget_set_tooltip_text(G.threads, "One thread: the first thread of each core, its second thread idle (the usual way). Both threads: "
                                           "both at once. Cycle A -> B -> both: the first thread, then the second, then both - each a step of "
                                           "its own; the core fails if any step fails (three times as long).");
    g_signal_connect(G.threads, "changed", G_CALLBACK(on_setting), NULL);
    gtk_box_pack_start(GTK_BOX(row), G.threads, FALSE, FALSE, 0);
    G.b_start = btn("Start", NULL, G_CALLBACK(on_start));
    G.b_stop = btn("Stop", "Stop the run: the results so far are kept (the core being tested shows as not tested)", G_CALLBACK(on_stop));
    G.b_skip = btn("Skip the wait", "After the last core SRS waits up to 5 minutes for errors the kernel reports late; this ends the wait now",
                   G_CALLBACK(on_skip));
    G.b_copy = btn("Copy report", "Copy the table, the status and the verdict as text", G_CALLBACK(on_copy));
    G.b_guide = btn("Guide", "Open the user guide at the Core Cycler (F1)", G_CALLBACK(on_guide));
    gtk_box_pack_start(GTK_BOX(row), G.b_start, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_skip, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(row), G.b_guide, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(row), G.b_copy, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctl), row, FALSE, FALSE, 0);
    G.est = lbl("", "dim-label");
    gtk_label_set_ellipsize(GTK_LABEL(G.est), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(ctl), G.est, FALSE, FALSE, 0);

    sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sc), TRUE);
    gtk_container_add(GTK_CONTAINER(sc), ctl);
    gtk_box_pack_start(GTK_BOX(page), sc, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(page), "srs-controls", ctl);

    /* the last run ended in a crash (or SRS ended without Stop): say so, offer Resume */
    G.banner = gtk_frame_new(NULL);
    hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(hb), 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_image_new_from_icon_name("dialog-warning-symbolic", GTK_ICON_SIZE_LARGE_TOOLBAR), FALSE, FALSE, 0);
    G.ban_text = wrap_lbl("", NULL);
    gtk_box_pack_start(GTK_BOX(hb), G.ban_text, TRUE, TRUE, 0);
    G.b_resume = btn("Resume", "Go on with that run: the cores it finished keep their results (asks first)", G_CALLBACK(on_resume));
    G.b_over = btn("Start over", "Forget that run and start a new one with the settings above (asks first)", G_CALLBACK(on_start));
    G.b_dismiss = btn("Dismiss", "Hide this message (it comes back the next time the tab opens, until a new run starts)", G_CALLBACK(on_dismiss));
    for (i = 0; i < 3; i++) {
        GtkWidget *b = i == 0 ? G.b_resume : i == 1 ? G.b_over : G.b_dismiss;
        gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
        gtk_box_pack_start(GTK_BOX(hb), b, FALSE, FALSE, 0);
    }
    /* MNEMONIC-END */
    gtk_container_add(GTK_CONTAINER(G.banner), hb);
    gtk_widget_show_all(hb);
    gtk_widget_set_no_show_all(G.banner, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.banner, FALSE, FALSE, 0);

    G.store = gtk_list_store_new(COL_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(G.store));
    for (i = 0; i < 8; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(col_title[i], r, "text", i, NULL);
        if (i == COL_RESULT) gtk_tree_view_column_add_attribute(c, r, "foreground", COL_COLOR);
        if (i == COL_RESULT) g_object_set(r, "weight", PANGO_WEIGHT_BOLD, NULL);
        if (i == COL_FAILED) { g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL); gtk_tree_view_column_set_expand(c, TRUE); }
        if (i == COL_CO) g_object_set(r, "foreground", col_dim, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    gtk_widget_set_tooltip_text(tv, "Core: the physical cores counted in package, die and core order (on CPUs with two CCDs or disabled cores the BIOS list "
                                    "may number them differently). CPUs: the Linux CPU numbers of its threads. Result: Pass, FAIL, "
                                    "testing... or waiting. Errors (MCE): machine-check errors the kernel logged for that core's CPUs. "
                                    "Top clock and Max temp: the highest seen during its turns.");
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(tv), COL_TIP);   /* a row's interrupt note; else the text above */
    G.view = tv;
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(page), sw, TRUE, TRUE, 0);

    G.status = wrap_lbl("", NULL);
    gtk_box_pack_start(GTK_BOX(page), G.status, FALSE, FALSE, 0);
    G.verdict = wrap_lbl("", NULL);
    {
        PangoAttrList *a = pango_attr_list_new();
        pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        gtk_label_set_attributes(GTK_LABEL(G.verdict), a);
        pango_attr_list_unref(a);
    }
    gtk_widget_set_no_show_all(G.verdict, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.verdict, FALSE, FALSE, 0);

    g_signal_connect(page, "destroy", G_CALLBACK(on_page_destroy), NULL);
    est_update();
    if (!G.mine && !G.sth) record_show();
    g_signal_connect(page, "map", G_CALLBACK(on_page_shown), NULL);
    g_signal_connect(page, "map", G_CALLBACK(on_page_map), NULL);   /* the CO is read when the tab is shown, not when it is built */
    refresh();
    G.timer = g_timeout_add(500, tick, NULL);
    if (testing()) {
        static int auto_done;
        script_start();
        if (!auto_done && getenv("SRS_TEST_CYCLER_AUTOSTART") && !strcmp(getenv("SRS_TEST_CYCLER_AUTOSTART"), "1")) {
            auto_done = 1;
            g_timeout_add(800, autostart, NULL);
        }
    }
    return page;
}
