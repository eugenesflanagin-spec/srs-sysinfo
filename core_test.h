/* core_test.h - one checked load on given CPUs for a set time: the Core Cycler's per-core test step (split out of
 * cycler.c run_step unchanged, 4.0), for the Core Cycler and the CO search.
 *
 * ctest_run starts one worker thread per CPU, each pinned to its CPU and running the checked load (cl_new_checked,
 * allocated after pinning), and watches them every 50 ms until the time is up. The step fails on:
 * - a wrong result from any pass (also from the last pass, cut short when the step ends or on Stop);
 * - a load that stops responding: no finished pass for watchdog_s (counted from the step's start before the first);
 * - the caller's tick saying so (a machine-check error).
 * When it ends, each worker is told to stop and is joined; one that has not ended within 2 s (all of them together) is
 * left behind, detached: its block is reference-counted and freed by the worker itself when it returns, so it never
 * touches freed memory. A worker the watchdog gave up on is detached at once.
 *
 * Test hooks (SRS_TESTING=1 only, unchanged from 3.2): SRS_TEST_CYCLER_HANG=<load id> (that load's worker sleeps 2 s
 * without a pass and without looking at Stop); SRS_TEST_CYCLER_FAULT / SRS_TEST_CYCLER_KAT through cpu_loads.c.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CORE_TEST_H
#define SRS_CORE_TEST_H

/* the verdict (ctest_out.verdict) */
enum { CTEST_PASS,      /* ran its time cleanly */
       CTEST_WRONG,     /* a wrong result (after_s) */
       CTEST_HANG,      /* the load stopped responding (after_s) */
       CTEST_NOPIN,     /* a worker could not be pinned to its CPU (cpu): "CPU N is not available" */
       CTEST_NOLOAD,    /* the load could not start: "(out of memory)" */
       CTEST_NOTHREAD,  /* "(out of memory or threads)": kept apart so run_step keeps both words (F18). Also ncpu outside
                           1..CTEST_MAX_CPUS (no worker started, no time spent) */
       CTEST_CALLER,    /* the tick returned 1: the caller failed the step */
       CTEST_STOP };    /* *stop became non-zero */

#define CTEST_MAX_CPUS 64   /* the Core Cycler and the CO search load one core's threads (at most 4) */

typedef struct {
    const int *cpus; int ncpu;      /* one pinned worker per CPU */
    int load;                       /* CL_* */
    double secs, watchdog_s;
    const int *stop;                /* read with __atomic_load_n: non-zero = Stop. NULL = no Stop. A worker left behind
                                       may still read it after ctest_run returns (only when fault_at_stop is set): it must
                                       point to storage that lives as long as the process (a static) */
    /* every 50 ms: elapsed / left seconds; return 0 = go on, 1 = the caller failed the step (a machine-check error).
       NULL = none. It runs first in each 50 ms round, before Stop is looked at: a Stop it causes (or sees) ends the step
       in the same round, as CTEST_STOP even when it also returned 1. Then the workers are checked (unless it returned 1),
       in the order: not pinned, load not started, wrong result, not responding. ctest_run takes no lock of its own */
    int (*tick)(void *arg, double elapsed_s, double left_s);
    void *arg;
    int fault_at_stop;              /* SRS_TEST_CYCLER_FAULT_AT_STOP passthrough: the pass cut short by Stop reports one
                                       wrong result */
} ctest_req;

/* after_s: seconds from the step's start to the failure (WRONG, HANG; as the 3.2 row's failed_after_s).
   cpu: the CPU of a NOPIN (-1 otherwise) */
typedef struct { int verdict; double after_s; int cpu; } ctest_out;

/* runs the step; returns when it ended and every worker was joined or left behind (at most about 2 s after the end).
   Call from one thread; several ctest_run may run at once in different threads (they share nothing) */
void ctest_run(const ctest_req *rq, ctest_out *out);

#endif
