/* cpw_co_gui.c - the CPU Tuning window's Curve Optimizer page, chain D's controls (SRS 4.0 "CPU writes", Task 14); see cpw_gui.h.
 *
 * Packed into chain C's Curve Optimizer tab under C's read-only CO table and C's plain "Open CO Search" button (the CO search stays tab 4
 * of Benchmarks & Stress: there is no second search UI here). Two parts:
 *
 *   The per-core table: Core / Start (BIOS) / Now / Set to / Check. "Set to" runs from the session floor (srs-burnerd's cpu-co-floor, the
 *   status or begin answer) to 0. A positive value is refused in the cell ("SRS never sets a CO above 0"), EXCEPT the core's own start value,
 *   which the cell always accepts (the return of that core, L2; below the floor too). [Apply] sends only the cores whose value changes,
 *   through cpw_apply_co (cpw_gui.c's worker: toward 0 first). The table is greyed while another load runs (ctune_write_blocked: a CO search,
 *   a check, the Core Cycler ...; the service's cpu-session-active is the backstop).
 *
 *   [Check this CO]: on the values in use now and the ticked cores (by default the cores whose value differs from their start value), the
 *   Checks tab's clock-stretch check (C's cpk_start, CPK_STRETCH; CPK_ASK is asked here and started again with asked = 1), then the Core
 *   Cycler's Standard set (cc_start). It writes nothing; the live session stays open (its heartbeat runs from the main loop). Requests IR-6 /
 *   IR-14 (the owners' front ends) are not provided, so this page wires itself what those front ends would (the brief's fallback): the load
 *   test terms (read from SRSDEF.ini, the same words), bench.lock for the whole run (bench_lock_take / _release, as cmd_cycle; the main
 *   window counts a CPU check as a load, so it keeps it), the Core Cycler part started in the same main-loop callback that sees the
 *   clock-stretch part end (near that end the callback holds the main loop, at most HOLD_MAX_MS, so the main window's 1 s load_ui_update
 *   cannot let go of bench.lock in the instant when neither part counts as running; the CO reading goes with it only if it has come), lg_blocked(LG_CYCLER) + lg_ask(LG_CYCLER) and the
 *   own window's benchmark before cc_start, D's Apply greyed on every D tab for the whole run (cpw_check_running), the run polled from the
 *   main loop, "Stop it / Keep running" when the window's close button is pressed during the Core Cycler part (C's own question covers its
 *   check), and the run stopped when the window closes, SRS quits and on SIGTERM / SIGHUP / SIGINT (cpwc_closed, cpwc_shutdown). A wrong
 *   result or a machine-check error in the clock-stretch part ends the run: the Core Cycler part does not start.
 *   cpk_* and cc_* are called from the GTK thread only (cpk_start's gate thread; one cc_* caller), except cc_stop for the Stop button,
 *   which runs in a thread of its own while the main thread calls no cc_* (as the Core Cycler tab does).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpw_gui.h"
#include "bench.h"
#include "burner.h"         /* burn_gpu_running */
#include "cpu_agree.h"
#include "cpu_checks.h"
#include "cpu_loads.h"
#include "cpu_tuning_gui.h"
#include "cycler.h"
#include "gpu_tune.h"       /* gtune_ini_path */
#include "load_gate.h"
#include "sec.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOCK_NAME "Check this CO"   /* bench.lock's test name while the run goes */
#define TICK_MS 50                  /* the run's poll */
#define HOLD_EARLY_S 0.3            /* (fix round 2) the hand-over hold starts this long before the last clock-stretch step should end ... */
#define HOLD_MAX_MS 1500            /* ... and holds the main loop at most this long (then the next tick holds again) ... */
#define HOLD_LATE_S 2.0             /* ... but never later than this after the step should have ended (a check that runs on, its watchdog
                                       included, is waited for by the normal ticks: the window is never frozen for long) */
#define TERMS_VER 1                 /* gui_gtk.c's load test terms version (its terms_ok is static there; this page reads the same key) */

enum { RUN_NONE, RUN_STRETCH, RUN_CYCLER };
static const char *const run_word[] = { "none", "stretch", "cycler" };

static struct {
    GtkWidget *page, *grid, *range, *reason, *info, *wnote, *apply, *check, *stop, *wstatus, *wdetails;
    GtkWidget *lstart[CT_MAX_CORES], *lnow[CT_MAX_CORES], *cell[CT_MAX_CORES], *cnote[CT_MAX_CORES], *tick[CT_MAX_CORES];
    int nrow, core[CT_MAX_CORES], edited[CT_MAX_CORES];
    int ticks_user;               /* the user changed a tick: no more automatic ticks until the session opens or ends */
    int filling, was_open, was_busy;
    char note[400]; int note_red;
    char check_why[300];          /* lg_blocked(LG_CPU_CHECK): why a CPU check cannot start now ("" = it can) */
    /* the Check run */
    int run, stopping, had_run;
    char stop_why[160];
    int n, cores[CT_MAX_CORES];
    cc_cfg cfg;                   /* the Core Cycler part's settings (its verdict colour is judged on them) */
    guint tid;
    int co_gen0;
    int asked_pid;                /* the other process's bench.lock the user said Yes to at the start (not asked about again) */
    int took_lock;                /* this run took bench.lock (finish lets go of it only then, and only while it still names this run) */
    int ntick;
    double step_secs;             /* seconds per clock-stretch step (C's default, or its test hook) */
    int last_step; gint64 last_t0;   /* when this page first saw the last clock-stretch step (monotonic us) */
    char sw[900];                 /* the clock-stretch part's words (status line) */
    char sdet[2400];              /* ... and its details */
    int sev;                      /* 0 fine, 1 orange, 2 red */
    char vals0[400];              /* the values in use when the run began */
    GThread *stopper; int stopper_done;
    char status[1400]; char details[4000];
} P;

static int testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

/* (fix round 1, I4) the load test terms: gui_gtk.c's terms_ok / terms_dialog are static there (A's lines, not edited), so this page reads the
   same SRSDEF.ini key ("Accepted Load Test Terms", written by gui_gtk.c's settings_save) and shows the same words; it never writes the key */
#define TERMS_HEAD "Stress tests and benchmarks: use at your own risk"
#define TERMS_TEXT "Stress tests and benchmarks push the processor, the graphics card, the memory, the drives and the power supply " \
    "to their limits. That can bring out faults and cause crashes, freezes, lost or damaged data, or overheating - " \
    "more so with an overclock or undervolt. Save your work and close other programs first.\n\n" \
    "SRS is provided as is, WITHOUT ANY WARRANTY, as its licence (the GNU General Public License) says. The authors " \
    "are not responsible for any damage, data loss or other harm that comes from using these tools.\n\n" \
    "This is a plain-English summary, not legal advice; the licence text is what counts.\n"
static int terms_agreed(void)
{
    char p[1100];
    GKeyFile *kf = g_key_file_new();
    int v = 0;
    if (gtune_ini_path(p, sizeof p) && g_key_file_load_from_file(kf, p, G_KEY_FILE_NONE, NULL)) v = g_key_file_get_integer(kf, "SRSDEF", "Accepted Load Test Terms", NULL);
    g_key_file_free(kf);
    return v >= TERMS_VER;
}
static const cpw_view *VV(void) { return cpw_view_get(); }
static void finish(const char *why_stopped);
static void cc_finish(void);

static GtkWidget *lab(const char *t, int dim)
{
    GtkWidget *l = gtk_label_new(t);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    if (dim) gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
    return l;
}
static GtkWidget *head(const char *t)
{
    GtkWidget *l = lab("", 0);
    char *m = g_markup_printf_escaped("<b>%s</b>", t);
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_free(m);
    gtk_widget_set_margin_top(l, 8);
    return l;
}
static GtkWidget *wrap(void)
{
    GtkWidget *l = lab("", 0);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 110);
    return l;
}
static void markup(GtkWidget *l, const char *color, const char *t)
{
    if (color && t[0]) { char *m = g_markup_printf_escaped("<span foreground=\"%s\">%s</span>", color, t); gtk_label_set_markup(GTK_LABEL(l), m); g_free(m); }
    else gtk_label_set_text(GTK_LABEL(l), t);
    gtk_widget_set_visible(l, t[0] != 0);
}
static void cap_first(char *s) { if (s[0] >= 'a' && s[0] <= 'z') s[0] = (char)(s[0] - 'a' + 'A'); }

/* ================================================================ the values (the service's, or A's CO read before a session) */
/* the session floor: the open session's, made stricter by status (cpu.conf changed since the begin, as the service counts it); else status */
static int floor_now(int *fl)
{
    const cpw_view *v = VV();
    int have = 0, f = 0;
    if (v->open && v->s.n > 0) { f = v->s.floor; have = 1; }
    if (v->have_svc && !v->svc_rc && (!have || v->sv.floor > f)) { f = v->sv.floor; have = 1; }
    if (have) *fl = f;
    return have ? 0 : -1;
}
static int start_of(int core, int *val)
{
    const cpw_view *v = VV();
    int i;
    if (v->open && v->s.n > 0) {
        for (i = 0; i < v->s.n; i++) if (v->s.core[i] == core) { *val = v->s.start[i]; return 1; }
        return 0;
    }
    return v->co.state == COS_OK && cs_co_of(&v->co, core, val);
}
static int now_of(int core, int *val)
{
    const cpw_view *v = VV();
    if (v->open && v->s.dinit && core >= 0 && core < CT_MAX_CORES && v->s.v_cur.co[core] != CS_CO_NONE) { *val = v->s.v_cur.co[core]; return 1; }
    return start_of(core, val);
}
/* the cores the table shows: the session's, else the CO reading's */
static int cores_now(int *core)
{
    const cpw_view *v = VV();
    int i, n = 0;
    if (v->open && v->s.n > 0) for (i = 0; i < v->s.n && n < CT_MAX_CORES; i++) core[n++] = v->s.core[i];
    else if (v->co.state == COS_OK) for (i = 0; i < v->co.n && n < CT_MAX_CORES; i++) core[n++] = v->co.core[i];
    return n;
}

/* one cell: 0 = a value SRS may send (*val), -1 = refused (why) */
static int cell_check(int row, int *val, char *why, size_t n)
{
    const char *t = gtk_entry_get_text(GTK_ENTRY(P.cell[row]));
    char *e;
    long x;
    int st, fl, have_st = start_of(P.core[row], &st);
    while (*t == ' ') t++;
    x = strtol(t, &e, 10);
    while (*e == ' ') e++;
    if (!*t || *e || x < -1000 || x > 1000) { snprintf(why, n, "a whole number, like -12"); return -1; }
    *val = (int)x;
    if (have_st && x == st) return 0;   /* the core's own start value: always (L2; below the floor too) */
    if (x > 0) { snprintf(why, n, "SRS never sets a CO above 0"); return -1; }
    if (have_st && st > 0) { snprintf(why, n, "this core starts at +%d (positive): SRS never writes it", st); return -1; }
    if (floor_now(&fl)) { snprintf(why, n, "the lowest value is not known yet"); return -1; }
    if (x < fl) { snprintf(why, n, "lowest %d (the administrator's limit)", fl); return -1; }
    return 0;
}
static void cell_note(int row)
{
    char why[160] = "";
    int v;
    if (cell_check(row, &v, why, sizeof why) == 0) why[0] = 0;
    markup(P.cnote[row], "#c01c28", why);
    gtk_widget_set_visible(P.cnote[row], TRUE);   /* (an empty label keeps the column) */
}

/* the values in use, in words (a change during a Check run is said) */
static void vals_text(char *b, size_t n)
{
    const cpw_view *v = VV();
    int i, x;
    size_t l = (size_t)snprintf(b, n, "%s:", v->open ? v->s.pub : "bios");
    for (i = 0; i < P.nrow && l < n; i++) if (now_of(P.core[i], &x)) l += (size_t)snprintf(b + l, n - l, " %d", x);
}

/* ================================================================ the table */
static void on_cell(GtkEditable *e, gpointer d)
{
    int r = GPOINTER_TO_INT(d);
    (void)e;
    if (P.filling) return;
    P.edited[r] = 1;
    cell_note(r);
}
static void on_tick(GtkToggleButton *b, gpointer d) { (void)b; (void)d; if (!P.filling) P.ticks_user = 1; }

static void rows_build(int n, const int *core)
{
    GList *l, *k;
    int i;
    l = gtk_container_get_children(GTK_CONTAINER(P.grid));
    for (k = l; k; k = k->next) gtk_widget_destroy(GTK_WIDGET(k->data));
    g_list_free(l);
    gtk_grid_attach(GTK_GRID(P.grid), lab("Core", 1), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(P.grid), lab("Start (BIOS)", 1), 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(P.grid), lab("Now", 1), 2, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(P.grid), lab("Set to", 1), 3, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(P.grid), lab("Check", 1), 5, 0, 1, 1);
    for (i = 0; i < n; i++) {
        char t[32];
        snprintf(t, sizeof t, "Core %d", core[i]);
        P.core[i] = core[i];
        P.edited[i] = 0;
        gtk_grid_attach(GTK_GRID(P.grid), lab(t, 0), 0, 1 + i, 1, 1);
        P.lstart[i] = lab("", 0);
        P.lnow[i] = lab("", 0);
        gtk_grid_attach(GTK_GRID(P.grid), P.lstart[i], 1, 1 + i, 1, 1);
        gtk_grid_attach(GTK_GRID(P.grid), P.lnow[i], 2, 1 + i, 1, 1);
        P.cell[i] = gtk_entry_new();
        gtk_entry_set_width_chars(GTK_ENTRY(P.cell[i]), 5);
        gtk_entry_set_max_width_chars(GTK_ENTRY(P.cell[i]), 5);
        gtk_widget_set_tooltip_text(P.cell[i], "The CO to set on this core: the session floor to 0 (or this core's own start value)");
        g_signal_connect(P.cell[i], "changed", G_CALLBACK(on_cell), GINT_TO_POINTER(i));
        gtk_grid_attach(GTK_GRID(P.grid), P.cell[i], 3, 1 + i, 1, 1);
        P.cnote[i] = lab("", 0);
        gtk_grid_attach(GTK_GRID(P.grid), P.cnote[i], 4, 1 + i, 1, 1);
        P.tick[i] = gtk_check_button_new();
        gtk_widget_set_tooltip_text(P.tick[i], "Check this core with Check this CO");
        g_signal_connect(P.tick[i], "toggled", G_CALLBACK(on_tick), NULL);
        gtk_grid_attach(GTK_GRID(P.grid), P.tick[i], 5, 1 + i, 1, 1);
    }
    P.nrow = n;
    gtk_widget_show_all(P.grid);
}

static void say(const char *t, int red)
{
    snprintf(P.note, sizeof P.note, "%s", t);
    P.note_red = red;
    if (P.note_red || t[0]) cpwc_refresh();
}

static void on_apply(GtkButton *b, gpointer d)
{
    int core[CT_MAX_CORES], co[CT_MAX_CORES], i, n = 0, v, cur;
    char why[200], t[400];
    (void)b; (void)d;
    for (i = 0; i < P.nrow; i++) {   /* every cell first: one refused cell sends nothing */
        if (cell_check(i, &v, why, sizeof why) == 0) continue;
        snprintf(t, sizeof t, "Not sent - core %d: %s.", P.core[i], why);
        say(t, 1);
        return;
    }
    for (i = 0; i < P.nrow; i++) {
        cell_check(i, &v, why, sizeof why);
        if (now_of(P.core[i], &cur) && v == cur) continue;
        core[n] = P.core[i];
        co[n++] = v;
    }
    if (!n) { say("Nothing to change: every core is already at the value in Set to.", 0); return; }
    say("", 0);
    if (cpw_apply_co(cpw_get(), core, co, n, NULL)) say("Not started - a change is already under way.", 0);
    /* (the cells follow the values again when the change has ended: cpwc_refresh) */
}

/* ================================================================ Check this CO */
static void tick_remove(void) { if (P.tid) { g_source_remove(P.tid); P.tid = 0; } }

/* bench.lock this run holds: taken once at the start, and again when the Core Cycler part starts if the main window let go of it in the
   instant between the two parts (its load_ui_update keeps it while a CPU check or the Core Cycler runs). bench_lock_take keeps another live
   holder's line to put back */
static void lock_hold(void)
{
    int pid = 0;
    bench_lock_other(NULL, 0, &pid);
    if (pid != (int)getpid()) {
        if (testing() && P.run) fprintf(stderr, "SRS-TEST: check this co: bench.lock taken again (it was %s)\n", pid ? "another process's" : "gone");
        bench_lock_take(LOCK_NAME);
    }
    P.took_lock = 1;
}
/* bench.lock let go: only the lock this run took, and only while it still names this run (another benchmark's line stays) */
static void lock_let_go(void)
{
    char who[100] = "";
    int pid = 0;
    bench_lock_other(who, sizeof who, &pid);
    if (P.took_lock && pid == (int)getpid() && !strcmp(who, LOCK_NAME)) bench_lock_release();
    P.took_lock = 0;
}
/* a benchmark of THIS SRS window holds bench.lock (lg_* count only another process's): its test name, "" = none */
static const char *own_bench(void)
{
    static char who[100];
    int pid = 0;
    who[0] = 0;
    bench_lock_other(who, sizeof who, &pid);
    if (pid != (int)getpid() || !strcmp(who, LOCK_NAME)) return "";
    if (!who[0]) snprintf(who, sizeof who, "a benchmark");
    return who;
}

static const char *stretch_word(const cpk_stretch_row *r)
{
    if (r->did_not_run) return "did not run";
    if (r->wrong) return "a wrong result";
    if (r->stopped_early) return "stopped early";
    return r->verdict == CPK_NO_STRETCH ? "no stretching seen" : r->verdict == CPK_MAYBE_STRETCH ? "possible stretching" :
           r->verdict == CPK_STRETCH_SEEN ? "stretching" : "not measured";
}

/* C's check has ended: its verdicts (cpk_stretch_rows) and its result rule (cpk_result), kept for the status line. 1 = a wrong result or a
   machine-check error (the run does not go on to the Core Cycler part: fix round 1, M2) */
static int stretch_take(const cpk_status *st)
{
    cpk_stretch_row *r = calloc(CT_MAX_CORES, sizeof *r);
    char msg[600] = "", w[600];
    int n = r ? cpk_stretch_rows(st->pts, st->npts, r, CT_MAX_CORES) : 0, i, res, fault = st->wrong;
    size_t l = (size_t)snprintf(P.sw, sizeof P.sw, "clock stretch:");
    P.sdet[0] = 0;
    for (i = 0; i < n && l < sizeof P.sw; i++) {
        l += (size_t)snprintf(P.sw + l, sizeof P.sw - l, "%s core %d %s", i ? "," : "", r[i].core, stretch_word(&r[i]));
        if (r[i].mce > 0 && l < sizeof P.sw) l += (size_t)snprintf(P.sw + l, sizeof P.sw - l, " (%d machine-check error%s)", r[i].mce, r[i].mce == 1 ? "" : "s");
        if (r[i].wrong || r[i].mce > 0) fault = 1;
        cpk_stretch_words(&r[i], w, sizeof w);
        snprintf(P.sdet + strlen(P.sdet), sizeof P.sdet - strlen(P.sdet), "%sClock stretch, core %d: %s", P.sdet[0] ? "\n" : "", r[i].core, w);
    }
    if (!n) snprintf(P.sw, sizeof P.sw, "clock stretch: no result%s%s", st->end_why[0] ? " (" : "", st->end_why[0] ? st->end_why : "");
    if (!n && st->end_why[0]) snprintf(P.sw + strlen(P.sw), sizeof P.sw - strlen(P.sw), ")");
    res = cpk_result(st, msg, sizeof msg, ". ", NULL);
    P.sev = res == 1 ? 2 : res ? 1 : 0;
    if (msg[0]) snprintf(P.sdet + strlen(P.sdet), sizeof P.sdet - strlen(P.sdet), "%sCPU check: %s", P.sdet[0] ? "\n" : "", msg);
    free(r);
    cpk_release_points();   /* M-9: the points are not kept (this page keeps the words) */
    if (fault) P.sev = 2;
    return fault;
}

static void cycler_start(void)
{
    const cpw_view *v = VV();
    cc_cfg *cfg = &P.cfg;
    char why[300];
    int i;
    if (cpw_closing() || P.stopping) { finish(P.stop_why[0] ? P.stop_why : "SRS is closing or the window closed"); return; }
    /* what the Core Cycler tab's Start looks at (cycler_may_start, lg_blocked, the bench.lock question): another load may have come */
    if (own_bench()[0] || burn_gpu_running()) snprintf(why, sizeof why, "%s is running in this SRS window", own_bench()[0] ? own_bench() : "Stress & Burnin's GPU part");
    else if (!lg_blocked(LG_CYCLER, why, sizeof why)) why[0] = 0;
    if (why[0]) {
        snprintf(P.sw + strlen(P.sw), sizeof P.sw - strlen(P.sw), "; the Core Cycler part did not start: %s", why);
        if (P.sev < 1) P.sev = 1;
        finish(NULL);
        return;
    }
    if (lg_ask(LG_CYCLER, why, sizeof why) && !(bench_lock_other(NULL, 0, &i) && i == P.asked_pid && P.asked_pid > 0)) {
        /* another process's benchmark (not the one the user already said Yes to) holds bench.lock: ask, as the Core Cycler tab does */
        char q[500], a[360];
        snprintf(a, sizeof a, "%s", why);
        cap_first(a);
        snprintf(q, sizeof q, "%s Start the Core Cycler part anyway?", a);
        if (!cpw_ask_here("Another load is running", q, "No", "Yes, start it") || cpw_closing() || P.stopping) {
            snprintf(P.sw + strlen(P.sw), sizeof P.sw - strlen(P.sw), "; the Core Cycler part was not started (you chose not to run it beside the other load)");
            if (P.sev < 1) P.sev = 1;
            finish(NULL);
            return;
        }
    }
    cc_cfg_default(cfg);
    cfg->preset = CC_STANDARD;   /* the Standard set: every load this CPU can run, one thread */
    cfg->ncores = P.n;
    for (i = 0; i < P.n; i++) cfg->cores[i] = P.cores[i];
    lock_hold();   /* bench.lock back first, if the main window let go of it in the instant between the parts: never the Core Cycler without it */
    cc_co_reading(v->co_gen != P.co_gen0 && v->co.state != COS_UNREAD ? &v->co : NULL);   /* A's CO read made for this run, if it has come (no wait) */
    if (cc_start(cfg, why, sizeof why)) {
        snprintf(P.sw + strlen(P.sw), sizeof P.sw - strlen(P.sw), "; the Core Cycler part did not start: %s", why);
        if (P.sev < 1) P.sev = 1;
        finish(NULL);
        return;
    }
    P.run = RUN_CYCLER;
}

static gpointer stopper_main(gpointer d) { (void)d; cc_stop(); g_atomic_int_set(&P.stopper_done, 1); return NULL; }

static gboolean run_tick(gpointer d)
{
    int show;
    (void)d;
    show = ++P.ntick % (250 / TICK_MS) == 0;   /* the page's words about 4 times a second */
    if (P.run == RUN_STRETCH) {
        cpk_status st;
        if (cpk_tick(&st)) {
            /* (fix round 2) the hand-over without a moment of "no load running": the main window's load_ui_update (a 1 s main-loop timer)
               lets go of this process's bench.lock whenever none of ITS loads runs, and C's check stops counting as one the moment its
               runner ends, before this page's next tick. So near the end of the last step this tick holds the main loop (at most
               HOLD_MAX_MS) until the check has ended, and starts the Core Cycler part in the same callback: load_ui_update cannot run in
               between, so bench.lock stays this run's. If the check runs past the hold, the next tick holds again, up to HOLD_LATE_S after
               the step should have ended; after that the normal ticks wait for it, and cycler_start takes bench.lock back if it went */
            if (st.nsteps > 0 && st.step == st.nsteps && !P.stopping) {
                gint64 now = g_get_monotonic_time();
                if (P.last_step != st.step) { P.last_step = st.step; P.last_t0 = now; }
                if (now >= P.last_t0 + (gint64)((P.step_secs - HOLD_EARLY_S) * G_USEC_PER_SEC) &&
                    now < P.last_t0 + (gint64)((P.step_secs + HOLD_LATE_S) * G_USEC_PER_SEC)) {
                    gint64 until = now + (gint64)HOLD_MAX_MS * 1000;
                    while (cpk_active() && g_get_monotonic_time() < until) g_usleep(1000);
                    if (!cpk_active() && !cpk_tick(&st)) goto ended;
                }
            }
            if (show) {
                snprintf(P.status, sizeof P.status, "Running: the clock stretch check - %s", st.status);
                cpwc_refresh();
            }
            return G_SOURCE_CONTINUE;
        }
ended:
        if (stretch_take(&st)) {   /* (fix round 1, M2) a wrong result or a machine-check error: the run ends here */
            snprintf(P.sw + strlen(P.sw), sizeof P.sw - strlen(P.sw), "; the Core Cycler part was not started: the clock stretch check found a wrong result or "
                     "a machine-check error, so this CO is not stable");
            finish(NULL);
            return G_SOURCE_CONTINUE;
        }
        if (st.stopped || P.stopping || cpw_closing()) { finish(P.stop_why[0] ? P.stop_why : "it was stopped"); return G_SOURCE_CONTINUE; }
        cycler_start();   /* (fix round 1, C1) in the same tick: no hand-over without an owner lock */
        cpwc_refresh();
        return G_SOURCE_CONTINUE;
    }
    if (P.run == RUN_CYCLER) {
        cc_status cs;
        if (P.stopper) {   /* only cc_active() while cc_stop runs in its thread */
            if (!g_atomic_int_get(&P.stopper_done)) return G_SOURCE_CONTINUE;
            g_thread_join(P.stopper);
            P.stopper = NULL;
        }
        if (cc_tick(&cs)) {
            if (show) {
                snprintf(P.status, sizeof P.status, "Running: the Core Cycler's Standard set - %s", cs.status);
                cpwc_refresh();
            }
            return G_SOURCE_CONTINUE;
        }
        cc_finish();
    }
    return G_SOURCE_CONTINUE;
}

static void cc_finish(void)
{
    cc_status cs;
    int i, col;
    size_t l;
    char t[1200];
    cc_tick(&cs);
    col = cc_verdict_color(&cs, &P.cfg);
    l = (size_t)snprintf(t, sizeof t, "Core Cycler Standard:");
    for (i = 0; i < cs.nrows && l < sizeof t; i++) {
        const cc_row *r = &cs.row[i];
        l += (size_t)snprintf(t + l, sizeof t - l, "%s core %d ", i ? "," : "", r->core);
        if (l >= sizeof t) break;
        if (r->state == CC_PASS) l += (size_t)snprintf(t + l, sizeof t - l, "passed");
        else if (r->state == CC_FAIL) l += (size_t)snprintf(t + l, sizeof t - l, "FAILED (%s)", r->why[0] ? r->why : "see the Core Cycler");
        else if (r->state == CC_SKIP) l += (size_t)snprintf(t + l, sizeof t - l, "skipped (%s)", r->why[0] ? r->why : "not run");
        else l += (size_t)snprintf(t + l, sizeof t - l, "not run%s%s%s", r->why[0] ? " (" : "", r->why, r->why[0] ? ")" : "");
    }
    snprintf(P.sw + strlen(P.sw), sizeof P.sw - strlen(P.sw), "; %s", t);
    snprintf(P.sdet + strlen(P.sdet), sizeof P.sdet - strlen(P.sdet), "%sCore Cycler: %s", P.sdet[0] ? "\n" : "", cs.status);
    if (col == C_RED) P.sev = 2;
    else if (col != C_GREEN && P.sev < 1) P.sev = 1;
    finish(cs.stopped ? (P.stop_why[0] ? P.stop_why : "Stop was pressed") : NULL);
}

/* the run is over (stopped: why, or NULL): bench.lock let go, the words on the page */
static void finish(const char *stopped)
{
    char now[400], list[200] = "";
    int i;
    if (testing()) fprintf(stderr, "SRS-TEST: check this co: over\n");
    tick_remove();
    lock_let_go();
    cpw_check_running(0);
    for (i = 0; i < P.n; i++) snprintf(list + strlen(list), sizeof list - strlen(list), "%s%d", i ? (i == P.n - 1 ? " and " : ", ") : "", P.cores[i]);
    snprintf(P.status, sizeof P.status, "Check this CO on core%s %s: %s%s%s.%s", P.n == 1 ? "" : "s", list, P.sw[0] ? P.sw : "nothing ran",
             stopped ? "; stopped: " : "", stopped ? stopped : "", P.sdet[0] ? " Details below." : "");
    vals_text(now, sizeof now);
    if (strcmp(now, P.vals0))
        snprintf(P.status + strlen(P.status), sizeof P.status - strlen(P.status), " The CPU's values changed during the check (a change, Back to BIOS values, or the "
                 "session ended), so the result may not be for the values you set.");
    if (stopped && P.sev < 1) P.sev = 1;
    snprintf(P.details, sizeof P.details, "%s", P.sdet);
    P.run = RUN_NONE;
    P.stopping = 0;
    P.stop_why[0] = 0;
    if (P.page) cpwc_refresh();
}

/* stop the run. wait = 1: until it has stopped (window close, quit, signals: its record then says "stopped"); 0: ask, the tick sees the end */
static void run_stop(int wait, const char *why)
{
    if (!P.run) return;
    if (!P.stopping) snprintf(P.stop_why, sizeof P.stop_why, "%s", why);
    P.stopping = 1;
    if (P.run == RUN_STRETCH) {
        if (wait) ctw_checks_stop();   /* C's: asks the check to stop and waits for it (its record says "stopped") */
        else cpk_stop();
        if (wait) { cpk_status st; cpk_tick(&st); stretch_take(&st); finish(P.stop_why); }
    } else if (P.run == RUN_CYCLER) {
        if (wait) {
            if (P.stopper) { g_thread_join(P.stopper); P.stopper = NULL; }
            else cc_stop();
            cc_finish();
        } else if (!P.stopper) {
            g_atomic_int_set(&P.stopper_done, 0);
            P.stopper = g_thread_new("srs-cpw-cc-stop", stopper_main, NULL);   /* Stop never blocks the window */
        }
    }
}

static int ticked(int *cores)
{
    int i, n = 0;
    for (i = 0; i < P.nrow; i++) if (P.tick[i] && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(P.tick[i]))) cores[n++] = P.core[i];
    return n;
}

static void on_check(GtkButton *b, gpointer d)
{
    cpk_cfg c;
    cc_cfg cc;
    char why[300], q[1200], list[200] = "", a[360];
    int rc, i, nl = 0, secs, ssecs, pre;
    (void)b; (void)d;
    if (P.run || cpw_closing()) return;
    memset(&c, 0, sizeof c);
    c.kind = CPK_STRETCH;
    c.ncores = ticked(c.cores);
    if (!c.ncores) { snprintf(P.status, sizeof P.status, "Tick at least one core to check."); P.sev = 1; cpwc_refresh(); return; }   /* (0 would be every core) */
    for (i = 0; i < c.ncores; i++) snprintf(list + strlen(list), sizeof list - strlen(list), "%s%d", i ? (i == c.ncores - 1 ? " and " : ", ") : "", c.cores[i]);
    cc_cfg_default(&cc);
    cc.preset = CC_STANDARD;
    for (i = 0; i < CL_N; i++) if (cc.loads & (1u << i)) nl++;
    secs = cc_step_seconds(&cc, nl) * nl * c.ncores;
    P.step_secs = testing() && getenv("SRS_TEST_CPUSEE_SECS") && atof(getenv("SRS_TEST_CPUSEE_SECS")) > 0 ? atof(getenv("SRS_TEST_CPUSEE_SECS")) : CPK_STRETCH_SECS;
    ssecs = (int)(P.step_secs * c.ncores + 0.5);
    if (!terms_agreed()) {   /* (fix round 1, I4) as the Core Cycler tab's Start: nothing starts before the load test terms are agreed */
        cpw_ask_here("Load test terms", TERMS_HEAD "\n" TERMS_TEXT "\nAgree to them first with Options > Load test terms... (or the question the Start of a Stress & Burnin or "
                     "benchmark page asks). Check this CO does not start until you agree.", "OK", "");
        snprintf(P.status, sizeof P.status, "Not started: the load test terms were not agreed (Options > Load test terms...).");
        P.sev = 1;
        cpwc_refresh();
        return;
    }
    snprintf(q, sizeof q, "Check this CO on core%s %s: the clock stretch check of the Checks tab (about %d s), then the Core Cycler's Standard set (about %d minute%s).\n"
             "It runs CPU loads on the values in use now and changes no CPU setting. The live session (if any) stays open. Save your work first.",
             c.ncores == 1 ? "" : "s", list, ssecs, (secs + 59) / 60, (secs + 59) / 60 == 1 ? "" : "s");
    if (!cpw_ask_here("Check this CO", q, "Cancel", "Start")) { snprintf(P.status, sizeof P.status, "Not started."); P.sev = 0; cpwc_refresh(); return; }
    if (cpw_closing() || P.run) return;
    if (own_bench()[0] || burn_gpu_running()) {   /* a load of THIS SRS window (lg_* count only another process's bench.lock): refused, as the Core Cycler tab's Start */
        snprintf(P.status, sizeof P.status, "Not started: %s is running in this SRS window; wait for it or press Stop on its page.",
                 own_bench()[0] ? own_bench() : "Stress & Burnin's GPU part");
        P.sev = 1;
        cpwc_refresh();
        return;
    }
    why[0] = 0;
    /* (fix round 2) bench.lock BEFORE cpk_start whenever no other process holds it: cpk_start takes cpu-check.lock first and returns only after
       its topology read and threads (tens of ms), so taken afterwards the run would hold its owner lock without bench.lock for that long.
       With another process's bench.lock it is taken only after the user's Yes below: taken first, it would hide that holder from lg_ask */
    if (!bench_lock_other(NULL, 0, NULL)) lock_hold();
    pre = P.took_lock;
    rc = cpk_start(&c, why, sizeof why);   /* C's gate: cpu-check.lock, lg_blocked, lg_ask */
    if (rc == CPK_ASK) {   /* warn, don't refuse: ask, naming the other load, and start again with asked = 1 */
        snprintf(a, sizeof a, "%s", why);
        cap_first(a);
        snprintf(q, sizeof q, "%s Start the check anyway?", a);
        if (!cpw_ask_here("Another load is running", q, "No", "Yes, start it") || cpw_closing()) {
            snprintf(P.status, sizeof P.status, "Not started - you chose not to run it beside the other load.");
            P.sev = 0;
            cpwc_refresh();
            return;
        }
        c.asked = 1;
        bench_lock_other(NULL, 0, &P.asked_pid);   /* (that holder is not asked about again at the Core Cycler part) */
        lock_hold();   /* the user said Yes: bench.lock now, before cpu-check.lock (its holder's line is put back at the end) */
        pre = P.took_lock;
        why[0] = 0;
        rc = cpk_start(&c, why, sizeof why);
    }
    if (rc != 0) {
        lock_let_go();
        snprintf(P.status, sizeof P.status, "Not started: %s", why[0] ? why : "the check could not start");
        P.sev = 1;
        cpwc_refresh();
        return;
    }
    if (testing()) fprintf(stderr, "SRS-TEST: check this co: begun (bench.lock taken %s cpu-check.lock)\n", pre ? "before" : "after");
    lock_hold();   /* (already this run's; a no-op unless something let go of it) */
    cpw_check_running(1);   /* every D tab's Apply is greyed for the whole run, the worker refuses a queued change */
    P.run = RUN_STRETCH;
    P.had_run = 1;
    if (!c.asked) P.asked_pid = 0;
    P.stopping = 0;
    P.stop_why[0] = P.sw[0] = P.sdet[0] = P.details[0] = 0;
    P.sev = 0;
    P.n = c.ncores;
    memcpy(P.cores, c.cores, sizeof P.cores);
    vals_text(P.vals0, sizeof P.vals0);
    P.co_gen0 = VV()->co_gen;
    P.last_step = 0;
    P.last_t0 = 0;
    cpw_co_refresh();   /* A's CO read for the Core Cycler's record, made while C's check runs (the values do not change meanwhile) */
    snprintf(P.status, sizeof P.status, "Running: the clock stretch check...");
    P.tid = g_timeout_add(TICK_MS, run_tick, NULL);
    cpwc_refresh();
}

static void on_stop(GtkButton *b, gpointer d) { (void)b; (void)d; run_stop(0, "Stop was pressed"); cpwc_refresh(); }

/* the window's close button: the Core Cycler part asks "Stop it / Keep running" (C's own question covers its check). TRUE = stay */
static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer d)
{
    (void)w; (void)e; (void)d;
    if (P.run == RUN_STRETCH) { run_stop(0, "the window was closed"); return FALSE; }   /* C asked and the user chose Stop */
    if (P.run != RUN_CYCLER) return FALSE;
    if (!cpw_ask_here("Check this CO is still running", "Stop it and close the window, or keep it running and stay here?", "Keep running", "Stop it")) return TRUE;
    run_stop(1, "the window was closed");
    return FALSE;
}

void cpwc_back(void) { if (P.run) run_stop(0, "Back to BIOS values was pressed (the values it checked are going)"); }
void cpwc_closed(void)
{
    run_stop(1, "the window was closed");
    tick_remove();
    P.page = NULL;
}
void cpwc_shutdown(void) { run_stop(1, "SRS is closing"); tick_remove(); }

static void page_gone(GtkWidget *w, gpointer d) { (void)w; (void)d; P.page = NULL; }

GtkWidget *cpw_co_page(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6), *row, *w = ctw_window();
    memset(&P, 0, sizeof P);   /* (a run of a closed window was stopped by cpwc_closed) */
    P.page = box;
    g_signal_connect(box, "destroy", G_CALLBACK(page_gone), NULL);
    gtk_box_pack_start(GTK_BOX(box), head("Set the CO by hand (live; gone after a restart)"), FALSE, FALSE, 0);
    P.grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(P.grid), 16);
    gtk_grid_set_row_spacing(GTK_GRID(P.grid), 3);
    gtk_box_pack_start(GTK_BOX(box), P.grid, FALSE, FALSE, 0);
    P.range = wrap();
    gtk_style_context_add_class(gtk_widget_get_style_context(P.range), "dim-label");
    gtk_box_pack_start(GTK_BOX(box), P.range, FALSE, FALSE, 0);
    P.reason = wrap();
    P.info = wrap();
    P.wnote = wrap();
    gtk_box_pack_start(GTK_BOX(box), P.reason, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), P.info, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), P.wnote, FALSE, FALSE, 0);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    /* MNEMONIC-MENU: cpu-tuning-co */
    P.apply = gtk_button_new_with_mnemonic("_Apply");
    gtk_widget_set_tooltip_text(P.apply, "Set the cores whose value in Set to differs from Now (toward 0 first)");
    gtk_box_pack_start(GTK_BOX(row), P.apply, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), head("Check this CO"), FALSE, FALSE, 0);
    {
        GtkWidget *d = wrap();
        gtk_label_set_text(GTK_LABEL(d), "On the ticked cores and the values in use now: the clock stretch check of the Checks tab, then the Core Cycler's Standard set. "
                                         "It changes no CPU setting; a live session stays open.");
        gtk_box_pack_start(GTK_BOX(box), d, FALSE, FALSE, 0);
    }
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    P.check = gtk_button_new_with_mnemonic("Check _this CO");
    P.stop = gtk_button_new_with_mnemonic("_Stop check");
    /* MNEMONIC-END */
    gtk_box_pack_start(GTK_BOX(row), P.check, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), P.stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    P.wstatus = wrap();
    P.wdetails = wrap();
    gtk_style_context_add_class(gtk_widget_get_style_context(P.wdetails), "dim-label");
    gtk_box_pack_start(GTK_BOX(box), P.wstatus, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), P.wdetails, FALSE, FALSE, 0);
    g_signal_connect(P.apply, "clicked", G_CALLBACK(on_apply), NULL);
    g_signal_connect(P.check, "clicked", G_CALLBACK(on_check), NULL);
    g_signal_connect(P.stop, "clicked", G_CALLBACK(on_stop), NULL);
    if (w) g_signal_connect(w, "delete-event", G_CALLBACK(on_delete), NULL);   /* after C's (connected when its window was built) */
    gtk_widget_show_all(box);
    gtk_widget_set_no_show_all(P.reason, TRUE);
    gtk_widget_set_no_show_all(P.info, TRUE);
    gtk_widget_set_no_show_all(P.wnote, TRUE);
    gtk_widget_set_no_show_all(P.stop, TRUE);
    gtk_widget_set_no_show_all(P.wdetails, TRUE);
    gtk_widget_hide(P.reason);
    gtk_widget_hide(P.info);
    gtk_widget_hide(P.wnote);
    gtk_widget_hide(P.stop);
    gtk_widget_hide(P.wdetails);
    cpwc_refresh();
    return box;
}

void cpwc_refresh(void)
{
    const cpw_view *v = VV();
    const char *gate;
    char t[900];
    int core[CT_MAX_CORES], n, i, fl, have_fl, greyed, st, nw, any_known = 1;
    static const char *const sev_col[3] = { NULL, "#d9730d", "#c01c28" };
    if (!P.page) return;
    P.filling = 1;
    n = cores_now(core);
    if (n > 0 && (n != P.nrow || memcmp(core, P.core, sizeof(int) * (size_t)n))) rows_build(n, core);
    if (v->open != P.was_open) { memset(P.edited, 0, sizeof P.edited); P.ticks_user = 0; P.was_open = v->open; }
    if (P.was_busy && !v->busy) memset(P.edited, 0, sizeof P.edited);   /* a change has ended: every cell shows the value in use */
    P.was_busy = v->busy;
    have_fl = floor_now(&fl) == 0;
    gate = cpw_gate_why(2);
    greyed = gate[0] || !have_fl || P.run;
    for (i = 0; i < P.nrow; i++) {
        int hs = start_of(P.core[i], &st), hn = now_of(P.core[i], &nw);
        if (hs) snprintf(t, sizeof t, "%d", st); else snprintf(t, sizeof t, "not read");
        gtk_label_set_text(GTK_LABEL(P.lstart[i]), t);
        if (hn) snprintf(t, sizeof t, "%d", nw); else snprintf(t, sizeof t, "not read");
        gtk_label_set_text(GTK_LABEL(P.lnow[i]), t);
        if (!hs || !hn) any_known = 0;
        if (!P.edited[i] && hn) { snprintf(t, sizeof t, "%d", nw); if (strcmp(gtk_entry_get_text(GTK_ENTRY(P.cell[i])), t)) gtk_entry_set_text(GTK_ENTRY(P.cell[i]), t); }
        cell_note(i);
        gtk_widget_set_sensitive(P.cell[i], !greyed && hn);
        if (!P.ticks_user && !P.run && hs && hn) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(P.tick[i]), nw != st);   /* default: the cores SRS moved */
        gtk_widget_set_sensitive(P.tick[i], !P.run);
    }
    if (have_fl) snprintf(t, sizeof t, "Each core from %d (the lowest the administrator allows) to 0. SRS never sets a CO above 0; a core's own start value is always allowed.", fl);
    else snprintf(t, sizeof t, "The lowest value is not known yet (SRS's service has not said it).");
    gtk_label_set_text(GTK_LABEL(P.range), t);
    if (gate[0]) markup(P.reason, "#d9730d", gate);
    else if (v->quiet > 0) markup(P.reason, "#d9730d", v->quiet_why);
    else if (v->co_skip[0] && !v->open) {   /* as the Per core tab: no read on its own beside another SMU program */
        snprintf(t, sizeof t, "CO: not read while another SMU program runs (%s)%s", v->co_skip,
                 P.nrow ? "; the values shown are from the last read." : ". SRS reads it again once a minute; close that program to set the CO here.");
        markup(P.reason, "#d9730d", t);
    } else if (!P.nrow && v->co.state != COS_UNREAD && v->co.state != COS_OK && !v->open) {
        cs_line(&v->co, t, sizeof t);
        markup(P.reason, "#d9730d", t);
    } else markup(P.reason, NULL, "");
    t[0] = 0;
    if (!gate[0] && v->have_svc && !v->agreed) snprintf(t, sizeof t, "Apply asks you to accept the CPU agreement (version %d) first.", CPU_AGREEMENT_VERSION);
    else if (!gate[0] && v->have_svc && !v->svc_rc && v->sv.agreement != CPU_AGREEMENT_VERSION) snprintf(t, sizeof t, "Apply asks for the administrator's acceptance of the CPU agreement first (the administrator password).");
    else if (!gate[0] && v->ask) snprintf(t, sizeof t, "Apply asks first: %s", v->ask_why);
    else if (!gate[0] && v->quiet < 0) snprintf(t, sizeof t, "%s: Apply asks first.", v->quiet_why);
    markup(P.info, NULL, t);
    markup(P.wnote, P.note_red ? "#c01c28" : NULL, P.note);
    gtk_widget_set_sensitive(P.apply, !greyed && P.nrow > 0 && any_known && !v->busy && v->quiet <= 0);
    /* Check this CO: C's gate words when a CPU check cannot start now (a CO search, Memory Test, the Core Cycler, Stress & Burnin ...) */
    if (!P.run && !cpk_active() && lg_blocked(LG_CPU_CHECK, P.check_why, sizeof P.check_why)) cap_first(P.check_why);
    else P.check_why[0] = 0;
    gtk_widget_set_sensitive(P.check, !P.run && !P.check_why[0] && !cpk_active() && P.nrow > 0 && !v->busy);
    gtk_widget_set_visible(P.stop, P.run != RUN_NONE);
    gtk_widget_set_sensitive(P.stop, P.run != RUN_NONE && !P.stopping);
    if (P.check_why[0] && !P.run) { snprintf(t, sizeof t, "Check this CO cannot start now: %s", P.check_why); markup(P.wstatus, "#d9730d", t); }
    else markup(P.wstatus, P.run ? NULL : sev_col[P.sev < 0 ? 0 : P.sev > 2 ? 2 : P.sev], P.status);
    markup(P.wdetails, NULL, P.run ? "" : P.details);
    P.filling = 0;
}

/* ================================================================ (Task 15) what the Profiles page reads, and Load into the tables */
int cpwc_start(int core, int *v) { return start_of(core, v); }
int cpwc_now(int core, int *v) { return now_of(core, v); }
int cpwc_floor(int *fl) { return floor_now(fl); }
int cpwc_load(const ctune_values *v, char *sk, size_t n)
{
    int c, i, k = 0;
    char t[24];
    if (!P.page) return 0;
    for (c = 0; c < CT_MAX_CORES; c++) {
        if (v->co[c] == CS_CO_NONE) continue;
        for (i = 0; i < P.nrow && P.core[i] != c; i++) ;
        if (i == P.nrow) {
            size_t l = strlen(sk);
            if (l + 3 < n) snprintf(sk + l, n - l, "%sCore %d CO %d (no such core in the table)", l ? "; " : "", c, v->co[c]);
            continue;
        }
        snprintf(t, sizeof t, "%d", v->co[c]);
        gtk_entry_set_text(GTK_ENTRY(P.cell[i]), t);   /* (marks the cell edited; its own check shows a refusal in the cell) */
        P.edited[i] = 1;
        k++;
    }
    return k;
}

/* ================================================================ tests (SRS_TESTING=1 and gtd_test_hooks_ok(1), through cpw_gui.c's script) */
static void first_label(GtkWidget *w, char *b, size_t n)
{
    GList *l, *k;
    if (b[0] || !w) return;
    if (GTK_IS_LABEL(w) && gtk_label_get_text(GTK_LABEL(w))[0]) { snprintf(b, n, "%s", gtk_label_get_text(GTK_LABEL(w))); return; }
    if (!GTK_IS_CONTAINER(w)) return;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k && !b[0]; k = k->next) first_label(k->data, b, n);
    g_list_free(l);
}
static GtkWidget *find_type(GtkWidget *w, GType t)
{
    GList *l, *k;
    GtkWidget *hit = NULL;
    if (!w) return NULL;
    if (G_TYPE_CHECK_INSTANCE_TYPE(w, t)) return w;
    if (!GTK_IS_CONTAINER(w)) return NULL;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k && !hit; k = k->next) hit = find_type(k->data, t);
    g_list_free(l);
    return hit;
}
static GtkWidget *find_button(GtkWidget *w, const char *label)
{
    GList *l, *k;
    GtkWidget *hit = NULL;
    if (!w) return NULL;
    if (GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w)) && !strcmp(gtk_button_get_label(GTK_BUTTON(w)), label)) return w;
    if (!GTK_IS_CONTAINER(w)) return NULL;
    l = gtk_container_get_children(GTK_CONTAINER(w));
    for (k = l; k && !hit; k = k->next) hit = find_button(k->data, label);
    g_list_free(l);
    return hit;
}
/* SRS's main window: the page its stack shows and the tab its notebook shows there (from 1; 0 = none) */
static void main_dump(FILE *f)
{
    GList *l = gtk_window_list_toplevels(), *k;
    for (k = l; k; k = k->next) {
        GtkWidget *w = k->data, *st, *ch, *nb;
        char lb[200] = "";
        int cur;
        if (w == ctw_window() || !GTK_IS_WINDOW(w) || !gtk_widget_get_visible(w) || !(st = find_type(w, GTK_TYPE_STACK))) continue;
        ch = gtk_stack_get_visible_child(GTK_STACK(st));
        nb = ch ? find_type(ch, GTK_TYPE_NOTEBOOK) : NULL;
        cur = nb ? gtk_notebook_get_current_page(GTK_NOTEBOOK(nb)) : -1;
        if (nb && cur >= 0) first_label(gtk_notebook_get_tab_label(GTK_NOTEBOOK(nb), gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb), cur)), lb, sizeof lb);
        fprintf(f, "main: %s | tab %d %s\n", gtk_stack_get_visible_child_name(GTK_STACK(st)) ? gtk_stack_get_visible_child_name(GTK_STACK(st)) : "?", cur + 1, lb);   /* counted from 1, as the brief's "tab 4" */
        break;
    }
    g_list_free(l);
}

void cpwc_dump(FILE *f)
{
    int i, fl;
    GtkWidget *cb = find_button(ctw_tab_box(CTW_TAB_CO), "Open CO Search");
    if (!P.page) { fprintf(f, "co page: none\n"); return; }
    fprintf(f, "co rows: %d\n", P.nrow);
    for (i = 0; i < P.nrow; i++)
        fprintf(f, "co row %d: start %s | now %s | set %s | %s%s| %s | tick %s\n", P.core[i], gtk_label_get_text(GTK_LABEL(P.lstart[i])), gtk_label_get_text(GTK_LABEL(P.lnow[i])),
                gtk_entry_get_text(GTK_ENTRY(P.cell[i])), gtk_label_get_text(GTK_LABEL(P.cnote[i])), gtk_label_get_text(GTK_LABEL(P.cnote[i]))[0] ? " " : "",
                gtk_widget_is_sensitive(P.cell[i]) ? "input" : "greyed",
                gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(P.tick[i])) ? "on" : "off");
    if (floor_now(&fl) == 0) fprintf(f, "co-range: (%d .. 0)\n", fl); else fprintf(f, "co-range: not known\n");
    fprintf(f, "co-reason: %s\n", gtk_widget_get_visible(P.reason) ? gtk_label_get_text(GTK_LABEL(P.reason)) : "");
    fprintf(f, "co-info: %s\n", gtk_widget_get_visible(P.info) ? gtk_label_get_text(GTK_LABEL(P.info)) : "");
    fprintf(f, "co-note: %s\n", gtk_widget_get_visible(P.wnote) ? gtk_label_get_text(GTK_LABEL(P.wnote)) : "");
    fprintf(f, "co-apply: %s\n", gtk_widget_is_sensitive(P.apply) ? "enabled" : "greyed");
    fprintf(f, "co-check: %s\n", gtk_widget_is_sensitive(P.check) ? "enabled" : "greyed");
    fprintf(f, "co-stop: %s\n", !gtk_widget_get_visible(P.stop) ? "hidden" : gtk_widget_is_sensitive(P.stop) ? "enabled" : "greyed");
    fprintf(f, "co-run: %s\n", run_word[P.run]);
    fprintf(f, "co-status: %s\n", gtk_widget_get_visible(P.wstatus) ? gtk_label_get_text(GTK_LABEL(P.wstatus)) : "");
    fprintf(f, "co-details: %s\n", gtk_widget_get_visible(P.wdetails) ? gtk_label_get_text(GTK_LABEL(P.wdetails)) : "");
    fprintf(f, "co-search-button: %s\n", cb && gtk_widget_get_visible(cb) ? gtk_button_get_label(GTK_BUTTON(cb)) : "(none)");
    ctwc_dump(f);   /* C's Checks tab (a check running there) */
    main_dump(f);
}

static gboolean close_idle(gpointer d) { (void)d; if (ctw_window()) gtk_window_close(GTK_WINDOW(ctw_window())); return G_SOURCE_REMOVE; }
int cpwc_script(const char *cmd, const char *a1, const char *rest, FILE *log)
{
    int i, core = atoi(a1);
    if (!strcmp(cmd, "co-closewin")) { g_idle_add(close_idle, NULL); fprintf(log, "co-closewin: asked\n"); return 1; }   /* the close button (delete-event) */
    if (strcmp(cmd, "co") && strcmp(cmd, "co-tick") && strcmp(cmd, "co-press")) return 0;
    if (!P.page) { fprintf(log, "%s: no Curve Optimizer page\n", cmd); return 1; }
    if (!strcmp(cmd, "co-press")) {
        GtkWidget *b = !strcmp(a1, "apply") ? P.apply : !strcmp(a1, "check") ? P.check : !strcmp(a1, "stop") ? P.stop :
                       !strcmp(a1, "open-co-search") ? find_button(ctw_tab_box(CTW_TAB_CO), "Open CO Search") : NULL;
        if (!b) fprintf(log, "co-press: no button %s\n", a1);
        else if (!gtk_widget_is_sensitive(b) || !gtk_widget_get_visible(b)) fprintf(log, "co-press %s: greyed or hidden\n", a1);
        else { cpw_test_click(b); fprintf(log, "co-press %s: pressed\n", a1); }
        return 1;
    }
    for (i = 0; i < P.nrow && P.core[i] != core; i++) ;
    if (i == P.nrow) { fprintf(log, "%s: no core %s\n", cmd, a1); return 1; }
    if (!strcmp(cmd, "co")) gtk_entry_set_text(GTK_ENTRY(P.cell[i]), rest);   /* (marks the cell edited) */
    else { gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(P.tick[i]), !strcmp(rest, "on")); P.ticks_user = 1; }
    fprintf(log, "%s %d: %s\n", cmd, core, rest);
    return 1;
}

/* wait-co (the table has every value), wait-check-phase stretch|cycler, wait-check-done (a run ended). 1 = a wait of this page */
int cpwc_wait(const char *cmd, const char *txt, int *done)
{
    int i, v;
    if (!strcmp(cmd, "wait-co")) {
        *done = P.page && P.nrow > 0;
        for (i = 0; *done && i < P.nrow; i++) if (!start_of(P.core[i], &v) || !now_of(P.core[i], &v)) *done = 0;
        return 1;
    }
    if (!strcmp(cmd, "wait-check-phase")) { *done = !strcmp(run_word[P.run], txt); return 1; }
    if (!strcmp(cmd, "wait-check-done")) { *done = P.had_run && P.run == RUN_NONE; return 1; }
    return 0;
}
