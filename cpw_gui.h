/* cpw_gui.h - chain D's pages of the CPU Tuning window (SRS 4.0 "CPU writes", Task 13): what the Limits, Curve Optimizer and Profiles
 * pages share (cpw_gui.c) and the Limits page (cpw_limits_gui.c).
 *
 * The pages are packed into chain C's window (cpu_tuning_gui.h) through C's one build hook, ctw_install_pages(), which cpw_gui.c defines;
 * C's page code is not edited. ctw_ro_hide(CTW_TAB_LIMITS, 1) hides C's read-only limit and boost rows and its "with CPU writes" line once D's
 * controls exist, so every value shows once.
 *
 * ONE live CPU session per window (cpu_tune.h, srs-burnerd's cpu_co_session_*): it begins at the first Apply (cpu-write.lock, the load
 * gate, the agreement, the program warnings, the machine-check quiet wait, then begin) and ends on [Back to BIOS values], when the
 * window closes, when SRS quits and on SIGTERM / SIGHUP / SIGINT (cpw_shutdown). The start values always go back.
 *
 * Threads. Every ctune_* request runs in ONE worker thread (cpw_gui.c), one at a time, so the session is never used by two threads. The
 * GTK main thread never waits on a socket. The heartbeat is DRIVEN by a g_timeout_add source on the GTK main loop: each tick only raises a
 * flag that the worker serves (between jobs, and while a job waits for the user's answer to a question); a set counts as a heartbeat at
 * the service. A hung window therefore stops heartbeating, and the service puts the start values back (R-21, M17).
 *
 * The Curve Optimizer page (cpw_co_gui.c, Task 14): a per-core CO table (Apply through cpw_apply_co) and "Check this CO" (C's clock-stretch
 * check, then the Core Cycler's Standard set, on the values in use; it writes nothing).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPW_GUI_H
#define SRS_CPW_GUI_H

#include <gtk/gtk.h>
#include <stdio.h>

#include "cpu_profile.h"
#include "cpu_tune.h"

typedef struct cpw_ctx cpw_ctx;
cpw_ctx *cpw_get(void);                                   /* one per window (NULL when the window is not open) */
/* the changes: each runs the whole way in the worker (the first one begins the session); 0 = started, -1 = not started (a job runs, or the
   window is closing). parent: the window the questions open over (NULL = the CPU Tuning window) */
int  cpw_apply_limits(cpw_ctx *c, const int lim[CS_LIM_N], GtkWindow *parent);
int  cpw_apply_boost(cpw_ctx *c, int boost, const char *epp, int max_mhz, int core, GtkWindow *parent);
int  cpw_apply_co(cpw_ctx *c, const int *core, const int *co, int n, GtkWindow *parent);   /* safe order: toward 0 first */
int  cpw_back_to_start(cpw_ctx *c);                       /* ctune_end; never gated; 0 = queued */
void cpw_on_change(cpw_ctx *c, void (*cb)(void *), void *arg);   /* called on every session change, drift and gate reading (1 s) */
void cpw_shutdown(void);                                  /* quit / signals: the session ended off the main thread, cpu-write.lock released */
const char *cpw_crash_text(void);                         /* the banner sentence ("" = none) */
void cpw_pages_install(void);                             /* packs D's pages into ctw_tab_box */
GtkWidget *cpw_limits_page(void);

/* ---- shared state for the pages (GTK main thread only) ---- */
typedef struct {
    int svc_rc; ctune_svc sv;     /* the newest status (ctune_status_d; svc_rc -1 = not read, sv.state / sv.msg say why) */
    int have_svc;                 /* a status has come back at least once */
    int open;                     /* this window holds a live session */
    ctune_session s;              /* this window's session as the worker left it after its last job (a copy) */
    char since[8];                /* "10:02": when the session began */
    int busy;                     /* a job runs (begin / set / end) */
    char busy_what[120];
    int blocked; char blocked_why[300];      /* the load gate: another load runs (refused) */
    int ask; char ask_why[300];              /* another process holds bench.lock (asked at Apply) */
    int other; char other_why[200];          /* cpu-write.lock held by another SRS window or command */
    int quiet; char quiet_why[300];          /* machine-check quiet wait: seconds left (0 = quiet, -1 = unknown) */
    int ps_ok; cpw_ps_state ps;              /* the kernel's power files as read now */
    char drift[400];                         /* what another program or a sleep changed since SRS set it ("" = nothing) */
    char note[700]; int note_red;            /* the last outcome in words */
    char crash[700];                         /* the banner sentence ("" = none) */
    int locked;                              /* this window holds cpu-write.lock (Back stays shown for a session not confirmed back) */
    int agreed;                              /* this user accepted the CPU agreement of this build (read in the worker) */
    double ratio;                            /* the real clock per kernel MHz (ctune_real_mhz, read in the worker; 0 = not read yet) */
    char choices[300];                       /* the programs the user chose to carry on with in this session (said in the report line) */
    /* (Task 14) A's CO read (gtune_cpu_co, in the worker): the values before a session, and the Core Cycler's CO line of a Check run */
    int co_gen;                              /* goes up with every reading (0 = none yet) */
    cs_read co;
    char co_skip[64];                        /* the SMU program the last read on its own was skipped for ("" = it was made) */
    /* (Task 15) the CPU a profile is checked against (ctune_cpu_id, in the worker, once, after a CO read that was made) */
    int cpu_ok; char cpu_model[96]; int cpu_codename, cpu_ncores;
} cpw_view;
const cpw_view *cpw_view_get(void);
/* why a change of this kind cannot be made now ("" = it can): kind 0 limits, 1 boost / EPP / highest clock, 2 CO */
const char *cpw_gate_why(int kind);
/* the session bar for one page (Live changes, [Back to BIOS values], the drift line, the crash banner); kept current by cpw_gui.c */
GtkWidget *cpw_bar_new(void);

/* ---- tests (SRS_TESTING=1 and gtd_test_hooks_ok(1) only): the Limits page's lines and its script commands (1 = handled) ---- */
void cpwl_dump(FILE *f);
int  cpwl_script(const char *cmd, const char *a1, const char *rest, FILE *log);
void cpwl_refresh(void);
void cpwl_closed(void);
void cpw_test_click(GtkWidget *b);   /* a button pressed from its own source, so the dialog it opens runs while the script goes on */

/* ---- Task 14: the Curve Optimizer page (cpw_co_gui.c): the per-core table and Check this CO ---- */
GtkWidget *cpw_co_page(void);
void cpwc_refresh(void);
void cpwc_closed(void);      /* the window is going: a Check run is stopped and waited for, bench.lock let go */
void cpwc_shutdown(void);    /* quit / SIGTERM / SIGHUP / SIGINT (cpw_shutdown): the same, before the session ends */
void cpwc_back(void);        /* Back to BIOS values was pressed: a Check run stops (the values it checks are going) */
int  cpw_closing(void);      /* 1 = SRS quits or the window closed: nothing new begins (Task 13's stop checks, for the page) */
void cpw_co_refresh(void);   /* the worker reads the CO again (gtune_cpu_co); V.co_gen goes up when it has */
int  cpw_ask_here(const char *title, const char *text, const char *no, const char *yes);   /* a question on the GTK thread: 1 = yes */
/* (fix round 1, C1) a Check this CO run is going (1) or over (0): every D page's Apply / Set / Profile apply is greyed for the WHOLE run
   (cpw_gate_why), and the worker refuses a change that was queued anyway. Back to BIOS values is never gated */
void cpw_check_running(int running);
/* (Task 14 fix round 3) 1 while a Check this CO run goes: gui_gtk.c's load_running() counts it as a load (named exception, weak there), so the
   main window keeps this process's bench.lock for the whole run, the instant between its two parts and its last moment included */
int  cpw_check_active(void);
/* tests: the page's lines, its script commands (co, co-tick, co-press, co-closewin; 1 = handled) and waits (wait-co, wait-check-phase, wait-check-done) */
void cpwc_dump(FILE *f);
int  cpwc_script(const char *cmd, const char *a1, const char *rest, FILE *log);
int  cpwc_wait(const char *cmd, const char *txt, int *done);
/* (Task 15) what the Profiles page reads from the two other pages: the values each shows and the bounds each uses (the service's) */
int  cpwl_start(int i);                      /* a limit's start value as the Limits tab shows it (-1 = not known) */
int  cpwl_now(int i, int *v);                /* a limit as the newest PM-table sample reads it: 1 = read */
int  cpwl_bounds(int i, int *lo, int *hi);   /* the Set to range (the service's; Tctl at most its start value): 0 = known */
int  cpwc_start(int core, int *v);           /* a core's start CO (the session's, else A's CO read): 1 = known */
int  cpwc_now(int core, int *v);             /* a core's CO now: 1 = known */
int  cpwc_floor(int *fl);                    /* the session floor (the lowest CO the administrator allows): 0 = known */
/* Load into the tables (sends nothing): the Set to cells take v's values (-1 / CS_CO_NONE / "" = left as they are); what could not be put in
   a cell is added to skipped ("; "-joined). The number of cells filled */
int  cpwl_load(const ctune_values *v, char *skipped, size_t n);
int  cpwc_load(const ctune_values *v, char *skipped, size_t n);

/* ---- Task 15: the Profiles page (cpw_profiles_gui.c) ---- */
GtkWidget *cpw_profiles_page(void);
/* apply a profile: ONE job in the worker - the session's questions as a manual Apply (for every kind the profile holds), then the steps of
   cpw_prof_plan on the session's values, one at a time, each with its own questions; it stops at the first refusal or safety stop and
   names the step. 0 = started, -1 = not (a job runs, or the window is closing) */
#define CPW_PLAN_MAX (CS_LIM_N + 2 * CT_MAX_CORES + 2)   /* the most steps a profile can plan */
/* (fix round 1, I-1) steps / nsteps: the plan the user confirmed. The worker plans again on the session's values; a plan that differs stops
   BEFORE the first send ("The plan changed since you confirmed it - check it again"), nothing sent */
int  cpw_apply_profile(cpw_ctx *c, const cpw_profile *p, const cpw_step *steps, int nsteps, GtkWindow *parent);
/* (fix round 1, I-1 / M5) the ONE "now" of a session, for the worker's plan and the page's preview alike: what SRS set (v_cur), else the
   start value; a kind the session has no part for stays "not known" */
void cpw_values_now(const ctune_session *s, ctune_values *now);
/* questions on the GTK thread in the worker's dialog style (the test script can answer them). 1 = yes */
int  cpw_ask_name(const char *title, const char *text, const char *yes, const char *initial, char *out, size_t n);   /* a name typed into an entry */
int  cpw_ask_mono(const char *title, const char *text, const char *mono, const char *no, const char *yes);         /* mono: a table in a fixed-width font */
void cpwp_refresh(void);
void cpwp_closed(void);
void cpwp_dump(FILE *f);
int  cpwp_script(const char *cmd, const char *a1, const char *rest, FILE *log);
int  cpwp_wait(const char *cmd, const char *txt, int *done);

#endif
