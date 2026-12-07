/* memtest.h - Memory Test (SRS 4.0): the controller. Start, the sequence, the engine child, the watchdog, the desktop
 * safety net, the kernel watches (machine checks, hwpoison lines, EDAC), the minimal run record and the verdict.
 *
 * Threads (as cycler.c): mtest_start runs on the caller thread (the GTK main thread or the CLI's loop) and does only the
 * refusals (spec 10.1, the load gate, the two-way test-mode interlock) and the first, minimal run record; it then starts
 * ONE controller thread and returns at once. Everything slow runs on that thread: opening the kernel log, the EDAC
 * baseline, forking the engine (PR_SET_PDEATHSIG follows the forking thread, so the engine is always forked from the
 * controller thread, also when it is started again after a hang), the allocation (a 17 GB lock never freezes the
 * window), the sequence and the late-error wait. g_mu guards the status; mtest_tick copies it. mtest_* calls come from
 * one caller thread at a time. Only mtest_stop blocks (until the child is gone: usually 1-3 s, about 6.5 s at most).
 *
 * The STEP record's numbers: step = the index into p->step[] (0-based; the profile's own number is p->step[step].num),
 * seq = the index into the sequence p->seq[] (0-based; = the row), cycle = the cycle, 0-based. The engine's data keys
 * and every error record (mtest_err.step / .seq / .cycle) use these.
 *
 * The watchdog (integrator ruling, Task 6 review): per worker, the time of its last PROGRESS on CLOCK_MONOTONIC (a
 * suspend does not fire it); no PROGRESS for 10 s (SRS_TEST_MEMTEST_WATCHDOG=<s> in test mode) = no heartbeat = a hang.
 * The clock starts when STEP is sent; it is never run during ALLOC. A worker stops being watched when its PROGRESS says
 * units_done == units_total (its job finished), after its SIGBUS, or when a SHRUNK says its area was given back; a
 * worker being given back is watched until then (a hung worker blocks a give-back: the watchdog ends that). HOLD records
 * are for the display only: the engine's heartbeat sends PROGRESS for every worker in a hold, so a hold whose lead
 * worker left by SIGBUS is not a hang while the others' heartbeats go on.
 *
 * Test hooks (SRS_TESTING=1 only): SRS_TEST_MEMTEST_WATCHDOG=<seconds>, and the shared SRS_TEST_SYSFS_ROOT (CPU topology,
 * check_interval, EDAC, sensors), SRS_TEST_CYCLER_KMSG(_OVERRUN), SRS_TEST_MEMTEST_* of memtest_sys.h / memtest_engine.h.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MEMTEST_H
#define SRS_MEMTEST_H

#include <stddef.h>
#include "memtest_algo.h"
#include "memtest_profile.h"
#include "memtest_sys.h"

enum { MTR_WAIT, MTR_RUN, MTR_DONE, MTR_FAIL, MTR_SKIP, MTR_CRASH };
enum { MTV_NONE, MTV_GREEN, MTV_ORANGE, MTV_RED };
enum { MT_REC_NONE, MT_REC_DONE, MT_REC_STOPPED, MT_REC_LIVE, MT_REC_CRASH, MT_REC_ABORTED, MT_REC_UNSURE,
       MT_REC_DAMAGED, MT_REC_FOREIGN };   /* DAMAGED: not well-formed JSON or its rows do not match its profile; FOREIGN: another PC or user's */
#define MTEST_MAX_ROWS MTP_MAX_SEQ
#define MTEST_MAX_ERRS 4096          /* full error records kept per run (the engine sends at most 256 per step) */
#define MTEST_CYCLES_KEPT 100        /* per row, the errors of the last 100 cycles (mtest_cycle_errors) */
#define MTEST_LOG_MAX 2000           /* log lines kept (mtest_log); later lines are only counted */
#define MTEST_LOG_ERRS 100           /* error lines in the log; later errors are only counted */

typedef struct {
    int seq, step, test, state, rounded_up, aborts;   /* seq = the row's sequence index, step = index into p->step[] */
    int unsure;                               /* Task 8: an abort of this row that could not be told from a PC restart */
    long long errors, read_errs, stored_errs;
    char why[120];
} mtest_row;
typedef struct {
    int running, phase;                       /* 0 sizing/alloc, 1 steps, 2 late wait, 3 done */
    char profile_name[160], profile_src[512]; int profile_kind;
    int cycle, cycles, cur_seq; double cur_pct, hold_left_s, elapsed_s, eta_s, late_left_s;
    int nrows; mtest_row row[MTEST_MAX_ROWS];
    long long errors, read_errs, stored_errs, distinct_offsets; unsigned long long bit[64]; int same_bit;
    double first_err_s; int errors_listed;    /* full records kept (<= 4096) */
    int workers; long per_mib, total_mib, start_mib, locked_mib; int huge_pct, lock_partial, swapped_seen, pin_failed;
    long start_locked_mib;                    /* locked at the first READY (locked_mib: of the areas still tested, <= total_mib) */
    char size_line[200], shrink_line[200], resume_line[200];
    int mce[4]; char mce_line[200]; int memfail; /* mce[] indexed by MCE_C_* */
    int edac_present, edac_rise; char edac_line[200];
    int errors_checked, log_lost, late_skipped, skipped_steps, stop_first_error;
    int stopped, oom_killed, child_sig, hangs, crashes_untied, stops_untied;
    char end_why[200], status[200], timings[200], timings_changed[240];
    int dimm_temp_c, dimm_temp_max_c;
    int rec_kind, rec_own;
    /* Task 7 additions (appended; Tasks 8-10 read them) */
    int sigbus;                               /* pages the kernel took away under the test (engine SIGBUS records): red */
    unsigned long long llc_bytes; int llc_fallback;   /* READY: the last-level cache used; 1 = not readable, 1 GiB used */
    int mem_unreadable;                       /* MemAvailable samples that could not be read (mtest_guard unreadable_seen) */
    int nonresident;                          /* pages of the area found not resident (mincore) at a step end */
    /* fix round 1 (I2): EDAC fail-closed */
    int edac_lost;                            /* the EDAC counts could not be read (or went down) during the run: orange */
    int edac_unwatched;                       /* modules past MTEST_EDAC_MAX, not watched: orange */
    /* Task 8: the run record, Resume and the report */
    char live_note[200];                      /* the last non-empty ctune_live_note() (chain D), "" = none; kept in the record */
    int resumed;                              /* this run is a Resume (or the record of one) */
    char profile_note[200];                   /* at Resume: the profile file changed or is missing, the embedded copy is used */
    int last_seq;                             /* the last sequence entry that ran to its end in this cycle (-1 = none) */
    long long pass;                           /* units done by the slowest worker at the last record (information only) */
    long long elapsed_ms;                     /* the record's: the run's time so far */
    char cpu[200]; long ram_mib;              /* the PC the run began on (mtest_cpu_line, MemTotal; Resume refuses a change) */
    int dimms;                                /* DIMMs counted at the start (mtest_dimm_count), -1 = not known */
    /* Task 8 fix round 1: what a Resume could not watch or compare (orange, kept in the record) */
    int gap_kern;                             /* machine checks not watched across the restart (log wrapped, unreadable, or another boot) */
    int gap_edac;                             /* EDAC not watched across the restart (another boot, or boot unknown) */
    int uncompared;                           /* installed memory or CPU could not be compared at Resume */
} mtest_status;
/* child_sig: the signal that ended the engine (not an OOM kill), -1 = it ended without a signal (an exit, EOF) or sent a
   bad record (end_why says which), 0 = none. oom_killed: a SIGKILL SRS did not send (Linux's out-of-memory killer). */

typedef struct {
    int cycles, time_pct, workers;            /* -1 = the profile's */
    long total_mib, per_worker_mib, headroom_mib; /* 0 = auto */
    int stop_on_error, no_lock, leave_one, skip_late;
} mtest_opts;

int  mtest_available(void);                   /* 1 on x86-64 Linux */
void mtest_opts_default(mtest_opts *o);
/* the checks of mtest_start that need no lock (bad input, the interlock, x86-64, sizing) and the yellow warnings of spec
   10.1 in this order: sizing (workers clamped, more than auto, less than 50 %), the lock limit, battery, DIMM above 70 C,
   memory-heavy programs, steps not available, profile notes. -1 = refused (why); else the number of warnings (<= maxw) */
int  mtest_precheck(const mtest_profile *p, const mtest_opts *o, mtest_size_out *sz, char (*warn)[200], int maxw, char *why, size_t n);
int  mtest_start(const mtest_profile *p, const mtest_opts *o, char *why, size_t n);   /* takes a copy of p */
/* Resume the run the record describes (CRASH, ABORTED or UNSURE; the checks of mtest_start, then): refused with a reason when
   the record is not an interrupted run, the installed RAM, the CPU, the profile saved with it or the engine version differ
   from what the run began with. The running step restarts as a whole (never in the middle: one step = one job). CRASH: that
   step is MTR_CRASH ("PC restarted during this test", red for good) and the run goes on with the next entry; ABORTED or
   UNSURE: it runs again, a second abort makes it FAIL. Memory is sized again, timings read again, the embedded profile used
   (with a note when its file changed or is gone). 0 = started, -1 + why. */
int  mtest_resume(char *why, size_t n);
/* the yellow warnings a Resume would give, as mtest_precheck gives them for a Start (the record's profile and options, this
   machine now, the live MemAvailable): the count, or -1 + why when the sizing is refused; 0 when the record cannot be resumed
   (mtest_resume says why) */
int  mtest_resume_precheck(char (*warn)[200], int maxw, char *why, size_t n);
void mtest_stop(void);                        /* returns when the child is gone (usually 1-3 s, about 6.5 s at most) */
void mtest_skip_late_wait(void);
int  mtest_tick(mtest_status *st);            /* copies the status; 1 = running */
int  mtest_errors(mtest_err *out, int from, int max);             /* the kept error records */
/* row's errors per cycle, oldest first: out[k] = cycle first+k+1 where first = max(0, cycles begun - MTEST_CYCLES_KEPT);
   the count returned (<= max) */
int  mtest_cycle_errors(int row, long long *out, int max);
int  mtest_active(void);                      /* this process */
int  mtest_verdict(const mtest_status *st, char *sentence, size_t n);   /* MTV_* */
int  mtest_hints(const mtest_status *st, char (*lines)[240], int max);
/* Task 7 additions: the controller's log ("HH:MM:SS  text"), lines from index from (0 = the first), at most max; the
   count copied. *total (may be NULL) = lines logged so far, kept or not. And the engine's PID (0 = none): the tests use
   it, nothing else does. */
int  mtest_log(char (*lines)[240], int from, int max, int *total);
int  mtest_engine_pid(void);
/* F1: "<pre>32 of 32 MB before the area was reduced<post>" once the area was reduced, else "" (report and window) */
void mtest_lock_was(const mtest_status *st, const char *pre, const char *post, char *b, size_t n);

/* ---- Task 8: the record, Resume, the report ----
   The record (memtest-run.json in rr_state_path, rr_write_synced; the lock memtest.lock) is the memtest's own: the Core
   Cycler's, the CO search's and SRS Burner's are other files. Written before every step, when a step ends, at the first
   error of each step, then at most once a second while errors arrive, at the late wait and at the end. Per-cycle counts are
   kept for the last MTEST_CYCLES_KEPT cycles, the first 256 error records are kept: the record stays bounded. */
#define MTEST_REC_ERRS 256
/* 1 = there is a record. st = what it says, shown as a finished or cut-short run (rec_kind MT_REC_*, status text, phase 3
   unless the run is live; a CRASH makes the running step MTR_CRASH, an ABORTED or UNSURE record reads as stopped); p (may be
   NULL) = the profile embedded in it, free it with mtp_free (zeroed when the copy is damaged); *crashed (may be NULL) = 1 for
   CRASH, ABORTED and UNSURE. mtest_render of such a status lists the error records and per-cycle counts this call read. */
int  mtest_record_get(mtest_status *st, mtest_profile *p, int *crashed);
void mtest_record_clear(void);
/* Task 10 (the window's Discard / Start over): the guarded removal; 0 = gone, -1 = refused or not removed (why = a sentence) */
int  mtest_record_discard(char *why, size_t n);
/* the error records and the per-row per-cycle counts of the record mtest_record_get read last (as mtest_errors and
   mtest_cycle_errors for the run going in this process) */
int  mtest_record_errors(mtest_err *out, int from, int max);
int  mtest_record_cycle_errors(int row, long long *out, int max);
/* the pure part of Resume (exposed for the tests' made-up records): applies kind (MT_REC_CRASH / ABORTED / UNSURE) to a
   record's status as read, and says where the run goes on. A crash outside a step counts in crashes_untied, an abort
   outside one in stops_untied. *late_only = 1: only the wait for late errors is left. 0 ok, -1 not a kind to resume */
int  mtest_resume_plan(mtest_status *st, int kind, int *start_cyc, int *start_row, int *late_only);
struct srs_out;
void s_memory_test(struct srs_out *o);                          /* the report item memory-test (Task 10) */
void mtest_render(struct srs_out *o, const mtest_status *st);
int  mtest_verdict_color(const mtest_status *st);                  /* C_GREEN / C_ORANGE / C_RED / C_BLACK (not yet) of sec.h */
int  mtest_save_text(const char *text, char *path, size_t n);        /* Task 10: the same file name and folder, text given (masked) by the caller */
int  mtest_save_report(const mtest_status *st, char *path, size_t n);   /* ~/.cache/srs/memtest-YYYYMMDD-HHMMSS.txt; 0 ok */
/* The verdict's orange reasons are also printed by the report under a red verdict (nothing less certain goes unsaid). */

/* The watchdog's decision (pure; the controller's own, exposed for the tests' made-up timelines). mtest_wd_start: a
   new step, every live worker watched from now. mtest_wd_progress: a PROGRESS (done == total: its job finished, no longer
   watched). mtest_wd_gone: its area was given back (SHRUNK) or a SIGBUS ended its step. mtest_wd_hung: the first worker
   watched and silent for more than limit_s seconds, -1 = none. */
enum { MTW_OFF, MTW_WATCH, MTW_DONE, MTW_GONE };
typedef struct { int n; double t[MTEST_MAX_WORKERS]; unsigned char st[MTEST_MAX_WORKERS]; } mtest_wd;
void mtest_wd_start(mtest_wd *w, const unsigned char *live, int n, double now);
void mtest_wd_progress(mtest_wd *w, int worker, unsigned long long done, unsigned long long total, double now);
void mtest_wd_gone(mtest_wd *w, int worker);
int  mtest_wd_hung(const mtest_wd *w, double now, double limit_s);


/* ---- Task 9: the command line (memtest_cli.c; cli.c's thin cmd_memtest) ----
   argv[0] = the program, argv[1] = "memtest". risk = the "use at your own risk" notice, ask = cli.c's ask_start (1 = yes, and
   it refuses without a terminal). Exit codes: 0 green, 1 red, 3 orange, 130 stopped by a signal (not red), 2 not started/usage. */
int  mtest_cli_main(int argc, char **argv, const char *risk, int (*ask)(const char *cmd, const char *what));

#endif
