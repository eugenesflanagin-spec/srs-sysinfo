/* memtest.h - Memory Test (SRS 4.0): the controller. Start, the sequence, the engine child, the watchdog, the desktop
 * safety net, the kernel watches (machine checks, hwpoison lines, EDAC), the minimal run record and the verdict.
 *
 * Threads (as cycler.c): mtest_start runs on the caller thread (the GTK main thread or the CLI's loop) and does only the
 * refusals (spec 10.1, the load gate, the two-way test-mode interlock) and the first, minimal run record; it then starts
 * ONE controller thread and returns at once. Everything slow runs on that thread: opening the kernel log, the EDAC
 * baseline, forking the engine (PR_SET_PDEATHSIG follows the forking thread, so the engine is always forked from the
 * controller thread, also when it is started again after a hang), the allocation (a 17 GB lock never freezes the
 * window), the sequence and the late-error wait. g_mu guards the status; mtest_tick copies it. mtest_* calls come from
 * one caller thread at a time. Only mtest_stop blocks (until the child is gone: at most about 3 s).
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
enum { MT_REC_NONE, MT_REC_DONE, MT_REC_STOPPED, MT_REC_LIVE, MT_REC_CRASH, MT_REC_ABORTED, MT_REC_UNSURE };
#define MTEST_MAX_ROWS MTP_MAX_SEQ
#define MTEST_MAX_ERRS 4096          /* full error records kept per run (the engine sends at most 256 per step) */
#define MTEST_CYCLES_KEPT 100        /* per row, the errors of the last 100 cycles (mtest_cycle_errors) */
#define MTEST_LOG_MAX 2000           /* log lines kept (mtest_log); later lines are only counted */
#define MTEST_LOG_ERRS 100           /* error lines in the log; later errors are only counted */

typedef struct {
    int seq, step, test, state, rounded_up, aborts;   /* seq = the row's sequence index, step = index into p->step[] */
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
int  mtest_resume(char *why, size_t n);       /* Task 8; until then: -1, nothing to resume */
void mtest_stop(void);                        /* returns when the child is gone (<= 3 s) */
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

#endif
