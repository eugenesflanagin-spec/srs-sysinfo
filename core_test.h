/* core_test.h - one checked load on given CPUs for a set time: one per-core test step (4.0: the Core Cycler's step,
 * moved out of cycler.c unchanged; shared with the CO search).
 *
 * ctest_run starts one worker thread per CPU, each pinned to its CPU and running the checked load (cl_new_checked,
 * allocated after pinning), and watches them every 50 ms until the time is up. The step fails on:
 * - a wrong result from any pass (also from the last pass, cut short when the step ends or on Stop);
 * - a load that stops responding: no finished pass for watchdog_s (counted from the step's start before the first);
 * - the caller's tick saying so.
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
       CTEST_NOTHREAD,  /* a worker thread could not be made, or its memory not allocated: "(out of memory or threads)" */
       CTEST_CALLER,    /* the tick returned 1: the caller failed the step */
       CTEST_STOP,      /* *stop became non-zero */
       CTEST_BADREQ };  /* the request itself is wrong (a caller's error, not the machine's): ncpu < 1, cpus NULL,
                           watchdog_s not above 0, or secs not above 0 or not finite (NaN, +inf). Nothing was started and
                           no time spent; the CPUs were not tested (never a PASS) */

typedef struct {
    const int *cpus; int ncpu;      /* one pinned worker per CPU (ncpu >= 1; no upper cap: the worker list is allocated
                                       per call) */
    int load;                       /* CL_* */
    double secs, watchdog_s;        /* the step's time (> 0 and finite); no finished pass for watchdog_s = not
                                       responding (> 0) */
    const int *stop;                /* read with __atomic_load_n: non-zero = Stop. NULL = no Stop. Only when fault_at_stop
                                       is set must *stop outlive ctest_run (a worker left behind reads it); otherwise any
                                       lifetime covering the call is enough */
    /* every 50 ms: elapsed / left seconds; return 0 = go on, 1 = the caller failed the step (for example on a
       machine-check error it watches for). NULL = none. It runs first in each 50 ms round, before Stop is looked at: a
       Stop it causes (or sees) ends the step in the same round, as CTEST_STOP even when it also returned 1. Then the
       workers are checked (unless it returned 1), in the order: not pinned, load not started, wrong result, not
       responding. ctest_run takes no lock of its own */
    int (*tick)(void *arg, double elapsed_s, double left_s);
    void *arg;
    int fault_at_stop;              /* test hook (the caller's SRS_TEST_CYCLER_FAULT_AT_STOP): the pass cut short by
                                       Stop reports one wrong result */
} ctest_req;

/* after_s: seconds from the step's start to the failure (WRONG, HANG; 0 otherwise).
   cpu: the CPU of a NOPIN (-1 otherwise) */
typedef struct { int verdict; double after_s; int cpu; } ctest_out;

/* runs the step; returns when it ended and every worker was joined or left behind (at most about 2 s after the end).
   rq and out must not be NULL. Call from one thread; several ctest_run may run at once in different threads (they share nothing) */
void ctest_run(const ctest_req *rq, ctest_out *out);

#endif
