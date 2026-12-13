/* cpw_gui.c - what chain D's pages of the CPU Tuning window share (SRS 4.0 "CPU writes", Task 13); see cpw_gui.h.
 *
 * ONE worker thread does every ctune_* request of the window's live CPU session (cpu_tune.h's calling rule: one call at a time per session;
 * never on the GTK thread). It takes jobs from a queue (a change, the end, the quiet watch's open / close) and, between jobs, reads the
 * service's status, the load gate, the quiet wait, the kernel's power files and the drift (once a second while the window is open), and
 * posts a copy of what it read to the GTK thread (g_idle_add). Only the worker touches the session struct (S); the GTK thread reads its
 * copy (V.s).
 *
 * The heartbeat is DRIVEN by the GTK main loop: a g_timeout_add tick raises hb_due, and the worker sends the heartbeat when it sees the
 * flag - between jobs, and while a job waits for the user's answer to a question (the dialog's nested loop keeps ticking). A main loop
 * that hangs raises nothing, so no heartbeat goes out and the service puts the start values back (R-21, M17). During a set no heartbeat
 * is sent: the service counts a set as one at its start and its end.
 *
 * Questions (the agreement, the administrator step, the program warnings, bench.lock, the not-reset questions, CoolerControl, the limit
 * change beside an SMU program) are modal dialogs on the GTK thread; the worker waits for the answer. When SRS quits, every question still
 * open is answered "no" and the session ends (cpw_shutdown).
 *
 * The worker also reads the CO (A's gtune_cpu_co, through the service; up to ~3 s) when the window opens, after a session ends, once a minute
 * while no session is open (a session's own values come from the service's answers), and when the Curve Optimizer page asks
 * (cpw_co_refresh, a Check run): V.co / V.co_gen (Task 14). The reads on its own are skipped while another SMU program runs (V.co_skip).
 *
 * Tests (SRS_TESTING=1 and gtd_test_hooks_ok(1)): SRS_TEST_CPW_SCRIPT=FILE + SRS_TEST_CPW_LOG=FILE drive the pages; SRS_TEST_CPUTUNE_HB_MS
 * is the heartbeat interval; SRS_TEST_PKEXEC=/FILE is the pkexec (tests/fake-pkexec.sh).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpw_gui.h"
#include "agree_dialog.h"
#include "cpu_agree.h"
#include "cpu_tuning_gui.h"
#include "gpu_tune.h"
#include "gpu_tune_gui_dlg.h"
#include "perf_autostart.h"   /* srs_spawn_pumped */
#include "run_record.h"       /* rr_lock_busy */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SERVICE_PROGRAM "/usr/lib/srs/srs-burnerd"   /* what the administrator runs (as the CO Search tab names it) */
#define CPW_PROBE_MS 1000

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }
static int hooks_ok(void) { return testing() && gtd_test_hooks_ok(1); }
static long long mono_ms(void) { return g_get_monotonic_time() / 1000; }

/* ================================================================ the worker's jobs */
enum { J_CHANGE, J_END, J_QUIET_OPEN, J_QUIET_CLOSE };
enum { K_LIM, K_BOOST, K_CO, K_PROF };
typedef struct {
    int kind, what;               /* J_*; K_* for a change */
    int gen;                      /* the window it was made in (a change of a window that has closed is dropped) */
    int lim[CS_LIM_N];
    int boost, max_mhz, core; char epp[CPW_EPP_MAX];
    int n, cores[CT_MAX_CORES], cos[CT_MAX_CORES];
    int p_co, p_lim, p_boost;     /* (Task 15) K_PROF: the kinds the profile holds */
    cpw_profile prof;             /* (Task 15) K_PROF: a copy of the profile */
    int pn; cpw_step psteps[CPW_PLAN_MAX];   /* (fix round 1, I-1) K_PROF: the plan the user confirmed */
} job_t;
/* (Task 15) the kinds a change touches: a profile can hold all three */
static int j_lim(const job_t *j) { return j->what == K_LIM || (j->what == K_PROF && j->p_lim); }
static int j_boost(const job_t *j) { return j->what == K_BOOST || (j->what == K_PROF && j->p_boost); }
static int j_co(const job_t *j) { return j->what == K_CO || (j->what == K_PROF && j->p_co); }

static struct {
    GMutex mu; GCond cv;
    GThread *th;
    GQueue q;                     /* job_t * */
    int running;                  /* a job runs */
    int hb_due;                   /* raised by the main loop's tick */
    int quit;                     /* SRS quits: every question is "no", no new job */
    int shown;                    /* a window is open: probe */
    int done_gen, want_gen;       /* cpw_shutdown: the end job it waits for */
    int win_gen;                  /* the open window's generation (0 = none) */
    int co_due;                   /* (Task 14) read the CO (gtune_cpu_co) between jobs: 1 = on its own (skipped beside another SMU program), 2 = asked for */
} W;

/* the worker's own state */
static ctune_session S;           /* never zeroed between sessions (cpu_tune.h) */
static int S_locked;              /* cpu-write.lock is held by this window */
static cpw_view Vw;               /* the worker's view, copied to the GTK thread */
static char carried[300];         /* the programs the user chose to carry on with in this session (the report line) */
static char ans_smu[200];         /* the SMU programs answered in this session (a CO set beside them asks no more; a LIMIT change always asks, M13) */
static char ans_ps[300];          /* the kernel-power programs answered in this session (a program not in it always shows its warning) */
static int accepted_cur, accepted_lim, accepted_bst;
static long long seen_mce_s;      /* the wall time of the machine-check line the quiet wait counts from */
static long long co_read_ms;      /* (Task 14) when the CO was last read (monotonic ms; 0 = never) */
static gint g_check_run;          /* (Task 14 fix round 1, C1) a Check this CO run is going (g_atomic: set on the GTK thread, read by the worker) */
static int prev_left;

/* the GTK thread's state */
static cpw_view V;
static GPtrArray *g_bars;         /* each page's session bar */
static guint g_tick, g_hbtick;
static int g_win_gen;
static void (*g_cb)(void *);
static void *g_cb_arg;
static GtkWidget *g_dlg;          /* the dialog open now (the test script reads it) */
static char g_crash[700];
static int dismissed;             /* the banner's Dismiss */

static void post_view(const char *note, int red);
static void status_now(void);

/* ================================================================ questions: asked on the GTK thread, waited for by the worker */
enum { Q_AGREE, Q_ADMIN, Q_CHOICE };
typedef struct {
    int refs, kind, answer, done;
    char title[120], text[2000], no[60], yes[60];
    char out[400];
} quest;

static GtkWindow *top(void) { GtkWidget *w = ctw_window(); return w ? GTK_WINDOW(w) : NULL; }

static void q_unref(quest *q) { if (g_atomic_int_dec_and_test(&q->refs)) g_free(q); }

static GtkWidget *dlg_new(const char *title, GtkWidget **box, const char *no, const char *yes)
{
    GtkWidget *d = gtk_dialog_new_with_buttons(title, top(), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL), *area, *c;
    c = gtk_dialog_add_button(GTK_DIALOG(d), no, GTK_RESPONSE_CANCEL);
    if (yes && *yes) gtk_style_context_add_class(gtk_widget_get_style_context(gtk_dialog_add_button(GTK_DIALOG(d), yes, GTK_RESPONSE_OK)), "destructive-action");
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);   /* Enter and Escape say no */
    gtk_widget_set_can_default(c, TRUE);
    gtk_widget_grab_default(c);
    g_object_set_data(G_OBJECT(d), "cancel", c);
    gtk_window_set_default_size(GTK_WINDOW(d), 700, -1);
    area = gtk_dialog_get_content_area(GTK_DIALOG(d));
    *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(*box), 14);
    gtk_box_pack_start(GTK_BOX(area), *box, TRUE, TRUE, 0);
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
        gtk_label_set_width_chars(GTK_LABEL(l), 76);
        gtk_label_set_max_width_chars(GTK_LABEL(l), 76);
        gtk_widget_set_margin_top(l, 4);
        gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 1);
    }
    g_free(t);
}
static int dlg_run(GtkWidget *d)
{
    int r = gtd_run(&d, NULL, &g_dlg);
    gtd_end(&d);
    return r;
}

/* the administrator's pkexec (a test names its own stand-in; root runs the program itself) */
static const char *cpw_pkexec(void)
{
    const char *pk = getenv("SRS_TEST_PKEXEC");
    if (testing()) return pk && pk[0] == '/' && gtd_test_hooks_ok(1) ? pk : "";   /* a test never runs the real pkexec */
    if (geteuid() == 0) return NULL;
    if (!access("/usr/bin/pkexec", X_OK)) return "/usr/bin/pkexec";
    if (!access("/bin/pkexec", X_OK)) return "/bin/pkexec";
    return "";
}
static int admin_run(char *text, size_t n)
{
    const char *pk = cpw_pkexec(), *argv[6];
    char *so = NULL, *se = NULL;
    int ws = -1, ex, k = 0;
    if (pk && !*pk) { snprintf(text, n, "pkexec (polkit) is not installed, so SRS cannot ask for the administrator password. In a terminal: sudo " SERVICE_PROGRAM " --setup " CPU_ACCEPT_OPT); return -1; }
    if (pk) argv[k++] = pk;
    argv[k++] = SERVICE_PROGRAM;
    argv[k++] = "--setup";
    argv[k++] = CPU_ACCEPT_OPT;   /* the version constant (IR-4), never a literal */
    argv[k] = NULL;
    ex = srs_spawn_pumped((char **)argv, 0, &so, &se, &ws, NULL) ? (WIFEXITED(ws) ? WEXITSTATUS(ws) : 128) : -1;
    if (ex == 0) snprintf(text, n, "done");
    else if (pk && (ex == 126 || ex == 127)) snprintf(text, n, "the administrator password was not given");
    else if (ex < 0) snprintf(text, n, "%s could not be started", pk ? "pkexec" : "srs-burnerd");
    else snprintf(text, n, "srs-burnerd ended with %d", ex);
    g_free(so);
    g_free(se);
    return ex == 0 ? 0 : -1;
}

static gboolean q_run(gpointer p)
{
    quest *q = p;
    GtkWidget *box, *d;
    int r = 0;
    g_mutex_lock(&W.mu);
    if (q->done || W.quit || !ctw_window()) { q->done = 1; q->answer = 0; g_cond_broadcast(&W.cv); g_mutex_unlock(&W.mu); q_unref(q); return G_SOURCE_REMOVE; }
    g_mutex_unlock(&W.mu);
    if (q->kind == Q_AGREE) {
        r = srs_agreement_dialog_ex(top(), "Unlock CPU changes", CPU_AGREEMENT_TITLE, CPU_AGREEMENT_WORDS, ctune_agreement_par, NULL, &g_dlg, NULL);
        if (r && ctune_agreement_set()) { r = -1; snprintf(q->out, sizeof q->out, "the agreement could not be saved: SRS could not write its settings file (SRSDEF.ini)"); }
    } else if (q->kind == Q_ADMIN) {
        d = dlg_new("Administrator step", &box, "Cancel", "Go on");
        dlg_text(box, "One more step: the administrator's acceptance", 1);
        dlg_text(box, "SRS's service also needs the administrator's acceptance of the CPU agreement, once for this PC. The system asks for the administrator password next "
                      "(pkexec " SERVICE_PROGRAM " --setup " CPU_ACCEPT_OPT "). It also lets your user use SRS's service and switches the service on if it is off. "
                      "It changes no CPU setting and switches no other program off.", 0);
        r = dlg_run(d) == GTK_RESPONSE_OK;
        if (r) r = admin_run(q->out, sizeof q->out) == 0 ? 1 : -1;
        else snprintf(q->out, sizeof q->out, "the administrator step was not done");
    } else {
        d = dlg_new(q->title, &box, q->no, q->yes);
        dlg_text(box, q->title, 1);
        dlg_text(box, q->text, 0);
        r = dlg_run(d) == GTK_RESPONSE_OK;
    }
    g_mutex_lock(&W.mu);
    q->answer = r;
    q->done = 1;
    g_cond_broadcast(&W.cv);
    g_mutex_unlock(&W.mu);
    q_unref(q);
    return G_SOURCE_REMOVE;
}

static void hb_now(void);
/* the worker asks and waits; the heartbeat goes on meanwhile. 1 = yes, 0 = no (or SRS quits), -1 = the step failed (out says why) */
static int ask(int kind, const char *title, const char *text, const char *no, const char *yes, char *out, size_t on)
{
    quest *q = g_new0(quest, 1);
    int r;
    q->refs = 2;
    q->kind = kind;
    snprintf(q->title, sizeof q->title, "%s", title ? title : "");
    snprintf(q->text, sizeof q->text, "%s", text ? text : "");
    snprintf(q->no, sizeof q->no, "%s", no ? no : "Cancel");
    snprintf(q->yes, sizeof q->yes, "%s", yes ? yes : "");
    g_idle_add(q_run, q);
    g_mutex_lock(&W.mu);
    while (!q->done && !W.quit) {
        g_cond_wait_until(&W.cv, &W.mu, g_get_monotonic_time() + 100000);
        if (W.hb_due && S.open) { W.hb_due = 0; g_mutex_unlock(&W.mu); hb_now(); g_mutex_lock(&W.mu); }
    }
    r = q->done ? q->answer : 0;
    q->done = 1;   /* (SRS quits: a dialog still to come is never shown) */
    g_mutex_unlock(&W.mu);
    if (out && on) snprintf(out, on, "%s", q->out);
    q_unref(q);
    return r;
}
static int choice(const char *title, const char *text, const char *no, const char *yes) { return ask(Q_CHOICE, title, text, no, yes, NULL, 0) == 1; }

/* ================================================================ the worker: session steps */
static void say(int red, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(int red, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(Vw.note, sizeof Vw.note, fmt, ap);
    va_end(ap);
    Vw.note_red = red;
    post_view(NULL, 0);
}
static void add_carried(const char *what)
{
    if (!what || !*what || strstr(carried, what)) return;
    snprintf(carried + strlen(carried), sizeof carried - strlen(carried), "%s%s", carried[0] ? ", " : "", what);
}
static void unlock_if_over(void)
{
    if (S_locked && !S.open) { ctune_write_unlock(); S_locked = 0; }
}
/* the heartbeat (the main loop asked for it); the session's end by the service is said */
static void hb_now(void)
{
    int rc;
    if (!S.open) return;
    rc = ctune_heartbeat(&S);
    if (rc != CTUNE_HB_OVER) return;
    {
        long long end = mono_ms() + (S.dinit && S.lim_touched ? ctune_return_wait_ms(&S) : 20000);
        while (!S.returned && mono_ms() < end) {
            int cr = ctune_return_check(&S);
            if (cr == CTUNE_CHECK_BACK || (!S.returning && cr != CTUNE_CHECK_HELD && cr != CTUNE_CHECK_UNREAD)) break;
            if (cr == CTUNE_CHECK_HELD) ctune_end_wait(&S, ctune_return_wait_ms(&S));
            g_usleep(500000);
        }
    }
    unlock_if_over();
    status_now();   /* the status as it is now (the session is gone), before the bar says so */
    if (S.returned) say(0, "The service ended the session and put the start values back: %s.", S.msg[0] ? S.msg : "no heartbeat reached it in time");
    else say(1, "The service ended the session, but the start values are NOT confirmed back: %s. Restart the PC (a full restart brings back the BIOS values).", S.msg);
    unlock_if_over();
}

/* end the session: the start values back (bounded, as the command line does). 1 = confirmed back */
static int end_session(void)
{
    int er, cr = CTUNE_CHECK_NOT;
    long long t_end;
    if (S.open) {
        er = ctune_end_wait(&S, ctune_return_wait_ms(&S));
        if (er && !S.open && !S.returned) cr = ctune_return_check(&S);
        t_end = mono_ms() + (S.dinit && S.lim_touched ? ctune_return_wait_ms(&S) : 20000);
        while (er && cr != CTUNE_CHECK_BACK && cr != CTUNE_CHECK_HELD && (S.returning || (cr == CTUNE_CHECK_UNREAD && S.dinit && S.lim_touched)) && mono_ms() < t_end) {
            g_usleep(500000);
            cr = ctune_return_check(&S);
        }
        if (er && S.open) ctune_end_wait(&S, ctune_return_wait_ms(&S));
    } else if (S.pub[0] && !S.returned) {
        t_end = mono_ms() + 20000;
        while (!S.returned && mono_ms() < t_end) {
            cr = ctune_return_check(&S);
            if (cr == CTUNE_CHECK_BACK) break;
            if (cr == CTUNE_CHECK_HELD) ctune_end_wait(&S, ctune_return_wait_ms(&S));
            if (!S.returning && cr != CTUNE_CHECK_HELD && cr != CTUNE_CHECK_UNREAD) break;
            g_usleep(500000);
        }
    }
    unlock_if_over();
    return S.returned;
}

static void job_end(void)
{
    int had = S.open || (S_locked && S.pub[0] && !S.returned);
    if (!had) { unlock_if_over(); return; }
    say(0, "Putting the start values back%s...", S.dinit && S.lim_touched ? " (with the limits this can take up to a minute and a half)" : "");
    had = end_session();
    status_now();
    if (had) say(0, "Back to BIOS values: the service confirmed the start values are back.%s%s%s%s", S.unsaved ? " (The service could not save its state file.)" : "",
                           carried[0] ? " In that session you carried on with " : "", carried, carried[0] ? " running (your choice)." : "");
    else say(1, "The start values are NOT confirmed back: %s. Check every value (restart the PC if they differ).", S.msg[0] ? S.msg : "no confirmation");
    carried[0] = ans_smu[0] = ans_ps[0] = 0;
    accepted_cur = accepted_lim = accepted_bst = 0;
}

/* (fix round 1, I-1 / M3) the change must not go on: SRS quits, its window closed, or Back to BIOS values (an END) is queued behind it.
   Checked right before the begin and before every set, and in the quiet wait */
static int stop_asked(const job_t *j)
{
    GList *l;
    int stop;
    g_mutex_lock(&W.mu);
    stop = W.quit || !j || j->gen != W.win_gen;
    for (l = W.q.head; l && !stop; l = l->next) if (((job_t *)l->data)->kind == J_END) stop = 1;
    g_mutex_unlock(&W.mu);
    return stop;
}
static const char *stop_words(void) { return "SRS is closing, the window closed, or Back to BIOS values was pressed"; }

/* the machine-check quiet wait before a write (the heartbeat goes on). 0 = go on, -1 = not started */
static int quiet_wait(const job_t *j)
{
    for (;;) {
        int left = ctune_quiet_left();
        if (left == 0) return 0;
        if (left < 0) {
            char t[600];
            snprintf(t, sizeof t, "%s\nSRS cannot tell whether machine-check errors are happening. Carry on only if you are sure the CPU is stable.", ctune_quiet_why());
            if (!choice("Machine checks cannot be watched", t, "Cancel", "Carry on anyway")) return -1;
            add_carried("an unwatched kernel log");
            return 0;
        }
        if (stop_asked(j)) return -1;
        g_mutex_lock(&W.mu);
        g_cond_wait_until(&W.cv, &W.mu, g_get_monotonic_time() + 500000);
        if (W.hb_due && S.open) { W.hb_due = 0; g_mutex_unlock(&W.mu); hb_now(); } else g_mutex_unlock(&W.mu);
    }
}

static int need_ok(const ctune_svc *sv, const job_t *j, char *why, size_t n)
{
    if (j_lim(j) && (!sv->have_lim || !sv->lim_write_ok)) { snprintf(why, n, "limits are not available: %s", sv->lim_why[0] ? sv->lim_why : "the service does not say why"); return 0; }
    if (j_boost(j) && !sv->boost_write_ok) { snprintf(why, n, "boost, EPP and highest clocks cannot be changed: %s", sv->boost_why[0] ? sv->boost_why : "the service does not say why"); return 0; }
    if (j_co(j) && !sv->write_ok) { snprintf(why, n, "This CPU is read-only for SRS: %s", sv->write_why); return 0; }
    return 1;
}

/* the session's begin, with every question first (A's order: lock, load gate, ask, begin; M4). 0 = open */
static int flow_begin(const job_t *j)
{
    static ctune_svc sv;
    char why[700], t[2000], run[160] = "", boot[300] = "", pst[300] = "", cool[200] = "", out[400] = "";
    int rc, asked_smu = 0, asked_cur = 0, asked_b = 0, asked_l = 0, smu_ok = 0, r;
    accepted_cur = accepted_lim = accepted_bst = 0;
    ans_smu[0] = ans_ps[0] = carried[0] = 0;
    if (ctune_agreement_get(NULL, 0) != CPU_AGREEMENT_VERSION) {   /* this user's own acceptance (the v2 text) */
        r = ask(Q_AGREE, NULL, NULL, NULL, NULL, out, sizeof out);
        if (r < 0) { say(1, "Not started - %s.", out); return -1; }
        if (!r) { say(0, "Not started - the CPU agreement was not accepted."); return -1; }
    }
    memset(&sv, 0, sizeof sv);
    if (ctune_status_d(&sv)) { say(0, "Not started - SRS's service cannot be used for the CPU: %s", sv.msg[0] ? sv.msg : "no answer"); return -1; }
    if (sv.agreement != CPU_AGREEMENT_VERSION) {   /* the service's own: the administrator's pkexec step, once */
        r = ask(Q_ADMIN, NULL, NULL, NULL, NULL, out, sizeof out);
        if (r <= 0) { say(r < 0, "Not started - %s.", r < 0 ? out : "the administrator step was not done"); return -1; }
        memset(&sv, 0, sizeof sv);
        if (ctune_status_d(&sv) || sv.agreement != CPU_AGREEMENT_VERSION) {
            say(1, "Not started - the administrator step ran, but SRS's service still does not report the CPU agreement as accepted. Try again, or in a terminal: sudo "
                   SERVICE_PROGRAM " --setup " CPU_ACCEPT_OPT);
            return -1;
        }
    }
    if (!need_ok(&sv, j, why, sizeof why)) { say(0, "Not started - %s", why); return -1; }
    if (ctune_write_lock(why, sizeof why)) { say(0, "Not started - %s.", why); return -1; }
    S_locked = 1;
    if (ctune_write_blocked(why, sizeof why)) { say(0, "Not started - change CPU settings between tests: %s", why); goto refused; }
    if (sv.prev) {
        char cs[700];
        ctune_crash_sentence(sv.prev_raw[0] ? sv.prev_raw : NULL, cs, sizeof cs);
        snprintf(t, sizeof t, "%s\nSRS checks that the values are back before it changes anything. Go on?", cs);
        if (!choice("An earlier session", t, "Cancel", "Go on")) { say(0, "Not started - cancelled."); goto refused; }
    }
    if (ctune_tools(run, sizeof run, boot, sizeof boot) == 1 && run[0]) {
        snprintf(t, sizeof t, "WARNING: another program that sends SMU commands is running: %s. It and SRS share the driver's command buffer (smu_args), which has no lock "
                 "between programs, so two commands can mix and change the wrong value.%s\n[Stop it myself first] changes nothing. [Carry on anyway] goes on with it "
                 "running (your choice, written in the report).", run, j_lim(j) ? " A limit change while it runs can restart the PC at once: you are asked again before every limit change." : "");
        if (!choice("Another SMU program", t, "Stop it myself first", "Carry on anyway")) { say(0, "Not started - you chose to stop %s yourself first.", run); goto refused; }
        smu_ok = 1;
        add_carried(run);
        ctune_names_add(ans_smu, sizeof ans_smu, run);
    }
    if (j_boost(j)) {
        int pr = ctune_programs(pst, sizeof pst, cool, sizeof cool);
        if (pr != 0 && pst[0]) {
            snprintf(t, sizeof t, "WARNING: another program changes the kernel's power settings: %s. It may undo or fight the boost, EPP and highest clock SRS sets.\n"
                     "[Stop it myself first] changes nothing. [Carry on anyway] goes on with it running (your choice, written in the report).", pst);
            if (!choice("A power settings program", t, "Stop it myself first", "Carry on anyway")) { say(0, "Not started - you chose to stop %s yourself first.", pst); goto refused; }
            add_carried(pst);
            ctune_names_add(ans_ps, sizeof ans_ps, pst);
        }
    }
    if (ctune_write_ask(why, sizeof why)) {
        snprintf(t, sizeof t, "%s\nChange CPU settings anyway?", why);
        if (!choice("Another load is running", t, "No", "Yes")) { say(0, "Not started - you chose not to change CPU settings now: %s", why); goto refused; }
    }
    if (quiet_wait(j)) { say(0, "Not started - %s.", stop_asked(j) ? stop_words() : "the machine-check wait was not passed"); goto refused; }
    for (;;) {
        if (stop_asked(j)) { say(0, "Not started - %s.", stop_words()); if (S.open) { end_session(); return -1; } goto refused; }
        rc = ctune_begin_accept_all(&S, smu_ok ? ans_smu : NULL, 0, accepted_cur, accepted_lim, accepted_bst);
        if (rc == CTUNE_REFUSED && S.ask == CTUNE_ASK_SMU_TOOL && !asked_smu) {
            asked_smu = 1;
            if (!choice("Another SMU program", S.msg, "Stop it myself first", "Carry on anyway")) break;
            ctune_tools(run, sizeof run, boot, sizeof boot);
            smu_ok = 1;
            add_carried(run[0] ? run : "another SMU program");
            ctune_names_add(ans_smu, sizeof ans_smu, run);
            continue;
        }
        if (rc == CTUNE_REFUSED && S.ask == CTUNE_ASK_CURRENT && !asked_cur) {
            asked_cur = 1;
            if (choice("The CPU still holds test values", S.msg, "Cancel", "Keep them as start values")) {
                if (sv.prev_set.boost >= 0) {   /* one accept_current also clears the service's boost record: its own words and its own answer */
                    snprintf(t, sizeof t, "The same answer also clears the record of the last session's boost values (boost was %s then), so the PC's present boost, EPP "
                             "and highest clocks become the start values too.", sv.prev_set.boost ? "on" : "off");
                    if (!choice("The last session's boost values", t, "Cancel", "Keep them as start values")) break;
                    accepted_bst = 1;
                }
                accepted_cur = 1;
                continue;
            }
            break;
        }
        if (rc == CTUNE_OK && j_boost(j) && !S.boost_ok && S.boost_ask && !accepted_bst && !asked_b) {   /* (final review M-3) its own question when the record cannot be read */
            asked_b = 1;
            if (choice("Boost still holds test values", S.boost_why, "Cancel", "Keep them as start values")) {
                if (ctune_end(&S) != 0) { end_session(); say(1, "Not started - the session could not be ended before a new one: %s.%s", S.msg, S_locked ? " Press Back to BIOS values." : ""); return -1; }
                accepted_cur = 1;
                accepted_bst = 1;
                continue;
            }
        }
        if (rc == CTUNE_OK && j_lim(j) && !S.lim_ok && S.lim_ask && !accepted_lim && !asked_l) {
            asked_l = 1;
            if (choice("The limits still hold test values", S.lim_why, "Cancel", "Keep them as start values")) {
                if (ctune_end_wait(&S, ctune_return_wait_ms(&S)) != 0) { end_session(); say(1, "Not started - the session could not be ended before a new one: %s.%s", S.msg, S_locked ? " Press Back to BIOS values." : ""); return -1; }
                accepted_lim = 1;   /* only the limits' own answer (accept_current_limits) */
                continue;
            }
        }
        break;
    }
    if (rc != CTUNE_OK) {
        say(rc == CTUNE_UNKNOWN, "Not started - %s", S.msg[0] ? S.msg : "the service did not begin a session");
        if (S.open) return -1;   /* (an earlier session still held: nothing is sent; Back to BIOS values ends it, the lock stays for it) */
        goto refused;
    }
    if ((j_lim(j) && !S.lim_ok) || (j_boost(j) && !S.boost_ok)) {
        int l = j_lim(j) && !S.lim_ok;
        say(0, "Not started - %s are not available in this session: %s", l ? "the limits" : "boost, EPP and highest clocks",
            l ? (S.lim_why[0] ? S.lim_why : "the service did not say why") : (S.boost_why[0] ? S.boost_why : "the service did not say why"));
        end_session();
        return -1;
    }
    {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        snprintf(Vw.since, sizeof Vw.since, "%02d:%02d", tm.tm_hour, tm.tm_min);
    }
    post_view(NULL, 0);   /* (fix round 1, M1) the bar shows the session and Back while the first change is written */
    return 0;
refused:
    if (!S.open) { ctune_write_unlock(); S_locked = 0; }
    return -1;
}

/* (fix round 1, M2) nothing of this session is changed yet */
static int session_unchanged(void)
{
    int i;
    if (!S.dinit) return 1;
    if (S.v_cur.boost >= 0 || S.v_cur.epp[0]) return 0;
    for (i = 0; i < CS_LIM_N; i++) if (S.v_cur.lim[i] >= 0) return 0;
    for (i = 0; i < CT_MAX_CORES; i++) if (S.v_cur.co[i] != CS_CO_NONE || S.v_cur.max_mhz[i] >= 0) return 0;
    return S.lim_touched == 0;
}
/* a change declined (or stopped) after the begin: a session with nothing changed yet is ended, so nothing is held */
static void declined(void)
{
    if (S.open && session_unchanged()) {
        char n[700];
        snprintf(n, sizeof n, "%s", Vw.note);
        end_session();
        snprintf(Vw.note, sizeof Vw.note, "%s Nothing was changed, so the session was ended.", n);
        post_view(NULL, 0);
    }
}

static const char *rc_word(int rc)
{
    return rc == CTUNE_REFUSED ? "refused" : rc == CTUNE_STOPPED ? "stopped by the service (a safety stop)" : rc == CTUNE_LOST ? "lost (the service has no such session)" :
           rc == CTUNE_NOT_SENT ? "not sent" : "not confirmed";
}
/* the outcome of a set that did not go through; the session may be over */
static void set_failed(const char *what, int rc)
{
    char ap[400] = "";
    if (S.applied[0]) snprintf(ap, sizeof ap, " Applied before it stopped: %s (it goes back with Back to BIOS values).", S.applied);
    say(rc != CTUNE_REFUSED, "%s was %s: %s.%s", what, rc_word(rc), S.msg, ap);
    if (!S.open) { if (S.pub[0] && !S.returned) end_session(); unlock_if_over(); }
}

/* one limits request with its questions (CoolerControl on a raise, the SMU program before EVERY limit change); what names it in the words.
   0 = applied (rb), -1 = not sent or not applied (said) */
/* cool_once (fix round 1, M2; NULL = a manual Apply): a profile apply asks the CoolerControl question once; after "Carry on anyway" *cool_once
   is 1 and its later raising steps do not ask again (the SMU question, M13, is still asked before EVERY limit change) */
/* (release ruling 2026-12-10, owner-approved) PPT / TDC / EDC set ABOVE the session's start value (the BIOS value): allowed, but the user confirms
   first in a dialog that names the start value and the new one (up: ctune_lim_raised's text). Lowering never asks. 1 = go on */
#define RAISE_TITLE "Raise a limit above its start value?"
static int raise_ok(const char *up)
{
    char t[700];
    snprintf(t, sizeof t, "This sets %s. That is above the value the CPU had when the session began (normally the BIOS value). A higher limit lets "
                          "the CPU draw more power and make more heat. It is put back at the end of the session (Back to BIOS values).", up);
    return choice(RAISE_TITLE, t, "Do not raise", "Raise it");
}
/* raise_once (NULL = a manual Apply: asked here): a profile apply asks once before its first step (do_prof) and passes 1 */
static int lim_send(const job_t *j, const int lim[CS_LIM_N], const char *what, ctune_values *rb, int *cool_once, const int *raise_once)
{
    char run[160] = "", boot[300] = "", pst[300] = "", cool[200] = "", t[800];
    int rc, ignore = 0, asked = 0, i, raise = 0, cool_ok = 0;
    if (!(raise_once && *raise_once) && ctune_lim_raised(t, sizeof t, lim, S.v_start.lim) && !raise_ok(t)) {
        say(0, "%s was not sent - you chose not to raise a limit above its start value.", what);
        declined();
        return -1;
    }
    for (i = 0; i < CS_LIM_N; i++) if (lim[i] >= 0 && (S.v_start.lim[i] < 0 || lim[i] > S.v_start.lim[i])) raise = 1;
    if (raise && cool_once && *cool_once) cool_ok = 1;   /* this profile apply was answered already */
    else if (raise) {   /* R-11: CoolerControl when a limit is RAISED (lowering asks nothing) */
        ctune_programs(pst, sizeof pst, cool, sizeof cool);
        if (cool[0]) {
            snprintf(t, sizeof t, "%s%s: CoolerControl controls your CPU fans. Higher limits make more heat; check that its CPU fan curve follows the CPU temperature.",
                     !strncmp(cool, "unknown", 7) ? "SRS could not check whether CoolerControl runs " : "", cool);
            if (!choice("CoolerControl and a higher limit", t, "Stop it myself first", "Carry on anyway")) { say(0, "%s was not sent - a limit raised while CoolerControl controls the fans.", what); declined(); return -1; }
            cool_ok = 1;
            if (cool_once) *cool_once = 1;
        }
    }
    for (;;) {
        if (stop_asked(j)) { say(0, "%s was not sent - %s.", what, stop_words()); return -1; }
        rc = ctune_limits_set(&S, lim, ignore, rb);   /* without ignore_smu_tool first: the question comes before EVERY limit change (M13) */
        if (rc == CTUNE_REFUSED && S.ask == CTUNE_ASK_SMU_TOOL && !asked) {
            asked = 1;
            ctune_tools(run, sizeof run, boot, sizeof boot);
            snprintf(t, sizeof t, "Another SMU program is running (%s). A limit change while it runs can restart the PC at once. Stop it first, or carry on?", run[0] ? run : "another SMU program");
            if (choice("A limit change beside another SMU program", t, "Stop it myself first", "Carry on anyway")) { ignore = 1; add_carried(run[0] ? run : "another SMU program"); continue; }
            say(0, "%s was not sent - %s is running.", what, run[0] ? run : "another SMU program");
            declined();
            return -1;
        }
        break;
    }
    if (cool_ok && (rc == CTUNE_OK || rc == CTUNE_STOPPED || rc == CTUNE_UNKNOWN || S.lim_applied_have)) add_carried("CoolerControl (a limit raised)");
    if (rc == CTUNE_OK) return 0;
    set_failed(what, rc);
    return -1;
}
static void do_lim(const job_t *j)
{
    static ctune_values rb;
    char what[160], got[200];
    ctune_lim_text(what, sizeof what, j->lim, 0);
    if (lim_send(j, j->lim, what, &rb, NULL, NULL)) return;
    ctune_lim_text(got, sizeof got, rb.lim, 1);
    say(0, "Set %s. Read back: %s.", what, got);
}

/* one boost / EPP / highest clock request with its question (a kernel-power program not answered for yet). 0 = applied (rb), -1 = not (said) */
static int boost_send(const job_t *j, int boost, const char *epp, int max_mhz, int core, const char *what, ctune_values *rb)
{
    char pst[300] = "", cool[200] = "", t[700];
    int rc, ignore = 0, asked = 0;
    for (;;) {
        if (stop_asked(j)) { say(0, "%s was not sent - %s.", what, stop_words()); return -1; }
        rc = ctune_boost_set(&S, boost, epp && epp[0] ? epp : NULL, max_mhz, core, ignore, rb);
        if (rc == CTUNE_REFUSED && S.ask == CTUNE_ASK_PSTATE_TOOL && !asked) {
            asked = 1;
            ctune_programs(pst, sizeof pst, cool, sizeof cool);
            if (pst[0] && ctune_names_covered(pst, ans_ps)) { ignore = 1; continue; }   /* only programs the user already answered for (as the command line) */
            snprintf(t, sizeof t, "%s\n[Stop it myself first] changes nothing. [Carry on anyway] goes on with it running (your choice, written in the report).", S.msg);
            if (choice("A power settings program", t, "Stop it myself first", "Carry on anyway")) {
                ignore = 1;
                add_carried(pst[0] ? pst : "a kernel-power program");
                ctune_names_add(ans_ps, sizeof ans_ps, pst[0] ? pst : "a kernel-power program");
                continue;
            }
            say(0, "%s was not sent - you chose to stop %s yourself first.", what, pst[0] ? pst : "the other program");
            declined();
            return -1;
        }
        break;
    }
    if (rc == CTUNE_OK) return 0;
    set_failed(what, rc);
    return -1;
}
static void do_boost(const job_t *j)
{
    static ctune_values rb;
    char what[300] = "";
    if (j->boost >= 0) snprintf(what + strlen(what), sizeof what - strlen(what), "boost %s", j->boost ? "on" : "off");
    if (j->epp[0]) snprintf(what + strlen(what), sizeof what - strlen(what), "%sEPP %s", what[0] ? ", " : "", j->epp);
    if (j->max_mhz > 0) snprintf(what + strlen(what), sizeof what - strlen(what), "%s%s highest clock %d MHz", what[0] ? ", " : "", j->core >= 0 ? "one core's" : "every core's", j->max_mhz);
    if (boost_send(j, j->boost, j->epp, j->max_mhz, j->core, what, &rb)) return;
    say(0, "Set %s. Read back: boost %s, EPP %s.", what, rb.boost < 0 ? "not read" : rb.boost ? "on" : "off", rb.epp[0] ? rb.epp : "not read");
}

/* one core's CO with its question (an SMU program not answered for yet). 0 = applied, -1 = not (said) */
static int co_send(const job_t *j, int c, int v, const char *what)
{
    static cs_read rb;
    char run[160] = "", boot[300] = "";
    int rc, ignore = 0, asked = 0;
    for (;;) {
        if (stop_asked(j)) { say(0, "%s was not sent - %s.", what, stop_words()); return -1; }
        rc = ctune_set(&S, c, v, ignore, &rb);
        if (rc == CTUNE_REFUSED && S.ask == CTUNE_ASK_SMU_TOOL && !asked) {
            asked = 1;
            ctune_tools(run, sizeof run, boot, sizeof boot);
            if (run[0] && ctune_names_covered(run, ans_smu)) { ignore = 1; continue; }
            if (choice("Another SMU program", S.msg, "Stop it myself first", "Carry on anyway")) { ignore = 1; add_carried(run[0] ? run : "another SMU program"); continue; }
            say(0, "%s was not sent - you chose to stop %s yourself first.", what, run[0] ? run : "the SMU program");
            declined();
            return -1;
        }
        break;
    }
    if (rc != CTUNE_OK) { set_failed(what, rc); return -1; }
    ctune_cur_co(&S, c, &rb);
    return 0;
}
static void do_co(const job_t *j)
{
    char what[80];
    int k, pass;
    for (pass = 0; pass < 2; pass++)   /* the safe order: every core toward 0 first, then the ones away from 0 */
        for (k = 0; k < j->n; k++) {
            int c = j->cores[k], v = j->cos[k], i, cur = CS_CO_NONE;
            for (i = 0; i < S.n; i++) if (S.core[i] == c) cur = S.v_cur.co[c] != CS_CO_NONE ? S.v_cur.co[c] : S.start[i];
            if ((pass == 0) != (cur == CS_CO_NONE || v >= cur)) continue;
            snprintf(what, sizeof what, "Core %d CO %d", c, v);
            if (co_send(j, c, v, what)) return;
        }
    say(0, "Set the CO of %d core%s.", j->n, j->n == 1 ? "" : "s");
}

/* (Task 15; fix round 1, M5: shared with the page's preview) a session's values now: what SRS set (v_cur), else the start values. A value the
   session has no part for stays "not known" (the planner then takes the careful side). Reads only the struct it is given */
void cpw_values_now(const ctune_session *s, ctune_values *now)
{
    int i;
    ctune_values_clear(now);
    for (i = 0; i < s->n && i < CT_MAX_CORES; i++) {
        int c = s->core[i];
        now->core[i] = c;
        if (c < 0 || c >= CT_MAX_CORES) continue;
        now->co[c] = s->dinit && s->v_cur.co[c] != CS_CO_NONE ? s->v_cur.co[c] : s->start[i];
    }
    now->n = s->n;
    if (!s->dinit) return;
    if (s->lim_ok) for (i = 0; i < CS_LIM_N; i++) now->lim[i] = s->v_cur.lim[i] >= 0 ? s->v_cur.lim[i] : s->v_start.lim[i];
    if (s->boost_ok) {
        now->boost = s->v_cur.boost >= 0 ? s->v_cur.boost : s->v_start.boost;
        snprintf(now->epp, sizeof now->epp, "%s", s->v_cur.epp[0] ? s->v_cur.epp : s->v_start.epp);
        for (i = 0; i < CT_MAX_CORES; i++) now->max_mhz[i] = s->v_cur.max_mhz[i] >= 0 ? s->v_cur.max_mhz[i] : s->v_start.max_mhz[i];
    }
}
/* (fix round 1, I-1) two plans are the same steps in the same order */
static int same_plan(const cpw_step *a, int na, const cpw_step *b, int nb)
{
    int i;
    if (na != nb) return 0;
    for (i = 0; i < na; i++)
        if (a[i].kind != b[i].kind || a[i].idx != b[i].idx || (a[i].kind == CPW_STEP_EPP ? strcmp(a[i].epp, b[i].epp) != 0 : a[i].value != b[i].value)) return 0;
    return 1;
}

/* (Task 15) a profile: its steps in the SAFE-FIRST order (R-9: CO toward 0, limits lowered, CO away from 0, limits raised, boost, EPP, the
   highest clocks), planned on the session's own values, one request per step, each with its own questions. It stops at the first refusal, a
   declined question or a safety stop, and names the step; what was applied before stays live until Back to BIOS values */
#define PROF_STEPS CPW_PLAN_MAX
static void do_prof(const job_t *j)
{
    static ctune_values now, rb;
    static cpw_step st[PROF_STEPS];
    const cpw_profile *p = &j->prof;
    char why[300], what[300], one[120], done[900] = "";
    int n, i, r, cool_once = 0, raise_once = 0;
    cpw_values_now(&S, &now);
    n = cpw_prof_plan(p, &now, st, PROF_STEPS, why, sizeof why);
    if (n < 0) { say(1, "Profile \"%s\" was not applied - %s. Nothing was sent.", p->name, why); declined(); return; }
    for (i = 0; i < n; i++) {   /* a step whose kind has no part in this session: refused before the first step (never a send) */
        int lim = st[i].kind == CPW_STEP_LIM, bst = st[i].kind == CPW_STEP_BOOST || st[i].kind == CPW_STEP_EPP || st[i].kind == CPW_STEP_MAX;
        if ((lim && !(S.dinit && S.lim_ok)) || (bst && !(S.dinit && S.boost_ok))) {
            cpw_step_text(&st[i], one, sizeof one);
            say(0, "Profile \"%s\" was not applied - the plan changes %s, but %s are not available in this session: %s. Nothing was sent.", p->name, one,
                lim ? "the limits" : "boost, EPP and highest clocks", lim ? (S.lim_why[0] ? S.lim_why : "the service did not say why") : (S.boost_why[0] ? S.boost_why : "the service did not say why"));
            declined();
            return;
        }
    }
    if (!same_plan(st, n, j->psteps, j->pn)) {   /* (fix round 1, I-1) never a step the user did not see: nothing is sent */
        say(0, "Profile \"%s\" was not applied. The plan changed since you confirmed it - check it again (Show / compare shows the new steps). Nothing was sent.", p->name);
        declined();
        return;
    }
    if (n == 0) { say(0, "Profile \"%s\": nothing to change - every value of the profile is already set.", p->name); declined(); return; }
    {   /* (release ruling 2026-12-10) a profile that raises PPT / TDC / EDC above the start value: ONE question naming each, before any step */
        int up[CS_LIM_N] = { -1, -1, -1, -1 };
        char t[300];
        for (i = 0; i < n; i++) if (st[i].kind == CPW_STEP_LIM && st[i].idx >= 0 && st[i].idx < CS_LIM_N) up[st[i].idx] = st[i].value;
        if (ctune_lim_raised(t, sizeof t, up, S.v_start.lim)) {
            if (!raise_ok(t)) { say(0, "Profile \"%s\" was not applied - you chose not to raise a limit above its start value. Nothing was sent.", p->name); declined(); return; }
            raise_once = 1;
        }
    }
    for (i = 0; i < n; i++) {
        cpw_step_text(&st[i], one, sizeof one);
        snprintf(what, sizeof what, "Profile \"%s\", step %d of %d (%s)", p->name, i + 1, n, one);
        say(0, "Applying profile \"%s\": step %d of %d (%s)...", p->name, i + 1, n, one);
        switch (st[i].kind) {
        case CPW_STEP_CO: r = co_send(j, st[i].idx, st[i].value, what); break;
        case CPW_STEP_LIM: {
            int l[CS_LIM_N] = { -1, -1, -1, -1 };
            if (st[i].idx < 0 || st[i].idx >= CS_LIM_N) { say(1, "%s: a limit this build does not know.", what); r = -1; break; }
            l[st[i].idx] = st[i].value;
            r = lim_send(j, l, what, &rb, &cool_once, &raise_once);
            break;
        }
        case CPW_STEP_BOOST: r = boost_send(j, st[i].value, NULL, -1, -1, what, &rb); break;
        case CPW_STEP_EPP: r = boost_send(j, -1, st[i].epp, -1, -1, what, &rb); break;
        case CPW_STEP_MAX: r = boost_send(j, -1, NULL, st[i].value, st[i].idx, what, &rb); break;
        default: say(1, "%s: a step this build does not know.", what); r = -1; break;
        }
        if (r) {   /* the step's own words are said; add what the profile had applied before it */
            char n0[700], rng[24];
            snprintf(n0, sizeof n0, "%s", Vw.note);
            if (i > 1) snprintf(rng, sizeof rng, "steps 1-%d", i); else snprintf(rng, sizeof rng, "step 1");
            /* ("Nothing more was sent" comes before the list, so a long list cannot cut it off) */
            if (!i) snprintf(Vw.note, sizeof Vw.note, "%s Nothing more was sent. No step of the profile was applied.", n0);
            else if (S.open) snprintf(Vw.note, sizeof Vw.note, "%s Nothing more was sent. Applied before it stopped: %s (%s); %s live until Back to BIOS values.",
                                      n0, rng, done, i > 1 ? "they stay" : "it stays");
            else snprintf(Vw.note, sizeof Vw.note, "%s Nothing more was sent. The profile's %s (%s) had been applied; the session is over (see above).", n0, rng, done);
            post_view(NULL, 0);
            return;
        }
        snprintf(done + strlen(done), sizeof done - strlen(done), "%s%s", done[0] ? ", " : "", one);
    }
    say(0, "Applied profile \"%s\": %d step%s (%s), in the safe order. They stay live until Back to BIOS values.", p->name, n, n == 1 ? "" : "s", done);
}

static void job_change(const job_t *j)
{
    char why[400], t[500];
    if (stop_asked(j)) { say(0, "Not started - %s.", stop_words()); return; }
    if (g_atomic_int_get(&g_check_run)) { say(0, "Not sent - change CPU settings between tests: Check this CO is running on the Curve Optimizer tab."); return; }
    if (!S.open) {
        if (flow_begin(j)) return;
    } else {
        if (ctune_write_blocked(why, sizeof why)) { say(0, "Not sent - change CPU settings between tests: %s", why); return; }
        if (ctune_write_ask(why, sizeof why)) {
            snprintf(t, sizeof t, "%s\nChange CPU settings anyway?", why);
            if (!choice("Another load is running", t, "No", "Yes")) { say(0, "Not sent - you chose not to change CPU settings now: %s", why); return; }
        }
        if (quiet_wait(j)) { say(0, "Not sent - %s.", stop_asked(j) ? stop_words() : "the machine-check wait was not passed"); return; }
    }
    if (j->what == K_LIM) do_lim(j);
    else if (j->what == K_BOOST) do_boost(j);
    else if (j->what == K_PROF) do_prof(j);
    else do_co(j);
}

/* ================================================================ the worker: reading (between jobs) */
static const char *ps_root(void)
{
    const char *r = gtune_test_root();
    if (testing() && (!r || r[0] != '/')) return NULL;
    return r ? r : "";
}
static int quiet_total_s(void)
{
    const char *e = testing() ? getenv("SRS_TEST_CPUTUNE_QUIET_MS") : NULL;
    return e && atoi(e) > 0 ? (atoi(e) + 999) / 1000 : 15;
}
static void status_now(void)
{
    memset(&Vw.sv, 0, sizeof Vw.sv);
    Vw.svc_rc = ctune_status_d(&Vw.sv);
    Vw.have_svc = 1;
    if (!Vw.svc_rc && Vw.sv.prev) ctune_crash_sentence(Vw.sv.prev_raw[0] ? Vw.sv.prev_raw : NULL, Vw.crash, sizeof Vw.crash);
    else Vw.crash[0] = 0;
}
static void probe(int n)
{
    const char *root = ps_root();
    int left;
    if (n % 2 == 0 || !Vw.have_svc) status_now();
    Vw.blocked = ctune_write_blocked(Vw.blocked_why, sizeof Vw.blocked_why);
    Vw.ask = ctune_write_ask(Vw.ask_why, sizeof Vw.ask_why);
    Vw.other = !S_locked && rr_lock_busy("cpu-write.lock");
    if (Vw.other) snprintf(Vw.other_why, sizeof Vw.other_why, "another SRS window or command holds a live CPU session");
    left = ctune_quiet_left();
    if (left > 0 && (prev_left <= 0 || left > prev_left)) seen_mce_s = (long long)time(NULL) - (quiet_total_s() - left);
    prev_left = left;
    Vw.quiet = left;
    if (left > 0) {
        time_t st = (time_t)seen_mce_s;
        struct tm tm;
        localtime_r(&st, &tm);
        snprintf(Vw.quiet_why, sizeof Vw.quiet_why, "A machine-check error was seen at %02d:%02d:%02d: waiting %d s", tm.tm_hour, tm.tm_min, tm.tm_sec, left);
    } else if (left < 0) snprintf(Vw.quiet_why, sizeof Vw.quiet_why, "%s", ctune_quiet_why());
    else Vw.quiet_why[0] = 0;
    Vw.agreed = ctune_agreement_get(NULL, 0) == CPU_AGREEMENT_VERSION;
    Vw.ratio = ctune_real_mhz(1000) / 1000.0;
    memset(&Vw.ps, 0, sizeof Vw.ps);
    Vw.ps_ok = root && cpw_ps_read(root, &Vw.ps) >= 0 && Vw.ps.usable;
    Vw.drift[0] = 0;
    if (S.open && ctune_drift(&S, Vw.drift, sizeof Vw.drift) == 0) Vw.drift[0] = 0;
    if (!S.open && (!co_read_ms || mono_ms() - co_read_ms > 60000)) { g_mutex_lock(&W.mu); if (!W.co_due) W.co_due = 1; g_mutex_unlock(&W.mu); }   /* once a minute */
    post_view(NULL, 0);
}
/* (Task 14) A's CO read through the service (bounded, ~3 s): the values before a session, and the Core Cycler's CO line. On its own it is
   never made while another SMU program runs (as the Per core tab and the Core Cycler tab: their reads skip it too); the read a Check run
   asks for is made (as the Core Cycler tab's Start) */
static void co_read(int asked)
{
    static cs_read r;
    char wr[64] = "";
    if (!asked && gtune_cpu_co_writer(wr, sizeof wr)) {
        snprintf(Vw.co_skip, sizeof Vw.co_skip, "%s", wr);
        co_read_ms = mono_ms();
        post_view(NULL, 0);
        return;
    }
    Vw.co_skip[0] = 0;
    if (asked && testing() && getenv("SRS_TEST_CPW_CO_DELAY_MS")) g_usleep((gulong)atoi(getenv("SRS_TEST_CPW_CO_DELAY_MS")) * 1000);   /* tests: a slow read */
    memset(&r, 0, sizeof r);
    gtune_cpu_co(&r);
    Vw.co = r;
    Vw.co_gen++;
    if (!Vw.cpu_ok && r.state == COS_OK)   /* (Task 15) the CPU a profile is checked against: once, and only next to a read that was made */
        Vw.cpu_ok = ctune_cpu_id(Vw.cpu_model, sizeof Vw.cpu_model, &Vw.cpu_codename, &Vw.cpu_ncores) == 0;
    co_read_ms = mono_ms();
    post_view(NULL, 0);
}

static gpointer worker(gpointer d)
{
    long long next = 0;
    int n = 0;
    (void)d;
    for (;;) {
        job_t *j = NULL;
        int hb = 0, pr = 0, co = 0;
        g_mutex_lock(&W.mu);
        for (;;) {
            if ((j = g_queue_pop_head(&W.q))) { W.running = 1; break; }
            if (W.hb_due) { W.hb_due = 0; hb = 1; break; }
            if (W.co_due && W.shown && !W.quit) { co = W.co_due; W.co_due = 0; break; }
            if (W.shown && !W.quit && mono_ms() >= next) { pr = 1; break; }
            g_cond_wait_until(&W.cv, &W.mu, g_get_monotonic_time() + 200000);
        }
        g_mutex_unlock(&W.mu);
        if (hb) { hb_now(); post_view(NULL, 0); continue; }
        if (co) { co_read(co == 2); continue; }
        if (pr) { probe(n++); next = mono_ms() + CPW_PROBE_MS; continue; }
        Vw.busy = 1;
        post_view(NULL, 0);
        g_mutex_lock(&W.mu);
        if (j->kind == J_CHANGE && j->gen != W.win_gen) j->kind = -1;   /* its window closed before it ran: nothing is sent */
        g_mutex_unlock(&W.mu);
        if (j->kind == J_CHANGE) job_change(j);
        else if (j->kind == J_END) job_end();
        else if (j->kind == J_QUIET_OPEN) { ctune_quiet_open(); prev_left = 0; }
        else if (j->kind == J_QUIET_CLOSE) ctune_quiet_close();
        Vw.busy = 0;
        if (j->kind == J_CHANGE || j->kind == J_END) { n = 0; if (!S.open) { g_mutex_lock(&W.mu); if (!W.co_due) W.co_due = 1; g_mutex_unlock(&W.mu); } }   /* read the status (and, with no session, the CO) again at once */
        next = 0;
        post_view(NULL, 0);
        g_mutex_lock(&W.mu);
        W.running = 0;
        if (j->kind == J_END) W.done_gen++;
        g_cond_broadcast(&W.cv);
        g_mutex_unlock(&W.mu);
        g_free(j);
    }
    return NULL;
}

static void worker_start(void)
{
    if (W.th) return;
    g_mutex_init(&W.mu);
    g_cond_init(&W.cv);
    g_queue_init(&W.q);
    W.th = g_thread_new("srs-cpw-worker", worker, NULL);
}
static int enqueue(job_t *j)
{
    g_mutex_lock(&W.mu);
    if (W.quit) { g_mutex_unlock(&W.mu); g_free(j); return -1; }
    g_queue_push_tail(&W.q, j);
    g_cond_broadcast(&W.cv);
    g_mutex_unlock(&W.mu);
    return 0;
}
static int simple_job(int kind) { job_t *j = g_new0(job_t, 1); j->kind = kind; return enqueue(j); }

/* ================================================================ the GTK thread: the view */
typedef struct { cpw_view v; int open; ctune_session s; } vmsg;
static void refresh_all(void);

static gboolean view_apply(gpointer p)
{
    vmsg *m = p;
    V = m->v;
    V.s = m->s;
    V.open = m->open;
    if (strcmp(g_crash, V.crash)) { snprintf(g_crash, sizeof g_crash, "%s", V.crash); dismissed = 0; }   /* a new record shows again */
    g_free(m);
    refresh_all();
    return G_SOURCE_REMOVE;
}
/* (worker) a copy of the view and the session to the GTK thread */
static void post_view(const char *note, int red)
{
    vmsg *m = g_new0(vmsg, 1);
    if (note) { snprintf(Vw.note, sizeof Vw.note, "%s", note); Vw.note_red = red; }
    snprintf(Vw.choices, sizeof Vw.choices, "%s", carried);
    Vw.locked = S_locked;
    m->v = Vw;
    m->s = S;
    m->open = S.open;
    g_idle_add(view_apply, m);
}

const cpw_view *cpw_view_get(void) { return &V; }
const char *cpw_crash_text(void) { return g_crash; }

/* another SRS window or command holds a live session: cpu-write.lock held elsewhere, or a session in status that is not this window's */
static int other_holds(void)
{
    if (V.open) return 0;
    if (V.other) return 1;
    return V.have_svc && !V.svc_rc && V.sv.sess_open && (!V.s.pub[0] || strcmp(V.sv.sess_id, V.s.pub));
}
const char *cpw_gate_why(int kind)
{
    static char b[800];
    const ctune_svc *sv = &V.sv;
    int admin_missing;
    b[0] = 0;
    if (!V.have_svc) { snprintf(b, sizeof b, "Reading SRS's service..."); return b; }
    if (V.svc_rc) { snprintf(b, sizeof b, "Changes are greyed: %s", sv->state == GSD_ABSENT ? "SRS's GPU service is not set up or not running" : sv->msg[0] ? sv->msg : "SRS's service cannot be read"); return b; }
    /* an older service: whatever its agreement says, it cannot make these changes */
    if (kind == 0 && !sv->have_lim) { snprintf(b, sizeof b, "Changes are greyed: %s", sv->lim_why); return b; }
    if (kind == 1 && sv->proto_minor != GTN_NONE && sv->proto_minor < 9) { snprintf(b, sizeof b, "Changes are greyed: %s", sv->boost_why); return b; }
    admin_missing = sv->agreement != CPU_AGREEMENT_VERSION;
    if (admin_missing) {   /* the service's gates all say "no" until the administrator accepted: Apply asks for that (pkexec), or it cannot be asked */
        if (cpw_pkexec() && !*cpw_pkexec())
            snprintf(b, sizeof b, "Changes are greyed: SRS's service has not been given the administrator's acceptance of the CPU agreement yet, and pkexec is not installed to ask for it. "
                                  "In a terminal: sudo " SERVICE_PROGRAM " --setup " CPU_ACCEPT_OPT);
    } else if (!sv->write_ok) snprintf(b, sizeof b, "Changes are greyed: This CPU is read-only for SRS: %s", sv->write_why);
    else if (kind == 0 && !sv->lim_write_ok) snprintf(b, sizeof b, "Changes are greyed: %s", sv->lim_why);
    else if (kind == 1 && !sv->boost_write_ok) snprintf(b, sizeof b, "Changes are greyed: %s", sv->boost_why);
    if (b[0]) return b;
    if (other_holds()) snprintf(b, sizeof b, "Changes are greyed: live CPU changes are held by another SRS window or command; end them there first.");
    else if (g_atomic_int_get(&g_check_run))
        snprintf(b, sizeof b, "Change CPU settings between tests: Check this CO is running on the Curve Optimizer tab; wait for it or press Stop check there.");
    else if (V.blocked) snprintf(b, sizeof b, "Change CPU settings between tests: %s", V.blocked_why);
    else if (V.open && kind == 0 && !V.s.lim_ok) snprintf(b, sizeof b, "Limits are not available in this session: %s", V.s.lim_why[0] ? V.s.lim_why : "the service did not say why");
    else if (V.open && kind == 1 && !V.s.boost_ok) snprintf(b, sizeof b, "Boost, EPP and highest clocks are not available in this session: %s", V.s.boost_why[0] ? V.s.boost_why : "the service did not say why");
    return b;
}

/* ---- the session bar ---- */
typedef struct { GtkWidget *box, *banner, *ban_text, *dismiss, *live, *back, *drift, *note, *choices; } bar_t;

static void live_text(char *b, size_t n)
{
    const ctune_session *s = &V.s;
    size_t l = 0;
    int k = 0, i;
#define LT(...) do { if (l < n) l += (size_t)snprintf(b + l, n - l, "%s", k ? ", " : ""); if (l < n) l += (size_t)snprintf(b + l, n - l, __VA_ARGS__); k++; } while (0)
    l = (size_t)snprintf(b, n, "Live changes since %s: ", V.since[0] ? V.since : "the session began");
    if (s->dinit) {
        for (i = 0; i < CS_LIM_N; i++) if (s->v_cur.lim[i] >= 0 && s->v_cur.lim[i] != s->v_start.lim[i]) LT("%s %d %s", ctune_lim_name(i), s->v_cur.lim[i], ctune_lim_unit(i));
        for (i = 0; i < CT_MAX_CORES; i++) {
            int j, st = CS_CO_NONE;
            if (s->v_cur.co[i] == CS_CO_NONE) continue;
            for (j = 0; j < s->n; j++) if (s->core[j] == i) st = s->start[j];
            if (s->v_cur.co[i] != st) LT("core %d CO %d", i, s->v_cur.co[i]);
        }
        if (s->v_cur.boost >= 0 && s->v_cur.boost != s->v_start.boost) LT("boost %s", s->v_cur.boost ? "on" : "off");
        if (s->v_cur.epp[0] && strcmp(s->v_cur.epp, s->v_start.epp)) LT("EPP %s", s->v_cur.epp);
        for (i = 0; i < CT_MAX_CORES; i++) if (s->v_cur.max_mhz[i] >= 0 && s->v_cur.max_mhz[i] != s->v_start.max_mhz[i]) LT("core %d highest clock %d MHz", i, s->v_cur.max_mhz[i]);
    }
#undef LT
    if (!k && l < n) snprintf(b + l, n - l, "none yet (the session is open)");
}

static void markup(GtkWidget *l, const char *color, const char *t)
{
    if (color) { char *m = g_markup_printf_escaped("<span foreground=\"%s\">%s</span>", color, t); gtk_label_set_markup(GTK_LABEL(l), m); g_free(m); }
    else gtk_label_set_text(GTK_LABEL(l), t);
}

static void bar_refresh(bar_t *b)
{
    char t[1200];
    int held = V.open || (V.s.pub[0] && !V.s.returned && (V.s.open || V.s.returning || V.locked));
    if (V.crash[0] && !dismissed) { markup(b->ban_text, "#c01c28", V.crash); gtk_widget_show_all(b->banner); }
    else gtk_widget_hide(b->banner);
    if (V.open) live_text(t, sizeof t);
    else if (other_holds()) snprintf(t, sizeof t, "Live changes: held by another SRS window or command");
    else snprintf(t, sizeof t, "Live changes: none (BIOS values in use)");
    gtk_label_set_text(GTK_LABEL(b->live), t);
    gtk_widget_set_visible(b->back, held || V.open);
    gtk_widget_set_sensitive(b->back, TRUE);   /* never greyed for this window's own session (L11) */
    if (V.open && V.drift[0]) {
        snprintf(t, sizeof t, "Changed since SRS set it: %s (another program, or a sleep)", V.drift);
        markup(b->drift, "#b8860b", t);
        gtk_widget_show(b->drift);
    } else gtk_widget_hide(b->drift);
    if (V.busy && !V.note[0]) markup(b->note, NULL, "Working...");
    else markup(b->note, V.note_red ? "#c01c28" : NULL, V.note);
    if (V.open && V.choices[0]) { snprintf(t, sizeof t, "Your choices in this session: carried on with %s running.", V.choices); markup(b->choices, "#d9730d", t); gtk_widget_show(b->choices); }
    else gtk_widget_hide(b->choices);
}

static void on_back(GtkButton *bt, gpointer d) { (void)bt; (void)d; cpwc_back(); cpw_back_to_start(cpw_get()); }   /* (a Check run stops: its values are going) */
static void on_dismiss(GtkButton *bt, gpointer d) { (void)bt; (void)d; dismissed = 1; refresh_all(); }
static void bar_gone(GtkWidget *w, gpointer d) { (void)w; if (g_bars) g_ptr_array_remove(g_bars, d); g_free(d); }

static GtkWidget *lbl(void)
{
    GtkWidget *l = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 110);
    return l;
}

GtkWidget *cpw_bar_new(void)
{
    bar_t *b = g_new0(bar_t, 1);
    GtkWidget *row;
    b->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    b->banner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    b->ban_text = lbl();
    gtk_box_pack_start(GTK_BOX(b->banner), b->ban_text, TRUE, TRUE, 0);
    /* MNEMONIC-MENU: cpu-tuning-limits, cpu-tuning-co, cpu-tuning-profiles (the bar is on all three tabs) */
    b->dismiss = gtk_button_new_with_mnemonic("D_ismiss");
    gtk_box_pack_start(GTK_BOX(b->banner), b->dismiss, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    b->live = lbl();
    gtk_box_pack_start(GTK_BOX(row), b->live, TRUE, TRUE, 0);
    b->back = gtk_button_new_with_mnemonic("Back to _BIOS values");
    /* MNEMONIC-END */
    gtk_widget_set_tooltip_text(b->back, "End the live session: the service puts every value SRS changed back to its start value");
    gtk_box_pack_start(GTK_BOX(row), b->back, FALSE, FALSE, 0);
    b->drift = lbl();
    b->note = lbl();
    b->choices = lbl();
    gtk_box_pack_start(GTK_BOX(b->box), b->banner, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b->box), row, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b->box), b->drift, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b->box), b->choices, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b->box), b->note, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b->box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 4);
    gtk_widget_show_all(b->box);
    gtk_widget_set_no_show_all(b->banner, TRUE);
    gtk_widget_set_no_show_all(b->back, TRUE);
    gtk_widget_set_no_show_all(b->drift, TRUE);
    gtk_widget_set_no_show_all(b->choices, TRUE);
    gtk_widget_hide(b->banner);
    gtk_widget_hide(b->back);
    gtk_widget_hide(b->drift);
    gtk_widget_hide(b->choices);
    g_signal_connect(b->back, "clicked", G_CALLBACK(on_back), NULL);
    g_signal_connect(b->dismiss, "clicked", G_CALLBACK(on_dismiss), NULL);
    g_signal_connect(b->box, "destroy", G_CALLBACK(bar_gone), b);
    if (!g_bars) g_bars = g_ptr_array_new();
    g_ptr_array_add(g_bars, b);
    bar_refresh(b);
    return b->box;
}

static void refresh_all(void)
{
    guint i;
    for (i = 0; g_bars && i < g_bars->len; i++) bar_refresh(g_bars->pdata[i]);
    if (ctw_window()) { cpwl_refresh(); cpwc_refresh(); cpwp_refresh(); }
    if (g_cb) g_cb(g_cb_arg);
}

/* ================================================================ the public calls */
struct cpw_ctx { int dummy; };
static cpw_ctx g_ctx;
cpw_ctx *cpw_get(void) { return ctw_window() ? &g_ctx : NULL; }
void cpw_on_change(cpw_ctx *c, void (*cb)(void *), void *arg) { (void)c; g_cb = cb; g_cb_arg = arg; }

static int change_job(job_t *j)
{
    j->gen = g_win_gen;
    if (V.busy) { g_free(j); return -1; }
    V.busy = 1;   /* (the worker says so too; a second click before its first reading is not queued) */
    V.note[0] = 0;
    refresh_all();
    return enqueue(j);
}
int cpw_apply_limits(cpw_ctx *c, const int lim[CS_LIM_N], GtkWindow *parent)
{
    job_t *j = g_new0(job_t, 1);
    (void)c; (void)parent;
    j->kind = J_CHANGE; j->what = K_LIM;
    memcpy(j->lim, lim, sizeof j->lim);
    return change_job(j);
}
int cpw_apply_boost(cpw_ctx *c, int boost, const char *epp, int max_mhz, int core, GtkWindow *parent)
{
    job_t *j = g_new0(job_t, 1);
    (void)c; (void)parent;
    j->kind = J_CHANGE; j->what = K_BOOST;
    j->boost = boost; j->max_mhz = max_mhz; j->core = core;
    snprintf(j->epp, sizeof j->epp, "%s", epp ? epp : "");
    return change_job(j);
}
int cpw_apply_co(cpw_ctx *c, const int *core, const int *co, int n, GtkWindow *parent)
{
    job_t *j = g_new0(job_t, 1);
    int i;
    (void)c; (void)parent;
    j->kind = J_CHANGE; j->what = K_CO;
    for (i = 0; i < n && i < CT_MAX_CORES; i++) { j->cores[i] = core[i]; j->cos[i] = co[i]; }
    j->n = i;
    return change_job(j);
}
int cpw_apply_profile(cpw_ctx *c, const cpw_profile *p, const cpw_step *steps, int nsteps, GtkWindow *parent)
{
    job_t *j;
    int i;
    (void)c; (void)parent;
    if (nsteps < 0 || nsteps > CPW_PLAN_MAX || (nsteps && !steps)) return -1;
    j = g_new0(job_t, 1);
    j->kind = J_CHANGE; j->what = K_PROF;
    j->prof = *p;
    j->pn = nsteps;
    for (i = 0; i < nsteps; i++) j->psteps[i] = steps[i];
    for (i = 0; i < CT_MAX_CORES; i++) { if (p->v.co[i] != CS_CO_NONE) j->p_co = 1; if (p->v.max_mhz[i] != -1) j->p_boost = 1; }
    for (i = 0; i < CS_LIM_N; i++) if (p->v.lim[i] != -1) j->p_lim = 1;
    if (p->v.boost != -1 || p->v.epp[0]) j->p_boost = 1;
    return change_job(j);
}
int cpw_back_to_start(cpw_ctx *c) { (void)c; return simple_job(J_END); }   /* never gated: queued behind a running job */

/* (Task 14) the page's own stop check: SRS quits or the window closed (nothing new begins then) */
int cpw_closing(void)
{
    int r;
    if (!W.th) return !ctw_window();
    g_mutex_lock(&W.mu);
    r = W.quit || !W.win_gen || !ctw_window();
    g_mutex_unlock(&W.mu);
    return r;
}
void cpw_check_running(int running) { g_atomic_int_set(&g_check_run, running ? 1 : 0); }
int cpw_check_active(void) { return g_atomic_int_get(&g_check_run); }
void cpw_co_refresh(void)
{
    if (!W.th) return;
    g_mutex_lock(&W.mu);
    W.co_due = 2;   /* asked for: made also beside another SMU program */
    g_cond_broadcast(&W.cv);
    g_mutex_unlock(&W.mu);
}
/* (Task 14) a question on the GTK thread, in the same dialog as the worker's (the test script can answer it). 1 = yes */
int cpw_ask_here(const char *title, const char *text, const char *no, const char *yes)
{
    GtkWidget *box, *d;
    if (cpw_closing()) return 0;
    d = dlg_new(title, &box, no, yes);
    dlg_text(box, title, 1);
    dlg_text(box, text, 0);
    return dlg_run(d) == GTK_RESPONSE_OK && !cpw_closing();
}

/* (Task 15) a name typed into an entry (Save, Rename), in the same dialog style. 1 = yes (out = the text) */
int cpw_ask_name(const char *title, const char *text, const char *yes, const char *initial, char *out, size_t n)
{
    GtkWidget *box, *d, *e;
    int r;
    if (n) out[0] = 0;
    if (cpw_closing()) return 0;
    d = dlg_new(title, &box, "Cancel", yes);
    dlg_text(box, title, 1);
    dlg_text(box, text, 0);
    e = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(e), 64);
    gtk_entry_set_text(GTK_ENTRY(e), initial ? initial : "");
    gtk_widget_set_margin_top(e, 6);
    gtk_box_pack_start(GTK_BOX(box), e, FALSE, FALSE, 0);
    r = gtd_run(&d, NULL, &g_dlg) == GTK_RESPONSE_OK;
    if (r && d && n) snprintf(out, n, "%s", gtk_entry_get_text(GTK_ENTRY(e)));   /* (read while the dialog is still there) */
    gtd_end(&d);
    return r && !cpw_closing();
}
/* (Task 15) a question with a table in a fixed-width font (the comparison and the steps) */
int cpw_ask_mono(const char *title, const char *text, const char *mono, const char *no, const char *yes)
{
    GtkWidget *box, *d, *l, *sw;
    char *m;
    if (cpw_closing()) return 0;
    d = dlg_new(title, &box, no, yes);
    dlg_text(box, title, 1);
    dlg_text(box, text, 0);
    l = gtk_label_new(NULL);
    m = g_markup_printf_escaped("<tt>%s</tt>", mono ? mono : "");
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_free(m);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_label_set_yalign(GTK_LABEL(l), 0);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 280);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(sw), TRUE);
    gtk_container_add(GTK_CONTAINER(sw), l);
    gtk_widget_set_margin_top(sw, 6);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
    return dlg_run(d) == GTK_RESPONSE_OK && !cpw_closing();
}

/* the heartbeat's tick: the main loop only raises the flag (a hung main loop raises nothing) */
static int hb_ms(void)
{
    const char *e = testing() ? getenv("SRS_TEST_CPUTUNE_HB_MS") : NULL;
    return e && atoi(e) > 0 ? atoi(e) : 5000;
}
static gboolean hb_tick(gpointer d)
{
    (void)d;
    if (!W.th) return G_SOURCE_CONTINUE;
    g_mutex_lock(&W.mu);
    W.hb_due = 1;
    g_cond_broadcast(&W.cv);
    g_mutex_unlock(&W.mu);
    return G_SOURCE_CONTINUE;
}
static gboolean ui_tick(gpointer d) { (void)d; if (ctw_window()) refresh_all(); return G_SOURCE_CONTINUE; }

/* (final review M-5) the note SRS shows while a quit waits for the start values to go back: a modal window, so nothing else is clicked meanwhile */
static int note_after_ms(void)
{
    const char *e = testing() ? getenv("SRS_TEST_CPW_NOTE_MS") : NULL;
    return e && atoi(e) >= 0 && e[0] ? atoi(e) : 1500;
}
static GtkWidget *note_new(GtkWidget **bar, GtkWidget **lab)
{
    GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL), *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *h, *t;
    gtk_window_set_title(GTK_WINDOW(w), "Putting the start values back");
    if (top()) gtk_window_set_transient_for(GTK_WINDOW(w), top());
    gtk_window_set_modal(GTK_WINDOW(w), TRUE);
    gtk_window_set_deletable(GTK_WINDOW(w), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(w), FALSE);
    gtk_window_set_position(GTK_WINDOW(w), GTK_WIN_POS_CENTER);
    gtk_container_set_border_width(GTK_CONTAINER(b), 16);
    h = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(h), "<b>Putting the start values back...</b>");
    gtk_label_set_xalign(GTK_LABEL(h), 0);
    t = gtk_label_new("SRS is putting your CPU settings back to what they were before it changed them, and checking that they are back.\n"
                      "This can take a few minutes when a PBO limit was changed. SRS closes by itself when it is done; please wait.");
    gtk_label_set_xalign(GTK_LABEL(t), 0);
    gtk_label_set_line_wrap(GTK_LABEL(t), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(t), 60);
    *bar = gtk_progress_bar_new();
    *lab = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(*lab), 0);
    gtk_box_pack_start(GTK_BOX(b), h, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b), t, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b), *bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(b), *lab, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), b);
    gtk_widget_show_all(w);
    return w;
}
static void note_tick(GtkWidget *bar, GtkWidget *lab, gint64 secs)
{
    char t[80];
    if (!bar || !lab) return;
    gtk_progress_bar_pulse(GTK_PROGRESS_BAR(bar));
    snprintf(t, sizeof t, "Waiting for the service: %lld s", (long long)secs);
    gtk_label_set_text(GTK_LABEL(lab), t);
}

void cpw_shutdown(void)
{
    gint64 until;
    int want;
    cpwc_shutdown();   /* (Task 14) a Check this CO run stops first (its record says "stopped"), before the start values go back */
    if (!W.th) return;
    g_mutex_lock(&W.mu);
    if (W.quit) { g_mutex_unlock(&W.mu); return; }
    {   /* (fix round 1, I-1) a change not started yet is dropped: nothing new begins or is written once SRS quits */
        GList *l, *nx;
        int ends = 0;
        for (l = W.q.head; l; l = nx) {
            nx = l->next;
            if (((job_t *)l->data)->kind == J_CHANGE) { g_free(l->data); g_queue_delete_link(&W.q, l); }
            else if (((job_t *)l->data)->kind == J_END) ends++;
        }
        want = W.done_gen + 1 + ends;   /* every END already queued, and this one */
    }
    W.win_gen = 0;
    {
        job_t *j = g_new0(job_t, 1);
        j->kind = J_END;
        g_queue_push_tail(&W.q, j);
    }
    W.quit = 1;   /* every open question is answered "no"; nothing new is queued */
    W.shown = 0;
    g_cond_broadcast(&W.cv);
    /* bounded: a set under way (its own wait) and the end with the limits' return. The return itself is not shortened or skipped. (final review M-5) When it
       takes longer than a moment, a small window says so and is kept alive from this loop (a pulse and the seconds), so SRS does not look hung while it waits */
    until = g_get_monotonic_time() + (gint64)(ctune_return_wait_ms(&V.s) + (V.busy ? ctune_set_wait_ms(CS_LIM_N) : 0) + 5000) * 1000;
    {
        gint64 t_begin = g_get_monotonic_time(), after = (gint64)note_after_ms() * 1000;
        GtkWidget *note = NULL, *bar = NULL, *lab = NULL;
        while (W.done_gen < want) {
            gint64 now, slice;
            int jobs_left = g_queue_get_length(&W.q) > 0 || W.running;
            if (!jobs_left) break;
            now = g_get_monotonic_time();
            if (now >= until) break;
            slice = now + 100000 < until ? now + 100000 : until;
            g_cond_wait_until(&W.cv, &W.mu, slice);   /* FALSE = this slice ended: look again (the overall bound is `until`) */
            if (W.done_gen >= want) break;
            if (g_get_monotonic_time() - t_begin < after || !gdk_display_get_default()) continue;
            g_mutex_unlock(&W.mu);   /* the window is drawn and the events it needs are handled with the worker free to go on */
            if (!note) { note = note_new(&bar, &lab); if (testing()) fprintf(stderr, "SRS-TEST: cpu writes: shutdown note shown\n"); }
            note_tick(bar, lab, (g_get_monotonic_time() - t_begin) / 1000000);
            while (gtk_events_pending()) gtk_main_iteration_do(FALSE);
            g_mutex_lock(&W.mu);
        }
        if (note) {
            g_mutex_unlock(&W.mu);
            gtk_widget_destroy(note);
            while (gtk_events_pending()) gtk_main_iteration_do(FALSE);
            g_mutex_lock(&W.mu);
        }
    }
    g_mutex_unlock(&W.mu);
    if (testing()) fprintf(stderr, "SRS-TEST: cpu writes: shutdown done\n");
}

/* ================================================================ the build hook and the window's end */
static void script_start(void);
static void on_win_destroy(GtkWidget *w, gpointer d)
{
    (void)w;
    if (GPOINTER_TO_INT(d) != g_win_gen) return;
    cpwc_closed();   /* (Task 14) a Check this CO run stops (waits), before the start values go back */
    cpwl_closed();
    cpwp_closed();
    g_mutex_lock(&W.mu);
    W.shown = 0;
    W.win_gen = 0;
    g_mutex_unlock(&W.mu);
    simple_job(J_END);          /* the window closed: the start values go back */
    simple_job(J_QUIET_CLOSE);
}

void cpw_pages_install(void)
{
    static const int tabs[3] = { CTW_TAB_LIMITS, CTW_TAB_CO, CTW_TAB_PROFILES };
    GtkWidget *w = ctw_window(), *box;
    int i;
    if (!w || W.quit) return;
    worker_start();
    for (i = 0; i < 3; i++) {
        if (!(box = ctw_tab_box(tabs[i]))) continue;
        GtkWidget *bar = cpw_bar_new();
        gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(box), bar, 0);   /* the session bar on top of the page */
        if (tabs[i] == CTW_TAB_LIMITS) {
            gtk_box_pack_start(GTK_BOX(box), cpw_limits_page(), FALSE, FALSE, 0);
            ctw_ro_hide(CTW_TAB_LIMITS, 1);   /* D's controls are here: C's limit and boost rows and its "with CPU writes" line go (M6, M9) */
        }
        if (tabs[i] == CTW_TAB_CO) gtk_box_pack_start(GTK_BOX(box), cpw_co_page(), FALSE, FALSE, 0);   /* (Task 14) under C's read-only table and its Open CO Search */
        if (tabs[i] == CTW_TAB_PROFILES) {   /* (Task 15) under C's "Values in effect now"; C's "Saved profiles arrive with CPU writes." goes (M9) */
            gtk_box_pack_start(GTK_BOX(box), cpw_profiles_page(), TRUE, TRUE, 0);
            ctw_ro_hide(CTW_TAB_PROFILES, 1);
        }
    }
    g_win_gen++;
    g_signal_connect(w, "destroy", G_CALLBACK(on_win_destroy), GINT_TO_POINTER(g_win_gen));
    simple_job(J_QUIET_OPEN);   /* the quiet watch opens with the window (M15): its kept-log scan sees a machine check from before */
    g_mutex_lock(&W.mu);
    W.shown = 1;
    if (!W.co_due) W.co_due = 1;   /* (Task 14) the CO as the window opens */
    W.win_gen = g_win_gen;
    g_cond_broadcast(&W.cv);
    g_mutex_unlock(&W.mu);
    if (!g_tick) g_tick = g_timeout_add(1000, ui_tick, NULL);
    if (!g_hbtick) g_hbtick = g_timeout_add(hb_ms(), hb_tick, NULL);
    script_start();
}

/* C's one build hook (cpu_tuning_gui.h declares it weak; this is the only definition in srs-gui, IR-15 (b)) */
void ctw_install_pages(void) { cpw_pages_install(); }

/* ================================================================ tests (SRS_TESTING=1, gtd_test_hooks_ok(1), SRS_TEST_CPW_SCRIPT) */
static char **g_ts;
static int g_tl, g_tclick;
static FILE *g_tlog;

static void walk_vis(GtkWidget *w, FILE *f, const char *pre)
{
    GList *l, *k;
    if (!gtk_widget_get_visible(w)) return;
    if (GTK_IS_LABEL(w) && gtk_label_get_text(GTK_LABEL(w))[0]) fprintf(f, "%s%s\n", pre, gtk_label_get_text(GTK_LABEL(w)));
    if (GTK_IS_ENTRY(w)) fprintf(f, "%s[input]\n", pre);
    if (!GTK_IS_CONTAINER(w)) return;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k; k = k->next) walk_vis(k->data, f, pre);
    g_list_free(l);
}
static void dlg_dump_w(GtkWidget *w, gpointer d)
{
    FILE *f = d;
    if (!gtk_widget_get_visible(w) && !GTK_IS_WINDOW(w)) return;
    if (GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) { fprintf(f, "  button: %s%s\n", gtk_button_get_label(GTK_BUTTON(w)) ? gtk_button_get_label(GTK_BUTTON(w)) : "", gtk_widget_is_sensitive(w) ? "" : " (greyed)"); return; }
    if (GTK_IS_CHECK_BUTTON(w)) { fprintf(f, "  tick: %s\n", gtk_button_get_label(GTK_BUTTON(w))); return; }
    if (GTK_IS_ENTRY(w)) { fprintf(f, "  entry: %s\n", gtk_entry_get_text(GTK_ENTRY(w))); return; }
    if (GTK_IS_LABEL(w)) { fprintf(f, "  text: %s\n", gtk_label_get_text(GTK_LABEL(w))); return; }
    if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), dlg_dump_w, d);
}
static void dlg_walk(GtkWidget *w, int kind, int *i, int want, GtkWidget **hit)
{
    GList *l, *k;
    if (!w || *hit) return;
    if (kind == 3 && GTK_IS_BUTTON(w) && !GTK_IS_CHECK_BUTTON(w)) { if ((*i)++ == want) *hit = w; return; }
    if (kind == 1 && GTK_IS_CHECK_BUTTON(w)) { if ((*i)++ == want) *hit = w; return; }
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

static void tdump(void)
{
    GtkWidget *w = ctw_window(), *lb = ctw_tab_box(CTW_TAB_LIMITS);
    int ww = 0, h = 0, mn = 0, nat = 0;
    char t[1200];
    fprintf(g_tlog, "window: %s\n", w ? "open" : "(none)");
    fprintf(g_tlog, "session: %s\n", V.open ? "open" : "none");
    fprintf(g_tlog, "busy: %d\n", V.busy);
    if (V.open) live_text(t, sizeof t);
    else if (other_holds()) snprintf(t, sizeof t, "Live changes: held by another SRS window or command");
    else snprintf(t, sizeof t, "Live changes: none (BIOS values in use)");
    fprintf(g_tlog, "bar: %s\n", t);
    fprintf(g_tlog, "svc: rc %d state %d minor %d agreement %d write %d (%s) lim %d/%d (%s) boost %d (%s) session %d %s\n", V.svc_rc, V.sv.state, V.sv.proto_minor, V.sv.agreement,
            V.sv.write_ok, V.sv.write_why, V.sv.have_lim, V.sv.lim_write_ok, V.sv.lim_why, V.sv.boost_write_ok, V.sv.boost_why, V.sv.sess_open, V.sv.sess_id);
    fprintf(g_tlog, "back: %s\n", !g_bars || !g_bars->len ? "none" : !gtk_widget_get_visible(((bar_t *)g_bars->pdata[0])->back) ? "hidden" :
            gtk_widget_is_sensitive(((bar_t *)g_bars->pdata[0])->back) ? "enabled" : "greyed");
    fprintf(g_tlog, "drift: %s\n", V.open && V.drift[0] ? V.drift : "");
    fprintf(g_tlog, "note: %s\n", V.note);
    fprintf(g_tlog, "choices: %s\n", V.choices);
    fprintf(g_tlog, "banner: %s\n", V.crash[0] && !dismissed ? V.crash : "");
    fprintf(g_tlog, "earlier-json: %s\n", V.have_svc && !V.svc_rc && V.sv.prev ? V.sv.prev_raw : "");
    fprintf(g_tlog, "bars: %u\n", g_bars ? g_bars->len : 0);
    fprintf(g_tlog, "gate limits: %s\n", cpw_gate_why(0));
    fprintf(g_tlog, "gate boost: %s\n", cpw_gate_why(1));
    fprintf(g_tlog, "quiet: %d %s\n", V.quiet, V.quiet_why);
    cpwl_dump(g_tlog);
    cpwc_dump(g_tlog);
    cpwp_dump(g_tlog);
    if (lb) walk_vis(lb, g_tlog, "vis: ");
    if (ctw_tab_box(CTW_TAB_PROFILES)) walk_vis(ctw_tab_box(CTW_TAB_PROFILES), g_tlog, "ptab: ");   /* (Task 15) the Profiles tab as shown ("ptab:", not "...vis:": the Limits checks grep "vis: ..." as text) */
    if (w) {
        gtk_window_get_size(GTK_WINDOW(w), &ww, &h);
        gtk_widget_get_preferred_width(w, &mn, &nat);
        fprintf(g_tlog, "window width: %d (smallest %d, natural %d)\n", ww, mn, nat);
    }
    fprintf(g_tlog, "end dump\n");
    fflush(g_tlog);
}

static void quit_srs(void)
{
    GList *l, *k, *keep = NULL;
    int n = 0;
    l = gtk_window_list_toplevels();
    for (k = l; k; k = k->next) {
        if (k->data != (gpointer)ctw_window() && GTK_IS_WINDOW(k->data) && !ctw_own_toplevel(k->data) && gtk_widget_get_visible(GTK_WIDGET(k->data)))
            if (getenv("SRS_TESTING")) fprintf(stderr, "SRS-TEST: quit leaves GTK's own window alone: %s\n", G_OBJECT_TYPE_NAME(k->data));   /* tooltip, popup, tray plug */
        if (k->data != (gpointer)ctw_window() && ctw_own_toplevel(k->data) && gtk_widget_get_visible(GTK_WIDGET(k->data))) keep = g_list_prepend(keep, g_object_ref(k->data));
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

static gboolean idle_click(gpointer d) { g_tclick = 0; if (GTK_IS_BUTTON(d)) gtk_button_clicked(GTK_BUTTON(d)); g_object_unref(d); return G_SOURCE_REMOVE; }
void cpw_test_click(GtkWidget *b) { g_tclick = 1; g_idle_add(idle_click, g_object_ref(b)); }

static gboolean script_tick(gpointer d)
{
    char *l, cmd[40] = "", a1[200] = "", rest[600] = "";
    static int tries;
    static gint64 until;
    (void)d;
    if (g_tclick) return G_SOURCE_CONTINUE;
    if (!(l = g_ts[g_tl])) { fprintf(g_tlog, "script: end\n"); fflush(g_tlog); return G_SOURCE_REMOVE; }
    g_tl++;
    if (!*l || *l == '#') return G_SOURCE_CONTINUE;
    sscanf(l, "%39s %199s %599[^\n]", cmd, a1, rest);
    if (!strcmp(cmd, "pause")) {
        if (!until) until = g_get_monotonic_time() + (gint64)atoi(a1) * 1000;
        if (g_get_monotonic_time() < until) { g_tl--; return G_SOURCE_CONTINUE; }
        until = 0;
        return G_SOURCE_CONTINUE;
    }
    if (!strncmp(cmd, "wait-", 5)) {   /* wait-X [TEXT] S: at most S seconds */
        char *sp = strrchr(l, ' ');
        int secs = sp ? atoi(sp + 1) : 10, done = 0;
        char txt[400] = "";
        if (sp && (size_t)(sp - l) > strlen(cmd) + 1) { snprintf(txt, sizeof txt, "%.*s", (int)(sp - l - strlen(cmd) - 1), l + strlen(cmd) + 1); }
        if (!strcmp(cmd, "wait-view")) done = V.have_svc && !V.busy;
        else if (!strcmp(cmd, "wait-idle")) done = !V.busy && !g_dlg && !W.running && !g_queue_get_length(&W.q);
        else if (!strcmp(cmd, "wait-dialog")) done = g_dlg != NULL;
        else if (!strcmp(cmd, "wait-dialog-title")) done = g_dlg && !strcmp(gtk_window_get_title(GTK_WINDOW(g_dlg)), txt);
        else if (!strcmp(cmd, "wait-open")) done = V.open && !V.busy;
        else if (!strcmp(cmd, "wait-closed")) done = !V.open && !V.busy;
        else if (!strcmp(cmd, "wait-note")) done = strstr(V.note, txt) != NULL;
        else if (!strcmp(cmd, "wait-drift")) done = V.open && V.drift[0];
        else if (!strcmp(cmd, "wait-quiet")) done = V.quiet == 0;
        else if (!strcmp(cmd, "wait-mce")) done = V.quiet > 0;
        else if (!strcmp(cmd, "wait-file")) done = access(txt, F_OK) == 0;
        else if (!strcmp(cmd, "wait-tooltip")) {   /* a GtkTooltipWindow is shown (GTK's, not ours): the quit that follows must leave it alone */
            GList *tl = gtk_window_list_toplevels(), *tk;
            for (tk = tl; tk; tk = tk->next) if (!strcmp(G_OBJECT_TYPE_NAME(tk->data), "GtkTooltipWindow") && gtk_widget_get_visible(GTK_WIDGET(tk->data))) done = 1;
            g_list_free(tl);
        }
        else if (!strcmp(cmd, "wait-banner")) done = V.crash[0] != 0;
        else if (!cpwc_wait(cmd, txt, &done) && !cpwp_wait(cmd, txt, &done)) { fprintf(g_tlog, "script: unknown wait %s\n", cmd); return G_SOURCE_CONTINUE; }
        if (!done && tries++ < secs * 10) { g_tl--; return G_SOURCE_CONTINUE; }
        fprintf(g_tlog, "%s: %s after %.1f s\n", cmd, done ? "yes" : "NO (timed out)", tries / 10.0);
        tries = 0;
        fflush(g_tlog);
        return G_SOURCE_CONTINUE;
    }
    fprintf(g_tlog, "> %s\n", l);
    if (!strcmp(cmd, "dump")) tdump();
    else if (!strcmp(cmd, "mark")) { }
    else if (!strcmp(cmd, "dialog")) {
        if (!g_dlg) fprintf(g_tlog, "dialog: none\n");
        else { fprintf(g_tlog, "dialog: %s\n", gtk_window_get_title(GTK_WINDOW(g_dlg))); gtk_container_forall(GTK_CONTAINER(g_dlg), dlg_dump_w, g_tlog); }
    } else if (!strcmp(cmd, "dialog-type") || !strcmp(cmd, "dialog-tick")) {
        GtkWidget *w = dlg_nth(!strcmp(cmd, "dialog-type") ? 0 : 1, atoi(a1));
        if (!w) fprintf(g_tlog, "%s: nothing\n", cmd);
        else if (GTK_IS_ENTRY(w)) gtk_entry_set_text(GTK_ENTRY(w), rest);
        else gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)));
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
    } else if (!strcmp(cmd, "back")) {
        bar_t *b = g_bars && g_bars->len ? g_bars->pdata[0] : NULL;
        if (!b || !gtk_widget_get_visible(b->back)) fprintf(g_tlog, "back: hidden\n");
        else if (!gtk_widget_is_sensitive(b->back)) fprintf(g_tlog, "back: greyed\n");
        else { gtk_button_clicked(GTK_BUTTON(b->back)); fprintf(g_tlog, "back: pressed\n"); }
    } else if (!strcmp(cmd, "dismiss")) {
        bar_t *b = g_bars && g_bars->len ? g_bars->pdata[0] : NULL;
        if (b) gtk_button_clicked(GTK_BUTTON(b->dismiss));
    } else if (!strcmp(cmd, "popup")) {   /* a GTK-style popup toplevel (as a menu's): the quit must leave it alone */
        GtkWidget *pw = gtk_window_new(GTK_WINDOW_POPUP);
        gtk_window_set_default_size(GTK_WINDOW(pw), 40, 20);
        gtk_widget_show(pw);
    } else if (!strcmp(cmd, "stall")) g_usleep((gulong)atoi(a1) * 1000);   /* the main loop hangs (M17): no heartbeat tick runs */
    else if (!strcmp(cmd, "close")) { if (ctw_window()) gtk_window_close(GTK_WINDOW(ctw_window())); }   /* as the close button: delete-event first (C's close question, D's handler), then the destroy */
    else if (!strcmp(cmd, "quit")) { fprintf(g_tlog, "script: quit\n"); fflush(g_tlog); quit_srs(); return G_SOURCE_REMOVE; }
    else if (!strcmp(cmd, "touch")) { FILE *f = fopen(a1, "w"); if (f) fclose(f); }
    else if (!cpwc_script(cmd, a1, rest, g_tlog) && !cpwl_script(cmd, a1, rest, g_tlog) && !cpwp_script(cmd, a1, rest, g_tlog)) fprintf(g_tlog, "script: unknown command %s\n", cmd);
    fflush(g_tlog);
    return G_SOURCE_CONTINUE;
}

static void script_start(void)
{
    const char *sf = getenv("SRS_TEST_CPW_SCRIPT"), *lf = getenv("SRS_TEST_CPW_LOG");
    char *text = NULL;
    static int started;
    if (started || !hooks_ok() || !sf || !lf) return;
    if (!g_file_get_contents(sf, &text, NULL, NULL)) return;
    started = 1;
    g_ts = g_strsplit(text, "\n", -1);
    g_free(text);
    if (!(g_tlog = fopen(lf, "w"))) return;
    g_timeout_add(100, script_tick, NULL);
}
