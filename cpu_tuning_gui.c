/* cpu_tuning_gui.c - the CPU Tuning window (SRS 4.0 "see everything", chain C, task 13). See cpu_tuning_gui.h.
 *
 * The shell: one toplevel window, a notebook of six tabs, the bottom row (Guide, Copy report), the one sampler thread, the
 * unload question at exit and the test script. The Monitor and Per core pages are cpu_tuning_mon_gui.c's. Checks, Limits,
 * Curve Optimizer and Profiles are empty boxes here (a short note each) that later steps and chain D fill through
 * ctw_tab_box() and the weak build hook ctw_install_pages().
 *
 * 4.3 Task 28: one plain line under the tabs when the board has AMD's overclocking interface (aod.c's aod_line; nothing shown
 * without it). It is read once per window, by the sampler on its first reading, never on the GTK thread.
 *
 * Nothing here blocks the GTK thread: the sampler reads the hardware (cpm_sample_read: the PM table through the once-a-second
 * limiter and, when this user cannot open it, SRS's GPU service with its own deadline; mcm_poll: the kernel log), and posts a
 * copy to the main loop. Hidden or closed = no sampling.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_tuning_gui.h"

#include "aod.h"   /* 4.3 Task 28: AMD's overclocking interface (AOD) line */
#include "cpu_hwread.h"
#include "cpu_topo.h"
#include "sec.h"

#include <limits.h>
#include <signal.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CTW_GUIDE_ID "#user-guide--927-cpu-tuning"   /* the guide build prefixes ids with the file name (gpu_top_gui.c) */
#define CTW_INTERVAL_US 1000000                       /* the refresh: 1 s (PLATYPUS: the PM table is read at most once a second) */
#define CTW_JOIN_MS 1500

typedef struct {
    cpm_sample s;
    int have_k;
    mcm_counts k;
    int ncores, ncpus[CT_MAX_CORES], cpus[CT_MAX_CORES][CT_MAX_SMT];
    char boost[40];              /* cpufreq boost switch as a word (task 14: read here, in the sampler, never on the GTK thread) */
    int smax_lo, smax_hi;        /* scaling_max_freq of the CPUs, lowest and highest, in MHz (-1 = not read) */
    int have_aod;                /* 4.3: the first sample carries the AOD line (read once per window) */
    char aod[400];               /* aod_line: "" = the board has no such interface (nothing shown) */
    unsigned gen;
} ctw_msg;

/* the sampler's own state: owned by its thread (which frees it); the window holds a pointer only until it asks it to quit */
typedef struct {
    GMutex mu;
    GCond cv;
    int active, quit;
    unsigned gen;
    char root[PATH_MAX];
    ctw_thr *thr;
} ctw_samp;
/* every sampler thread is kept here (not in the sampler's own struct, which the thread frees) until it has been JOINED: shutdown and
   the next window build wait on this state, so SRS never reaches exit() while a thread is still unwinding (fix round 1, review I-1) */
struct ctw_thr { GThread *th; int done; };
static GMutex g_thr_mu;
static GCond g_thr_cv;
static GList *g_thr;

static struct {
    GtkWidget *win, *nb, *box[CTW_TAB_N], *page[CTW_TAB_N], *guide, *copy;
    GtkWidget *aod;              /* 4.3: the AOD line under the tabs (hidden while it is empty) */
    ctw_samp *samp;
    unsigned gen;
    int samples;                 /* samples the window has applied (tests) */
    int mapped, paused;          /* the sampler runs only while the window is shown and not paused */
    cpm_sample last;
    int have_last;
    char boost[40];
    int smax_lo, smax_hi;

    char *copied;                /* tests: the last report copied */
} G;
static unsigned g_gen_next;

/* the read-only tabs' widgets (task 14); the pointers die with the window (on_destroy) */
static struct {
    GtkWidget *lim_grid, *lim_val[4], *sys_grid, *boost, *epp, *maxclk, *fmax, *bios;   /* Limits */
    GtkWidget *co_line, *co_grid, *co_btn, *co_val[CT_MAX_CORES];                         /* Curve Optimizer */
    int co_rows;
    GtkWidget *pr_heading, *pr_grid, *pr_co, *pr_lim[4], *pr_boost, *pr_epp, *pr_saved;  /* Profiles */
} R;
static void (*g_open_item)(const char *id);
void ctw_set_open_item_hook(void (*f)(const char *id)) { g_open_item = f; }

static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* the made-up /sys of a test (cpu_topo.c's rule), else "" */
static const char *sys_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    if (!testing() || !r || r[0] != '/' || !r[1] || strlen(r) >= 200) return "";
    if (realpath(r, rp) && !strcmp(rp, "/")) return "";
    return r;
}

/* ---------------------------------------------------------------- the sampler */

/* the cpufreq switch and the highest clock each CPU is allowed (world-readable sysfs, read as the user, opened with open()) */
static int read_num(const char *path, long *v)
{
    char *t = NULL, *e;
    gsize n = 0;
    int bad;
    if (!g_file_get_contents(path, &t, &n, NULL) || n > 64) { g_free(t); return -1; }
    *v = strtol(t, &e, 10);
    bad = e == t;
    g_free(t);
    return bad ? -1 : 0;
}

static void read_sys(const char *root, ctw_msg *m, const ct_core *cores, int nc)
{
    char p[PATH_MAX];
    long v;
    int i, j;
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/boost", root);
    if (read_num(p, &v)) snprintf(m->boost, sizeof m->boost, "not read (this driver has no boost switch)");
    else snprintf(m->boost, sizeof m->boost, "%s", v ? "on" : "off");
    m->smax_lo = m->smax_hi = -1;
    for (i = 0; i < nc; i++)
        for (j = 0; j < cores[i].ncpu && j < CT_MAX_SMT; j++) {
            snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpu%d/cpufreq/scaling_max_freq", root, cores[i].cpu[j]);
            if (read_num(p, &v) || v <= 0) continue;
            v /= 1000;
            if (m->smax_lo < 0 || v < m->smax_lo) m->smax_lo = (int)v;
            if (v > m->smax_hi) m->smax_hi = (int)v;
        }
}

static gboolean msg_apply(gpointer p)
{
    ctw_msg *m = p;
    if (G.win && m->gen == G.gen) {   /* a sample of a window that is gone is dropped */
        G.last = m->s;
        G.have_last = 1;
        G.samples++;
        snprintf(G.boost, sizeof G.boost, "%s", m->boost);
        G.smax_lo = m->smax_lo;
        G.smax_hi = m->smax_hi;
        if (m->have_aod && G.aod) {   /* 4.3: once per window; nothing is shown on a board without the interface */
            gtk_label_set_text(GTK_LABEL(G.aod), m->aod);
            gtk_widget_set_visible(G.aod, m->aod[0] != 0);
        }
        ctwm_update(&m->s, &m->k, m->have_k, (const int (*)[CT_MAX_SMT])m->cpus, m->ncpus);
        ctw_ro_refresh();
    }
    g_free(m);
    return G_SOURCE_REMOVE;
}

/* (fix round 1, I-2) the journal's part of a wrapped kernel log, read by a thread of its own so the sampler never waits for it:
   the sampler applies the result when it is there. refs: the sampler and the reader; the last one frees it */
typedef struct { long long before_us; mcm_jr *res; gint done, refs; } ctw_jjob;
static void jjob_unref(ctw_jjob *j) { if (j && g_atomic_int_dec_and_test(&j->refs)) { mcm_journal_free(j->res); g_free(j); } }
static gpointer jjob_main(gpointer p)
{
    ctw_jjob *j = p;
    j->res = mcm_journal_read(j->before_us);
    g_atomic_int_set(&j->done, 1);
    jjob_unref(j);
    return NULL;
}

static gpointer samp_main(gpointer p)
{
    ctw_samp *sp = p;
    mcm *mc = NULL;
    mcm_counts k;
    int opened = 0;
    ctw_jjob *jj = NULL;
    memset(&k, 0, sizeof k);
    for (;;) {
        ctw_msg *m;
        ct_core cores[CT_MAX_CORES];
        int i, j, nc;
        gint64 next;
        g_mutex_lock(&sp->mu);
        while (!sp->quit && !sp->active) g_cond_wait(&sp->cv, &sp->mu);   /* hidden or paused: nothing is read */
        if (sp->quit) { g_mutex_unlock(&sp->mu); break; }
        g_mutex_unlock(&sp->mu);
        next = g_get_monotonic_time() + CTW_INTERVAL_US;
        m = g_new0(ctw_msg, 1);
        m->gen = sp->gen;
        cpm_sample_read(NULL, sp->root, &m->s);   /* always filled; a PM table that was not read says why in pm_why */
        nc = ct_cores_at(sp->root, cores, CT_MAX_CORES);
        if (nc < 0) nc = 0;
        m->ncores = nc;
        for (i = 0; i < nc; i++) {
            m->ncpus[i] = cores[i].ncpu;
            for (j = 0; j < CT_MAX_SMT; j++) m->cpus[i][j] = j < cores[i].ncpu ? cores[i].cpu[j] : -1;
        }
        read_sys(sp->root, m, cores, nc);
        if (!opened) {   /* from the oldest kernel line: the counts since boot */
            aod_info a;
            opened = 1;
            /* 4.3: AMD's overclocking interface, once per window (WMI device names and links only; no setting is opened). aod.c
               takes the same made-up root (SRS_TESTING=1, SRS_TEST_SYSFS_ROOT) as sys_root() above */
            memset(&a, 0, sizeof a);
            aod_read(&a);
            aod_line(&a, m->aod, sizeof m->aod);
            m->have_aod = 1;
            mc = mcm_open(cores, nc, &k);
            if (mcm_wants_journal(mc)) {   /* (n4) a wrapped log: the journal's older lines, read off this thread (I-2) */
                GThread *th;
                jj = g_new0(ctw_jjob, 1);
                jj->before_us = mcm_first_us(mc);
                jj->refs = 2;
                if ((th = g_thread_try_new("srs-ctw-journal", jjob_main, jj, NULL))) g_thread_unref(th);
                else {   /* (re-review N-1) no thread: the kernel log's counts stay, and the reason says what happened */
                    jj->refs = 1;
                    jj->res = mcm_journal_not_read("no worker thread could be started to read the systemd journal");
                    g_atomic_int_set(&jj->done, 1);
                }
            }
        } else if (mc) mcm_poll(mc, &k);
        if (jj && g_atomic_int_get(&jj->done)) {   /* the journal's part is in: put it in front of the kernel log's lines */
            mcm_journal_apply(mc, jj->res, &k);   /* (frees the result) */
            jj->res = NULL;
            jjob_unref(jj);
            jj = NULL;
        }
        k.journal_pending = jj != NULL;
        m->have_k = 1;
        m->k = k;
        g_idle_add(msg_apply, m);
        g_mutex_lock(&sp->mu);
        if (testing() && getenv("SRS_TEST_CTW_STALL")) while (!sp->quit) g_cond_wait(&sp->cv, &sp->mu);   /* test: a read that never ends */
        while (!sp->quit && sp->active && g_get_monotonic_time() < next) g_cond_wait_until(&sp->cv, &sp->mu, next);
        g_mutex_unlock(&sp->mu);
    }
    if (mc) mcm_close(mc);
    jjob_unref(jj);   /* a reader still running frees it when it ends */
    if (testing()) fprintf(stderr, "SRS-TEST: cpu tuning sampler stopped\n");
    g_mutex_clear(&sp->mu);
    g_cond_clear(&sp->cv);
    {
        ctw_thr *t = sp->thr;
        g_free(sp);
        g_mutex_lock(&g_thr_mu);
        t->done = 1;   /* the very last thing: nothing of the sampler is used after this */
        g_cond_broadcast(&g_thr_cv);
        g_mutex_unlock(&g_thr_mu);
    }
    return NULL;
}

static void thr_reap(int wait_ms);
ctw_thr *ctw_worker_start(const char *name, GThreadFunc f, gpointer arg, ctw_thr **slot)
{
    ctw_thr *t = g_new0(ctw_thr, 1);
    thr_reap(0);
    g_mutex_lock(&g_thr_mu);
    if (slot) *slot = t;   /* the worker's own record is in place BEFORE the thread can run (fix round 2: it was assigned from the return value, after) */
    t->th = g_thread_try_new(name, f, arg, NULL);
    if (t->th) g_thr = g_list_prepend(g_thr, t);
    else if (slot) *slot = NULL;
    g_mutex_unlock(&g_thr_mu);
    if (testing() && getenv("SRS_TEST_CTW_WORKER_DELAY_MS")) g_usleep((gulong)atoi(getenv("SRS_TEST_CTW_WORKER_DELAY_MS")) * 1000);   /* test: the thread runs before the caller goes on */
    if (!t->th) { g_free(t); return NULL; }
    return t;
}

void ctw_worker_done(ctw_thr *t, const char *what)
{
    if (!t) {   /* belt and braces: no record, nothing to mark (the caller bug is said in test mode) */
        if (testing()) fprintf(stderr, "SRS-TEST: cpu tuning %s stopped WITHOUT a thread record\n", what);
        return;
    }
    if (testing()) fprintf(stderr, "SRS-TEST: cpu tuning %s stopped\n", what);
    g_mutex_lock(&g_thr_mu);
    t->done = 1;
    g_cond_broadcast(&g_thr_cv);
    g_mutex_unlock(&g_thr_mu);
}

/* join every sampler thread that has finished (all = wait up to ms for the others first) */
static void thr_reap(int wait_ms)
{
    gint64 end = g_get_monotonic_time() + (gint64)wait_ms * 1000;
    GList *l, *next;
    g_mutex_lock(&g_thr_mu);
    for (;;) {
        int pending = 0;
        for (l = g_thr; l; l = l->next) if (!((ctw_thr *)l->data)->done) pending++;
        if (!pending || !wait_ms || !g_cond_wait_until(&g_thr_cv, &g_thr_mu, end)) break;
    }
    for (l = g_thr; l; l = next) {
        ctw_thr *t = l->data;
        next = l->next;
        if (!t->done) continue;
        g_thr = g_list_delete_link(g_thr, l);
        g_mutex_unlock(&g_thr_mu);
        g_thread_join(t->th);   /* it has left every use of shared state */
        g_free(t);
        g_mutex_lock(&g_thr_mu);
    }
    g_mutex_unlock(&g_thr_mu);
}

static void samp_set_active(int on)
{
    ctw_samp *sp = G.samp;
    if (!sp) return;
    g_mutex_lock(&sp->mu);
    sp->active = on;
    g_cond_broadcast(&sp->cv);
    g_mutex_unlock(&sp->mu);
}

static void samp_start(void)
{
    ctw_samp *sp = g_new0(ctw_samp, 1);
    ctw_thr *t = g_new0(ctw_thr, 1);
    g_mutex_init(&sp->mu);
    g_cond_init(&sp->cv);
    sp->gen = G.gen;
    snprintf(sp->root, sizeof sp->root, "%s", sys_root());
    sp->thr = t;
    G.samp = sp;
    thr_reap(0);   /* the threads of windows closed before are joined now */
    g_mutex_lock(&g_thr_mu);
    t->th = g_thread_try_new("srs-ctw-sampler", samp_main, sp, NULL);
    if (t->th) g_thr = g_list_prepend(g_thr, t);
    g_mutex_unlock(&g_thr_mu);
    if (!t->th) { G.samp = NULL; g_mutex_clear(&sp->mu); g_cond_clear(&sp->cv); g_free(sp); g_free(t); }
}

static void samp_stop(void)
{
    ctw_samp *sp = G.samp;
    G.samp = NULL;
    if (!sp) return;
    g_mutex_lock(&sp->mu);
    sp->quit = 1;   /* the thread ends by itself (a read in progress finishes first); its result is dropped by gen */
    g_cond_broadcast(&sp->cv);
    g_mutex_unlock(&sp->mu);
}

void ctw_shutdown(void)
{
    if (G.win) gtk_widget_destroy(G.win);   /* the window must not stay on screen behind the unload question (its destroy stops the sampler) */
    ctw_checks_stop();   /* a running check ends (and writes "stopped") before SRS does */
    samp_stop();
    thr_reap(CTW_JOIN_MS);   /* bounded: a read that is stuck in the service is left (SRS ends anyway) */
}

/* ---------------------------------------------------------------- the window */

static void on_map(GtkWidget *w, gpointer d) { (void)w; (void)d; G.mapped = 1; samp_set_active(!G.paused); }
static void on_unmap(GtkWidget *w, gpointer d) { (void)w; (void)d; G.mapped = 0; samp_set_active(0); }
void ctw_sampler_pause(int paused) { G.paused = paused != 0; samp_set_active(G.mapped && !G.paused); ctwm_paused(G.paused); }

static void on_destroy(GtkWidget *w, gpointer d)
{
    (void)w; (void)d;
    samp_stop();
    ctwc_closed();   /* a running check is asked to stop: no load runs on without a window */
    ctwm_closed();
    G.win = NULL;
    G.nb = NULL;
    memset(G.box, 0, sizeof G.box);
    memset(G.page, 0, sizeof G.page);
    G.guide = G.copy = NULL;
    G.aod = NULL;
    G.have_last = 0;
    G.samples = 0;
    G.gen = 0;
    G.mapped = G.paused = 0;
    memset(&R, 0, sizeof R);
}

/* the close button: a running check asks "Stop it / Keep running" (as the Core Cycler tab does); TRUE = the window stays */
static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer d)
{
    int stay;
    (void)w; (void)e; (void)d;
    stay = ctwc_close_guard() ? TRUE : FALSE;
    if (getenv("SRS_TESTING")) fprintf(stderr, "SRS-TEST: cpu tuning window delete-event: %s\n", stay ? "kept open" : "closing");   /* tests: the close button's path ran */
    return stay;
}

static void on_guide(GtkButton *b, gpointer d)
{
    char msg[4000] = "";
    (void)b; (void)d;
    if (testing() && getenv("SRS_TEST_CTW_SCRIPT")) {   /* a test never starts a viewer */
        fprintf(stderr, "SRS-TEST: guide %s\n", CTW_GUIDE_ID);
        return;
    }
    if (!srs_guide_open(CTW_GUIDE_ID, getenv("SRS_GUIDE_DRY_RUN") != NULL, msg, sizeof msg) || *msg) {
        GtkWidget *dlg = gtk_message_dialog_new(G.win ? GTK_WINDOW(G.win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s",
                                                *msg ? msg : "Could not open the user guide.");
        gtk_window_set_title(GTK_WINDOW(dlg), "SRS User Guide");
        gtk_dialog_run(GTK_DIALOG(dlg));
        gtk_widget_destroy(dlg);
    }
}

static int (*g_clip)(const char *);
void ctw_set_copy_hook(int (*f)(const char *text)) { g_clip = f; }

GtkWidget *ctw_window(void) { return G.win; }

/* the window's one path from text to the clipboard (Copy report here, Copy result on the Checks tab) */
static int g_copy_failed;   /* tests: how many Copy attempts failed (nothing copied) */
int ctw_copy_text(const char *t)
{
    int fail = 0;
    if (g_clip) fail = g_clip(t) != 0;   /* Options > Redact, like every other Copy */
    else {   /* no hook (never expected): FAIL CLOSED - mask the text with SRS's own redaction, whatever the option, and restore srs_redact */
        int was = srs_redact;
        char *r;
        srs_redact = 1;
        errno = 0;
        r = srs_redact_text(t);
        srs_redact = was;
        if (!r && errno == ENOMEM) fail = 1;   /* not checked: nothing is copied */
        else {
            gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), r ? r : t, -1);
            gtk_clipboard_store(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        }
        free(r);
    }
    if (fail) {   /* review M-7: say so, copy nothing */
        const char *ts = getenv("SRS_TESTING");
        g_copy_failed++;
        if (ts && !strcmp(ts, "1")) fprintf(stderr, "SRS-TEST: Copy failed: out of memory while hiding identifiers; nothing was copied\n");
        else {
            GtkWidget *m = gtk_message_dialog_new(G.win ? GTK_WINDOW(G.win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s", "Copy failed");
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "SRS ran out of memory while hiding identifiers, so nothing was copied.");
            gtk_dialog_run(GTK_DIALOG(m));
            gtk_widget_destroy(m);
        }
        return -1;
    }
    return 0;
}

static void on_copy(GtkButton *b, gpointer d)
{
    char *t = ctwm_report_text();
    (void)b; (void)d;
    if (!t) return;
    if (ctw_copy_text(t)) { g_free(t); return; }   /* "Copy failed": nothing was copied, so nothing is recorded as copied */
    g_free(G.copied);
    G.copied = t;
}

static void on_switch(GtkNotebook *nb, GtkWidget *page, guint num, gpointer d)
{
    (void)nb; (void)page; (void)d;
    if ((int)num == CTW_TAB_CHECKS) ctwc_shown();   /* the gate is looked at as the tab shows */
    if ((int)num == CTW_TAB_PERCORE || (int)num == CTW_TAB_CO || (int)num == CTW_TAB_PROFILES) ctwm_co_wanted();   /* a thread, at most once a minute */
}

static GtkWidget *stub_box(const char *note)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *l = gtk_label_new(note);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 80);
    gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    return box;
}

static GtkWidget *scrolled(GtkWidget *inner)
{
    GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);   /* a page never sets a big minimum width */
    gtk_container_add(GTK_CONTAINER(sc), inner);
    return sc;
}


/* ---------------------------------------------------------------- Limits, Curve Optimizer, Profiles (task 14: read only)
   Plain labels in grids. No change control, no Alt+letter (chain D owns those regions). The parts chain D's pages replace are kept in
   R and only hidden by ctw_ro_hide, so ctw_ro_refresh keeps them current and a show brings them back as they are now. */

static const char *const lim_caption[4] = { "Package power limit (PPT)", "Current limit (TDC)", "Peak current limit (EDC)", "Temperature limit (THM)" };

static GtkWidget *ro_label(const char *t, int dim)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 80);
    if (dim) gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
    return l;
}

static GtkWidget *ro_grid(void)
{
    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(g), 16);
    gtk_grid_set_row_spacing(GTK_GRID(g), 4);
    return g;
}

/* one row: the caption on the left (dim), the value on the right; returns the value's label */
static GtkWidget *ro_row(GtkWidget *grid, int row, const char *caption)
{
    GtkWidget *c = ro_label(caption, 1), *v = ro_label("not read yet", 0);
    gtk_grid_attach(GTK_GRID(grid), c, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), v, 1, row, 1, 1);
    return v;
}

/* a part chain D's pages may replace: shown now, and never re-shown by gtk_widget_show_all of the window (set_no_show_all) */
static void ro_hideable(GtkWidget *w)
{
    gtk_widget_show_all(w);
    gtk_widget_set_no_show_all(w, TRUE);
}

static int g_hide[CTW_TAB_N];   /* the hide choice per tab: kept when there is no window, applied when the tab is built, never cleared on close */

static void ro_apply_hide(int tab)
{
    if (tab == CTW_TAB_LIMITS && R.lim_grid) {
        gtk_widget_set_visible(R.lim_grid, !g_hide[tab]);
        gtk_widget_set_visible(R.sys_grid, !g_hide[tab]);
        gtk_widget_set_visible(R.fmax, !g_hide[tab]);
    } else if (tab == CTW_TAB_PROFILES && R.pr_saved) gtk_widget_set_visible(R.pr_saved, !g_hide[tab]);
}

static GtkWidget *tab_limits(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    int i;
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    R.lim_grid = ro_grid();
    for (i = 0; i < 4; i++) R.lim_val[i] = ro_row(R.lim_grid, i, lim_caption[i]);
    ro_hideable(R.lim_grid);
    gtk_box_pack_start(GTK_BOX(box), R.lim_grid, FALSE, FALSE, 0);
    R.sys_grid = ro_grid();
    R.boost = ro_row(R.sys_grid, 0, "Boost (cpufreq)");
    R.epp = ro_row(R.sys_grid, 1, "Energy preference (EPP)");
    R.maxclk = ro_row(R.sys_grid, 2, "Highest clock allowed (scaling_max_freq)");
    ro_hideable(R.sys_grid);
    gtk_box_pack_start(GTK_BOX(box), R.sys_grid, FALSE, FALSE, 0);
    R.fmax = ro_label("Fmax and the PBO scalar are shown with CPU writes", 1);
    ro_hideable(R.fmax);
    gtk_box_pack_start(GTK_BOX(box), R.fmax, FALSE, FALSE, 0);
    R.bios = ro_label("Your BIOS keeps the permanent values.", 1);
    gtk_box_pack_start(GTK_BOX(box), R.bios, FALSE, FALSE, 0);
    ro_apply_hide(CTW_TAB_LIMITS);
    return box;
}

static void co_open_clicked(GtkButton *b, gpointer d)
{
    (void)b; (void)d;
    if (testing() && getenv("SRS_TEST_CPUSEE_FAKE_COSEARCH")) { fprintf(stderr, "SRS-TEST: open co-search\n"); return; }   /* a test switches nothing */
    if (g_open_item) g_open_item("co-search");
}

static GtkWidget *tab_co(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    R.co_line = ro_label("CO: not read yet", 0);
    gtk_box_pack_start(GTK_BOX(box), R.co_line, FALSE, FALSE, 0);
    R.co_grid = ro_grid();
    gtk_box_pack_start(GTK_BOX(box), R.co_grid, FALSE, FALSE, 0);
    /* shown only when Benchmarks & Stress has the CO search (A's item "co-search"); a plain button, no Alt+letter */
    R.co_btn = gtk_button_new_with_label("Open CO Search");
    gtk_widget_set_halign(R.co_btn, GTK_ALIGN_START);
    gtk_widget_set_tooltip_text(R.co_btn, "Go to the CO search on the Benchmarks & Stress page");
    g_signal_connect(R.co_btn, "clicked", G_CALLBACK(co_open_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(box), R.co_btn, FALSE, FALSE, 0);
    gtk_widget_set_no_show_all(R.co_btn, TRUE);
    if (srs_section_find("co-search") || (testing() && getenv("SRS_TEST_CPUSEE_FAKE_COSEARCH"))) gtk_widget_show(R.co_btn);
    return box;
}

static GtkWidget *tab_profiles(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12), *h;
    int i;
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    h = ro_label("Values in effect now", 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(h), "heading");
    R.pr_heading = h;
    gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 0);
    R.pr_grid = ro_grid();
    R.pr_co = ro_row(R.pr_grid, 0, "Curve Optimizer");
    for (i = 0; i < 4; i++) R.pr_lim[i] = ro_row(R.pr_grid, 1 + i, lim_caption[i]);
    R.pr_boost = ro_row(R.pr_grid, 5, "Boost (cpufreq)");
    R.pr_epp = ro_row(R.pr_grid, 6, "Energy preference (EPP)");
    gtk_box_pack_start(GTK_BOX(box), R.pr_grid, FALSE, FALSE, 0);
    R.pr_saved = ro_label("Saved profiles arrive with CPU writes.", 1);
    ro_hideable(R.pr_saved);
    gtk_box_pack_start(GTK_BOX(box), R.pr_saved, FALSE, FALSE, 0);
    ro_apply_hide(CTW_TAB_PROFILES);
    return box;
}

/* the cores' CO rows: rebuilt when the core count changes */
static void co_rows(const cpm_sample *s)
{
    GList *l, *k;
    int i;
    if (!R.co_grid) return;
    if (!s) return;
    if (R.co_rows != s->ncore) {
        l = gtk_container_get_children(GTK_CONTAINER(R.co_grid));
        for (k = l; k; k = k->next) gtk_widget_destroy(GTK_WIDGET(k->data));
        g_list_free(l);
        memset(R.co_val, 0, sizeof R.co_val);
        for (i = 0; i < s->ncore && i < CT_MAX_CORES; i++) {
            char c[40];
            snprintf(c, sizeof c, "Core %d", s->core[i]);
            R.co_val[i] = ro_row(R.co_grid, i, c);
        }
        R.co_rows = s->ncore;
        gtk_widget_show_all(R.co_grid);
    }
    for (i = 0; i < s->ncore && i < CT_MAX_CORES; i++) {
        char t[120];
        ctwm_co_cell(s->core[i], t, sizeof t);
        if (R.co_val[i]) gtk_label_set_text(GTK_LABEL(R.co_val[i]), t);
    }
}

static void range_text(char *b, size_t n)
{
    if (G.smax_lo < 0) snprintf(b, n, "not read");
    else if (G.smax_lo == G.smax_hi) snprintf(b, n, "%d MHz", G.smax_hi);
    else snprintf(b, n, "%d to %d MHz", G.smax_lo, G.smax_hi);
}

void ctw_ro_refresh(void)
{
    const cpm_sample *s = G.have_last ? &G.last : NULL;
    char t[400], rg[60];
    int i;
    if (!G.win || !R.lim_grid) return;
    for (i = 0; i < 4; i++) {
        if (s) ctwm_limit_text(s, i, t, sizeof t); else snprintf(t, sizeof t, "not read yet");
        gtk_label_set_text(GTK_LABEL(R.lim_val[i]), t);
        if (s) ctwm_limit_value_text(s, i, t, sizeof t); else snprintf(t, sizeof t, "not read yet");
        gtk_label_set_text(GTK_LABEL(R.pr_lim[i]), t);
    }
    range_text(rg, sizeof rg);
    gtk_label_set_text(GTK_LABEL(R.boost), s ? G.boost : "not read yet");
    gtk_label_set_text(GTK_LABEL(R.pr_boost), s ? G.boost : "not read yet");
    gtk_label_set_text(GTK_LABEL(R.epp), s ? (s->epp[0] ? s->epp : "not read") : "not read yet");
    gtk_label_set_text(GTK_LABEL(R.pr_epp), s ? (s->epp[0] ? s->epp : "not read") : "not read yet");
    gtk_label_set_text(GTK_LABEL(R.maxclk), s ? rg : "not read yet");
    ctwm_co_line(t, sizeof t);
    gtk_label_set_text(GTK_LABEL(R.co_line), t);
    co_rows(s);
    {   /* Profiles: the CO per core when it was read, else the sentence that says why not */
        char line[600] = "";
        int ok = s != NULL, n = 0;
        for (i = 0; s && i < s->ncore; i++) {
            char c[120];
            if (!ctwm_co_cell(s->core[i], c, sizeof c)) { ok = 0; break; }
            n += snprintf(line + n, sizeof line - (size_t)n, "%sCore %d: %s", i ? ", " : "", s->core[i], c);
            if ((size_t)n >= sizeof line - 40) break;
        }
        if (!ok || !s || !s->ncore) ctwm_co_line(line, sizeof line);
        gtk_label_set_text(GTK_LABEL(R.pr_co), line);
    }
}

int ctw_ro_hide(int tab, int hide)
{
    if (tab != CTW_TAB_LIMITS && tab != CTW_TAB_PROFILES) return -1;
    g_hide[tab] = hide != 0;
    if (G.win) ro_apply_hide(tab);
    return 0;
}

static void script_start(void);

void ctw_open(GtkWindow *parent)
{
    GtkWidget *vb, *bar;
    static const char *const notes[CTW_TAB_N] = {
        NULL, NULL,
        NULL,
        NULL, NULL, NULL };
    int i;
    if (G.win) { gtk_window_present(GTK_WINDOW(G.win)); return; }
    if (testing() && getenv("SRS_TEST_CTW_NO_HOOK")) g_clip = NULL;   /* test: as if gui_gtk.c never installed the hook */
    G.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(G.win), "SRS - CPU Tuning");
    gtk_window_set_default_size(GTK_WINDOW(G.win), 1000, 720);
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(G.win), parent);
    G.gen = ++g_gen_next;
    vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    gtk_container_add(GTK_CONTAINER(G.win), vb);
    G.nb = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(G.nb), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), G.nb, TRUE, TRUE, 0);
    /* 4.3 Task 28: AMD's overclocking interface (AOD): one plain line under the tabs, filled by the sampler's first reading;
       hidden while empty (a board without the interface shows nothing) */
    G.aod = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(G.aod), 0);
    gtk_label_set_line_wrap(GTK_LABEL(G.aod), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(G.aod), 120);
    gtk_style_context_add_class(gtk_widget_get_style_context(G.aod), "dim-label");
    gtk_widget_set_no_show_all(G.aod, TRUE);
    gtk_box_pack_start(GTK_BOX(vb), G.aod, FALSE, FALSE, 0);
    /* MNEMONIC-MENU: cpu-tuning */
    {
        static const char *const labels[CTW_TAB_N] = { "_Monitor", "_Per core", "C_hecks", "_Limits", "Curve _Optimizer", "P_rofiles" };
        for (i = 0; i < CTW_TAB_N; i++) {
            if (i == CTW_TAB_MONITOR) G.box[i] = ctwm_monitor_page();
            else if (i == CTW_TAB_PERCORE) G.box[i] = ctwm_percore_page();
            else if (i == CTW_TAB_CHECKS) G.box[i] = ctwc_checks_page();
            else if (i == CTW_TAB_LIMITS) G.box[i] = tab_limits();
            else if (i == CTW_TAB_CO) G.box[i] = tab_co();
            else if (i == CTW_TAB_PROFILES) G.box[i] = tab_profiles();
            else G.box[i] = stub_box(notes[i]);
            G.page[i] = scrolled(G.box[i]);
            gtk_notebook_append_page(GTK_NOTEBOOK(G.nb), G.page[i], gtk_label_new_with_mnemonic(labels[i]));
        }
    }
    bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    G.guide = gtk_button_new_with_mnemonic("_Guide");
    gtk_widget_set_tooltip_text(G.guide, "Open the user guide at CPU Tuning (9.27)");
    g_signal_connect(G.guide, "clicked", G_CALLBACK(on_guide), NULL);
    gtk_box_pack_start(GTK_BOX(bar), G.guide, FALSE, FALSE, 0);
    G.copy = gtk_button_new_with_mnemonic("_Copy report");
    gtk_widget_set_tooltip_text(G.copy, "Copy the CPU monitor and machine-check report as text");
    g_signal_connect(G.copy, "clicked", G_CALLBACK(on_copy), NULL);
    gtk_box_pack_start(GTK_BOX(bar), G.copy, FALSE, FALSE, 0);
    /* MNEMONIC-END */
    gtk_box_pack_start(GTK_BOX(vb), bar, FALSE, FALSE, 0);
    g_signal_connect(G.win, "map", G_CALLBACK(on_map), NULL);
    g_signal_connect(G.win, "unmap", G_CALLBACK(on_unmap), NULL);
    g_signal_connect(G.win, "destroy", G_CALLBACK(on_destroy), NULL);
    g_signal_connect(G.win, "delete-event", G_CALLBACK(on_delete), NULL);
    g_signal_connect(G.nb, "switch-page", G_CALLBACK(on_switch), NULL);
    if (&ctw_install_pages) ctw_install_pages();   /* chain D's pages (IR-15 (b)): once per build, never per present */
    samp_start();
    gtk_widget_show_all(G.win);
    ctwm_co_wanted();   /* the values in effect now include the CO: read once when the window opens (a thread of its own) */
    script_start();
}

GtkWidget *ctw_tab_box(int tab) { return G.win && tab >= 0 && tab < CTW_TAB_N ? G.box[tab] : NULL; }
const cpm_sample *ctw_last_sample(void) { return G.have_last ? &G.last : NULL; }

/* ---------------------------------------------------------------- the unload question at exit */

static char *srs_root_path(void)
{
    char *p = g_find_program_in_path("srs-root"), exe[1024] = "", h[1100];
    ssize_t l;
    if (p) return p;
    l = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (l > 0) {
        exe[l] = 0;
        if (strrchr(exe, '/')) *strrchr(exe, '/') = 0;
        snprintf(h, sizeof h, "%s/srs-root", exe);
        if (!access(h, X_OK)) return g_strdup(h);
    }
    return g_strdup("srs-root");
}

static void unload_say(const char *text)
{
    GtkWidget *m;
    if (testing()) { fprintf(stderr, "SRS-TEST: ec_sys unload: %s\n", text); return; }
    m = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s", text);
    gtk_window_set_title(GTK_WINDOW(m), "EC reader");
    gtk_dialog_run(GTK_DIALOG(m));
    gtk_widget_destroy(m);
}

#define CTW_UNLOAD_TIMEOUT_S 120   /* a password prompt nobody answers must not keep a closed SRS in the process list */

static void unload_run(void)
{
    const char *pk = getenv("SRS_TEST_PKEXEC"), *tmo = getenv("SRS_TEST_CTW_UNLOAD_TIMEOUT_S");
    char *argv[6], *root = NULL, msg[600];
    int st = 0, n = 0, limit = CTW_UNLOAD_TIMEOUT_S, ok, done = 0, i;
    GPid pid = 0;
    GError *ge = NULL;
    if (testing()) {   /* a test never runs the real pkexec: only an absolute stand-in named by the test */
        if (!pk || pk[0] != '/') { fprintf(stderr, "SRS-TEST: ec_sys unload: would run pkexec srs-root --ec-sys unload\n"); return; }
        argv[n++] = (char *)pk;
        argv[n++] = "srs-root";
        if (tmo && atoi(tmo) > 0) limit = atoi(tmo);
    } else {
        root = srs_root_path();
        argv[n++] = !access("/usr/bin/pkexec", X_OK) ? "/usr/bin/pkexec" : "pkexec";
        argv[n++] = root;
    }
    argv[n++] = "--ec-sys";
    argv[n++] = "unload";
    argv[n] = NULL;
    /* SRS's windows are gone and the password prompt is pkexec's own, so waiting here freezes nothing; but not for ever */
    ok = g_spawn_async_with_pipes(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                                  NULL, NULL, &pid, NULL, NULL, NULL, &ge);
    if (!ok) { snprintf(msg, sizeof msg, "Could not start pkexec: %s. Unload it yourself: pkexec srs-root --ec-sys unload", ge ? ge->message : "unknown error"); unload_say(msg); }
    else {
        gint64 end = g_get_monotonic_time() + (gint64)limit * G_USEC_PER_SEC;
        while (!done && g_get_monotonic_time() < end) {
            if (waitpid(pid, &st, WNOHANG) == pid) done = 1; else g_usleep(50000);
        }
        if (!done) {   /* the one process this started: ask it to end, then make it */
            kill(pid, SIGTERM);
            for (i = 0; i < 40 && !done; i++) { if (waitpid(pid, &st, WNOHANG) == pid) done = 1; else g_usleep(50000); }
            if (!done) { kill(pid, SIGKILL); waitpid(pid, &st, 0); }
            snprintf(msg, sizeof msg, "The EC reader (ec_sys) was not unloaded: no answer from the password prompt within %d s. Try again with: pkexec srs-root --ec-sys unload", limit);
            unload_say(msg);
        } else if (g_spawn_check_exit_status(st, NULL)) {
            int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
            if (code == 126 || code == 127) { if (testing()) unload_say("not unloaded (the password prompt was cancelled)"); }
            else {
                snprintf(msg, sizeof msg, "The EC reader (ec_sys) was not unloaded (exit %d). Try again with: pkexec srs-root --ec-sys unload", code);
                unload_say(msg);
            }
        }
        g_spawn_close_pid(pid);
    }
    if (ge) g_error_free(ge);
    g_free(root);
}

void ctw_exit_offer(void)
{
    const char *ans = getenv("SRS_TEST_CTW_UNLOAD_ANSWER");
    int yes;
    char path[PATH_MAX];
    if (!chr_ec_loaded_by_srs(path, sizeof path)) return;   /* only an ec_sys SRS's own marker names; a module the user loaded is never offered */
    if (testing() && ans && *ans) {
        yes = !strcmp(ans, "yes");
        fprintf(stderr, "SRS-TEST: ec_sys unload question shown, answered %s, CPU Tuning window %s\n", yes ? "yes" : "no", G.win ? "still open" : "closed");
    } else {
        GtkWidget *m = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Unload the EC reader (ec_sys) that SRS loaded?");
        gtk_window_set_title(GTK_WINDOW(m), "EC reader");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m),
            "SRS loaded the kernel's ec_sys module (read only) to read the embedded controller. Unloading it puts the PC back as it was "
            "before. It asks for your password. Choose No to leave it loaded (SRS will offer again after the next use).");
        gtk_dialog_add_buttons(GTK_DIALOG(m), "_No", GTK_RESPONSE_NO, "_Yes, unload it", GTK_RESPONSE_YES, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(m), GTK_RESPONSE_NO);
        yes = gtk_dialog_run(GTK_DIALOG(m)) == GTK_RESPONSE_YES;
        gtk_widget_destroy(m);
    }
    if (yes) unload_run();
}

/* ---------------------------------------------------------------- tests (SRS_TESTING=1 and SRS_TEST_CTW_SCRIPT only) */
/* One command a line: dump, wait MS, tab N, hide, show, pause, resume, copy, guide, close (the window), quit (SRS's main window, so the exit path
   runs), end. dump writes what the window shows to SRS_TEST_CTW_LOG. */

static char **g_ts;
static int g_tl;
static FILE *g_tlog;
static gint64 g_tuntil;
static int g_tdump;

/* tests: what the three read-only tabs show, "ro TAB KEY: text | shown|hidden" (hidden = the widget or a parent is not visible) */
static void rv(FILE *f, const char *tab, const char *key, GtkWidget *w)
{
    if (w) fprintf(f, "ro %s %s: %s | %s\n", tab, key, gtk_label_get_text(GTK_LABEL(w)), gtk_widget_is_visible(w) ? "shown" : "hidden");
}
static void ro_count(GtkWidget *w, int *buttons, int *mnem)
{
    if (GTK_IS_BUTTON(w) && gtk_widget_is_visible(w)) (*buttons)++;
    if (GTK_IS_LABEL(w) && gtk_label_get_use_underline(GTK_LABEL(w))) (*mnem)++;
    if (GTK_IS_CONTAINER(w)) {
        GList *l = gtk_container_get_children(GTK_CONTAINER(w)), *k;
        for (k = l; k; k = k->next) ro_count(GTK_WIDGET(k->data), buttons, mnem);
        g_list_free(l);
    }
}
static void ro_dump(FILE *f)
{
    static const char *const k4[4] = { "PPT", "TDC", "EDC", "THM" };
    int i, b = 0, m = 0;
    if (!R.lim_grid) return;
    for (i = 0; i < 4; i++) rv(f, "limits", k4[i], R.lim_val[i]);
    rv(f, "limits", "boost", R.boost); rv(f, "limits", "epp", R.epp); rv(f, "limits", "max-clock", R.maxclk);
    rv(f, "limits", "fmax", R.fmax); rv(f, "limits", "bios", R.bios);
    rv(f, "co", "line", R.co_line);
    for (i = 0; i < R.co_rows && i < CT_MAX_CORES; i++) {
        char key[40];
        GtkWidget *c = R.co_val[i] ? gtk_grid_get_child_at(GTK_GRID(R.co_grid), 0, i) : NULL;
        snprintf(key, sizeof key, "row %s", c ? gtk_label_get_text(GTK_LABEL(c)) : "?");
        rv(f, "co", key, R.co_val[i]);
    }
    fprintf(f, "ro co open-search: %s\n", gtk_widget_get_visible(R.co_btn) ? "present" : "absent");
    if (gtk_widget_get_visible(R.co_btn)) fprintf(f, "ro co open-search-label: %s\n", gtk_button_get_label(GTK_BUTTON(R.co_btn)));
    rv(f, "profiles", "heading", R.pr_heading); rv(f, "profiles", "co", R.pr_co);
    for (i = 0; i < 4; i++) rv(f, "profiles", k4[i], R.pr_lim[i]);
    rv(f, "profiles", "boost", R.pr_boost); rv(f, "profiles", "epp", R.pr_epp); rv(f, "profiles", "saved", R.pr_saved);
    for (i = CTW_TAB_LIMITS; i <= CTW_TAB_PROFILES; i++) if (G.box[i]) ro_count(G.box[i], &b, &m);
    fprintf(f, "ro buttons: %d\nro mnemonics: %d\n", b, m);
}

static void dump(void)
{
    int i, w = 0, h = 0, mn = 0, nat = 0;
    fprintf(g_tlog, "> dump %d\n", ++g_tdump);
    fprintf(g_tlog, "window: %s\n", G.win ? gtk_window_get_title(GTK_WINDOW(G.win)) : "(none)");
    if (!G.win) { fprintf(g_tlog, "end dump\n"); fflush(g_tlog); return; }
    fprintf(g_tlog, "visible: %d\n", gtk_widget_get_visible(G.win));
    fprintf(g_tlog, "tabs:");
    for (i = 0; i < gtk_notebook_get_n_pages(GTK_NOTEBOOK(G.nb)); i++)
        fprintf(g_tlog, "%s%s", i ? " | " : " ", gtk_notebook_get_tab_label_text(GTK_NOTEBOOK(G.nb), gtk_notebook_get_nth_page(GTK_NOTEBOOK(G.nb), i)));
    fprintf(g_tlog, "\ncurrent tab: %d\n", gtk_notebook_get_current_page(GTK_NOTEBOOK(G.nb)));
    fprintf(g_tlog, "buttons: %s | %s\n", gtk_button_get_label(GTK_BUTTON(G.guide)), gtk_button_get_label(GTK_BUTTON(G.copy)));
    fprintf(g_tlog, "samples: %d\npaused: %d\n", G.samples, G.paused);
    if (G.aod && gtk_widget_get_visible(G.aod)) fprintf(g_tlog, "aod: %s | %s\n", gtk_label_get_text(GTK_LABEL(G.aod)), gtk_widget_is_visible(G.aod) ? "shown" : "hidden");
    else fprintf(g_tlog, "aod: (none)\n");
    ctwm_dump(g_tlog);
    ro_dump(g_tlog);
    ctwc_dump(g_tlog);
    for (i = 0; i < CTW_TAB_N; i++) {   /* every label of a tab that is not C's own page: chain D's probe, the stubs' notes */
        GList *l, *k;
        if (i == CTW_TAB_MONITOR || i == CTW_TAB_PERCORE) continue;
        l = gtk_container_get_children(GTK_CONTAINER(G.box[i]));
        for (k = l; k; k = k->next)
            if (GTK_IS_LABEL(k->data)) fprintf(g_tlog, "tab %d label: %s\n", i, gtk_label_get_text(GTK_LABEL(k->data)));
        g_list_free(l);
    }
    fprintf(g_tlog, "copy-failed: %d\n", g_copy_failed);
    fprintf(g_tlog, "copied: %zu bytes\n", G.copied ? strlen(G.copied) : (size_t)0);
    if (G.copied) {
        char *c = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        fprintf(g_tlog, "clipboard: %zu bytes%s\n", c ? strlen(c) : (size_t)0, c && strstr(c, "[cpu-monitor]") && strstr(c, "[machine-checks]") ? " (cpu-monitor and machine-checks)" : "");
        fprintf(g_tlog, "copied-has-host: %d\n", G.copied && strstr(G.copied, "\\\\") ? 1 : 0);
        {
            const char *h = strstr(G.copied, "Held back by"), *probe = getenv("SRS_TEST_CTW_PROBE");
            fprintf(g_tlog, "copied-held: %.*s\n", h ? (int)strcspn(h, "\n") : 0, h ? h : "");
            fprintf(g_tlog, "copied-not-held-by: %d\n", strstr(G.copied, "Not held by a power") ? 1 : 0);
            if (probe && *probe) fprintf(g_tlog, "clipboard-probe: %d\n", c && strstr(c, probe) ? 1 : 0);
            if (probe && *probe) {   /* C-2: the host name as a WHOLE word (SRS's redaction rule: no letter or digit on either side), anywhere in
                                        the copied text; a short host name may also sit inside another word, which is not it */
                char hn[256] = "";
                int words = 0;
                if (!gethostname(hn, sizeof hn) && hn[0] && c) {
                    size_t hl = strlen(hn);
                    const char *q = c;
                    while ((q = strstr(q, hn))) {
                        if ((q == c || !g_ascii_isalnum(q[-1])) && !g_ascii_isalnum(q[hl])) words++;
                        q += hl;
                    }
                }
                fprintf(g_tlog, "clipboard-host-words: %d\n", words);
            }
        }
        g_free(c);
    }
    gtk_window_get_size(GTK_WINDOW(G.win), &w, &h);
    gtk_widget_get_preferred_width(G.win, &mn, &nat);
    fprintf(g_tlog, "window width: %d (smallest %d, natural %d)\n", w, mn, nat);
    fprintf(g_tlog, "end dump\n");
    fflush(g_tlog);
}

/* a normal window SRS built (a GtkWindow or a dialog of type TOPLEVEL): never GTK's own toplevels (the tooltip window, menus and combo popups - type
   POPUP - and the tray icon's plug), which GTK keeps pointers to: destroying one made the main window's hide log thousands of Gtk-CRITICAL.
   The one test for the test-only quit loops here and in cpw_gui.c */
int ctw_own_toplevel(gpointer w)
{
    return GTK_IS_WINDOW(w) && (G_OBJECT_TYPE(w) == GTK_TYPE_WINDOW || GTK_IS_DIALOG(w)) && gtk_window_get_window_type(GTK_WINDOW(w)) == GTK_WINDOW_TOPLEVEL;
}
/* tests: SRS's main window closes, so the exit path runs. Destroying one window can destroy others (and gtk_window_list_toplevels does not
   hold a reference): each window is referenced first and skipped when it is already being destroyed (fix round 1, review I-1: this
   loop used the list after a window in it had been freed, and crashed about one run in ten) */
static void quit_srs(void)
{
    GList *l, *k, *keep = NULL;
    int n = 0;
    l = gtk_window_list_toplevels();
    for (k = l; k; k = k->next) {
        if (k->data != (gpointer)G.win && GTK_IS_WINDOW(k->data) && !ctw_own_toplevel(k->data) && gtk_widget_get_visible(GTK_WIDGET(k->data)))
            if (getenv("SRS_TESTING")) fprintf(stderr, "SRS-TEST: quit leaves GTK's own window alone: %s\n", G_OBJECT_TYPE_NAME(k->data));   /* tooltip, popup, tray plug */
        if (k->data != (gpointer)G.win && ctw_own_toplevel(k->data) && gtk_widget_get_visible(GTK_WIDGET(k->data))) keep = g_list_prepend(keep, g_object_ref(k->data));
    }
    g_list_free(l);
    for (k = keep; k; k = k->next) {
        GtkWidget *w = k->data;
        if (!gtk_widget_in_destruction(w) && GTK_IS_WINDOW(w)) { gtk_widget_destroy(w); n++; }
        g_object_unref(w);
    }
    g_list_free(keep);
    if (!n) gtk_main_quit();
}

int srs_test_proc_cputune(void) __attribute__((weak));   /* gui_gtk.c's (tests only); absent in a build without the main window */
static gboolean script_tick(gpointer d)
{
    char *l, cmd[32] = "", a1[200] = "";
    (void)d;
    if (g_tuntil && g_get_monotonic_time() < g_tuntil) return G_SOURCE_CONTINUE;
    if (ctwc_script_waiting()) return G_SOURCE_CONTINUE;
    g_tuntil = 0;
    if (!(l = g_ts[g_tl])) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); return G_SOURCE_REMOVE; }
    g_tl++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %199s", cmd, a1);
    if (ctwc_script(cmd, a1)) return G_SOURCE_CONTINUE;
    if (!strcmp(cmd, "wait")) g_tuntil = g_get_monotonic_time() + (gint64)atoi(a1) * 1000;
    else if (!strcmp(cmd, "dump")) dump();
    else if (!strcmp(cmd, "tab") && G.nb) gtk_notebook_set_current_page(GTK_NOTEBOOK(G.nb), atoi(a1));
    else if (!strcmp(cmd, "hide") && G.win) gtk_widget_hide(G.win);
    else if (!strcmp(cmd, "show") && G.win) gtk_widget_show(G.win);
    else if (!strcmp(cmd, "rohide")) { int t = atoi(a1), h = 0; sscanf(l, "%*s %*s %d", &h); fprintf(g_tlog, "rohide %d %d -> %d\n", t, h, ctw_ro_hide(t, h)); fflush(g_tlog); }
    else if (!strcmp(cmd, "coopen")) { if (R.co_btn && gtk_widget_get_visible(R.co_btn)) gtk_button_clicked(GTK_BUTTON(R.co_btn)); else { fprintf(g_tlog, "coopen: no button\n"); fflush(g_tlog); } }
    else if (!strcmp(cmd, "pause")) ctw_sampler_pause(1);
    else if (!strcmp(cmd, "resume")) ctw_sampler_pause(0);
    else if (!strcmp(cmd, "copy") && G.copy) gtk_button_clicked(GTK_BUTTON(G.copy));
    else if (!strcmp(cmd, "guide") && G.guide) gtk_button_clicked(GTK_BUTTON(G.guide));
    else if (!strcmp(cmd, "close") && G.win) gtk_widget_destroy(G.win);
    else if (!strcmp(cmd, "open")) ctw_open(NULL);
    else if (!strcmp(cmd, "procbtn")) {   /* (4.0, owner 2026-12-10) the Processor page's "CPU Tuning..." button, clicked (gui_gtk.c) */
        fprintf(g_tlog, "procbtn: %s\n", srs_test_proc_cputune && srs_test_proc_cputune() ? "clicked" : "not found");
        fflush(g_tlog);
    }
    else if (!strcmp(cmd, "closemain")) {   /* SRS's main window gets its close button (delete-event) */
        GList *l = gtk_window_list_toplevels(), *k;
        for (k = l; k; k = k->next) if (k->data != (gpointer)G.win && GTK_IS_WINDOW(k->data) && gtk_widget_get_visible(GTK_WIDGET(k->data))) { gtk_window_close(GTK_WINDOW(k->data)); break; }
        g_list_free(l);
    }
    else if (!strcmp(cmd, "quit")) { fprintf(g_tlog, "script: quit\n"); fflush(g_tlog); quit_srs(); return G_SOURCE_REMOVE; }
    else if (!strcmp(cmd, "end")) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); return G_SOURCE_REMOVE; }
    return G_SOURCE_CONTINUE;
}

static void script_start(void)
{
    const char *sf = getenv("SRS_TEST_CTW_SCRIPT"), *lf = getenv("SRS_TEST_CTW_LOG");
    char *text = NULL;
    static int started;
    if (!testing() || !sf || !lf || started) return;
    if (!g_file_get_contents(sf, &text, NULL, NULL)) return;
    started = 1;
    g_ts = g_strsplit(text, "\n", -1);
    g_free(text);
    g_tlog = fopen(lf, "w");
    if (!g_tlog) return;
    g_timeout_add(100, script_tick, NULL);
}
