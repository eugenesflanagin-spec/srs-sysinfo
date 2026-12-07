/* cpu_tuning_gui.c - the CPU Tuning window (SRS 4.0 "see everything", chain C, task 13). See cpu_tuning_gui.h.
 *
 * The shell: one toplevel window, a notebook of six tabs, the bottom row (Guide, Copy report), the one sampler thread, the
 * unload question at exit and the test script. The Monitor and Per core pages are cpu_tuning_mon_gui.c's. Checks, Limits,
 * Curve Optimizer and Profiles are empty boxes here (a short note each) that later steps and chain D fill through
 * ctw_tab_box() and the weak build hook ctw_install_pages().
 *
 * Nothing here blocks the GTK thread: the sampler reads the hardware (cpm_sample_read: the PM table through the once-a-second
 * limiter and, when this user cannot open it, SRS's GPU service with its own deadline; mcm_poll: the kernel log), and posts a
 * copy to the main loop. Hidden or closed = no sampling.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_tuning_gui.h"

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
    unsigned gen;
} ctw_msg;

/* the sampler's own state: owned by its thread (which frees it); the window holds a pointer only until it asks it to quit */
typedef struct ctw_thr ctw_thr;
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
    ctw_samp *samp;
    unsigned gen;
    int samples;                 /* samples the window has applied (tests) */
    int mapped, paused;          /* the sampler runs only while the window is shown and not paused */
    cpm_sample last;
    int have_last;
    char *copied;                /* tests: the last report copied */
} G;
static unsigned g_gen_next;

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

static gboolean msg_apply(gpointer p)
{
    ctw_msg *m = p;
    if (G.win && m->gen == G.gen) {   /* a sample of a window that is gone is dropped */
        G.last = m->s;
        G.have_last = 1;
        G.samples++;
        ctwm_update(&m->s, &m->k, m->have_k, (const int (*)[CT_MAX_SMT])m->cpus, m->ncpus);
    }
    g_free(m);
    return G_SOURCE_REMOVE;
}

static gpointer samp_main(gpointer p)
{
    ctw_samp *sp = p;
    mcm *mc = NULL;
    mcm_counts k;
    int opened = 0;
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
        if (!opened) { mc = mcm_open(cores, nc, &k); opened = 1; }   /* from the oldest kernel line: the counts since boot */
        else if (mc) mcm_poll(mc, &k);
        m->have_k = 1;
        m->k = k;
        g_idle_add(msg_apply, m);
        g_mutex_lock(&sp->mu);
        if (testing() && getenv("SRS_TEST_CTW_STALL")) while (!sp->quit) g_cond_wait(&sp->cv, &sp->mu);   /* test: a read that never ends */
        while (!sp->quit && sp->active && g_get_monotonic_time() < next) g_cond_wait_until(&sp->cv, &sp->mu, next);
        g_mutex_unlock(&sp->mu);
    }
    if (mc) mcm_close(mc);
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
    ctwm_closed();
    G.win = NULL;
    G.nb = NULL;
    memset(G.box, 0, sizeof G.box);
    memset(G.page, 0, sizeof G.page);
    G.guide = G.copy = NULL;
    G.have_last = 0;
    G.samples = 0;
    G.gen = 0;
    G.mapped = G.paused = 0;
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

static void (*g_clip)(const char *);
void ctw_set_copy_hook(void (*f)(const char *text)) { g_clip = f; }

static void on_copy(GtkButton *b, gpointer d)
{
    char *t = ctwm_report_text();
    (void)b; (void)d;
    if (!t) return;
    if (g_clip) g_clip(t);   /* Options > Redact, like every other Copy */
    else {   /* no hook (never expected): FAIL CLOSED - mask the text with SRS's own redaction, whatever the option, and restore srs_redact */
        int was = srs_redact;
        char *r;
        srs_redact = 1;
        r = srs_redact_text(t);
        srs_redact = was;
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), r ? r : t, -1);
        gtk_clipboard_store(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        free(r);
    }
    g_free(G.copied);
    G.copied = t;
}

static void on_switch(GtkNotebook *nb, GtkWidget *page, guint num, gpointer d)
{
    (void)nb; (void)page; (void)d;
    if ((int)num == CTW_TAB_PERCORE) ctwm_co_wanted();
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

static void script_start(void);

void ctw_open(GtkWindow *parent)
{
    GtkWidget *vb, *bar;
    static const char *const notes[CTW_TAB_N] = {
        NULL, NULL,
        "Checks (4.0): timed CPU checks (boost by core count, clock stretching) arrive in a later step of this window.",
        "Limits (4.0): the power, current and temperature limits arrive in a later step of this window.",
        "Curve Optimizer (4.0): the Curve Optimizer values read from the CPU arrive in a later step of this window.",
        "Profiles (4.0): the values in effect now arrive in a later step of this window." };
    int i;
    if (G.win) { gtk_window_present(GTK_WINDOW(G.win)); return; }
    if (testing() && getenv("SRS_TEST_CTW_NO_HOOK")) g_clip = NULL;   /* test: as if gui_gtk.c never installed the hook */
    G.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(G.win), "SRS - CPU Tuning (4.0)");
    gtk_window_set_default_size(GTK_WINDOW(G.win), 1000, 720);
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(G.win), parent);
    G.gen = ++g_gen_next;
    vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    gtk_container_add(GTK_CONTAINER(G.win), vb);
    G.nb = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(G.nb), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), G.nb, TRUE, TRUE, 0);
    /* MNEMONIC-MENU: cpu-tuning */
    {
        static const char *const labels[CTW_TAB_N] = { "_Monitor", "_Per core", "C_hecks", "_Limits", "Curve _Optimizer", "P_rofiles" };
        for (i = 0; i < CTW_TAB_N; i++) {
            if (i == CTW_TAB_MONITOR) G.box[i] = ctwm_monitor_page();
            else if (i == CTW_TAB_PERCORE) G.box[i] = ctwm_percore_page();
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
    g_signal_connect(G.nb, "switch-page", G_CALLBACK(on_switch), NULL);
    if (&ctw_install_pages) ctw_install_pages();   /* chain D's pages (IR-15 (b)): once per build, never per present */
    samp_start();
    gtk_widget_show_all(G.win);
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
    ctwm_dump(g_tlog);
    for (i = 0; i < CTW_TAB_N; i++) {   /* every label of a tab that is not C's own page: chain D's probe, the stubs' notes */
        GList *l, *k;
        if (i == CTW_TAB_MONITOR || i == CTW_TAB_PERCORE) continue;
        l = gtk_container_get_children(GTK_CONTAINER(G.box[i]));
        for (k = l; k; k = k->next)
            if (GTK_IS_LABEL(k->data)) fprintf(g_tlog, "tab %d label: %s\n", i, gtk_label_get_text(GTK_LABEL(k->data)));
        g_list_free(l);
    }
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
        }
        g_free(c);
    }
    gtk_window_get_size(GTK_WINDOW(G.win), &w, &h);
    gtk_widget_get_preferred_width(G.win, &mn, &nat);
    fprintf(g_tlog, "window width: %d (smallest %d, natural %d)\n", w, mn, nat);
    fprintf(g_tlog, "end dump\n");
    fflush(g_tlog);
}

/* tests: SRS's main window closes, so the exit path runs. Destroying one window can destroy others (and gtk_window_list_toplevels does not
   hold a reference): each window is referenced first and skipped when it is already being destroyed (fix round 1, review I-1: this
   loop used the list after a window in it had been freed, and crashed about one run in ten) */
static void quit_srs(void)
{
    GList *l, *k, *keep = NULL;
    int n = 0;
    l = gtk_window_list_toplevels();
    for (k = l; k; k = k->next)
        if (k->data != (gpointer)G.win && GTK_IS_WINDOW(k->data) && gtk_widget_get_visible(GTK_WIDGET(k->data))) keep = g_list_prepend(keep, g_object_ref(k->data));
    g_list_free(l);
    for (k = keep; k; k = k->next) {
        GtkWidget *w = k->data;
        if (!gtk_widget_in_destruction(w) && GTK_IS_WINDOW(w)) { gtk_widget_destroy(w); n++; }
        g_object_unref(w);
    }
    g_list_free(keep);
    if (!n) gtk_main_quit();
}

static gboolean script_tick(gpointer d)
{
    char *l, cmd[32] = "", a1[200] = "";
    (void)d;
    if (g_tuntil && g_get_monotonic_time() < g_tuntil) return G_SOURCE_CONTINUE;
    g_tuntil = 0;
    if (!(l = g_ts[g_tl])) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); return G_SOURCE_REMOVE; }
    g_tl++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%31s %199s", cmd, a1);
    if (!strcmp(cmd, "wait")) g_tuntil = g_get_monotonic_time() + (gint64)atoi(a1) * 1000;
    else if (!strcmp(cmd, "dump")) dump();
    else if (!strcmp(cmd, "tab") && G.nb) gtk_notebook_set_current_page(GTK_NOTEBOOK(G.nb), atoi(a1));
    else if (!strcmp(cmd, "hide") && G.win) gtk_widget_hide(G.win);
    else if (!strcmp(cmd, "show") && G.win) gtk_widget_show(G.win);
    else if (!strcmp(cmd, "pause")) ctw_sampler_pause(1);
    else if (!strcmp(cmd, "resume")) ctw_sampler_pause(0);
    else if (!strcmp(cmd, "copy") && G.copy) gtk_button_clicked(GTK_BUTTON(G.copy));
    else if (!strcmp(cmd, "guide") && G.guide) gtk_button_clicked(GTK_BUTTON(G.guide));
    else if (!strcmp(cmd, "close") && G.win) gtk_widget_destroy(G.win);
    else if (!strcmp(cmd, "open")) ctw_open(NULL);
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
