/* cycler.h - the Core Cycler run engine (SRS 3.2): one physical core at a time under checked single-thread loads,
 * a verdict per core, machine-check errors tied to cores, a watchdog, a run record on the disk and Resume after a crash.
 *
 * Threads: cc_start / cc_resume start one controller thread that runs the whole sequence and one worker thread per
 * tested CPU thread (pinned with pthread_setaffinity_np; every other CPU stays idle). Everything the caller sees is
 * copied out by cc_tick under the engine's lock, so cc_tick is cheap and may be called from the GUI or CLI thread
 * (~1/s). cc_* calls must come from one thread at a time (the GUI thread, or the CLI's loop).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CYCLER_H
#define SRS_CYCLER_H

#include <stddef.h>
#include "cpu_topo.h"

enum { CC_QUICK, CC_STANDARD, CC_OVERNIGHT, CC_CUSTOM };    /* presets */
enum { CC_T_ONE, CC_T_BOTH, CC_T_CYCLE };                   /* threads: first thread only / all threads / A, B, both */

typedef struct {
    int preset;                 /* CC_QUICK ... CC_CUSTOM */
    int minutes;                /* CC_CUSTOM: minutes per core, 1 to 120 */
    unsigned loads;             /* bit mask of 1 << CL_* (cpu_loads.h); loads this CPU cannot run are left out */
    int threads;                /* CC_T_* */
    int ncores;                 /* 0 = every core */
    int cores[CT_MAX_CORES];    /* core numbers ("Core N", ct_core.index) in the order to test them */
} cc_cfg;

/* Quick, every load this CPU can run, one thread, every core */
void cc_cfg_default(cc_cfg *c);
/* seconds per load for one thread step of one core: Quick 120/n, Standard 360/n, Overnight 360/n (per round), Custom
   minutes*60/n; 0 when n < 1 or the custom minutes are not 1 to 120. Tests: SRS_TESTING=1 + SRS_TEST_CYCLER_SECS=k gives k. */
int cc_step_seconds(const cc_cfg *c, int nloads_running);

enum { CC_WAIT, CC_RUN, CC_PASS, CC_FAIL, CC_SKIP };        /* row states */

typedef struct {
    int core;                   /* "Core N" (ct_core.index) */
    int state;                  /* CC_WAIT ... CC_SKIP */
    int failed_load;            /* CL_* of the failing load, -1 = none */
    double failed_after_s;      /* seconds into that load when it failed, -1 = not known (a crash) */
    char why[96];               /* "wrong result", "load stopped responding", "machine-check error", "machine-check error
                                   before its turn", "error reported after its turn", "crash", "CPU N is not available",
                                   "stopped before the end of its turn" (a WAIT row after Stop) */
    int mce;                    /* machine-check errors the kernel logged for this core's CPUs during the run */
    int top_mhz;                /* highest scaling_cur_freq of the loaded CPUs seen during its turns, 0 = none */
    int max_temp_c;             /* highest k10temp Tctl / Tccd during its turns, -1 = not readable */
    int late;                   /* 1 = failed by an error reported after its turn */
} cc_row;

typedef struct {
    int running;
    int phase;                  /* 0 loads, 1 late-error wait, 2 done */
    int cur_core;               /* core number being tested, -1 = none */
    int cur_load;               /* CL_* being run, -1 = none */
    int cur_thread_step;        /* 0 = first thread (A), 1 = second thread (B), 2 = all threads of the core */
    double step_left_s, late_left_s;
    int nrows;
    cc_row row[CT_MAX_CORES];   /* one per tested core, in test order */
    int shared_mce;             /* errors from shared parts (L3, memory controller, ...) or not tied to any CPU */
    int other_mce;              /* errors naming a CPU of a core that is not in this run */
    int errors_checked;         /* 0 = the kernel log could not be read: machine-check errors are not checked */
    char errors_why[160];       /* why not (a plain sentence) */
    char status[200];           /* one line: what is going on */
    int round;                  /* Overnight: the round, from 1 */
    int stopped;                /* 1 = ended by Stop (results are partial) */
    int late_skipped;           /* 1 = the wait for late errors was skipped or cut short */
} cc_status;

/* 0 = started; -1 + a plain sentence in why: another SRS load runs (Stress & Burnin, a GPU test), a run is already
   going, custom minutes not 1 to 120, no load or core to run, or the run record cannot be written */
int cc_start(const cc_cfg *c, char *why, size_t n);
/* continue the run whose record says it was still running (a crash): finished rows kept, the crashed core FAIL
   "crash", on with the next core. -1 + why when there is nothing to resume or another load runs */
int cc_resume(char *why, size_t n);
void cc_stop(void);             /* waits until the workers have stopped; the record says "stopped" */
void cc_skip_late_wait(void);   /* end the wait for late errors (after at least 1 s, so the last report completes) */
int cc_tick(cc_status *st);     /* copies the status; 1 while running */
int cc_active(void);            /* 1 while a run is going (other SRS loads can refuse to start) */

/* the run record (~/.local/state/srs/core-cycler-run.json, $XDG_STATE_HOME/srs when set): 1 = there is one (st / cfg
   filled when not NULL; crashed = 1 when it still says "running", i.e. SRS or the PC went down during a step) */
int cc_record_get(cc_status *st, cc_cfg *cfg, int *crashed);
void cc_record_clear(void);

struct srs_out;
void cc_render(struct srs_out *o, const cc_status *st, const cc_cfg *c);
/* -> ~/.cache/srs/core-cycler-YYYYMMDD-HHMMSS.txt; 0 ok */
int cc_save_summary(const cc_status *st, const cc_cfg *c, char *path, size_t n);

#endif
