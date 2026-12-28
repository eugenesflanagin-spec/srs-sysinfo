/* co_search_gui.c - the CO Search tab (SRS 4.0, chain A); see co_search_gui.h. It only drives the runner (co_run.h) and the CPU
 * session's client (cpu_tune.h): every number and every sentence about a search comes from cor_tick / cor_record_get /
 * cor_render / ctune_*.
 *
 * Threads. Everything that waits for the service (ctune_status, the CO read, the SMU programs list, cor_record_get: up to a few
 * seconds each) runs in ONE worker thread (probe_main) and comes back in an idle callback (probe_done), which checks that the
 * tab it was started for is still the tab. cor_start / cor_resume / cor_stop / cor_tick never block and are called from the main
 * thread. Stop only asks (cor_stop); the tick collects the end, and it outlives the tab (a closed tab still has to let go of
 * bench.lock). The lg_* gates stay on the main thread. Quitting (co_search_tab_shutdown) waits for the end in a thread of its own.
 *
 * Warn, don't refuse: every warning (the agreement, another SMU program, another benchmark's bench.lock, the CPU still holding
 * test values) is shown and the user decides; the tab never answers a question for him. The runner's own safety nets stay.
 *
 * Tests (SRS_TESTING=1, a made-up root and a service socket that is not the real one: gtd_test_hooks_ok(1)):
 * SRS_TEST_CO_SCRIPT=FILE + SRS_TEST_CO_LOG=FILE drive the tab and write what it shows (commands: dump, dialog, press NAME,
 * dialog-press LABEL, dialog-tick N, dialog-type N TEXT, dialog-spin N VALUE, wait-probe S, wait-dialog S, wait-dialog-title TEXT S,
 * wait-running S, wait-idle S, pause MS, gates, menu-copy, close-window, quit); SRS_TEST_CO_CORES=0,1 narrows the search to
 * those cores; SRS_TEST_PKEXEC=/FILE is the pkexec (tests/fake-pkexec.sh).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "co_search_gui.h"
#include "agree_dialog.h"
#include "bench.h"
#include "burner_plan.h"    /* bp_floor_warning, BP_CPU_FLOOR_* */
#include "co_run.h"
#include "co_search.h"
#include "cpu_agree.h"
#include "cpu_loads.h"
#include "cpu_smu.h"
#include "cpu_tune.h"
#include "cpu_topo.h"
#include "cycler.h"          /* cc_step_seconds, cc_running_anywhere */
#include "gpu_tune.h"        /* gtune_cpu_co, gtr_running */
#include "gpu_tune_gui_dlg.h"
#include "gpu_tune_run.h"    /* gtr_running: an SRS Burner search */
#include "load_gate.h"
#include "perf_autostart.h"  /* srs_spawn_pumped */
#include "sec.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SERVICE_PROGRAM "/usr/lib/srs/srs-burnerd"   /* what the administrator runs (the documents and the pkexec line name it) */

enum { COL_CORE, COL_CPUS, COL_BIOS, COL_TESTING, COL_BEST, COL_RESULT, COL_ERR, COL_CLOCK, COL_TEMP, COL_COLOR, COL_N };
static const char *const col_title[9] = { "Core", "CPUs", "BIOS CO", "Testing", "Best so far", "Result", "Errors", "Top clock", "Max temp" };
static const char *const col_pass = "#26a269", *const col_fail = "#c01c28", *const col_run = "#d9730d", *const col_dim = "#77767b";

/* everything the worker reads for the tab (one pass) */
typedef struct {
    GtkWidget *page;              /* the tab it was started for */
    int go;                       /* 0 = the tab's own refresh, 1 = a Start / Resume continues with it */
    int after_admin;              /* go: the administrator step has just run */
    ctune_svc sv; int sv_rc;
    cs_read co;
    char run[160], boot[300];
    int tools_found;
    char skip[240];               /* go 0: the CO read was left out (an SMU program runs, or a search / Core Cycler run is going): why */
    cor_status rec; cor_cfg reccfg; int rec_have, rec_crashed;
} probe_t;

static struct {
    GtkWidget *page, *cpu, *co, *floor, *b_floor, *steps, *loads, *est, *b_start, *b_stop, *b_skip, *b_copy, *b_guide, *note;
    GtkWidget *banner, *ban_text, *b_resume, *b_over, *b_dismiss;
    GtkWidget *view, *status, *result, *margin, *verdict, *reasons, *warn;
    GtkListStore *store;
    guint timer;
    int mine;                     /* a search started or resumed in this tab is going (until its final tick) */
    int stopping;                 /* Stop asked, the end not collected yet */
    int starting;                 /* Start / Resume is between the click and cor_start (reading, dialogs) */
    int probing;                  /* a worker is reading */
    int probed;                   /* the first reading has come back */
    probe_t pr;                   /* the latest reading (pr.page = NULL: none) */
    int have;                     /* st / cfg hold a search (this one, or the last one from its record) */
    cor_status st;
    cor_cfg cfg;
    char smu_names[96];   /* a Resume's SMU choice is for exactly the programs the user was shown (I-1) */
    int is_resume, smu_ok, asked_smu, asked_cur, over;   /* the run being started: Resume?, the Resume's SMU choice, the questions answered, unfinished record to set aside */
    cor_cfg scfg;                 /* a Start's settings (including its answers) */
    char saved[1100];
    char note_text[500];          /* "Not started - ...": shown instead of the status until the next search */
    int note_red;
    char *copied;
    int ncores;
    ct_core all[CT_MAX_CORES];
    gint64 probe_last;            /* monotonic us of the last reading the tab asked for by itself */
    int verdict_color;
    int back_latch;               /* the last search of this window ended with its start values NOT confirmed back (cleared by the next start) */
    char back_latch_why[400];
    char co_skip[240];            /* the tab's own CO read was left out: why (the line says it; Start reads) */
} G;
static co_search_hooks H;
static GtkWidget *close_win;      /* the window to close once a Stop is collected (and the values are confirmed back) */
static GtkWidget *g_dlg;          /* the dialog that is open now (the test script reads it) */

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }
static int hooks_ok(void) { return testing() && gtd_test_hooks_ok(1); }

void co_search_tab_hooks(const co_search_hooks *h) { if (h) H = *h; }

/* ---- small text helpers ---- */
static void fmt_time(double s, char *b, size_t n)
{
    int m;
    if (s < 90) { snprintf(b, n, "%.0f s", s < 1 ? 1 : s); return; }
    m = (int)(s / 60 + 0.5);
    if (m >= 60) snprintf(b, n, "%d h %02d min", m / 60, m % 60);
    else snprintf(b, n, "%d min", m);
}
static void co_word(int v, char *b, size_t n) { if (v == CS_CO_NONE) snprintf(b, n, "-"); else snprintf(b, n, v > 0 ? "+%d" : "%d", v); }
static void capital(char *s) { if (s && s[0]) s[0] = (char)toupper((unsigned char)s[0]); }

/* the cores this search takes: every core of the CPU; the test hook narrows it */
static void cfg_cores(cor_cfg *c)
{
    const char *h = hooks_ok() ? getenv("SRS_TEST_CO_CORES") : NULL;
    char *t, *p, *sv = NULL;
    c->ncores = 0;
    if (!h || !*h) return;
    t = g_strdup(h);
    for (p = strtok_r(t, ",", &sv); p && c->ncores < CT_MAX_CORES; p = strtok_r(NULL, ",", &sv)) c->cores[c->ncores++] = atoi(p);
    g_free(t);
}
static int cfg_ncores(const cor_cfg *c) { return c->ncores > 0 ? c->ncores : G.ncores > 0 ? G.ncores : 1; }

/* ---- the estimate: the Quick step, the Standard check, the final run; about what the command line says ---- */
typedef struct { double total, quick, standard, final; int n; } est_t;
static void estimate(const cor_cfg *c, const cs_read *co, int floor_eff, est_t *e)
{
    cc_cfg q;
    int nl = __builtin_popcount(c->loads), i, j, n = cfg_ncores(c);
    memset(&q, 0, sizeof q);
    memset(e, 0, sizeof *e);
    if (nl < 1) nl = 1;
    q.preset = CC_QUICK; q.loads = c->loads;
    e->quick = (double)cc_step_seconds(&q, nl) * nl;
    q.preset = CC_STANDARD;
    e->standard = (double)cc_step_seconds(&q, nl) * nl;
    e->final = e->standard * n;
    e->n = n;
    for (i = 0; i < n; i++) {
        int core = c->ncores ? c->cores[i] : i < G.ncores ? G.all[i].index : i, b = -10, steps;
        for (j = 0; co && co->state == COS_OK && j < co->n; j++) if (co->core[j] == core) b = co->co[j];
        if (b > 0) continue;
        steps = (b - floor_eff + 1) / 2;
        e->total += e->standard + e->quick * ((steps > 0 ? steps : 0) + 2) + 2 * e->standard;   /* the BIOS check, the steps and a refine, the confirm, a back-off or two */
    }
    e->total += e->final;
}
static int floor_eff(void)
{
    if (G.pr.page && !G.pr.sv_rc && G.pr.sv.floor) return G.pr.sv.floor;
    return CSR_FLOOR_DEFAULT;
}

/* ---- the lines under the controls ---- */
static void lines_update(void)
{
    cor_cfg c;
    est_t e;
    char t[600], a[40], b[40], d[40], cl[260] = "";
    int l, k = 0;
    if (!G.page) return;
    cor_cfg_default(&c);
    cfg_cores(&c);
    for (l = 0; l < CL_N; l++)
        if (c.loads & (1u << l)) snprintf(cl + strlen(cl), sizeof cl - strlen(cl), "%s%s", k++ ? ", " : "", cl_name[l]);
    snprintf(t, sizeof t, "Loads: %s - one thread per core, its sibling idle (fixed for the search)", cl[0] ? cl : "none available");
    gtk_label_set_text(GTK_LABEL(G.loads), t);
    estimate(&c, G.pr.page ? &G.pr.co : NULL, floor_eff(), &e);
    fmt_time(e.total, a, sizeof a);
    fmt_time(e.quick, b, sizeof b);
    fmt_time(e.standard, d, sizeof d);
    snprintf(t, sizeof t, "About %s for %d core%s (each step: Quick ~%s; each check: Standard ~%s; the final run ~", a, e.n, e.n == 1 ? "" : "s", b, d);
    fmt_time(e.final, a, sizeof a);
    snprintf(t + strlen(t), sizeof t - strlen(t), "%s), plus the wait for late errors. A core that fails early takes less.", a);
    gtk_label_set_text(GTK_LABEL(G.est), t);
}

static void co_line_update(void)
{
    char t[400], f[200], cpu[300];
    const char *name = sys_cpu_name();
    int nthr = 0, i;
    if (!G.page) return;
    for (i = 0; i < G.ncores; i++) nthr += G.all[i].ncpu;
    snprintf(cpu, sizeof cpu, "%s - %d core%s", name && *name ? name : "CPU", G.ncores, G.ncores == 1 ? "" : "s");
    if (G.pr.page && G.pr.co.state == COS_OK) {
        if (G.pr.co.family[0]) snprintf(cpu + strlen(cpu), sizeof cpu - strlen(cpu), " - %s", G.pr.co.family);
        snprintf(cpu + strlen(cpu), sizeof cpu - strlen(cpu), "%s", G.pr.co.layout_ok ? ", one CCD" : ", core numbering not verified");
    }
    gtk_label_set_text(GTK_LABEL(G.cpu), cpu);
    if (!G.pr.page) snprintf(t, sizeof t, "CO: reading...");
    else if (G.pr.skip[0]) snprintf(t, sizeof t, "%s", G.pr.skip);
    else cs_line(&G.pr.co, t, sizeof t);
    gtk_label_set_text(GTK_LABEL(G.co), t);
    if (G.pr.page && !G.pr.sv_rc) {
        snprintf(f, sizeof f, "Lowest CO: %d", G.pr.sv.floor);
        snprintf(t, sizeof t, "The lowest CO value a search may use (%s). It is the administrator's limit: Change... asks the system for the password.",
                 G.pr.sv.floor_source[0] ? G.pr.sv.floor_source : "the default");
    } else {
        snprintf(f, sizeof f, "Lowest CO: %d", CSR_FLOOR_DEFAULT);
        snprintf(t, sizeof t, "The default; SRS's service tells the real limit once it answers.");
    }
    gtk_label_set_text(GTK_LABEL(G.floor), f);
    gtk_widget_set_tooltip_text(G.floor, t);
    (void)nthr;
}

/* ---- why Start cannot start now (NULL = it can). The service's own words where it has them ---- */
static const char *co_pkexec(void);
static const char *start_block(char *b, size_t n)
{
    const char *other = H.other_load ? H.other_load() : NULL;
    char tmp[400];
    if (G.pr.page) {
        const ctune_svc *sv = &G.pr.sv;
        if (G.pr.sv_rc) {   /* the service: absent, down, an older one (its own words) */
            snprintf(b, n, "Start is greyed: %s", sv->msg[0] ? sv->msg : "SRS's GPU service cannot be used for the CPU");
            return b;
        }
        if (!sv->write_ok) { snprintf(b, n, "Start is greyed: This CPU is read-only for SRS: %s", sv->write_why); return b; }
        if (!sv->agreement) {
            const char *pk = co_pkexec();
            if (pk && !*pk) {   /* the administrator step cannot be asked for from here */
                snprintf(b, n, "Start is greyed: SRS's service has not been given the administrator's acceptance of the CPU agreement yet, and pkexec is not "
                         "installed to ask for it. In a terminal: sudo " SERVICE_PROGRAM " --setup " CPU_ACCEPT_OPT);
                return b;
            }
        }
        if (G.pr.co.state == COS_OK && !G.pr.co.layout_ok) {
            snprintf(b, n, "Start is greyed: This CPU is read-only for SRS: the core numbering is not verified on this layout (more than one CCD, or disabled cores)");
            return b;
        }
    }
    if (other) { snprintf(b, n, "Start is greyed: %s is running - wait for it or press Stop on its page", other); return b; }
    if (gtr_running(NULL, NULL, 0)) { snprintf(b, n, "Start is greyed: An SRS Burner search is running - wait for it or press Stop on its page"); return b; }
    if (lg_blocked(LG_CO_SEARCH, tmp, sizeof tmp)) { capital(tmp); snprintf(b, n, "Start is greyed: %s", tmp); return b; }
    if (cor_running_anywhere() && !G.mine) { snprintf(b, n, "Start is greyed: A CO search is running in another SRS window - stop it there first (one search per PC)"); return b; }
    return NULL;
}

/* ---- the table, the status, the result ---- */
static void row_cells(const cor_row *r, char cc[9][160], const char **color)
{
    int k, j;
    char t[40];
    snprintf(cc[0], sizeof cc[0], "%d", r->core);
    cc[1][0] = 0;
    for (j = 0; j < r->cpus_n; j++) snprintf(cc[1] + strlen(cc[1]), sizeof cc[1] - strlen(cc[1]), "%s%d", j ? "," : "", r->cpus[j]);
    if (!cc[1][0]) snprintf(cc[1], sizeof cc[1], "-");
    co_word(r->bios, cc[2], sizeof cc[2]);
    if (r->now_testing != CS_CO_NONE && (G.st.running || G.st.rec_kind)) {
        co_word(r->now_testing, cc[3], sizeof cc[3]);
        if (r->set >= 0) snprintf(cc[3] + strlen(cc[3]), sizeof cc[3] - strlen(cc[3]), " (%s)", r->set == CSR_STANDARD ? "Standard" : "Quick");
    } else snprintf(cc[3], sizeof cc[3], "-");
    co_word(r->state == CSR_FOUND ? r->found : r->best, cc[4], sizeof cc[4]);
    *color = col_dim;
    switch (r->state) {
    case CSR_FOUND:
        co_word(r->found, t, sizeof t);
        snprintf(cc[5], sizeof cc[5], "Found %s%s", t, r->note == CSR_NOTE_AT_BIOS ? " (kept at your BIOS value)" :
                 r->note == CSR_NOTE_FLOOR || r->note == CSR_NOTE_AT_FLOOR ? " (at the lowest CO allowed)" : r->note == CSR_NOTE_RAISED_FINAL ? " (raised in the final run)" : "");
        *color = col_pass;
        break;
    case CSR_BIOS_FAIL: case CSR_CAP_FAIL: snprintf(cc[5], sizeof cc[5], "Unstable at the BIOS value"); *color = col_fail; break;
    case CSR_SKIPPED: snprintf(cc[5], sizeof cc[5], "Not searched"); break;
    case CSR_BIOS_CHECK: snprintf(cc[5], sizeof cc[5], "checking the BIOS value..."); *color = col_run; break;
    case CSR_STEPPING: snprintf(cc[5], sizeof cc[5], "searching..."); *color = col_run; break;
    case CSR_REFINE: snprintf(cc[5], sizeof cc[5], "refining..."); *color = col_run; break;
    case CSR_CONFIRM: snprintf(cc[5], sizeof cc[5], "confirming at the lowest CO..."); *color = col_run; break;
    case CSR_BACKING_OFF: snprintf(cc[5], sizeof cc[5], "backing off..."); *color = col_run; break;
    default: snprintf(cc[5], sizeof cc[5], "%s", G.st.running ? "waiting" : "not tested"); break;
    }
    if (!G.st.errors_checked) snprintf(cc[6], sizeof cc[6], "%s", G.st.running || G.st.rec_kind == COR_REC_NONE ? "-" : "not checked");
    else snprintf(cc[6], sizeof cc[6], "%d", r->mce);
    if (r->top_mhz > 0) snprintf(cc[7], sizeof cc[7], "%d MHz", r->top_mhz); else snprintf(cc[7], sizeof cc[7], "-");
    if (r->max_temp_c >= 0) snprintf(cc[8], sizeof cc[8], "%d\xC2\xB0" "C", r->max_temp_c); else snprintf(cc[8], sizeof cc[8], "-");
    (void)k;
}

/* the start values of the last search are NOT confirmed back (never green, never orange: red, "check the CO values"). Latched when the search
   ends, because the record that is read afterwards (the stopped banner) does not carry it */
static int unconfirmed(void)
{
    int k = G.st.rec_kind;
    if (G.mine) return 0;
    if (G.back_latch) return 1;
    if (G.have && G.st.began && !G.st.returned && !G.st.running &&   /* this search, or a record of this boot (another window, or this one before a restart of SRS) */
        (k == COR_REC_NONE || ((k == COR_REC_DONE || k == COR_REC_STOPPED || k == COR_REC_SAFETY) && G.st.rec_same_boot))) return 1;
    return G.pr.page && !G.pr.sv_rc && G.pr.sv.last_have && (!G.pr.sv.last_ok || G.pr.sv.last_core0_unconf);   /* the service itself says the last session's values are not confirmed back (or Core 0, which started at 0, cannot be) */
}

/* the report as text (cor_render, what Copy report gives and the summary file holds), with the line the command line adds when
   the start values are not confirmed back; g_free it */
static char *report_text(void)
{
    char *buf = NULL, *r;
    size_t len = 0;
    FILE *f;
    srs_out o;
    if (!G.have || !(f = open_memstream(&buf, &len))) return NULL;
    so_text_init(&o, f);
    cor_render(&o, &G.st, &G.cfg);
    if (o.col) fputc('\n', f);
    if (unconfirmed())
        fprintf(f, "WARNING: the start values are NOT confirmed back%s%s. Check the CO values: read every core's CO and restart the PC if they differ.\n",
                G.back_latch_why[0] ? ": " : G.st.back_why[0] ? ": " : "", G.back_latch_why[0] ? G.back_latch_why : G.st.back_why);
    fclose(f);
    r = g_strdup(buf ? buf : "");
    free(buf);
    return r;
}

static int finished_result(void)   /* the table of a search that ended with a result worth typing into the BIOS */
{
    return G.have && !unconfirmed() && !G.st.running && G.st.began && G.st.table[0] && !G.st.not_started && !G.st.stopped && !G.st.safety_stop &&
           (G.st.rec_kind == COR_REC_NONE || G.st.rec_kind == COR_REC_DONE);
}

/* the paragraphs cor_render writes between its "Loads" line and the status line, as one text ("" = none) */
static void reasons_text(char *b, size_t n)
{
    char *rep, *p, *e, *o = b;
    b[0] = 0;
    if (!G.have || !G.st.began || !(rep = report_text())) return;
    p = strstr(rep, "Loads  ");
    p = p ? strchr(p, '\n') : NULL;
    e = p && G.st.status[0] ? strstr(p, G.st.status) : NULL;
    if (p && e && e > p) {
        int nl = 0;
        for (; p < e && (size_t)(o - b) + 2 < n; p++) {
            if (*p == '\n') { nl++; continue; }
            if (nl && o != b) *o++ = '\n';
            nl = 0;
            *o++ = *p;
        }
        *o = 0;
    }
    g_free(rep);
}

static void table_fill(void)
{
    GtkTreeModel *m = GTK_TREE_MODEL(G.store);
    GtkTreeIter it;
    int i, nrows = G.have ? G.st.nrows : 0, n = gtk_tree_model_iter_n_children(m, NULL);
    char *rep, *v;
    if (n != nrows) gtk_list_store_clear(G.store);
    for (i = 0; i < nrows; i++) {
        char cc[9][160];
        const char *color = NULL;
        row_cells(&G.st.row[i], cc, &color);
        if (n == nrows) gtk_tree_model_iter_nth_child(m, &it, NULL, i); else gtk_list_store_append(G.store, &it);
        gtk_list_store_set(G.store, &it, COL_CORE, cc[0], COL_CPUS, cc[1], COL_BIOS, cc[2], COL_TESTING, cc[3], COL_BEST, cc[4], COL_RESULT, cc[5],
                           COL_ERR, cc[6], COL_CLOCK, cc[7], COL_TEMP, cc[8], COL_COLOR, color, -1);
    }
    if (nrows == 0 && !G.have && G.pr.page && G.pr.co.state == COS_OK) {   /* nothing run yet: the cores and their BIOS values */
        for (i = 0; i < G.ncores; i++) {
            int co, k;
            char cc[9][160];
            cc[0][0] = cc[1][0] = 0;
            snprintf(cc[0], sizeof cc[0], "%d", G.all[i].index);
            for (k = 0; k < G.all[i].ncpu; k++) snprintf(cc[1] + strlen(cc[1]), sizeof cc[1] - strlen(cc[1]), "%s%d", k ? "," : "", G.all[i].cpu[k]);
            if (cs_co_of(&G.pr.co, G.all[i].index, &co)) co_word(co, cc[2], sizeof cc[2]); else snprintf(cc[2], sizeof cc[2], "-");
            gtk_list_store_append(G.store, &it);
            gtk_list_store_set(G.store, &it, COL_CORE, cc[0], COL_CPUS, cc[1], COL_BIOS, cc[2], COL_TESTING, "-", COL_BEST, "-", COL_RESULT, "not tested",
                               COL_ERR, "-", COL_CLOCK, "-", COL_TEMP, "-", COL_COLOR, col_dim, -1);
        }
    }
    /* the result to type into the BIOS (the table line of the report) */
    if (finished_result()) {
        char t[1400];
        snprintf(t, sizeof t, "Result: %s - type these into the BIOS (Curve Optimizer, per core).", G.st.table);
        gtk_label_set_text(GTK_LABEL(G.result), t);
        gtk_widget_show(G.result);
        gtk_widget_show(G.margin);
    } else { gtk_widget_hide(G.result); gtk_widget_hide(G.margin); }
    /* why the result is less certain, in cor_render's own words (carried on with an SMU program, start values taken as found, an earlier session
       not confirmed back, a CO that changed, a crash charge): the paragraphs it writes above the status line */
    {
        char rs[1400];
        reasons_text(rs, sizeof rs);
        gtk_label_set_text(GTK_LABEL(G.reasons), rs);
        gtk_widget_set_visible(G.reasons, rs[0] != 0);
    }
    /* the verdict line is cor_render's own: one wording for the tab, Copy report, the summary and the command line */
    if (G.st.running || !G.have) {
        gtk_widget_hide(G.verdict);
        if (!G.st.running && unconfirmed()) {   /* no record of a search here, but the service itself says the last session's values are not confirmed back: red */
            char w[800];
            const char *why = G.back_latch_why[0] ? G.back_latch_why : G.pr.page && G.pr.sv.last_core0_unconf ? CTU_CORE0_WORDS : G.pr.page ? G.pr.sv.last_why : "";
            snprintf(w, sizeof w, "Check the CO values: the start values are NOT confirmed back%s%s. Read every core's CO (the Core Cycler tab or sysreport-search co-search status) "
                     "and restart the PC if they differ.", why[0] ? " - " : "", why);
            gtk_label_set_text(GTK_LABEL(G.warn), w);
            gtk_widget_show(G.warn);
        } else gtk_widget_hide(G.warn);
        G.verdict_color = C_BLACK;
        return;
    }
    rep = report_text();
    v = rep ? strstr(rep, "Verdict") : NULL;
    if (v) { char *e = strchr(v, '\n'); if (e) *e = 0; }
    {
        int vc = cor_verdict_color(&G.st), unconf = unconfirmed();
        const char *hex;
        PangoAttrList *a = pango_attr_list_new();
        if (unconf) vc = C_RED;   /* the return is not confirmed: the CO values need checking, whatever else the verdict says */
        hex = vc == C_GREEN ? col_pass : vc == C_RED ? col_fail : vc == C_ORANGE ? col_run : NULL;
        pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        if (hex) {
            GdkRGBA rgba;
            if (gdk_rgba_parse(&rgba, hex))
                pango_attr_list_insert(a, pango_attr_foreground_new((guint16)(rgba.red * 65535), (guint16)(rgba.green * 65535), (guint16)(rgba.blue * 65535)));
        }
        gtk_label_set_text(GTK_LABEL(G.verdict), v ? v : "");
        gtk_label_set_attributes(GTK_LABEL(G.verdict), a);
        pango_attr_list_unref(a);
        gtk_widget_set_visible(G.verdict, v != NULL);
        if (unconf) {
            char w[800];
            const char *why = G.back_latch_why[0] ? G.back_latch_why : G.st.back_why[0] ? G.st.back_why :
                              G.pr.page && G.pr.sv.last_core0_unconf ? CTU_CORE0_WORDS : G.pr.page ? G.pr.sv.last_why : "";
            snprintf(w, sizeof w, "Check the CO values: the start values are NOT confirmed back%s%s. Read every core's CO (the Core Cycler tab or sysreport-search co-search status) "
                     "and restart the PC if they differ.", why[0] ? " - " : "", why);
            gtk_label_set_text(GTK_LABEL(G.warn), w);
        }
        gtk_widget_set_visible(G.warn, unconf);
        G.verdict_color = vc;
    }
    g_free(rep);
}

static void status_update(void)
{
    char t[1800];
    if (G.stopping && close_win) snprintf(t, sizeof t, "Putting your values back... (the load ends, SRS's service puts every core's start value back; this window closes when they are confirmed back)");
    else if (G.stopping) snprintf(t, sizeof t, "Stopping... (the load ends, SRS's service puts every core's start value back, and the record is written: this takes a few seconds)");
    else if (G.mine && !G.st.began) {
        snprintf(t, sizeof t, "Beginning the session with SRS's GPU service...%s%s", G.st.earlier[0] ? " Note: " : "", G.st.earlier);
    }
    else if (G.starting) snprintf(t, sizeof t, "Reading the CPU and SRS's service...");
    else if (G.note_text[0]) snprintf(t, sizeof t, "%s", G.note_text);
    else if (!G.have) snprintf(t, sizeof t, "Not run yet. Press Start search... - it asks first, and nothing runs or changes until you answer.");
    else if (!G.mine && G.saved[0]) snprintf(t, sizeof t, "%s Summary saved to %s", G.st.status, G.saved);
    else snprintf(t, sizeof t, "%s", G.st.status);
    if (G.mine && G.st.began && G.st.errors_checked && G.st.log_lost) snprintf(t + strlen(t), sizeof t - strlen(t), " Some kernel log lines were lost - errors may have been missed.");
    gtk_label_set_text(GTK_LABEL(G.status), t);
    {
        PangoAttrList *a = pango_attr_list_new();
        if (G.note_text[0] && G.note_red && !G.mine && !G.starting) {
            GdkRGBA rgba;
            if (gdk_rgba_parse(&rgba, col_fail))
                pango_attr_list_insert(a, pango_attr_foreground_new((guint16)(rgba.red * 65535), (guint16)(rgba.green * 65535), (guint16)(rgba.blue * 65535)));
        }
        gtk_label_set_attributes(GTK_LABEL(G.status), a);
        pango_attr_list_unref(a);
    }
}

static void sens(void)
{
    int idle = !G.mine && !G.starting && !G.probing, running = G.mine && !G.stopping;
    char b[700];
    const char *why = idle || (!G.mine && !G.starting) ? start_block(b, sizeof b) : NULL;
    gtk_widget_set_sensitive(G.b_start, idle && !why && G.probed);
    gtk_widget_set_tooltip_text(G.b_start, why ? why : "Start the search: it asks first, and nothing changes until you answer");
    gtk_widget_set_tooltip_text(G.b_resume, why ? why : "Go on with that search: the cores it finished keep their values (asks first)");
    gtk_widget_set_tooltip_text(G.b_over, why ? why : "Forget that search and start a new one (asks first; the old record is kept aside)");
    if (G.mine) gtk_label_set_text(GTK_LABEL(G.note), "");
    else gtk_label_set_text(GTK_LABEL(G.note), why ? why : "");
    gtk_widget_set_sensitive(G.b_stop, running);
    gtk_widget_set_sensitive(G.b_skip, running && G.st.phase == CSR_PH_LATE);
    gtk_widget_set_sensitive(G.b_copy, G.have);
    gtk_widget_set_sensitive(G.b_floor, idle);
    gtk_widget_set_sensitive(G.b_resume, idle && !why && G.probed);
    gtk_widget_set_sensitive(G.b_over, idle && !why && G.probed);
}

static void refresh(void)
{
    if (!G.page) return;
    co_line_update();
    lines_update();
    table_fill();
    status_update();
    sens();
}

static void banner_show(const char *text, int resumable, int over)
{
    gtk_label_set_text(GTK_LABEL(G.ban_text), text);
    gtk_widget_set_visible(G.b_resume, resumable);
    gtk_widget_set_visible(G.b_over, over);
    gtk_widget_show(G.banner);
}

/* the last search's record, as a probe read it: the table, and the banner (Task 11's words) */
static void record_apply(const probe_t *p)
{
    const cor_status *s = &p->rec;
    char t[1400];
    int i;
    if (G.mine) return;
    if (p->rec_have < 0) {   /* a record that cannot be used: never read as "no record" */
        G.have = 0;
        banner_show(s->status, 0, 1);
        return;
    }
    if (p->rec_have == 0) { G.have = 0; gtk_widget_hide(G.banner); return; }
    if (s->rec_kind == COR_REC_DONE && G.have && G.st.began) { gtk_widget_hide(G.banner); return; }   /* the search that just ended here: its own live result stays */
    G.st = *s;
    G.cfg = p->reccfg;
    G.have = 1;
    switch (s->rec_kind) {
    case COR_REC_LIVE:
        snprintf(t, sizeof t, "%s Stop it there first: one CO search at a time per PC.", s->status);
        banner_show(t, 0, 0);
        break;
    case COR_REC_CRASH: case COR_REC_ABORTED: case COR_REC_UNSURE:
        snprintf(t, sizeof t, "%s", s->crash_text[0] ? s->crash_text : s->status);
        if (s->crash_text[0] && s->rec_kind != COR_REC_CRASH) snprintf(t + strlen(t), sizeof t - strlen(t), " %s", s->status);
        if (s->earlier_boot[0]) snprintf(t + strlen(t), sizeof t - strlen(t), " %s", s->earlier_boot);
        if (s->co_changed[0]) snprintf(t + strlen(t), sizeof t - strlen(t), " %s", s->co_changed);
        snprintf(t + strlen(t), sizeof t - strlen(t), " Resume goes on; Start over begins again.");
        banner_show(t, 1, 1);
        break;
    case COR_REC_STOPPED: {
        int core = -1, v = CS_CO_NONE;
        char w[40];
        for (i = 0; i < s->nrows; i++) if (s->row[i].now_testing != CS_CO_NONE) { core = s->row[i].core; v = s->row[i].now_testing; break; }
        if (core >= 0) { co_word(v, w, sizeof w); snprintf(t, sizeof t, "The search was stopped at core %d (CO %s).", core, w); }
        else snprintf(t, sizeof t, "The search was stopped.");
        if (s->end_why[0]) snprintf(t + strlen(t), sizeof t - strlen(t), " %s%s", s->end_why, s->end_why[strlen(s->end_why) - 1] == '.' ? "" : ".");
        snprintf(t + strlen(t), sizeof t - strlen(t), " Resume tests that step again.");
        if (s->earlier_boot[0]) snprintf(t + strlen(t), sizeof t - strlen(t), " %s", s->earlier_boot);
        if (s->co_changed[0]) snprintf(t + strlen(t), sizeof t - strlen(t), " %s", s->co_changed);
        banner_show(t, 1, 1);
        break;
    }
    case COR_REC_SAFETY:
        snprintf(t, sizeof t, "The search stopped for safety%s%s. A safety stop is not resumed: look at the cause, then Start over.", s->end_why[0] ? ": " : "", s->end_why);
        banner_show(t, 0, 1);
        break;
    default: gtk_widget_hide(G.banner); break;   /* a finished search: its table */
    }
}

/* ---- the worker: everything that waits for the service ---- */
static void probe_done_flow(probe_t *p);
static int probe_start(int go, int after_admin);
static gboolean probe_done(gpointer d)
{
    probe_t *p = d;
    if (G.page && p->page == G.page) {
        G.probing = 0;
        G.probed = 1;
        if (G.pr.page) { /* free nothing: probe_t is plain data */ }
        G.pr = *p;
        if (!p->go) G.probe_last = g_get_monotonic_time();
        if (!G.mine) record_apply(p);
        if (p->go && G.starting) probe_done_flow(p);
        if (G.page) refresh();
    } else if (p->page == G.page || !G.page) { G.probing = 0; }
    g_free(p);
    return G_SOURCE_REMOVE;
}
static gpointer probe_main(gpointer d)
{
    probe_t *p = d;
    int crashed = 0;
    p->sv_rc = ctune_status(&p->sv);
    if (!p->go && !p->skip[0]) {   /* the tab's own read waits for Start while another SMU program runs (they share one command buffer: warn, don't read) */
        char w[64] = "";
        if (gtune_cpu_co_writer(w, sizeof w)) snprintf(p->skip, sizeof p->skip, "CO: not read automatically while %s runs (it shares the SMU buffer) - read at Start", w);
    }
    if (p->skip[0]) { memset(&p->co, 0, sizeof p->co); p->co.state = COS_UNREAD; p->co.codename = -1; }
    else gtune_cpu_co(&p->co);
    p->tools_found = ctune_tools(p->run, sizeof p->run, p->boot, sizeof p->boot) == 1;
    p->rec_have = cor_record_get(&p->rec, &p->reccfg, &crashed);
    p->rec_crashed = crashed;
    g_idle_add(probe_done, p);
    return NULL;
}
static int probe_start(int go, int after_admin)
{
    probe_t *p;
    GThread *th;
    if (!G.page || G.probing || G.mine) return 0;
    p = g_new0(probe_t, 1);
    p->page = G.page;
    p->go = go;
    p->after_admin = after_admin;
    if (!go && (cor_running_anywhere() || cc_running_anywhere())) snprintf(p->skip, sizeof p->skip, "CO: not read during a CO search or Core Cycler run - read at Start");
    G.probing = 1;
    th = g_thread_try_new("srs-co-probe", probe_main, p, NULL);
    if (th) g_thread_unref(th);
    else {   /* no thread: the answer is that nothing could be read */
        p->sv_rc = -1;
        snprintf(p->sv.msg, sizeof p->sv.msg, "SRS could not start a thread to read the service");
        p->co.state = COS_FAILED;
        p->rec_have = 0;
        probe_done(p);
    }
    return 1;
}

/* ---- dialogs ---- */
static GtkWindow *top(void)
{
    GtkWidget *t = G.page ? gtk_widget_get_toplevel(G.page) : NULL;
    return t && GTK_IS_WINDOW(t) ? GTK_WINDOW(t) : NULL;
}

/* a dialog of this tab: Cancel (or the first button) the default and focused, so Enter and Escape never go on. btns: label, response */
static GtkWidget *dlg_new(const char *title, GtkWidget **box, const char *const *lab, const int *resp, int n, int scroll)
{
    GtkWidget *d = gtk_dialog_new_with_buttons(title, top(), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL), *area, *b0 = NULL, *bx;
    int i;
    for (i = 0; i < n; i++) {
        GtkWidget *b = gtk_dialog_add_button(GTK_DIALOG(d), lab[i], resp[i]);
        if (resp[i] == GTK_RESPONSE_OK) gtk_style_context_add_class(gtk_widget_get_style_context(b), "destructive-action");
        if (!b0 || resp[i] == GTK_RESPONSE_CANCEL) b0 = resp[i] == GTK_RESPONSE_CANCEL || !b0 ? b : b0;
    }
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    if (b0) { gtk_widget_set_can_default(b0, TRUE); gtk_widget_grab_default(b0); g_object_set_data(G_OBJECT(d), "cancel", b0); }
    gtk_window_set_default_size(GTK_WINDOW(d), 760, -1);
    area = gtk_dialog_get_content_area(GTK_DIALOG(d));
    bx = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(bx), 14);
    if (scroll) {
        GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sw), TRUE);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sw), 560);
        gtk_container_add(GTK_CONTAINER(sw), bx);
        gtk_box_pack_start(GTK_BOX(area), sw, TRUE, TRUE, 0);
    } else gtk_box_pack_start(GTK_BOX(area), bx, TRUE, TRUE, 0);
    *box = bx;
    return d;
}
static void dlg_text(GtkWidget *box, const char *text, int bold)
{
    char *t = g_strdup(text), *line, *sv = NULL;
    for (line = strtok_r(t, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
        GtkWidget *l = gtk_label_new(NULL);
        if (bold) { char *m = g_markup_printf_escaped("<b>%s</b>", line); gtk_label_set_markup(GTK_LABEL(l), m); g_free(m); }
        else gtk_label_set_text(GTK_LABEL(l), line);
        gtk_label_set_xalign(GTK_LABEL(l), 0);
        gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
        gtk_label_set_width_chars(GTK_LABEL(l), 84);
        gtk_label_set_max_width_chars(GTK_LABEL(l), 84);
        gtk_widget_set_margin_top(l, 4);
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 1);
    }
    g_free(t);
}
/* run it; the response (Cancel when the dialog went away meanwhile) */
static int dlg_run(GtkWidget *d)
{
    int r = gtd_run(&d, NULL, &g_dlg);
    gtd_end(&d);
    return r;
}

/* Continue / Cancel on a question the service asked (title, its own words, what Continue means); 1 = Continue */
static int ask_dialog(const char *title, const char *words, const char *means)
{
    /* MNEMONIC-MENU: co-search-ask */
    static const char *const lab[2] = { "Ca_ncel", "_Continue" };
    static const int resp[2] = { GTK_RESPONSE_CANCEL, GTK_RESPONSE_OK };
    GtkWidget *box, *d = dlg_new(title, &box, lab, resp, 2, 0);
    /* MNEMONIC-END */
    dlg_text(box, title, 1);
    dlg_text(box, words, 0);
    dlg_text(box, means, 0);
    return dlg_run(d) == GTK_RESPONSE_OK;
}

/* ---- the administrator's pkexec (as the GPU Limits dialog: a test names its own stand-in, root runs the program itself) ---- */
static const char *co_pkexec(void)
{
    const char *pk = getenv("SRS_TEST_PKEXEC");
    if (testing() && pk && pk[0] == '/' && gtd_test_hooks_ok(1)) return pk;
    if (testing()) return "";   /* a test never runs the real pkexec */
    if (geteuid() == 0) return NULL;
    if (!access("/usr/bin/pkexec", X_OK)) return "/usr/bin/pkexec";
    if (!access("/bin/pkexec", X_OK)) return "/bin/pkexec";
    return "";
}
/* run SERVICE_PROGRAM with args (NULL-terminated, at most 4) as the administrator, the main loop turning; 0 = it ended with 0 (text = its last
   line), else why in text */
static int admin_run(const char *const *args, char *text, size_t n)
{
    const char *pk = co_pkexec(), *argv[8];
    char *so = NULL, *se = NULL, lo[400] = "", le[400] = "", cmd[300] = "";
    int ws = -1, ex, k = 0, i;
    for (i = 0; args[i]; i++) snprintf(cmd + strlen(cmd), sizeof cmd - strlen(cmd), " %s", args[i]);
    if (pk && !*pk) { snprintf(text, n, "pkexec (polkit) is not installed, so SRS cannot ask for the administrator password. In a terminal: sudo %s%s", SERVICE_PROGRAM, cmd); return -1; }
    if (pk) argv[k++] = pk;
    argv[k++] = SERVICE_PROGRAM;
    for (i = 0; args[i] && k < 7; i++) argv[k++] = args[i];
    argv[k] = NULL;
    ex = srs_spawn_pumped((char **)argv, 0, &so, &se, &ws, NULL) ? (WIFEXITED(ws) ? WEXITSTATUS(ws) : 128) : -1;
    if (so) { char *e = so + strlen(so), *s; while (e > so && isspace((unsigned char)e[-1])) e--; *e = 0; s = strrchr(so, '\n'); snprintf(lo, sizeof lo, "%s", s ? s + 1 : so); }
    if (se) { char *e = se + strlen(se), *s; while (e > se && isspace((unsigned char)e[-1])) e--; *e = 0; s = strrchr(se, '\n'); snprintf(le, sizeof le, "%s", s ? s + 1 : se); }
    g_free(so);
    g_free(se);
    if (ex == 0) { snprintf(text, n, "%s", lo[0] ? lo : "done"); return 0; }
    if (pk && (ex == 126 || ex == 127)) snprintf(text, n, "the administrator password was not given");
    else if (ex < 0) snprintf(text, n, "%s could not be started", pk ? "pkexec" : "srs-burnerd");
    else snprintf(text, n, "srs-burnerd ended with %d: %s", ex, le[0] ? le : lo[0] ? lo : "it gave no reason");
    return ex > 0 ? ex : -1;
}

/* ---- Start / Resume: reading, the agreement, the start dialog, then the runner ---- */
static void flow_end(const char *note, int red)
{
    G.starting = 0;
    snprintf(G.note_text, sizeof G.note_text, "%s", note);
    G.note_red = red;
    if (G.page) refresh();
}

/* the start dialog (also Resume's): limits, estimate, honesty, the SMU programs found (a real choice), another benchmark's lock.
   0 = nothing starts; 1 = go on; 2 = go on with the SMU programs running (the user's choice) */
static int start_dialog(int resume, const cor_cfg *c, const probe_t *p, int over)
{
    /* MNEMONIC-MENU: co-search-start */
    static const char *const lab_go[3] = { "_Cancel", "_Start the search", "_Resume the search" };
    /* MNEMONIC-END */
    /* MNEMONIC-MENU: co-search-smu */
    static const char *const lab_smu[2] = { "_Stop it myself first", "_Carry on anyway" };
    /* MNEMONIC-END */
    static const int resp[2] = { GTK_RESPONSE_CANCEL, GTK_RESPONSE_OK };
    GtkWidget *box, *d;
    const char *labs[2];
    char t[2000], a[40], cl[260] = "", why[400];
    est_t e;
    int l, k = 0, fl = p->sv_rc ? CSR_FLOOR_DEFAULT : p->sv.floor, tools = p->run[0], benched, r;
    estimate(c, &p->co, fl, &e);
    if (tools) { labs[0] = lab_smu[0]; labs[1] = lab_smu[1]; }
    else { labs[0] = lab_go[0]; labs[1] = resume ? lab_go[2] : lab_go[1]; }
    d = dlg_new(resume ? "Resume the CO search" : "Start the CO search", &box, labs, resp, 2, 1);
    dlg_text(box, resume ? "Resume the CO search?" : "Start the CO search?", 1);
    dlg_text(box, resume ? "This continues the search that was cut short. The cores that finished keep their values, and the step that was cut short is tested again."
                         : "It finds how far each core's Curve Optimizer (CO) can go down and still pass the checked loads, one core at a time.", 0);
    if (over)
        dlg_text(box, "START OVER: the earlier unfinished search (stopped, cut short by a crash, or not usable) is set aside, and its results are NOT used (Resume would have kept them; "
                      "its record is kept as co-search-run.cleared.json). After a crash, the new search may test the value that crashed the PC again. To keep the earlier search, press "
                      "Cancel and use Resume on the banner instead.", 0);
    for (l = 0; l < CL_N; l++) if (c->loads & (1u << l)) snprintf(cl + strlen(cl), sizeof cl - strlen(cl), "%s%s", k++ ? ", " : "", cl_name[l]);
    snprintf(t, sizeof t, "Loads: %s - one thread per core, its sibling idle (fixed). The first pass goes down 2 at a time from the core's BIOS value to the lowest CO (%d); "
             "near the first failure it tests 1 at a time; a value that fails is backed off 2 counts and tested again with the Standard set, never above the core's BIOS "
             "value (and never above 0). Then every found value is tested together.", cl[0] ? cl : "-", fl);
    dlg_text(box, t, 0);
    fmt_time(e.total, a, sizeof a);
    snprintf(t, sizeof t, "Time: about %s for %d core%s, plus the wait for late errors (a core that fails early takes much less; repeats add to it).", a, e.n, e.n == 1 ? "" : "s");
    dlg_text(box, t, 0);
    dlg_text(box, "Tested on one PC: the CO read and a first CO write (one core, one step toward 0 and back) were checked on one real PC (a Ryzen 7 7800X3D). Yours may behave differently.", 0);
    dlg_text(box, "Changing the CO is at your own risk, as in the agreement you accepted: a core with too little voltage can crash or restart the PC, and unsaved work can "
                  "be lost. Save your work and close other programs first. SRS puts the values back when the search ends; a full restart brings back the BIOS values. If the "
                  "PC does restart, open the CO Search tab again: it says which core it was and can resume.", 0);
    if (tools) {
        snprintf(t, sizeof t, "WARNING: another program that sends SMU commands is running: %s. It and SRS share the driver's command buffer (smu_args), which has no lock between "
                 "programs, so two commands can mix and change the wrong core's value. Stopping it before the search is strongly suggested.\n[Stop it myself first] closes this "
                 "and starts nothing. [Carry on anyway] goes on with it running (your choice, written in the report; the result is then never green).", p->run);
        dlg_text(box, t, 1);
    }
    if (p->boot[0] && strncmp(p->boot, "unknown", 7)) {
        snprintf(t, sizeof t, "Note: enabled at boot to set CO or power values: %s. The BIOS values SRS reads may be that program's values, and the search puts those back.", p->boot);
        dlg_text(box, t, 0);
    }
    benched = lg_ask(LG_CO_SEARCH, why, sizeof why);
    if (benched) { snprintf(t, sizeof t, "WARNING: %s", why); dlg_text(box, t, 1); }
    r = dlg_run(d);
    if (r != GTK_RESPONSE_OK) return 0;
    return tools ? 2 : 1;
}

/* the administrator's step, once: the service needs its own acceptance; 1 = go on to the pkexec */
static int admin_dialog(void)
{
    /* MNEMONIC-MENU: co-search-admin */
    static const char *const lab[2] = { "_Cancel", "_Go on" };
    /* MNEMONIC-END */
    static const int resp[2] = { GTK_RESPONSE_CANCEL, GTK_RESPONSE_OK };
    GtkWidget *box, *d = dlg_new("Administrator step", &box, lab, resp, 2, 0);
    dlg_text(box, "One more step: the administrator's acceptance", 1);
    dlg_text(box, "SRS's service also needs the administrator's acceptance of the CPU agreement, once for this PC. The system asks for the administrator password next "
                  "(pkexec " SERVICE_PROGRAM " --setup " CPU_ACCEPT_OPT "). It also lets your user use SRS's service and switches the service on if it is off. It changes no CPU setting and switches no other program off.", 0);
    return dlg_run(d) == GTK_RESPONSE_OK;
}

static void ensure_timer(void);
/* the runner's start or resume, with its own question about an SMU program that has started since (Resume) */
static int launch(char *why, size_t n)
{
    int rc, tries;
    for (tries = 0; tries < 2; tries++) {
        if (G.is_resume) {
            if (G.smu_ok) cor_resume_ignore_smu_tool(G.smu_names);   /* consumed by every cor_resume: armed again for each */
            rc = cor_resume(why, n);
        } else rc = cor_start(&G.scfg, why, n);
        if (rc && G.is_resume && strstr(why, "SMU commands") && !G.asked_smu) {   /* the stop was smu-tool-new: the user decides (R-g) */
            G.asked_smu = 1;
            if (ask_dialog("Another SMU program", why, "Continue resumes with it running (your choice, written in the report). Cancel resumes nothing: close it first.")) {
                G.smu_ok = 1;
                cor_resume_ask_tools(G.smu_names, sizeof G.smu_names);   /* exactly the programs the dialog above named */
                continue;
            }
        }
        break;
    }
    return rc;
}

static void begin_run(void)
{
    char why[400];
    if (launch(why, sizeof why)) {
        char t[460];
        snprintf(t, sizeof t, "Not started - %s", why);
        flow_end(t, 0);
        return;
    }
    G.starting = 0;
    G.mine = 1;
    G.stopping = 0;
    G.back_latch = 0;
    G.back_latch_why[0] = 0;
    G.have = 1;
    G.saved[0] = 0;
    G.note_text[0] = 0;
    G.cfg = G.is_resume ? G.pr.reccfg : G.scfg;
    memset(&G.st, 0, sizeof G.st);
    G.st.cur_core = G.st.cur_load = G.st.cur_set = -1;
    gtk_widget_hide(G.banner);
    if (H.changed) H.changed(1);   /* takes bench.lock; the other pages' Start buttons follow */
    cor_tick(&G.st);
    ensure_timer();
    refresh();
}

static void probe_done_flow(probe_t *p)
{
    char b[700], t[760], r[500];
    const char *blk;
    cor_cfg c;
    int carry, rc;
    G.note_text[0] = 0;
    G.note_red = 0;
    if ((blk = start_block(b, sizeof b))) {
        snprintf(t, sizeof t, "Not started - %s", !strncmp(blk, "Start is greyed: ", 17) ? blk + 17 : blk);
        flow_end(t, 0);
        return;
    }
    if (G.is_resume) {
        int k = p->rec.rec_kind;
        if (p->rec_have != 1 || !(k == COR_REC_STOPPED || k == COR_REC_CRASH || k == COR_REC_ABORTED || k == COR_REC_UNSURE)) {
            flow_end("Not started - there is no stopped or interrupted CO search to resume.", 0);
            gtk_widget_hide(G.banner);
            return;
        }
        c = p->reccfg;
        G.over = 0;
    } else {
        cor_cfg_default(&c);
        cfg_cores(&c);
        G.over = p->rec_have < 0 || (p->rec_have == 1 && p->rec.rec_kind != COR_REC_DONE && p->rec.rec_kind != COR_REC_NONE);
    }
    if (ctune_agreement_get(NULL, 0) != CPU_AGREEMENT_VERSION) {   /* this user's own acceptance, once */
        int ok = srs_agreement_dialog_ex(top(), "Unlock the CO search", CPU_AGREEMENT_TITLE, CPU_AGREEMENT_WORDS, ctune_agreement_par, NULL, &g_dlg, NULL);
        if (!G.page) { G.starting = 0; return; }
        if (!ok) { flow_end("Not started - the CPU agreement was not accepted.", 0); return; }
        if (ctune_agreement_set()) { flow_end("Not started - the agreement could not be saved: SRS could not write its settings file (SRSDEF.ini).", 1); return; }
    }
    if (!p->sv.agreement) {   /* the service's own, once: the administrator's pkexec step */
        const char *run[3] = { "--setup", CPU_ACCEPT_OPT, NULL };
        if (p->after_admin) {
            flow_end("Not started - the administrator step ran, but SRS's service still does not report the CPU agreement as accepted. Try again, or in a terminal: "
                     "sudo " SERVICE_PROGRAM " --setup " CPU_ACCEPT_OPT, 1);
            return;
        }
        if (!admin_dialog()) { flow_end("Not started - the administrator step was not done.", 0); return; }
        if (!G.page) { G.starting = 0; return; }
        rc = admin_run(run, r, sizeof r);
        if (!G.page) { G.starting = 0; return; }
        if (rc) { snprintf(t, sizeof t, "Not started - the administrator step did not work: %s", r); flow_end(t, 1); return; }
        if (!probe_start(1, 1)) flow_end("Not started - SRS could not read the service again.", 1);
        return;   /* the flow goes on when that reading is back: the service must now report the agreement */
    }
    carry = start_dialog(G.is_resume, &c, p, G.over);
    if (!G.page) { G.starting = 0; return; }
    if (!carry) {
        snprintf(t, sizeof t, "Not started - %s", p->run[0] ? "you chose to stop the SMU program yourself first; press Start search... again when it is closed." : "cancelled.");
        flow_end(t, 0);
        return;
    }
    G.asked_smu = G.asked_cur = 0;
    if (G.is_resume) { G.smu_ok = carry == 2; snprintf(G.smu_names, sizeof G.smu_names, "%s", carry == 2 ? p->run : ""); }
    else {
        G.scfg = c;
        G.scfg.ignore_smu_tool = carry == 2;   /* only after the warning naming the program was shown and answered ... */
        snprintf(G.scfg.answered_tools, sizeof G.scfg.answered_tools, "%s", carry == 2 ? p->run : "");   /* ... and only for the programs it named */
        G.scfg.accept_current = 0;
        if (G.over) cor_record_clear();   /* the earlier unfinished record is set aside, never overwritten */
    }
    begin_run();
}

static void go_press(int resume)
{
    char why[300], t[400];
    if (!G.page || G.mine || G.starting || G.probing) return;
    G.note_text[0] = 0;
    G.note_red = 0;
    if (H.may_start && !H.may_start(top(), why, sizeof why)) {
        snprintf(t, sizeof t, "Not started - %s", why);
        flow_end(t, 0);
        return;
    }
    G.is_resume = resume;
    G.smu_ok = G.asked_smu = G.asked_cur = G.over = 0;
    G.smu_names[0] = 0;
    G.starting = 1;
    if (!probe_start(1, 0)) { G.starting = 0; flow_end("Not started - SRS is still reading the service; try again in a moment.", 0); return; }
    refresh();
}
static void on_start(GtkWidget *b, gpointer d) { (void)b; (void)d; go_press(0); }
static void on_resume(GtkWidget *b, gpointer d) { (void)b; (void)d; go_press(1); }

/* ---- during and at the end of a search ---- */
static void close_after_end(void);
static void finish_run(int gui)
{
    cor_tick(&G.st);   /* running is 0: the thread is collected */
    G.mine = 0;
    G.stopping = 0;
    G.saved[0] = 0;
    G.note_text[0] = 0;
    G.note_red = 0;
    G.back_latch = 0;
    G.back_latch_why[0] = 0;
    if (G.st.began && !G.st.returned) {   /* the start values are not confirmed back: kept until the next search starts, whatever record is read after */
        G.back_latch = 1;
        snprintf(G.back_latch_why, sizeof G.back_latch_why, "%s", G.st.back_why);
    }
    if (G.st.not_started) {   /* nothing was written: no summary; the reason (red when the start values are in doubt) */
        snprintf(G.note_text, sizeof G.note_text, "Not started - %s%s%s", G.st.end_why[0] ? G.st.end_why : G.st.status, G.st.back_why[0] ? " " : "", G.st.back_why);
        G.note_red = G.st.back_why[0] && !G.st.ask;
        G.have = 0;
    } else {
        G.have = 1;
        if (G.st.began && cor_save_summary(&G.st, &G.cfg, G.saved, sizeof G.saved)) G.saved[0] = 0;
    }
    if (gui && H.changed) H.changed(0);
    if (gui && G.page) { probe_start(0, 0); refresh(); }   /* the record again: the stopped banner, the CO now */
    if (gui) close_after_end();
}

/* a begin the service refused with a question: the user decides (Continue / Cancel), once per kind per run; 1 = the runner started again */
static int ask_again(void)
{
    char words[500], why[400], t[460];
    int ask = G.st.ask;
    snprintf(words, sizeof words, "%s", G.st.end_why[0] ? G.st.end_why : ask == CTUNE_ASK_SMU_TOOL ? "another program that sends SMU commands is running or started" :
             "the CPU still holds the last session's test values");
    G.st.not_started = 0;
    if (ask == CTUNE_ASK_SMU_TOOL && !G.asked_smu) {
        G.asked_smu = 1;
        if (ask_dialog("Another SMU program", words, "Continue goes on with it running (your choice, written in the report; the result is then never green). Cancel starts nothing: close it first.")) {
            if (G.is_resume) { G.smu_ok = 1; snprintf(G.smu_names, sizeof G.smu_names, "%s", G.st.ask_tools); }
            else { G.scfg.ignore_smu_tool = 1; snprintf(G.scfg.answered_tools, sizeof G.scfg.answered_tools, "%s", G.st.ask_tools); G.scfg.accept_current = 0; }
            if (!launch(why, sizeof why)) return 1;
            snprintf(t, sizeof t, "Not started - %s", why);
            snprintf(G.note_text, sizeof G.note_text, "%s", t);
            return 0;
        }
    } else if (ask == CTUNE_ASK_CURRENT && !G.asked_cur) {
        G.asked_cur = 1;
        if (ask_dialog("The CPU still holds test values", words,
                       "Continue keeps the CPU's present values as this search's start values (they are then not proven to be your BIOS values; the result is never green). "
                       "Cancel starts nothing: restart the PC to get the BIOS values back.")) {
            G.scfg.accept_current = 0;   /* a Start's Continue is for this one question: only the very next start carries it */
            if (G.is_resume) {
                if (cor_resume_accept_current(1) != 0) { snprintf(G.note_text, sizeof G.note_text, "Not started - SRS could not accept that answer. Press Resume to try again."); return 0; }
            } else G.scfg.accept_current = 1;
            if (!launch(why, sizeof why)) { G.scfg.accept_current = 0; return 1; }
            G.scfg.accept_current = 0;
            snprintf(t, sizeof t, "Not started - %s", why);
            snprintf(G.note_text, sizeof G.note_text, "%s", t);
            return 0;
        }
    }
    cor_cancel_ask();
    snprintf(G.note_text, sizeof G.note_text, "Not started - %s", words);
    return 0;
}

static gboolean tick(gpointer d)
{
    (void)d;
    if (G.mine) {
        int running = cor_tick(&G.st);
        if (running) { if (G.page) refresh(); return G_SOURCE_CONTINUE; }
        if (!G.stopping && G.st.not_started && G.st.ask) {
            char keep[500];
            if (!G.page) cor_cancel_ask();   /* the tab is gone: a kept Continue is forgotten */
            else if (ask_again()) { if (G.page) refresh(); return G_SOURCE_CONTINUE; }
            snprintf(keep, sizeof keep, "%s", G.note_text);
            finish_run(1);
            if (keep[0]) { snprintf(G.note_text, sizeof G.note_text, "%s", keep); if (G.page) refresh(); }
            return G_SOURCE_CONTINUE;
        }
        finish_run(1);
        return G_SOURCE_CONTINUE;
    }
    if (!G.page) { G.timer = 0; return G_SOURCE_REMOVE; }
    if (gtk_widget_get_mapped(G.page)) sens();   /* (on screen: on_page_map does it otherwise) another page's load may have started or ended */
    return G_SOURCE_CONTINUE;
}
static void ensure_timer(void) { if (!G.timer) G.timer = g_timeout_add(500, tick, NULL); }

void co_search_tab_stop(void)
{
    if (!G.mine || G.stopping) return;
    G.stopping = 1;
    cor_stop();   /* returns at once; the tick collects the end */
    if (G.page) { status_update(); sens(); }
}
int co_search_tab_busy(void) { return G.mine && !G.stopping; }
int co_search_tab_running(void) { return G.mine; }

static gpointer stop_wait_main(gpointer d) { (void)d; cor_stop_wait(); return NULL; }
void co_search_tab_shutdown(void)
{
    GThread *th;
    if (!G.mine) return;
    G.stopping = 1;
    th = g_thread_new("srs-co-stop", stop_wait_main, NULL);   /* the end can take a while with a slow service: not on the main thread's own stack of calls */
    g_thread_join(th);
    finish_run(0);
    if (G.st.began && !G.st.returned)
        fprintf(stderr, "srs-gui: the CO search ended and the start values are NOT confirmed back%s%s. Check every core's CO (restart the PC if they differ).\n",
                G.st.back_why[0] ? ": " : "", G.st.back_why);
    bench_lock_release();
}

/* the window was closed (or SRS quit) while a search goes and the user chose "Stop it": the window stays, insensitive, with "putting your values back..."
   until the end is collected; it closes only when the start values are confirmed back - else it stays, with the red line and the plain steps */
void co_search_tab_close_when_done(GtkWidget *win)
{
    if (!G.mine) return;
    close_win = win;
    gtk_widget_set_sensitive(win, FALSE);
    co_search_tab_stop();
    if (G.page) status_update();
}
static gboolean close_idle(gpointer d) { gtk_widget_destroy(GTK_WIDGET(d)); return G_SOURCE_REMOVE; }
static void close_after_end(void)
{
    GtkWidget *w = close_win;
    if (!w) return;
    close_win = NULL;
    if (G.st.returned || !G.st.began) { g_idle_add(close_idle, w); return; }
    gtk_widget_set_sensitive(w, TRUE);   /* not confirmed back: the window stays, red */
    if (G.page) { refresh(); return; }
    {   /* M-7: the tab is not on screen (its page is gone): the red line cannot show there, so a message does, and the window stays */
        /* MNEMONIC-MENU: co-search-notback */
        static const char *const lab[1] = { "_OK" };
        /* MNEMONIC-END */
        static const int resp[1] = { GTK_RESPONSE_CANCEL };
        GtkWidget *box, *d = dlg_new("CO values not confirmed back", &box, lab, resp, 1, 0);
        char t[900];
        dlg_text(box, "Check the CO values", 1);
        snprintf(t, sizeof t, "SRS could not confirm that every core's CO is back at its start value%s%s. Check every core's CO (restart the PC if they differ).",
                 G.st.back_why[0] ? ": " : "", G.st.back_why);
        dlg_text(box, t, 0);
        dlg_run(d);
    }
}
static void on_stop(GtkWidget *b, gpointer d) { (void)b; (void)d; co_search_tab_stop(); }
static void on_skip(GtkWidget *b, gpointer d) { (void)b; (void)d; if (G.mine && !G.stopping) cor_skip_late_wait(); }
static void on_dismiss(GtkWidget *b, gpointer d) { (void)b; (void)d; gtk_widget_hide(G.banner); }
static void on_guide(GtkWidget *b, gpointer d) { (void)b; (void)d; if (H.guide) H.guide(); }
void co_search_tab_copy(void)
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
static void on_copy(GtkWidget *b, gpointer d) { (void)b; (void)d; co_search_tab_copy(); }

/* ---- the lowest CO: the administrator's limit (owner Q3), through pkexec srs-burnerd --set-limit cpu-co-floor=N ---- */
typedef struct { GtkWidget *ok, *tick, *entry; } floor_gate_t;
static void floor_gate(GtkWidget *w, gpointer d)
{
    floor_gate_t *u = d;
    (void)w;
    gtk_widget_set_sensitive(u->ok, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(u->tick)) && !strcmp(gtk_entry_get_text(GTK_ENTRY(u->entry)), CPU_AGREEMENT_WORDS));
}
static void on_floor(GtkWidget *b, gpointer d)
{
    /* MNEMONIC-MENU: co-search-floor */
    static const char *const lab[2] = { "Ca_ncel", "_Change the limit" };
    /* MNEMONIC-END */
    static const int resp[2] = { GTK_RESPONSE_CANCEL, GTK_RESPONSE_OK };
    GtkWidget *box, *d1, *row, *sp;
    char t[1800], spec[60], res[500], w[1600];
    int now = G.pr.page && !G.pr.sv_rc ? G.pr.sv.floor : CSR_FLOOR_DEFAULT, want, loosen, rc;
    const char *args[4];
    (void)b; (void)d;
    if (!G.page || G.mine || G.starting || G.probing) return;
    d1 = dlg_new("Lowest CO", &box, lab, resp, 2, 0);
    dlg_text(box, "The lowest CO a search may use", 1);
    snprintf(t, sizeof t, "Now: %d. This is the administrator's limit of SRS's service: it never writes a value below it, and a search never goes below it. The default is %d; "
             "values from %d down to %d can be set. Each change asks for the administrator password (the system's own prompt). Moving it below the default shows a strong "
             "warning first and asks you to type " CPU_AGREEMENT_WORDS ".", now, BP_CPU_FLOOR_DEFAULT, BP_CPU_FLOOR_DEFAULT, BP_CPU_FLOOR_LOWEST);
    dlg_text(box, t, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new("Lowest CO:"), FALSE, FALSE, 0);
    sp = gtk_spin_button_new_with_range(BP_CPU_FLOOR_LOWEST, -1, 1);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(sp), TRUE);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp), now);
    gtk_box_pack_start(GTK_BOX(row), sp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 4);
    {
        gboolean ok;
        GtkWidget *dd = d1;
        int r = gtd_run(&dd, NULL, &g_dlg);
        ok = r == GTK_RESPONSE_OK && dd;
        if (ok) { gtk_spin_button_update(GTK_SPIN_BUTTON(sp)); want = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(sp)); }
        else want = now;
        gtd_end(&dd);
        if (!ok) return;
    }
    if (want == now) { snprintf(G.note_text, sizeof G.note_text, "The lowest CO is as it was (%d): nothing was sent.", now); G.note_red = 0; refresh(); return; }
    loosen = want < BP_CPU_FLOOR_DEFAULT;
    if (loosen) {   /* past the default: the service's own strong warning, then the typed words, then --i-accept-the-risk */
        GtkWidget *tick, *entry, *ok, *d2, *b2, *row2;
        /* MNEMONIC-MENU: co-search-floor-risk */
        static const char *const lab2[2] = { "Ca_ncel", "_Change the limit" };
        /* MNEMONIC-END */
        int r2;
        d2 = dlg_new("Lowest CO", &b2, lab2, resp, 2, 1);
        dlg_text(b2, "You are removing a safety limit", 1);
        bp_floor_warning(w, sizeof w, BP_FLOOR_CPU, want, "cpu-co-floor", SERVICE_PROGRAM);
        dlg_text(b2, w, 0);
        tick = gtk_check_button_new_with_label("I have read this and I accept the risk.");
        entry = gtk_entry_new();
        gtk_entry_set_width_chars(GTK_ENTRY(entry), 12);
        gtk_widget_set_margin_top(tick, 10);
        gtk_box_pack_start(GTK_BOX(b2), tick, FALSE, FALSE, 0);
        row2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_box_pack_start(GTK_BOX(row2), gtk_label_new("Type " CPU_AGREEMENT_WORDS " (in capital letters) to change the limit:"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row2), entry, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(b2), row2, FALSE, FALSE, 4);
        ok = gtk_dialog_get_widget_for_response(GTK_DIALOG(d2), GTK_RESPONSE_OK);
        gtk_widget_set_sensitive(ok, FALSE);
        {
            floor_gate_t *u = g_malloc(sizeof *u);
            u->ok = ok; u->tick = tick; u->entry = entry;
            g_object_set_data_full(G_OBJECT(d2), "gate", u, g_free);
            g_signal_connect(tick, "toggled", G_CALLBACK(floor_gate), u);
            g_signal_connect(entry, "changed", G_CALLBACK(floor_gate), u);
        }
        r2 = dlg_run(d2);
        if (r2 != GTK_RESPONSE_OK) return;
    }
    if (want == BP_CPU_FLOOR_DEFAULT) snprintf(spec, sizeof spec, "cpu-co-floor=default"); else snprintf(spec, sizeof spec, "cpu-co-floor=%d", want);
    args[0] = "--set-limit"; args[1] = spec; args[2] = loosen ? "--i-accept-the-risk" : NULL; args[3] = NULL;
    G.starting = 1;
    refresh();
    rc = admin_run(args, res, sizeof res);
    G.starting = 0;
    snprintf(G.note_text, sizeof G.note_text, rc ? "The lowest CO was not changed: %s" : "The lowest CO: %s", res);
    G.note_red = rc != 0;
    if (G.page) { probe_start(0, 0); refresh(); }
}

/* ---- the tab ---- */
static void on_page_map(GtkWidget *w, gpointer d)
{
    (void)d;
    if (w == G.page && !G.mine) sens();
    if (w != G.page || G.probing || G.mine || G.starting) return;
    if (G.probe_last && g_get_monotonic_time() - G.probe_last < 30 * G_USEC_PER_SEC) return;   /* at most every 30 s by itself */
    probe_start(0, 0);
    refresh();
}
static void on_page_destroy(GtkWidget *w, gpointer d)
{
    (void)d;
    if (w != G.page) return;   /* an older tab (the newer one owns the state) */
    G.page = NULL;
    G.probing = 0;   /* a reading under way is dropped when it ends (its page is gone) */
    G.starting = 0;
    if (G.timer && !G.mine) { g_source_remove(G.timer); G.timer = 0; }   /* a search still going keeps its tick: it must collect the end and let go of bench.lock */
    if (G.store) g_object_unref(G.store);
    G.store = NULL;
    co_search_tab_stop();   /* closing the tab ends its search, as Stop does (never blocks) */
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
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);   /* a long path (the summary file) never widens the window */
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

/* ---- tests ---- */
static FILE *g_tlog;
static char **g_ts;
static int g_tl, g_tclick;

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
static void count_starts(GtkWidget *w, gpointer d)
{
    int *n = d;
    if (GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w))) {
        const char *t = gtk_button_get_label(GTK_BUTTON(w));
        if (!strcmp(t, "_Run") || !strcmp(t, "S_tart")) { n[0]++; n[1] += gtk_widget_is_sensitive(w); }
    }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), count_starts, d);
}
static void count_checks(GtkWidget *w, gpointer d)
{
    if (GTK_IS_CHECK_BUTTON(w)) (*(int *)d)++;
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), count_checks, d);
}
static void dlg_dump_w(GtkWidget *w, gpointer d)
{
    FILE *f = d;
    if (!gtk_widget_get_visible(w) && !GTK_IS_WINDOW(w)) return;
    if (GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) {
        const char *t = gtk_button_get_label(GTK_BUTTON(w));
        fprintf(f, "  button: %s%s\n", t ? t : "", gtk_widget_is_sensitive(w) ? "" : " (greyed)");
        return;
    }
    if (GTK_IS_CHECK_BUTTON(w)) { fprintf(f, "  tick: %s%s\n", gtk_button_get_label(GTK_BUTTON(w)), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) ? " (ticked)" : ""); return; }
    if (GTK_IS_ENTRY(w) && !GTK_IS_SPIN_BUTTON(w)) { fprintf(f, "  entry: %s\n", gtk_entry_get_text(GTK_ENTRY(w))); return; }
    if (GTK_IS_SPIN_BUTTON(w)) { fprintf(f, "  spin: %d\n", gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w))); return; }
    if (GTK_IS_LABEL(w)) { fprintf(f, "  text: %s\n", gtk_label_get_text(GTK_LABEL(w))); return; }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), dlg_dump_w, d);
}
static void dlg_walk(GtkWidget *w, int kind, int *i, int want, GtkWidget **hit)   /* the want-th entry (kind 0), tick (1), spin (2) or button (3) of a dialog */
{
    GList *l, *k;
    if (!w || *hit) return;
    if (kind == 3 && GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) { if ((*i)++ == want) *hit = w; return; }
    if (kind == 1 && GTK_IS_CHECK_BUTTON(w)) { if ((*i)++ == want) *hit = w; return; }
    if (kind == 2 && GTK_IS_SPIN_BUTTON(w)) { if ((*i)++ == want) *hit = w; return; }
    if (kind == 0 && GTK_IS_ENTRY(w) && !GTK_IS_SPIN_BUTTON(w)) { if ((*i)++ == want) *hit = w; return; }
    if (!GTK_IS_CONTAINER(w) || GTK_IS_BUTTON(w)) return;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k && !*hit; k = k->next) dlg_walk(k->data, kind, i, want, hit);
    g_list_free(l);
}
static GtkWidget *dlg_nth(int kind, int want)
{
    GtkWidget *hit = NULL;
    int i = 0;
    if (g_dlg) dlg_walk(g_dlg, kind, &i, want, &hit);
    return hit;
}
static void bench_lock_dump(void)
{
    const char *f = getenv("SRS_TEST_BENCH_LOCK");
    char b[200] = "", *e;
    FILE *x = f ? fopen(f, "r") : NULL;
    if (x) { if (fgets(b, sizeof b, x)) { if ((e = strchr(b, '\n'))) *e = 0; } fclose(x); }
    fprintf(g_tlog, "bench.lock: %s\n", x ? b : "(none)");
}
static void tdump(void)
{
    GtkNotebook *nb = NULL;
    GtkWidget *pg = nb_page(&nb), *top_w = gtk_widget_get_toplevel(G.page);
    GtkTreeModel *m = GTK_TREE_MODEL(G.store);
    GtkTreeIter it;
    int i, at, n = gtk_tree_model_iter_n_children(m, NULL), cnt[2] = { 0, 0 }, checks = 0;
    fprintf(g_tlog, "tab: %s\n", pg ? tab_name(nb, pg) : "?");
    at = pg ? gtk_notebook_page_num(nb, pg) : -1;
    fprintf(g_tlog, "before: %s\n", at > 0 ? tab_name(nb, gtk_notebook_get_nth_page(nb, at - 1)) : "-");
    fprintf(g_tlog, "in view: %d\n", pg && gtk_notebook_get_current_page(nb) == at);
    fprintf(g_tlog, "cpu: %s\n", gtk_label_get_text(GTK_LABEL(G.cpu)));
    fprintf(g_tlog, "co-line: %s\n", gtk_label_get_text(GTK_LABEL(G.co)));
    fprintf(g_tlog, "floor-line: %s\n", gtk_label_get_text(GTK_LABEL(G.floor)));
    fprintf(g_tlog, "steps-line: %s\n", gtk_label_get_text(GTK_LABEL(G.steps)));
    fprintf(g_tlog, "loads-line: %s\n", gtk_label_get_text(GTK_LABEL(G.loads)));
    fprintf(g_tlog, "estimate: %s\n", gtk_label_get_text(GTK_LABEL(G.est)));
    count_checks(G.page, &checks);
    fprintf(g_tlog, "check-boxes: %d\n", checks);
    fprintf(g_tlog, "buttons: start=%d stop=%d skip=%d copy=%d floor=%d\n", gtk_widget_is_sensitive(G.b_start), gtk_widget_is_sensitive(G.b_stop),
            gtk_widget_is_sensitive(G.b_skip), gtk_widget_is_sensitive(G.b_copy), gtk_widget_is_sensitive(G.b_floor));
    fprintf(g_tlog, "start-note: %s\n", gtk_label_get_text(GTK_LABEL(G.note)));
    fprintf(g_tlog, "banner: %s\n", gtk_widget_get_visible(G.banner) ? "shown" : "hidden");
    if (gtk_widget_get_visible(G.banner))
        fprintf(g_tlog, "banner-text: %s\nbanner-buttons: resume=%s start-over=%s dismiss=%s\n", gtk_label_get_text(GTK_LABEL(G.ban_text)),
                gtk_widget_get_visible(G.b_resume) ? "shown" : "hidden", gtk_widget_get_visible(G.b_over) ? "shown" : "hidden",
                gtk_widget_get_visible(G.b_dismiss) ? "shown" : "hidden");
    fprintf(g_tlog, "status: %s\n", gtk_label_get_text(GTK_LABEL(G.status)));
    fprintf(g_tlog, "result: %s\n", gtk_widget_get_visible(G.result) ? gtk_label_get_text(GTK_LABEL(G.result)) : "-");
    fprintf(g_tlog, "margin: %s\n", gtk_widget_get_visible(G.margin) ? gtk_label_get_text(GTK_LABEL(G.margin)) : "-");
    {
        const char *rs = gtk_widget_get_visible(G.reasons) ? gtk_label_get_text(GTK_LABEL(G.reasons)) : "-", *c;
        fprintf(g_tlog, "reasons: ");
        for (c = rs; *c; c++) fputs(*c == '\n' ? " | " : (char[2]){ *c, 0 }, g_tlog);
        fprintf(g_tlog, "\n");
    }
    fprintf(g_tlog, "verdict: %s\n", gtk_widget_get_visible(G.verdict) ? gtk_label_get_text(GTK_LABEL(G.verdict)) : "-");
    fprintf(g_tlog, "warn: %s\n", gtk_widget_get_visible(G.warn) ? gtk_label_get_text(GTK_LABEL(G.warn)) : "-");
    if (gtk_widget_get_visible(G.verdict))
        fprintf(g_tlog, "verdict-color: %s\n", G.verdict_color == C_GREEN ? "green" : G.verdict_color == C_ORANGE ? "orange" : G.verdict_color == C_RED ? "red" : "black");
    fprintf(g_tlog, "rows: %d\n", n);
    for (i = 0; i < n && gtk_tree_model_iter_nth_child(m, &it, NULL, i); i++) {
        int c;
        fprintf(g_tlog, "row %d:", i);
        for (c = 0; c < 9; c++) {
            char *v = NULL;
            gtk_tree_model_get(m, &it, c, &v, -1);
            fprintf(g_tlog, "%s %s", c ? " |" : "", v ? v : "");
            g_free(v);
        }
        fprintf(g_tlog, "\n");
    }
    fprintf(g_tlog, "columns:");
    for (i = 0; i < 9; i++) {
        GtkTreeViewColumn *col = gtk_tree_view_get_column(GTK_TREE_VIEW(G.view), i);
        fprintf(g_tlog, " [%s]", col ? gtk_tree_view_column_get_title(col) : "?");
    }
    fprintf(g_tlog, "\n");
    for (i = 0; nb && i < gtk_notebook_get_n_pages(nb); i++)
        if (gtk_notebook_get_nth_page(nb, i) != pg) count_starts(gtk_notebook_get_nth_page(nb, i), cnt);
    fprintf(g_tlog, "others: %d start buttons, %d can be pressed\n", cnt[0], cnt[1]);
    bench_lock_dump();
    fprintf(g_tlog, "copied: %zu bytes%s\n", G.copied ? strlen(G.copied) : (size_t)0, G.copied && strstr(G.copied, "Verdict") ? " (with the verdict)" : "");
    if (G.copied) {
        const char *c;
        fprintf(g_tlog, "copied-text: ");
        for (c = G.copied; *c; c++) fputc(*c == '\n' ? ' ' : *c, g_tlog);
        fprintf(g_tlog, "\n");
    }
    if (GTK_IS_WINDOW(top_w)) {
        int w = 0, h = 0, mn = 0, nat = 0;
        gtk_window_get_size(GTK_WINDOW(top_w), &w, &h);
        gtk_widget_get_preferred_width(top_w, &mn, &nat);
        fprintf(g_tlog, "window width: %d (smallest %d, natural %d)\n", w, mn, nat);
    }
    fprintf(g_tlog, "end dump\n");
}
static gboolean idle_click(gpointer d)
{
    g_tclick = 0;   /* the script goes on while the dialog this click opens is up */
    if (G.page || d == G.b_floor) gtk_button_clicked(GTK_BUTTON(d));
    return G_SOURCE_REMOVE;
}
static gboolean script_tick(gpointer d)
{
    char *l, cmd[40] = "", a1[200] = "", rest[400] = "";
    static int tries;
    static gint64 until;
    (void)d;
    if (g_tclick) return G_SOURCE_CONTINUE;
    if (!(l = g_ts[g_tl])) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); exit(0); }
    g_tl++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%39s %199s %399[^\n]", cmd, a1, rest);
    if (!strcmp(cmd, "pause")) {
        if (!until) until = g_get_monotonic_time() + (gint64)atoi(a1) * 1000;
        if (g_get_monotonic_time() < until) { g_tl--; return G_SOURCE_CONTINUE; }
        until = 0;
        return G_SOURCE_CONTINUE;
    }
    if (!strncmp(cmd, "wait-", 5)) {   /* at most S seconds; wait-dialog-title TEXT S: the title is everything between */
        int secs, done = 0;
        char title[300] = "";
        if (!strcmp(cmd, "wait-dialog-title")) {
            char *sp = strrchr(l, ' ');
            snprintf(title, sizeof title, "%s", l + strlen("wait-dialog-title "));
            secs = sp ? atoi(sp + 1) : 10;
            if (sp && (size_t)(sp - l) > strlen("wait-dialog-title ")) title[sp - l - strlen("wait-dialog-title ")] = 0;
            done = g_dlg && !strcmp(gtk_window_get_title(GTK_WINDOW(g_dlg)), title);
        } else {
            secs = atoi(a1);
            if (!strcmp(cmd, "wait-probe")) done = G.probed && !G.probing;
            else if (!strcmp(cmd, "wait-dialog")) done = g_dlg != NULL;
            else if (!strcmp(cmd, "wait-running")) done = G.mine && !G.stopping && G.st.began && G.st.cur_core >= 0 && G.st.cur_load >= 0;
            else if (!strcmp(cmd, "wait-idle")) done = !G.mine && !G.starting && !G.probing && !g_dlg;
            else { fprintf(g_tlog, "script: unknown wait %s\n", cmd); return G_SOURCE_CONTINUE; }
        }
        if (!done && tries++ < secs * 5) { g_tl--; return G_SOURCE_CONTINUE; }
        fprintf(g_tlog, "%s: %s after %.1f s\n", cmd, done ? "yes" : "NO (timed out)", tries / 5.0);
        tries = 0;
        fflush(g_tlog);
        return G_SOURCE_CONTINUE;
    }
    fprintf(g_tlog, "> %s\n", l);
    if (!G.page && strcmp(cmd, "quit")) fprintf(g_tlog, "%s: the tab is gone\n", cmd);
    else if (!strcmp(cmd, "dump")) tdump();
    else if (!strcmp(cmd, "dialog")) {
        if (!g_dlg) fprintf(g_tlog, "dialog: none\n");
        else { fprintf(g_tlog, "dialog: %s\n", gtk_window_get_title(GTK_WINDOW(g_dlg))); gtk_container_forall(GTK_CONTAINER(g_dlg), dlg_dump_w, g_tlog); }
    } else if (!strcmp(cmd, "press")) {
        static const char *const nm[] = { "start", "stop", "skip", "copy", "resume", "start-over", "dismiss", "floor", "guide" };
        GtkWidget *bt[] = { G.b_start, G.b_stop, G.b_skip, G.b_copy, G.b_resume, G.b_over, G.b_dismiss, G.b_floor, G.b_guide };
        size_t i;
        for (i = 0; i < sizeof nm / sizeof nm[0] && strcmp(nm[i], a1); i++) ;
        if (i == sizeof nm / sizeof nm[0]) fprintf(g_tlog, "press: no button %s\n", a1);
        else if (!gtk_widget_is_visible(bt[i])) fprintf(g_tlog, "press %s: hidden\n", a1);
        else if (!gtk_widget_is_sensitive(bt[i])) fprintf(g_tlog, "press %s: greyed\n", a1);
        else if (i == 1) { gtk_button_clicked(GTK_BUTTON(bt[i])); fprintf(g_tlog, "press stop: pressed, status: %s\n", gtk_label_get_text(GTK_LABEL(G.status))); }
        else { g_tclick = 1; g_idle_add(idle_click, bt[i]); fprintf(g_tlog, "press %s: pressed\n", a1); }   /* from its own source: the dialog it opens runs while the script goes on */
    } else if (!strcmp(cmd, "dialog-type") || !strcmp(cmd, "dialog-tick")) {
        GtkWidget *w = dlg_nth(!strcmp(cmd, "dialog-type") ? 0 : 1, atoi(a1));
        if (!w) fprintf(g_tlog, "%s: nothing to %s\n", cmd, cmd + 7);
        else if (GTK_IS_ENTRY(w)) gtk_entry_set_text(GTK_ENTRY(w), rest);
        else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)));
    } else if (!strcmp(cmd, "dialog-spin")) {
        GtkWidget *w = dlg_nth(2, atoi(a1));
        if (!w) fprintf(g_tlog, "dialog-spin: no such field\n");
        else gtk_spin_button_set_value(GTK_SPIN_BUTTON(w), atof(rest));
    } else if (!strcmp(cmd, "dialog-press")) {   /* a button by the start of its label (underscores ignored) */
        const char *want = l + strlen("dialog-press ");
        GtkWidget *w = NULL;
        int i;
        for (i = 0; g_dlg && (w = dlg_nth(3, i)); i++) {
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
    } else if (!strcmp(cmd, "mark")) {   /* a name for the lines that follow (the test reads them by it) */
    } else if (!strcmp(cmd, "gates")) {
        if (H.gates) H.gates();
        bench_lock_dump();
    } else if (!strcmp(cmd, "menu-copy")) {
        g_free(G.copied);
        G.copied = NULL;
        fprintf(g_tlog, "menu-copy: %s\n", H.menu_copy && H.menu_copy() ? "activated" : "no Copy This Tab entry");
    } else if (!strcmp(cmd, "close-tab")) {   /* the tab closed as Ctrl+W, its x and the tab menu's Close do: its page destroyed */
        GtkNotebook *nb = NULL;
        GtkWidget *pg = nb_page(&nb);
        fprintf(g_tlog, "close-tab: %s\n", pg ? "closed" : "no notebook");
        if (pg) gtk_widget_destroy(pg);
    } else if (!strcmp(cmd, "close-window")) {   /* the window's close button: the main window's own way out (its leave guard) */
        GtkWidget *tw = gtk_widget_get_toplevel(G.page);
        fprintf(g_tlog, "close-window: sent\n");
        fflush(g_tlog);
        if (GTK_IS_WINDOW(tw) && gtk_widget_get_window(tw)) {
            GdkEvent *ev = gdk_event_new(GDK_DELETE);
            ev->any.window = g_object_ref(gtk_widget_get_window(tw));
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
    const char *s = getenv("SRS_TEST_CO_SCRIPT"), *lg = getenv("SRS_TEST_CO_LOG");
    char *txt = NULL;
    if (g_ts || !s || !lg || !hooks_ok()) return;
    if (!g_file_get_contents(s, &txt, NULL, NULL) || !(g_tlog = fopen(lg, "w"))) { g_free(txt); return; }
    g_ts = g_strsplit(txt, "\n", -1);
    g_free(txt);
    g_timeout_add(200, script_tick, NULL);
}

GtkWidget *co_search_tab_build(void)
{
    GtkWidget *page, *ctl, *sc, *row, *hb, *tv, *sw;
    int i;
    if (G.page && G.timer && !G.mine) { g_source_remove(G.timer); G.timer = 0; }
    if (G.store) { g_object_unref(G.store); G.store = NULL; }
    G.ncores = ct_cores(G.all, CT_MAX_CORES);
    if (G.ncores < 0) G.ncores = 0;
    page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(page), 4);
    G.page = page;
    G.probing = G.probed = G.starting = 0;
    G.pr.page = NULL;
    ctl = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);   /* the controls scroll sideways in a narrow window instead of widening it */

    /* MNEMONIC-MENU: co-search, benchmarks-page (the page's launchers and SRS Burner share the window and take every letter of these
       buttons' names: they have no Alt+letter rather than one that would only move the focus) */
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G.cpu = lbl("", NULL);
    {
        PangoAttrList *a = pango_attr_list_new();
        pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        gtk_label_set_attributes(GTK_LABEL(G.cpu), a);
        pango_attr_list_unref(a);
    }
    gtk_label_set_ellipsize(GTK_LABEL(G.cpu), PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(G.cpu, "Each core is searched on its own: its Curve Optimizer value is lowered step by step and tested under checked loads while the rest of the CPU idles.");
    gtk_box_pack_start(GTK_BOX(row), G.cpu, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctl), row, FALSE, FALSE, 0);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    G.co = lbl("CO: reading...", "dim-label");
    gtk_label_set_ellipsize(GTK_LABEL(G.co), PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(G.co, "Curve Optimizer (CO): the BIOS setting that moves each core's voltage curve. SRS reads it from the CPU's SMU through SRS's GPU service "
                                      "(read only here). It is the value in effect: a tool that sets the CO at boot can make it differ from the BIOS's.");
    gtk_box_pack_start(GTK_BOX(row), G.co, FALSE, FALSE, 0);
    G.floor = lbl("", NULL);
    gtk_box_pack_start(GTK_BOX(row), G.floor, FALSE, FALSE, 0);
    G.b_floor = btn("Change...", "Change the lowest CO a search may use: the administrator's limit (asks for the password)", G_CALLBACK(on_floor));
    gtk_box_pack_start(GTK_BOX(row), G.b_floor, FALSE, FALSE, 0);
    G.steps = lbl("Steps: 2, then 1 near a failure     Back-off: never above the BIOS value", NULL);
    gtk_widget_set_tooltip_text(G.steps, "The first pass goes down 2 counts at a time; near the first failure it tests 1 at a time. A value that fails is backed off 2 counts and "
                                         "tested again with the Standard set, never above the core's BIOS value.");
    gtk_box_pack_start(GTK_BOX(row), G.steps, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctl), row, FALSE, FALSE, 0);

    G.loads = lbl("", "dim-label");
    gtk_label_set_ellipsize(GTK_LABEL(G.loads), PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(G.loads, "Every checked load this CPU can run, one thread per core. They are fixed for the search: nothing to choose.");
    gtk_box_pack_start(GTK_BOX(ctl), G.loads, FALSE, FALSE, 0);
    G.est = lbl("", "dim-label");
    gtk_label_set_ellipsize(GTK_LABEL(G.est), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(ctl), G.est, FALSE, FALSE, 0);

    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G.b_start = btn("Start search...", "Start the search: it asks first, and nothing changes until you answer", G_CALLBACK(on_start));
    G.b_stop = btn("Stop", "Stop the search: the start values are put back and the results so far are kept (Resume goes on)", G_CALLBACK(on_stop));
    G.b_skip = btn("Skip the wait", "After the last core SRS waits for errors the kernel reports late; this ends the wait now", G_CALLBACK(on_skip));
    G.b_copy = btn("Copy report", "Copy the table, the status and the verdict as text", G_CALLBACK(on_copy));
    G.b_guide = btn("Guide", "Open the user guide at the CO Search (F1)", G_CALLBACK(on_guide));
    gtk_box_pack_start(GTK_BOX(row), G.b_start, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_skip, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_copy, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), G.b_guide, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ctl), row, FALSE, FALSE, 0);
    G.note = lbl("", "dim-label");   /* why Start is greyed, in a line of its own */
    gtk_label_set_line_wrap(GTK_LABEL(G.note), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(G.note), 140);
    gtk_box_pack_start(GTK_BOX(ctl), G.note, FALSE, FALSE, 0);

    sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sc), TRUE);
    gtk_container_add(GTK_CONTAINER(sc), ctl);
    gtk_box_pack_start(GTK_BOX(page), sc, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(page), "srs-controls", ctl);

    /* the last search ended with the PC going down, or was stopped: say so, offer Resume */
    G.banner = gtk_frame_new(NULL);
    hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(hb), 6);
    gtk_box_pack_start(GTK_BOX(hb), gtk_image_new_from_icon_name("dialog-warning-symbolic", GTK_ICON_SIZE_LARGE_TOOLBAR), FALSE, FALSE, 0);
    G.ban_text = wrap_lbl("", NULL);
    gtk_box_pack_start(GTK_BOX(hb), G.ban_text, TRUE, TRUE, 0);
    G.b_resume = btn("Resume", "Go on with that search: the cores it finished keep their values (asks first)", G_CALLBACK(on_resume));
    G.b_over = btn("Start over", "Forget that search and start a new one (asks first; the old record is kept aside)", G_CALLBACK(on_start));
    G.b_dismiss = btn("Dismiss", "Hide this message (it comes back the next time the tab opens, until a new search starts)", G_CALLBACK(on_dismiss));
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

    G.store = gtk_list_store_new(COL_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_STRING);
    tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(G.store));
    for (i = 0; i < 9; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(col_title[i], r, "text", i, NULL);
        if (i == COL_RESULT) { gtk_tree_view_column_add_attribute(c, r, "foreground", COL_COLOR); g_object_set(r, "weight", PANGO_WEIGHT_BOLD, NULL); gtk_tree_view_column_set_expand(c, TRUE); }
        if (i == COL_BIOS) g_object_set(r, "foreground", col_dim, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    gtk_widget_set_tooltip_text(tv, "Core: the physical cores in package, die and core order. CPUs: the Linux CPU numbers of its threads. BIOS CO: the value the CPU had when the search "
                                    "began. Testing: the value being tested and its set (Quick or Standard). Best so far: the deepest value that passed (the found value when done). "
                                    "Errors: machine-check errors the kernel logged for that core's CPUs. Top clock and Max temp: the highest seen during its turns.");
    G.view = tv;
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(page), sw, TRUE, TRUE, 0);

    G.status = wrap_lbl("", NULL);
    gtk_box_pack_start(GTK_BOX(page), G.status, FALSE, FALSE, 0);
    G.result = wrap_lbl("", NULL);
    {
        PangoAttrList *a = pango_attr_list_new();
        pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        gtk_label_set_attributes(GTK_LABEL(G.result), a);
        pango_attr_list_unref(a);
    }
    gtk_label_set_selectable(GTK_LABEL(G.result), TRUE);
    gtk_widget_set_no_show_all(G.result, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.result, FALSE, FALSE, 0);
    G.margin = wrap_lbl("How the margin works: a value is 2 steps above the first value that failed (or your lowest CO when none failed), but never above your BIOS value; "
                        "it passed the Standard set, and the final run with every core at its new value.", "dim-label");
    gtk_widget_set_no_show_all(G.margin, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.margin, FALSE, FALSE, 0);
    G.reasons = wrap_lbl("", NULL);   /* why the result is less certain: orange, in cor_render's words */
    {
        PangoAttrList *a = pango_attr_list_new();
        GdkRGBA rgba;
        if (gdk_rgba_parse(&rgba, col_run)) pango_attr_list_insert(a, pango_attr_foreground_new((guint16)(rgba.red * 65535), (guint16)(rgba.green * 65535), (guint16)(rgba.blue * 65535)));
        gtk_label_set_attributes(GTK_LABEL(G.reasons), a);
        pango_attr_list_unref(a);
    }
    gtk_widget_set_no_show_all(G.reasons, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.reasons, FALSE, FALSE, 0);
    G.verdict = wrap_lbl("", NULL);
    gtk_widget_set_no_show_all(G.verdict, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.verdict, FALSE, FALSE, 0);
    G.warn = wrap_lbl("", NULL);   /* the start values are not confirmed back: red, check the CO values */
    {
        PangoAttrList *a = pango_attr_list_new();
        GdkRGBA rgba;
        pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
        if (gdk_rgba_parse(&rgba, col_fail)) pango_attr_list_insert(a, pango_attr_foreground_new((guint16)(rgba.red * 65535), (guint16)(rgba.green * 65535), (guint16)(rgba.blue * 65535)));
        gtk_label_set_attributes(GTK_LABEL(G.warn), a);
        pango_attr_list_unref(a);
    }
    gtk_widget_set_no_show_all(G.warn, TRUE);
    gtk_box_pack_start(GTK_BOX(page), G.warn, FALSE, FALSE, 0);

    g_signal_connect(page, "destroy", G_CALLBACK(on_page_destroy), NULL);
    if (!G.mine) { G.have = 0; memset(&G.st, 0, sizeof G.st); G.st.cur_core = G.st.cur_load = G.st.cur_set = -1; }
    refresh();
    g_signal_connect(page, "map", G_CALLBACK(on_page_map), NULL);   /* the service, the CO and the record are read when the tab is shown, not when it is built */
    ensure_timer();
    if (testing()) script_start();
    return page;
}
