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
#include "cpu_smu.h"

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
    int aborts;                 /* times SRS itself went down (same boot) while this core ran; the 2nd = FAIL */
    int co;                     /* 3.2 (design 13): the Curve Optimizer value its recorded result was tested at (the run's
                                   start, or the reading at Resume for a turn after it), CS_CO_NONE = not read */
    int co_next;                /* Overnight + Resume: the CO read at Resume, taken as co when its next turn begins (a later
                                   round); CS_CO_NONE = none waiting */
    char irq_note[240];         /* 4.3: "core 3 also handled most of the NVMe interrupts during this test (41,000) - ..."
                                   (irq_map.c), the row's first note in the run; "" = none. Informational only: never a state
                                   or a verdict. In the run record ("irq_note"), so Resume and another window keep it */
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
    int log_lost;               /* 1 = the kernel log overran while it was read (lines lost): errors may have been missed */
    char errors_why[160];       /* why not (a plain sentence) */
    char status[200];           /* one line: what is going on */
    int round;                  /* Overnight: the round, from 1 */
    int stopped;                /* 1 = ended by Stop (results are partial) */
    int late_skipped;           /* 1 = the full wait for late errors did not happen (skipped, Stop, Overnight) */
    int crashes_untied;         /* (3.2 release check S1) times the PC went down while no core was under test (in the wait for
                                   late errors, or before a load began) and the run went on after Resume: a pass is less certain */
    int stops_untied;           /* times the run was cut short without Stop (SRS ended, or SRS could not tell whether the PC
                                   restarted) and went on after Resume with nothing failed for it: a pass is less certain */
    char end_why[180];          /* why the run ended itself early ("" = Stop or a normal end), e.g. the record not written */
    int co_state;               /* 3.2: the CO reading when the run started (cpu_smu.h COS_*) */
    char co_line[300];          /* ... in a sentence: "CO (read from the CPU): all-core -25", "CO: needs the ryzen_smu driver" */
    char co_changed[300];       /* Resume: "CO changed since the run began: core 2 -25 -> -22." ("" = no change seen) */
    char co_resume_line[320];   /* Resume: "At Resume: CO (read from the CPU): all-core -22" - the CO the cores still to run
                                   run at ("" = not resumed, or nothing read then); co_line stays the run's start */
    int rec_kind;               /* cc_record_get only: CC_REC_* */
    int rec_own;                /* cc_record_get only, CC_REC_LIVE: 1 = the run is this process's own (0 = another SRS) */
    char live_note[600];        /* 4.0 chain D: the live CPU settings the run had (live_note.h), sampled on the run's own thread at its start
                                   and end and kept in the run record; "" = none, or a record from before this build. Never asked at draw time */
} cc_status;

/* what a run record says (cc_status.rec_kind from cc_record_get) */
enum {
    CC_REC_NONE,
    CC_REC_DONE,                /* finished */
    CC_REC_STOPPED,             /* Stop, or ended itself early (end_why) */
    CC_REC_LIVE,                /* "running" and its owner is alive (this or another SRS window holds the run lock): not a crash */
    CC_REC_CRASH,               /* "running" from another boot (the PC restarted): the running core is "not stable at its CO" */
    CC_REC_ABORTED,             /* "running", same boot, owner gone: SRS stopped without Stop; Resume tests that core again
                                   (a second time on the same core: that core FAILs "SRS itself stopped twice ...") */
    CC_REC_UNSURE               /* "running", owner gone, and no boot_id on both sides with only a btime to go by that differs
                                   (the clock may have been stepped) or no identity in common: handled as ABORTED, with
                                   "cannot tell whether the PC restarted" */
};

/* 0 = started; -1 + a plain sentence in why: another SRS load runs (Stress & Burnin, a GPU test), a run is already
   going (here, or "in another SRS window": one run per PC, held by a lock file in the state folder), custom minutes not
   1 to 120, no load or core to run, or the run record cannot be written. A before-step record write that fails later
   ends the run as stopped (end_why), so a crash is never tied to the wrong core. */
int cc_start(const cc_cfg *c, char *why, size_t n);
/* 3.2: the CO reading (cpu_smu.h) the caller made right before cc_start / cc_resume (the window and the command line ask
   SRS's GPU service: gpu_tune.c gtune_cpu_co); the next cc_start / cc_resume takes it (and forgets it). A start without
   one says "CO: not read". At Resume the finished rows keep the CO recorded for them (or none), the rows still to run take
   the CO read at Resume (co_resume_line), and a recorded value that differs now is noted (cc_status.co_changed). The
   reading is forgotten after the next cc_start / cc_resume, whether it started or not. The engine itself never reads the SMU */
void cc_co_reading(const cs_read *r);
/* continue the run whose record says it was still running: finished rows kept. After a crash of the PC (CC_REC_CRASH)
   the running core is FAIL "crash" and the run goes on with the next core. After SRS ended without Stop on the same boot
   (CC_REC_ABORTED) or when SRS cannot tell whether the PC restarted (CC_REC_UNSURE), that core is tested again - unless
   SRS already went down once on it (cc_row.aborts == 1): then it is FAIL "SRS itself stopped twice while this core was
   tested" and the run goes on with the next core. Takes the run lock first, then reads the record. -1 + why when there
   is nothing to resume, the run is still going in another SRS window, or another load runs */
int cc_resume(char *why, size_t n);
void cc_stop(void);             /* waits until the workers have stopped; the record says "stopped" */
void cc_skip_late_wait(void);   /* end the wait for late errors (after at least 1 s, so the last report completes) */
int cc_tick(cc_status *st);     /* copies the status; 1 while running */
int cc_active(void);            /* 1 while a run is going (other SRS loads can refuse to start) */
/* 1 while a Core Cycler run is going in ANY process of this user, this one included (the run lock in the state folder
   is held): SRS Burner's searches and the windows' gates use it, since cc_active() only knows this process */
int cc_running_anywhere(void);

/* the run record (~/.local/state/srs/core-cycler-run.json, $XDG_STATE_HOME/srs when set): 1 = there is one (st / cfg
   filled when not NULL; st->rec_kind says which kind, st->status says it in a sentence). crashed = 1 for a real crash or
   abnormal end (CC_REC_CRASH, CC_REC_ABORTED, CC_REC_UNSURE); 0 for a run still going (CC_REC_LIVE), a finished or a stopped one */
int cc_record_get(cc_status *st, cc_cfg *cfg, int *crashed);
void cc_record_clear(void);

struct srs_out;
void cc_render(struct srs_out *o, const cc_status *st, const cc_cfg *c);
/* the colour (C_GREEN, C_ORANGE, C_RED, C_BLACK ...) of the verdict's sentence as cc_render draws it: green only for a pass
   nothing makes less certain (not for unchecked errors, lost log lines, errors not tied to a core, or a cut-short wait for
   late errors) */
int cc_verdict_color(const cc_status *st, const cc_cfg *c);
/* -> ~/.cache/srs/core-cycler-YYYYMMDD-HHMMSS.txt; 0 ok */
int cc_save_summary(const cc_status *st, const cc_cfg *c, char *path, size_t n);

#endif
