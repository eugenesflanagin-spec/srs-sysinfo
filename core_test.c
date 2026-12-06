/* core_test.c - one checked load on given CPUs for a set time (see core_test.h): the Core Cycler's run_step, moved out
 * of cycler.c unchanged (4.0) so the CO search runs exactly the same test.
 *
 * Locking: each worker has its own heap block (worker) with atomics that only it writes (passes, wrong results, last
 * pass time, state) and a run flag that only ctest_run writes. The block is reference-counted (ctest_run + worker): a
 * worker abandoned by the watchdog, or one that does not stop in time, keeps its block until it returns, so it never
 * touches freed memory. A worker reads nothing of the request after it starts (its block has copies) but *stop, and
 * that only with the fault_at_stop hook.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "core_test.h"
#include "cpu_loads.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define STOP_WAIT_S 2.0      /* a stopped worker ends within one sweep (milliseconds); 2 s without it = not responding */
#define TICK_S 0.05          /* the watching loop */

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static long long now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void nap(double s)
{
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&ts, &ts) && errno == EINTR) { }
}

static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

typedef struct worker {
    int refs;                   /* atomic: ctest_run + thread; the last one out frees the block */
    int cpu, load;
    volatile int run;           /* 1 = keep going (cl_pass polls it); written by ctest_run only */
    long bad, passes;           /* atomic, written by the worker */
    long long last_us;          /* atomic: CLOCK_MONOTONIC microseconds of the last finished pass, 0 = none yet */
    int fail;                   /* atomic: 0, W_NOPIN, W_NOLOAD */
    int ended;                  /* atomic: 1 = the thread is about to return */
    int fault_at_stop;          /* the request's, copied: a worker left behind never reads the request */
    const int *stop;
    pthread_t th;
} worker;
enum { W_NOPIN = 1, W_NOLOAD };

static void w_unref(worker *w)
{
    if (__atomic_sub_fetch(&w->refs, 1, __ATOMIC_ACQ_REL) == 0) free(w);
}

static int pin_self(int cpu)
{
    cpu_set_t *set;
    size_t sz;
    int rc;
    if (cpu < 0 || cpu > 65535 || !(set = CPU_ALLOC(cpu + 1))) return -1;
    sz = CPU_ALLOC_SIZE(cpu + 1);
    CPU_ZERO_S(sz, set);
    CPU_SET_S(cpu, sz, set);
    rc = pthread_setaffinity_np(pthread_self(), sz, set);
    CPU_FREE(set);
    return rc ? -1 : 0;
}

static int hang_hook(int load)
{
    const char *h = getenv("SRS_TEST_CYCLER_HANG");
    return testing() && h && !strcmp(h, cl_id[load]);
}

static void *w_main(void *p)
{
    worker *w = p;
    cl_state *s;
    if (pin_self(w->cpu)) __atomic_store_n(&w->fail, W_NOPIN, __ATOMIC_RELEASE);
    else if (hang_hook(w->load)) nap(2.0);   /* a load that stops responding: no pass, deaf to Stop */
    else if (!(s = cl_new_checked(w->load))) __atomic_store_n(&w->fail, W_NOLOAD, __ATOMIC_RELEASE);
    else {   /* allocated after pinning: the memory is local to this core */
        while (__atomic_load_n(&w->run, __ATOMIC_ACQUIRE) == 1) {
            long b = 0;
            cl_pass(s, &w->run, &b);
            if (w->fault_at_stop && w->stop && __atomic_load_n(w->stop, __ATOMIC_ACQUIRE)) b++;   /* test hook */
            if (b) __atomic_add_fetch(&w->bad, b, __ATOMIC_ACQ_REL);
            __atomic_add_fetch(&w->passes, 1, __ATOMIC_ACQ_REL);
            __atomic_store_n(&w->last_us, now_us(), __ATOMIC_RELEASE);
        }
        cl_free(s);
    }
    __atomic_store_n(&w->ended, 1, __ATOMIC_RELEASE);
    w_unref(w);
    return NULL;
}

static int stop_seen(const ctest_req *rq) { return rq->stop && __atomic_load_n(rq->stop, __ATOMIC_ACQUIRE); }

void ctest_run(const ctest_req *rq, ctest_out *out)
{
    worker **w;
    int *abandoned;
    int nw = 0, i, v = CTEST_PASS;
    double t0, end, wait_end, after = 0;

    out->verdict = CTEST_BADREQ;
    out->after_s = 0;
    out->cpu = -1;
    /* the caller's error: nothing started (NaN too). A step of no time (or of no end) is never a PASS */
    if (rq->ncpu < 1 || !rq->cpus || !(rq->watchdog_s > 0) || !(rq->secs > 0) || !isfinite(rq->secs)) return;
    /* the per-call arrays on the heap: no fixed cap on the number of CPUs */
    w = calloc((size_t)rq->ncpu, sizeof *w);
    abandoned = calloc((size_t)rq->ncpu, sizeof *abandoned);
    if (!w || !abandoned) {
        free(w);
        free(abandoned);
        out->verdict = CTEST_NOTHREAD;   /* out of memory */
        return;
    }
    t0 = now_s();
    end = t0 + rq->secs;

    for (i = 0; i < rq->ncpu; i++) {
        worker *x = calloc(1, sizeof *x);
        if (!x) break;
        x->refs = 2;
        x->cpu = rq->cpus[i];
        x->load = rq->load;
        x->run = 1;
        x->fault_at_stop = rq->fault_at_stop;
        x->stop = rq->stop;
        if (pthread_create(&x->th, NULL, w_main, x)) { free(x); break; }
        w[nw++] = x;
    }
    if (nw < rq->ncpu) v = CTEST_NOTHREAD;   /* the workers that did start are still stopped and joined below */

    while (v == CTEST_PASS) {
        double t;
        int caller = 0;
        nap(TICK_S);
        if (rq->tick) {
            t = now_s();
            caller = rq->tick(rq->arg, t - t0, end - t > 0 ? end - t : 0);
        }
        t = now_s();   /* after the tick (it may poll the kernel log and write a record): the watchdog counts from here */
        if (stop_seen(rq)) { v = CTEST_STOP; break; }
        if (caller) { v = CTEST_CALLER; break; }
        for (i = 0; i < nw && v == CTEST_PASS; i++) {
            int f = __atomic_load_n(&w[i]->fail, __ATOMIC_ACQUIRE);
            long long last = __atomic_load_n(&w[i]->last_us, __ATOMIC_ACQUIRE);
            double since = last ? t - last / 1e6 : t - t0;
            if (since > t - t0) since = t - t0;
            if (f == W_NOPIN) {
                v = CTEST_NOPIN;
                out->cpu = w[i]->cpu;
            } else if (f == W_NOLOAD) {
                v = CTEST_NOLOAD;
            } else if (__atomic_load_n(&w[i]->bad, __ATOMIC_ACQUIRE) > 0) {
                v = CTEST_WRONG;
                after = t - t0;
            } else if (since > rq->watchdog_s) {
                v = CTEST_HANG;
                after = t - t0;
                abandoned[i] = 1;
            }
        }
        if (v == CTEST_PASS && t >= end) break;
    }

    /* stop the workers: each ends within one sweep; one that does not within STOP_WAIT_S is left behind (detached, its
       block freed by itself when it returns) */
    for (i = 0; i < nw; i++) __atomic_store_n(&w[i]->run, 0, __ATOMIC_RELEASE);
    wait_end = now_s() + STOP_WAIT_S;
    for (i = 0; i < nw; i++) {
        while (!abandoned[i] && !__atomic_load_n(&w[i]->ended, __ATOMIC_ACQUIRE) && now_s() < wait_end) nap(0.005);
        if (!abandoned[i] && __atomic_load_n(&w[i]->ended, __ATOMIC_ACQUIRE)) {
            pthread_join(w[i]->th, NULL);
            if ((v == CTEST_PASS || v == CTEST_STOP) && __atomic_load_n(&w[i]->bad, __ATOMIC_ACQUIRE) > 0) {
                v = CTEST_WRONG;   /* the last, cut-short pass, also on Stop */
                after = now_s() - t0;
            }
        } else {
            pthread_detach(w[i]->th);
            if (v == CTEST_PASS) {   /* a failure found first keeps its reason; Stop stays Stop */
                v = CTEST_HANG;
                after = now_s() - t0;
            }
        }
        w_unref(w[i]);
    }
    free(w);
    free(abandoned);
    out->verdict = v;
    out->after_s = after;
}
