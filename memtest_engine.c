/* memtest_engine.c - Memory Test (SRS 4.0): the engine child (locked, pinned worker areas, oom_score_adj 1000, SIGBUS,
 * give-back) and its fixed-record pipe protocol. See memtest_engine.h for the protocol and every rule.
 *
 * Threads: the main thread is the only reader of stdin and never blocks for more than 20 ms; allocation, locking, steps
 * and holds all run on the worker threads (one per worker, pinned, alive for the whole run). Records go out with one
 * write() each from whichever thread has them (< PIPE_BUF: atomic).
 *
 * The rules this file keeps:
 *  - the heartbeat: the kernels beat every 2^20 words (memtest_algo.h); the main thread turns beats, parked workers and
 *    holds into PROGRESS at most once a second, and on_block is where Stop (any step) and a SIGBUS leave a unit.
 *  - ONE mtest_algo_run per worker per STEP: a give-back parks the workers at a heartbeat block / on_chunk / the hold, or, in a cross-check
 *    step, at the unit boundary the whole group latched (mtest_cross_boundary's on_gate): a gate, it never
 *    returns and re-calls, so mf_begin_step (the once-per-step burst) runs once per job.
 *  - one stop flag per step, shared by every job (the cross-check latch reads it from whichever thread is serial).
 *  - an area is unmapped only when no job holds it any more as its own area or as a cross-check peer: a give-back parks
 *    every worker still in the step at a chunk boundary, re-pairs the peers over the workers left, then unmaps; an area a
 *    SIGBUS dropped stays mapped (its errors no longer counted) until the step's jobs have all returned.
 *  - the barrier rule: in a cross-check step every worker thread takes part in every barrier; a worker whose job ended
 *    early (SIGBUS, give-back, a stopped hang) or that has no area runs mtest_cross_standin with the waits it made.
 *  - the SIGBUS handler only records the address and kind in the worker's slot and siglongjmps (sigsetjmp(.., 1)); the
 *    main thread sends MTK_SIGBUS.
 *  - first touch by the pinned worker; mlock by raw syscall (sanitizer builds turn the libc mlock into a no-op), one
 *    granule at a time, MemAvailable >= 512 MiB checked before each granule (unreadable = stop locking).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "memtest_engine.h"
#include "memtest_fault.h"
#include "bench_cachemem.h"      /* CM_ISA_* */
#include "srs.h"                 /* SRS_VERSION */

#if defined(__x86_64__) && defined(__linux__)
#define MTK_ENGINE 1
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#else
#define MTK_ENGINE 0
#endif

/* ================================================================ the protocol (every build) */

void mtk_init(mtk_msg *m, int type)
{
    memset(m, 0, sizeof *m);
    m->magic = MTK_MAGIC; m->type = (uint32_t)type; m->ver = MTK_VER; m->len = MTK_LEN;
}

int mtk_send(int fd, const mtk_msg *m)
{
    for (;;) {
        ssize_t r = write(fd, m, MTK_LEN);                  /* one write: < PIPE_BUF, atomic */
        if (r == MTK_LEN) return 0;
        if (r < 0 && errno == EINTR) continue;
        return -1;
    }
}

int mtk_recv(int fd, mtk_msg *m, unsigned char *acc, size_t *accn)
{
    if (*accn >= MTK_LEN) *accn = 0;
    ssize_t r = read(fd, acc + *accn, MTK_LEN - *accn);
    if (r < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
    if (r == 0) { *accn = 0; return -1; }                   /* EOF: a partial record is discarded */
    *accn += (size_t)r;
    if (*accn < MTK_LEN) return 0;
    memcpy(m, acc, MTK_LEN);
    *accn = 0;
    return 1;
}

static int chk_fail(char *why, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static int chk_fail(char *why, size_t n, const char *fmt, ...)
{
    if (why && n) {
        va_list ap; va_start(ap, fmt);
        int k = snprintf(why, n, "bad record: ");
        if (k > 0 && (size_t)k < n) vsnprintf(why + k, n - (size_t)k, fmt, ap);
        va_end(ap);
    }
    return -1;
}
static int nul_in(const char *s, size_t n) { return memchr(s, 0, n) != NULL; }

int mtk_check(const mtk_msg *m, int nw, size_t aw, char *why, size_t n)
{
    if (why && n) why[0] = 0;
    if (!m) return chk_fail(why, n, "none");
    if (m->magic != MTK_MAGIC) return chk_fail(why, n, "wrong magic 0x%08x", m->magic);
    if (m->ver != MTK_VER) return chk_fail(why, n, "version %u, not %d", m->ver, MTK_VER);
    if (m->len != MTK_LEN) return chk_fail(why, n, "length %u, not %d", m->len, MTK_LEN);
    int maxw = nw > 0 ? nw : MTK_MAX_W;
#define BADW(w, lo) ((w) < (lo) || (w) >= maxw)
    switch (m->type) {
    case MTK_ALLOC: {
        int k = m->u.alloc.nworkers;
        if (k < 1 || k > MTK_MAX_W) return chk_fail(why, n, "ALLOC for %d workers", k);
        if (m->u.alloc.per_mib < 1 || m->u.alloc.per_mib > (1LL << 24)) return chk_fail(why, n, "ALLOC of %lld MiB per worker", (long long)m->u.alloc.per_mib);
        if (m->u.alloc.gran_mib < 0 || m->u.alloc.gran_mib > m->u.alloc.per_mib) return chk_fail(why, n, "lock granularity %lld MiB", (long long)m->u.alloc.gran_mib);
        if ((m->u.alloc.lock | m->u.alloc.huge) & ~1) return chk_fail(why, n, "ALLOC flags");
        for (int w = 0; w < k; w++) if (m->u.alloc.cpu[w] >= 1024) return chk_fail(why, n, "CPU %u for worker %d", m->u.alloc.cpu[w], w);
        return 0;
    }
    case MTK_STEP: {
        const mtest_step *s = &m->u.step.st;
        if (s->test < 0 || s->test >= MT_NTESTS) return chk_fail(why, n, "test %d", s->test);
        if (!nul_in(s->unavailable, sizeof s->unavailable) || !nul_in(s->test_id, sizeof s->test_id) ||
            !nul_in(s->src_line, sizeof s->src_line) || !nul_in(s->srs_line, sizeof s->srs_line))
            return chk_fail(why, n, "STEP text without its end");
        if (s->unavailable[0]) return chk_fail(why, n, "STEP for a step that is not available");
        if (s->time_pct < 0 || s->time_pct > 100000 || m->u.step.main_pct < 0 || m->u.step.main_pct > 100000)
            return chk_fail(why, n, "Time %% out of range");
        if (m->u.step.step < 0 || m->u.step.seq < 0 || m->u.step.cycle < 0) return chk_fail(why, n, "STEP position");
        if (m->u.step.nworkers_cross < 0 || m->u.step.nworkers_cross > MTK_MAX_W) return chk_fail(why, n, "STEP workers");
        if (aw && m->u.step.chunk_words > aw) return chk_fail(why, n, "chunk of %llu words in an area of %zu",
                                                              (unsigned long long)m->u.step.chunk_words, aw);
        if (m->u.step.isa < CM_ISA_AUTO || m->u.step.isa > CM_ISA_AVX512) return chk_fail(why, n, "ISA %d", m->u.step.isa);
        if (m->u.step.hold_s < 0 || m->u.step.hold_s > 600) return chk_fail(why, n, "hold of %d s", m->u.step.hold_s);
        if (m->u.step.units > (1ULL << 40)) return chk_fail(why, n, "%llu units", (unsigned long long)m->u.step.units);
        return 0;
    }
    case MTK_STOP: case MTK_QUIT: return 0;
    case MTK_SHRINK:
        if (m->u.shrink.keep < 1 || m->u.shrink.keep > maxw) return chk_fail(why, n, "SHRINK keep %d", m->u.shrink.keep);
        return 0;
    case MTK_READY: {
        int k = m->u.ready.workers;
        if (k < 0 || k > MTK_MAX_W || (nw > 0 && k != nw)) return chk_fail(why, n, "READY for %d workers", k);
        if (m->u.ready.lock_partial & ~1 || m->u.ready.llc_fallback & ~1) return chk_fail(why, n, "READY flags");
        if (m->u.ready.huge_pct < -1 || m->u.ready.huge_pct > 100) return chk_fail(why, n, "huge page share %d %%", m->u.ready.huge_pct);
        if (m->u.ready.pin_failed < 0 || m->u.ready.pin_failed > k) return chk_fail(why, n, "%d pin failures", m->u.ready.pin_failed);
        if (m->u.ready.per_mib < 0 || m->u.ready.locked_mib < 0 || m->u.ready.locked_mib > m->u.ready.per_mib * k)
            return chk_fail(why, n, "READY sizes");
        if (!nul_in(m->u.ready.version, sizeof m->u.ready.version) || !nul_in(m->u.ready.why, sizeof m->u.ready.why))
            return chk_fail(why, n, "READY text without its end");
        return 0;
    }
    case MTK_PROGRESS:
        if (BADW(m->u.progress.worker, 0)) return chk_fail(why, n, "PROGRESS for worker %d", m->u.progress.worker);
        if (m->u.progress.units_done > m->u.progress.units_total) return chk_fail(why, n, "PROGRESS past the end");
        return 0;
    case MTK_ERROR: {
        const mtest_err *e = &m->u.error.e;
        if (BADW(e->worker, 0)) return chk_fail(why, n, "ERROR for worker %d", e->worker);
        if (e->kind != MTE_READ && e->kind != MTE_STORED) return chk_fail(why, n, "ERROR kind %d", e->kind);
        if (e->test < 0 || e->test >= MT_NTESTS) return chk_fail(why, n, "ERROR test %d", e->test);
        if (e->offset % 8) return chk_fail(why, n, "ERROR offset %llu is not a word", e->offset);
        if (aw && e->offset / 8 >= aw) return chk_fail(why, n, "ERROR offset %llu outside the area", e->offset);
        if (e->pass < 0 || e->step < 0 || e->seq < 0 || e->cycle < 0) return chk_fail(why, n, "ERROR position");
        return 0;
    }
    case MTK_HOLD:
        if (m->u.hold.left_s < 0 || m->u.hold.left_s > 600) return chk_fail(why, n, "HOLD %d s", m->u.hold.left_s);
        return 0;
    case MTK_SIGBUS:
        if (BADW(m->u.sigbus.worker, -1)) return chk_fail(why, n, "SIGBUS for worker %d", m->u.sigbus.worker);
        if (m->u.sigbus.locked_mib < 0 || (aw > 0 && (uint64_t)m->u.sigbus.locked_mib > ((uint64_t)aw * 8) >> 20))
            return chk_fail(why, n, "SIGBUS locked size");
        return 0;
    case MTK_STEP_END: {
        if (m->u.end.status != MTJ_DONE && m->u.end.status != MTJ_STOPPED) return chk_fail(why, n, "STEP_END status %d", m->u.end.status);
        if (BADW(m->u.end.worker_bus, -1)) return chk_fail(why, n, "STEP_END bus worker %d", m->u.end.worker_bus);
        if (m->u.end.rounded_up & ~1 || m->u.end.burst_short & ~1) return chk_fail(why, n, "STEP_END flags");
        if (m->u.end.jobs < 0 || m->u.end.jobs > maxw) return chk_fail(why, n, "STEP_END jobs %d", m->u.end.jobs);
        if (m->u.end.read_errs + m->u.end.stored_errs != m->u.end.errors) return chk_fail(why, n, "STEP_END counts disagree");
        if (!nul_in(m->u.end.note, sizeof m->u.end.note)) return chk_fail(why, n, "STEP_END text without its end");
        return 0;
    }
    case MTK_SHRUNK:
        if (m->u.shrunk.workers < 0 || m->u.shrunk.workers > maxw || m->u.shrunk.mib_total < 0 || m->u.shrunk.locked_mib < 0 ||
            m->u.shrunk.locked_mib > m->u.shrunk.mib_total) return chk_fail(why, n, "SHRUNK sizes");
        return 0;
    case MTK_FAIL:
        if (!nul_in(m->u.fail.why, sizeof m->u.fail.why)) return chk_fail(why, n, "FAIL text without its end");
        return 0;
    default:
        return chk_fail(why, n, "type %u", m->type);
    }
#undef BADW
}

#if MTK_ENGINE
/* ================================================================ the engine (x86-64 Linux) */

extern char **environ;
/* a burst is at most the words of half the smallest area (1 MiB in test mode): do_alloc refuses anything smaller */
_Static_assert(MF_BURST_MAX <= (1 << 20) / 8 / 2, "MF_BURST_MAX needs the 1 MiB minimum test-mode area");

enum { T_NONE, T_ALLOC, T_STEP, T_EXIT };
enum { LEFT_NO, LEFT_BUS, LEFT_RELEASED, LEFT_STOP };   /* LEFT_STOP: Stop inside a unit (that unit not counted) */

typedef struct {
    int idx, cpu, pin_ok;
    pthread_t th; int th_ok;
    uint64_t *area; size_t bytes, words, locked;
    int live;                       /* the area is mapped and tested (main thread only) */
    int dropped;                    /* atomic: a SIGBUS hit this area: dropped for the run, its errors not counted */
    int stale;                      /* atomic: this worker left the step early: its area is no longer written, so what
                                       its verifier reads there until the ring is re-paired is not counted either */
    int alloc_fail; char alloc_why[120];
    /* the step: everything changed after sigsetjmp lives here, not in locals */
    int run, hang, left, released, parked, in_job, left_sent;
    mtest_job job; mtest_jobres res;
    unsigned long long w0;
    sigjmp_buf jb; volatile int armed;
    unsigned long long errs, rerrs, serrs, ignored; unsigned bit[64];
    struct timespec last_prog; int prog_sent;
    unsigned long long beat, beat_sent, units_now;   /* beat: the kernels' heartbeat (atomic); units_now: units done */
    int holding;                    /* atomic: in a refresh hold */
    double hb_t;                    /* main thread: when it last sent this worker a heartbeat PROGRESS */
    /* SIGBUS slot (the handler writes it) */
    int bus_hit, bus_code, bus_sent; uintptr_t bus_addr;
} mtk_worker;

static struct {
    int n, testing, lock, huge; long per_mib, gran_mib, test_mb;
    mtk_worker *w;
    mf_faults *faults;
    pthread_mutex_t mu; pthread_cond_t cv;
    int gen, task, ndone;           /* ndone: atomic */
    int stop, abort_alloc;          /* atomic */
    int gate, keep;                 /* a give-back waits: workers park at the next chunk boundary */
    int stepping, cross, ring, lead, hang, jobs;
    unsigned long long err_sent;    /* atomic: errors seen this step (64-bit: the 256 cap never reopens by wrapping) */
    pthread_barrier_t bar; int bar_ok;
    mtest_step st;
    mtk_msg cur;
    unsigned long long units, llc; size_t chunk_words; int flush, isa, rounded_up; double hold_s;
    char note[160];
    unsigned long long llc_bytes; int llc_fallback;
    cpu_set_t start_set; int have_set;
    int lock_stop; char lock_why[120];
    int floor_stop; char floor_why[120];   /* the free-memory floor tripped during the set-up: no more memory is taken (atomic flag) */
    int block_delay_ms;             /* test hook SRS_TEST_MEMTEST_BLOCK_DELAY_MS: a slow unit (sleep per heartbeat block) */
    int bus_other_hit, bus_other_code, bus_other_sent; uintptr_t bus_other_addr;
    int peer_bus, peer_bus_done;    /* test hook SRS_TEST_MEMTEST_PEER_BUS=<w>: worker w's AR SIGBUS on its peer's area */
} E;

static _Thread_local int tl_w = -1;

static void elog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void elog(const char *fmt, ...)
{
    char b[400];
    va_list ap; va_start(ap, fmt);
    int k = snprintf(b, sizeof b, "memtest-engine[%d]: ", (int)getpid());
    vsnprintf(b + k, sizeof b - (size_t)k, fmt, ap);
    va_end(ap);
    size_t l = strlen(b);
    if (l + 1 < sizeof b) { b[l++] = '\n'; b[l] = 0; }
    if (write(2, b, l) < 0) {}
}
static void out(const mtk_msg *m) { (void)mtk_send(1, m); }
static void out_fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out_fail(const char *fmt, ...)
{
    mtk_msg m; mtk_init(&m, MTK_FAIL);
    va_list ap; va_start(ap, fmt);
    vsnprintf(m.u.fail.why, sizeof m.u.fail.why, fmt, ap);
    va_end(ap);
    elog("FAIL %s", m.u.fail.why);
    out(&m);
}
static double now_s(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static void nap_ms(int ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
    while (nanosleep(&t, &t) && errno == EINTR) {}
}
static const char *hook(const char *name)
{
    const char *v = E.testing ? getenv(name) : NULL;
    return v && *v ? v : NULL;
}

/* ---------------------------------------------------------------- the interlock (M11), before anything else */

static int env_check(char *why, size_t n)
{
    const char *t = getenv("SRS_TESTING");
    E.testing = t && !strcmp(t, "1");
    if (!E.testing) {
        for (char **e = environ; e && *e; e++)
            if (!strncmp(*e, "SRS_TEST_MEMTEST_", 17) || !strncmp(*e, "SRS_TEST_SYSFS_ROOT=", 20)) {
                snprintf(why, n, "test settings found outside test mode - not started");
                return -1;
            }
        return 0;
    }
    const char *mb = getenv("SRS_TEST_MEMTEST_MB");
    char *end = NULL;
    long v = mb && *mb ? strtol(mb, &end, 10) : 0;
    if (!mb || !*mb || *end || v < 16 || v > 256) {
        snprintf(why, n, "tests run only on a made-up size (SRS_TEST_MEMTEST_MB 16..256)");
        return -1;
    }
    E.test_mb = v;
    return 0;
}

/* ---------------------------------------------------------------- SIGBUS */

static void bus_body(int code, uintptr_t addr)
{
    int owner = -1, me = tl_w;
    for (int i = 0; i < E.n; i++) {
        mtk_worker *x = &E.w[i];
        if (x->area && addr >= (uintptr_t)x->area && addr < (uintptr_t)x->area + x->bytes) { owner = i; break; }
    }
    int who = owner >= 0 ? owner : me;
    if (who >= 0) {
        mtk_worker *x = &E.w[who];
        if (!__atomic_load_n(&x->bus_hit, __ATOMIC_ACQUIRE)) {
            x->bus_code = code; x->bus_addr = addr;
            __atomic_store_n(&x->bus_hit, 1, __ATOMIC_RELEASE);
        }
        __atomic_store_n(&x->dropped, 1, __ATOMIC_RELEASE);
    } else if (!__atomic_load_n(&E.bus_other_hit, __ATOMIC_ACQUIRE)) {
        E.bus_other_code = code; E.bus_other_addr = addr;
        __atomic_store_n(&E.bus_other_hit, 1, __ATOMIC_RELEASE);
    }
    if (code == BUS_MCEERR_AR) {
        if (me >= 0 && E.w[me].armed) {
            __atomic_store_n(&E.w[me].stale, 1, __ATOMIC_RELEASE);
            if (E.cross && E.stepping) __atomic_store_n(&E.gate, 1, __ATOMIC_RELEASE);   /* re-pair at the next boundary */
            E.w[me].left = LEFT_BUS;
            siglongjmp(E.w[me].jb, 1);
        }
        signal(SIGBUS, SIG_DFL);                            /* not in a job: SRS cannot go on (signal 7) */
        raise(SIGBUS);
    }
    /* BUS_MCEERR_AO: the area's worker leaves its job at its next chunk boundary (on_chunk sees `dropped`) */
}
static void on_sigbus(int sig, siginfo_t *si, void *uc)
{
    (void)sig; (void)uc;
    if (si && (si->si_code == BUS_MCEERR_AR || si->si_code == BUS_MCEERR_AO)) { bus_body(si->si_code, (uintptr_t)si->si_addr); return; }
    signal(SIGBUS, SIG_DFL);                                /* any other bus error: the process ends with signal 7 */
    raise(SIGBUS);
}
/* sigbus:<w> (test mode): the same body, with the made-up address of word w of worker 0, on worker 0's thread */
static void bus_hook(void *u, size_t word)
{
    (void)u;
    if (E.n > 0 && E.w[0].area && word < E.w[0].words) bus_body(BUS_MCEERR_AR, (uintptr_t)(E.w[0].area + word));
}

/* ---------------------------------------------------------------- the gate, progress, errors, holds */

static int stopped(void) { return __atomic_load_n(&E.stop, __ATOMIC_ACQUIRE); }
static void leave(mtk_worker *wk, int why)
{
    wk->left = why;
    siglongjmp(wk->jb, 1);
}
/* a give-back waits: park here (a chunk boundary or a hold slice) until the main thread has re-paired and unmapped */
static void gate(mtk_worker *wk)
{
    if (!__atomic_load_n(&E.gate, __ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&E.mu);
    if (E.gate) {
        __atomic_store_n(&wk->parked, 1, __ATOMIC_RELEASE);
        while (E.gate) pthread_cond_wait(&E.cv, &E.mu);
        __atomic_store_n(&wk->parked, 0, __ATOMIC_RELEASE);
    }
    int rel = wk->released;
    pthread_mutex_unlock(&E.mu);
    if (rel && wk->armed) leave(wk, LEFT_RELEASED);
}
/* BUS_MCEERR_AO (or a verifier's AR) on this worker's area: it leaves at this chunk boundary */
static void bus_leave(mtk_worker *wk)
{
    if (!__atomic_load_n(&wk->dropped, __ATOMIC_ACQUIRE) || !wk->armed) return;
    __atomic_store_n(&wk->stale, 1, __ATOMIC_RELEASE);
    if (E.cross) __atomic_store_n(&E.gate, 1, __ATOMIC_RELEASE);
    leave(wk, LEFT_BUS);
}
static void on_gate(void *u) { gate(u); }                    /* cross-check: the group's latched boundary */
/* every 2^20 words inside a sweep (memtest_algo.h's heartbeat): Stop and a SIGBUS leave the job here; a non-cross step
   parks here for a give-back. A cross-check group parks only at its latched unit boundary (a parked worker mid-unit
   would leave the others waiting at a barrier), so a give-back during a cross-check step completes at the next unit. */
static void on_block(void *u)
{
    mtk_worker *wk = u;
    for (int d = E.block_delay_ms; d > 0 && !stopped(); d -= 50) nap_ms(d > 50 ? 50 : d);   /* test hook only */
    /* test hook (SRS_TEST_MEMTEST_PEER_BUS=<w>, test mode only): once per engine, in a cross-check step, worker w takes an
       AR SIGBUS on a word of the peer area it verifies (the verifier's path: the page's owner is the peer) */
    if (E.peer_bus >= 0 && wk->idx == E.peer_bus && E.cross && wk->armed && !__atomic_exchange_n(&E.peer_bus_done, 1, __ATOMIC_ACQ_REL)) {
        int pw = wk->job.peer_owner > 0 ? wk->job.peer_owner - 1 : (wk->idx + E.n - 1) % E.n;
        if (pw != wk->idx && E.w[pw].area && E.w[pw].words > 100) bus_body(BUS_MCEERR_AR, (uintptr_t)(E.w[pw].area + 100));
    }
    if (stopped() && wk->armed) {                            /* the group's stand-ins finish the unit's barrier waits */
        __atomic_store_n(&wk->stale, 1, __ATOMIC_RELEASE);
        leave(wk, LEFT_STOP);
    }
    bus_leave(wk);
    if (!E.cross) gate(wk);
}
static void on_chunk(void *u, unsigned long long done)
{
    mtk_worker *wk = u;
    __atomic_store_n(&wk->units_now, done, __ATOMIC_RELAXED);
    bus_leave(wk);
    if (!E.cross) gate(wk);                                  /* a cross-check group parks at the latched boundary */
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    long ms = (long)(t.tv_sec - wk->last_prog.tv_sec) * 1000 + (t.tv_nsec - wk->last_prog.tv_nsec) / 1000000;
    /* the last unit always (Task 7): the controller's watchdog stops watching a worker only when its PROGRESS says
       units_done == units_total, and a worker that finished early would otherwise look hung while a peer runs on */
    unsigned long long last = E.st.test == MT_FADE ? 2 : E.units;
    if (!wk->prog_sent || ms >= 100 || done >= last) {
        mtk_msg m; mtk_init(&m, MTK_PROGRESS);
        m.u.progress.worker = wk->idx; m.u.progress.units_done = done;
        m.u.progress.units_total = E.st.test == MT_FADE ? 2 : E.units;
        if (done > m.u.progress.units_total) m.u.progress.units_total = done;
        out(&m);
        wk->last_prog = t; wk->prog_sent = 1;
    }
}
static void on_error(void *u, const mtest_err *e)
{
    mtk_worker *wk = u;
    if (e->worker >= 0 && e->worker < E.n && (__atomic_load_n(&E.w[e->worker].dropped, __ATOMIC_ACQUIRE) ||
                                              __atomic_load_n(&E.w[e->worker].stale, __ATOMIC_ACQUIRE))) {
        wk->ignored++;                                      /* a dropped or stale area: not an error of the RAM */
        return;
    }
    wk->errs++;
    if (e->kind == MTE_READ) wk->rerrs++; else wk->serrs++;
    for (uint64_t d = e->read ^ e->expect; d; d &= d - 1) wk->bit[__builtin_ctzll(d)]++;
    if (__atomic_fetch_add(&E.err_sent, 1, __ATOMIC_RELAXED) < MTK_MAX_ERRORS) {
        mtk_msg m; mtk_init(&m, MTK_ERROR);
        m.u.error.e = *e;
        out(&m);
    }
}
static int hold_fn(void *u, double seconds)
{
    mtk_worker *wk = u;
    double t0 = now_s(), end = t0 + seconds, next = t0;
    __atomic_store_n(&wk->holding, 1, __ATOMIC_RELEASE);
    for (;;) {
        double t = now_s();
        if (stopped()) { __atomic_store_n(&wk->holding, 0, __ATOMIC_RELEASE); return 1; }
        bus_leave(wk);
        gate(wk);
        if (wk->idx == E.lead && t >= next) {               /* HOLD once a second, from one worker */
            mtk_msg m; mtk_init(&m, MTK_HOLD);
            double left = end - t;
            m.u.hold.left_s = left > 0 ? (int)(left + 0.999) : 0;
            out(&m);
            next += 1.0;
        }
        if (t >= end) { __atomic_store_n(&wk->holding, 0, __ATOMIC_RELEASE); return 0; }
        double s = end - t;
        nap_ms(s > 0.1 ? 100 : (int)(s * 1000) + 1);
    }
}

/* ---------------------------------------------------------------- allocation: map, lock, first touch (on the worker) */

static void lock_stop(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void lock_stop(const char *fmt, ...)
{
    pthread_mutex_lock(&E.mu);
    if (!E.lock_stop) {
        va_list ap; va_start(ap, fmt);
        vsnprintf(E.lock_why, sizeof E.lock_why, fmt, ap);
        va_end(ap);
        __atomic_store_n(&E.lock_stop, 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&E.mu);
}
static void floor_stop(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void floor_stop(const char *fmt, ...)
{
    pthread_mutex_lock(&E.mu);
    if (!E.floor_stop) {
        va_list ap; va_start(ap, fmt);
        vsnprintf(E.floor_why, sizeof E.floor_why, fmt, ap);
        va_end(ap);
        __atomic_store_n(&E.floor_stop, 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&E.mu);
}
static void worker_alloc(mtk_worker *wk)
{
    size_t bytes = (size_t)E.per_mib << 20, gran = (size_t)(E.gran_mib > 16 ? 16 : E.gran_mib) << 20;   /* the floor is checked per slice of at most 16 MiB, whatever a profile asks for */
    int alias = wk->idx == 0 && mf_has(E.faults, "alias");  /* the memfd path only when the alias fault asks for it */
    wk->area = mtest_area_alloc(bytes, E.huge, alias, alias ? mf_param(E.faults, "alias", 0) : 0,
                                alias ? mf_param(E.faults, "alias", 1) : 0, wk->alloc_why, sizeof wk->alloc_why);
    if (!wk->area) { wk->alloc_fail = 1; return; }
    wk->bytes = bytes; wk->words = bytes / 8;
    const char *dl = hook("SRS_TEST_MEMTEST_ALLOC_DELAY_MS");
    int delay = dl ? atoi(dl) : 0, nolock = hook("SRS_TEST_MEMTEST_NOLOCK") != NULL;
    for (size_t off = 0; off < bytes; off += gran) {
        size_t len = bytes - off < gran ? bytes - off : gran;
        for (int d = delay; d > 0; d -= 100) {              /* Review Focus 5: in slices, so STOP is seen */
            if (__atomic_load_n(&E.abort_alloc, __ATOMIC_ACQUIRE)) break;
            nap_ms(d > 100 ? 100 : d);
        }
        if (__atomic_load_n(&E.abort_alloc, __ATOMIC_ACQUIRE)) { wk->alloc_fail = 2; return; }
        {   /* the floor, between granules, locked or not: below it no more memory is taken (spec 10.2; the desktop comes first) */
            long av = mtest_memavail_mib();
            if (av < 0) floor_stop("free memory could not be read");
            else if (av < 512) floor_stop("only %ld MB left", av);
            if (__atomic_load_n(&E.floor_stop, __ATOMIC_ACQUIRE)) { wk->alloc_fail = 3; return; }   /* before the first touch of this granule */
        }
        if (E.lock && !__atomic_load_n(&E.lock_stop, __ATOMIC_ACQUIRE)) {
            if (nolock) lock_stop("mlock refused (SRS_TEST_MEMTEST_NOLOCK)");
            else if (syscall(SYS_mlock, (char *)wk->area + off, len)) lock_stop("mlock: %s", strerror(errno));
            else wk->locked += len;
        }
        for (size_t p = off; p < off + len; p += 4096) ((volatile uint64_t *)wk->area)[p / 8] = 0;   /* first touch, here */
    }
}
static void area_drop(mtk_worker *wk)
{
    if (!wk->area) return;
    uint64_t *a = wk->area;
    size_t b = wk->bytes;
    if (wk->locked) syscall(SYS_munlock, a, b);
    wk->area = NULL;                                         /* the SIGBUS lookup no longer finds it */
    wk->locked = 0; wk->live = 0;
    mtest_area_free(a, b);
}

/* ---------------------------------------------------------------- one worker's part of a step */

static void worker_step(mtk_worker *wk)
{
    wk->w0 = mtest_barrier_waits();
    if (!wk->run) {                                          /* no area: idle, or a stand-in at every barrier */
        if (E.cross) mtest_cross_standin(&wk->job, 0);
        return;
    }
    /* in_job was set by the main thread before the task started: a give-back never unmaps an area a job may still
       start on; it is cleared the moment this worker no longer touches its area */
    if (sigsetjmp(wk->jb, 1) == 0) {
        wk->armed = 1;
        if (wk->hang) {                                      /* hang:<test>: sleeps without finishing chunks */
            while (!stopped()) nap_ms(50);
            wk->armed = 0;
            wk->res.status = MTJ_STOPPED;
            __atomic_store_n(&wk->in_job, 0, __ATOMIC_RELEASE);
            if (E.cross) mtest_cross_standin(&wk->job, 0);
        } else {
            __atomic_fetch_add(&E.jobs, 1, __ATOMIC_RELAXED);
            mtest_algo_run(&wk->job, &wk->res);              /* ONE job per worker per STEP */
            wk->armed = 0;
            __atomic_store_n(&wk->in_job, 0, __ATOMIC_RELEASE);
        }
    } else {                                                 /* left early: a SIGBUS, Stop, or given back */
        wk->armed = 0;
        __atomic_store_n(&wk->holding, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&wk->in_job, 0, __ATOMIC_RELEASE);
        if (E.cross) mtest_cross_standin(&wk->job, mtest_barrier_waits() - wk->w0);
    }
}

static void *worker_main(void *arg)
{
    mtk_worker *wk = arg;
    tl_w = wk->idx;
    wk->pin_ok = 0;
    if (!E.have_set || CPU_ISSET(wk->cpu, &E.start_set)) {   /* never outside the CPUs this process was given */
        cpu_set_t one; CPU_ZERO(&one); CPU_SET(wk->cpu, &one);
        wk->pin_ok = pthread_setaffinity_np(pthread_self(), sizeof one, &one) == 0;
    }
    int seen = 0;
    pthread_mutex_lock(&E.mu);
    for (;;) {
        while (E.gen == seen) pthread_cond_wait(&E.cv, &E.mu);
        seen = E.gen;
        int task = E.task;
        pthread_mutex_unlock(&E.mu);
        if (task == T_EXIT) return NULL;
        if (task == T_ALLOC) worker_alloc(wk);
        else if (task == T_STEP) worker_step(wk);
        __atomic_fetch_add(&E.ndone, 1, __ATOMIC_ACQ_REL);
        pthread_mutex_lock(&E.mu);
    }
}

static void start_task(int task)
{
    pthread_mutex_lock(&E.mu);
    __atomic_store_n(&E.ndone, 0, __ATOMIC_RELEASE);
    E.task = task;
    E.gen++;
    pthread_cond_broadcast(&E.cv);
    pthread_mutex_unlock(&E.mu);
}
static int task_done(void) { return __atomic_load_n(&E.ndone, __ATOMIC_ACQUIRE) >= E.n; }

/* ---------------------------------------------------------------- main-thread helpers */

static int live_count(void)
{
    int k = 0;
    for (int i = 0; i < E.n; i++) k += E.w[i].live;
    return k;
}
static void send_shrunk(void)
{
    mtk_msg m; mtk_init(&m, MTK_SHRUNK);
    m.u.shrunk.workers = live_count();
    m.u.shrunk.mib_total = (int64_t)m.u.shrunk.workers * E.per_mib;
    size_t locked = 0;                                       /* the areas kept: area_drop zeroed the released ones */
    for (int i = 0; i < E.n; i++) if (E.w[i].live) locked += E.w[i].locked;
    m.u.shrunk.locked_mib = (int64_t)(locked >> 20);
    elog("gave back memory: %d workers, %lld MiB left (%lld MiB locked)", m.u.shrunk.workers, (long long)m.u.shrunk.mib_total,
         (long long)m.u.shrunk.locked_mib);
    out(&m);
}
static void send_buses(void)
{
    for (int i = 0; i < E.n; i++) {
        mtk_worker *x = &E.w[i];
        if (!__atomic_load_n(&x->bus_hit, __ATOMIC_ACQUIRE) || x->bus_sent) continue;
        x->bus_sent = 1;
        mtk_msg m; mtk_init(&m, MTK_SIGBUS);
        m.u.sigbus.worker = i; m.u.sigbus.code = x->bus_code; m.u.sigbus.addr = (uint64_t)x->bus_addr;
        m.u.sigbus.locked_mib = (int64_t)(x->locked >> 20);
        elog("SIGBUS (code %d) in worker %d's area: the kernel took a page away", x->bus_code, i);
        out(&m);
        if (!E.stepping) area_drop(x);                       /* between steps: no job holds it */
    }
    if (__atomic_load_n(&E.bus_other_hit, __ATOMIC_ACQUIRE) && !E.bus_other_sent) {
        E.bus_other_sent = 1;
        mtk_msg m; mtk_init(&m, MTK_SIGBUS);
        m.u.sigbus.worker = -1; m.u.sigbus.code = E.bus_other_code; m.u.sigbus.addr = (uint64_t)E.bus_other_addr;
        out(&m);
    }
}
/* the cross-check ring over the workers still in the step with a good area: each verifies the one before it */
static int ring_build(void)
{
    int mem[MTK_MAX_W], r = 0;
    for (int i = 0; i < E.n; i++) {
        mtk_worker *x = &E.w[i];
        if (x->run && x->live && x->area && !x->released && !__atomic_load_n(&x->stale, __ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&x->dropped, __ATOMIC_ACQUIRE)) mem[r++] = i;
    }
    for (int k = 0; k < r; k++) {
        mtk_worker *x = &E.w[mem[k]], *p = &E.w[mem[(k + r - 1) % r]];
        x->job.peer = p->area; x->job.peer_words = p->words; x->job.peer_owner = p->idx + 1; x->job.nworkers = r;
    }
    return r;
}
/* The gate: a give-back (keep) or a re-pair after a SIGBUS in a cross-check step. Applied when every worker still in a
   job is parked at a chunk boundary; between steps a give-back is applied at once. */
static void try_gate(void)
{
    int shrunk = 0;
    if (!E.stepping) {
        if (E.keep) {
            for (int i = E.keep; i < E.n; i++) if (E.w[i].live) area_drop(&E.w[i]);
            E.keep = 0;
            shrunk = 1;
        }
        __atomic_store_n(&E.gate, 0, __ATOMIC_RELEASE);
    } else {
        if (!__atomic_load_n(&E.gate, __ATOMIC_ACQUIRE)) return;
        pthread_mutex_lock(&E.mu);
        for (int i = 0; i < E.n; i++)
            if (__atomic_load_n(&E.w[i].in_job, __ATOMIC_ACQUIRE) && !__atomic_load_n(&E.w[i].parked, __ATOMIC_ACQUIRE)) {
                pthread_mutex_unlock(&E.mu);
                return;
            }
        if (E.keep) {
            for (int i = E.keep; i < E.n; i++) {
                mtk_worker *x = &E.w[i];
                if (!x->live) continue;
                x->released = 1;                             /* it leaves at the gate and never touches the area again */
            }
            shrunk = 1;
        }
        if (E.ring) E.ring = ring_build();                   /* re-paired before any area goes away */
        if (E.keep) for (int i = E.keep; i < E.n; i++) if (E.w[i].live) area_drop(&E.w[i]);
        E.keep = 0;
        __atomic_store_n(&E.gate, 0, __ATOMIC_RELEASE);
        pthread_cond_broadcast(&E.cv);
        pthread_mutex_unlock(&E.mu);
    }
    if (shrunk) send_shrunk();
}

static long huge_pct(void)
{
    FILE *f = fopen("/proc/self/smaps_rollup", "r");
    long huge = -1;
    char l[200];
    if (!f) return -1;
    while (fgets(l, sizeof l, f)) if (!strncmp(l, "AnonHugePages:", 14)) huge = atol(l + 14);
    fclose(f);
    long tot = (long)live_count() * E.per_mib * 1024;
    if (huge < 0 || tot <= 0) return huge < 0 ? -1 : 0;
    long p = huge * 100 / tot;
    return p > 100 ? 100 : p;
}
static unsigned long long nonresident(void)
{
    unsigned long long k = 0;
    long pg = sysconf(_SC_PAGESIZE);
    if (pg <= 0) return 0;
    for (int i = 0; i < E.n; i++) {
        mtk_worker *x = &E.w[i];
        if (!x->live || !x->area) continue;
        size_t np = (x->bytes + (size_t)pg - 1) / (size_t)pg;
        unsigned char *v = malloc(np);
        if (!v) continue;
        if (!mincore(x->area, x->bytes, v)) for (size_t p = 0; p < np; p++) k += !(v[p] & 1);
        free(v);
    }
    return k;
}

/* The heartbeat (fix round 1): at most once a second per worker, PROGRESS for every worker of the step whose beat moved,
   or that is parked at a gate or in a refresh hold, so "no PROGRESS for 10 s" means a hang, not a long unit. */
static void heartbeat(void)
{
    double t = now_s();
    for (int i = 0; i < E.n; i++) {
        mtk_worker *x = &E.w[i];
        if (!x->run || !__atomic_load_n(&x->in_job, __ATOMIC_ACQUIRE) || t - x->hb_t < 1.0) continue;
        unsigned long long b = __atomic_load_n(&x->beat, __ATOMIC_RELAXED);
        if (b == x->beat_sent && !__atomic_load_n(&x->parked, __ATOMIC_ACQUIRE) && !__atomic_load_n(&x->holding, __ATOMIC_ACQUIRE))
            continue;
        mtk_msg m; mtk_init(&m, MTK_PROGRESS);
        m.u.progress.worker = i;
        m.u.progress.units_done = __atomic_load_n(&x->units_now, __ATOMIC_RELAXED);
        m.u.progress.units_total = E.st.test == MT_FADE ? 2 : E.units;
        if (m.u.progress.units_done > m.u.progress.units_total) m.u.progress.units_total = m.u.progress.units_done;
        out(&m);
        x->beat_sent = b; x->hb_t = t;
    }
}

/* Fix round 1 (I1): a worker that left its job early (its own or a peer's SIGBUS, a give-back, Stop) sends no more
   heartbeat. It is announced once with a PROGRESS whose units_done == units_total (it has nothing left to do in this
   step), so the controller's watchdog stops watching it - a cross-check verifier that left on its peer's bad page would
   otherwise read as "test stopped responding" 10 s later. */
static void announce_left(void)
{
    for (int i = 0; i < E.n; i++) {
        mtk_worker *x = &E.w[i];
        if (!x->run || x->left_sent || __atomic_load_n(&x->in_job, __ATOMIC_ACQUIRE) || x->left == LEFT_NO) continue;
        mtk_msg m; mtk_init(&m, MTK_PROGRESS);
        m.u.progress.worker = i;
        m.u.progress.units_total = E.st.test == MT_FADE ? 2 : E.units;
        m.u.progress.units_done = m.u.progress.units_total;
        out(&m);
        x->left_sent = 1;
    }
}

/* ---------------------------------------------------------------- STEP */

static void step_begin(const mtk_msg *m)
{
    E.cur = *m;
    E.st = m->u.step.st;
    const mtest_step *st = &E.st;
    int L = live_count();
    size_t words = (size_t)E.per_mib << 17;
    int clamped = 0;
    E.chunk_words = m->u.step.chunk_words ? (size_t)m->u.step.chunk_words : mtest_chunk_words(words, st->chunk_mb, &clamped);
    if (E.chunk_words > words || !E.chunk_words) E.chunk_words = words;
    E.rounded_up = 0;
    E.units = m->u.step.units ? m->u.step.units
            : mtest_units(st->test, m->u.step.main_pct > 0 ? m->u.step.main_pct : 100, st->time_pct, words, E.chunk_words, &E.rounded_up);
    E.isa = mtest_resolve_isa(m->u.step.isa != CM_ISA_AUTO ? m->u.step.isa : st->isa, NULL, 0);
    E.llc = m->u.step.llc_bytes ? m->u.step.llc_bytes : E.llc_bytes;
    E.flush = mtest_flush_needed(E.chunk_words * 8, L > 0 ? L : 1, E.llc);
    E.hold_s = m->u.step.hold_s > 0 ? m->u.step.hold_s : mtest_fade_wait_s(st);
    E.note[0] = 0;
    /* a burst must fit the words its first verify covers (the first chunk; a move test verifies half of it) */
    long burst = mf_param(E.faults, "burst", 0);
    if (burst > 0 && E.w[0].live && (st->test == MT_RANDOM || st->test == MT_BLOCK_MOVE || st->test == MT_WIDE_MOVE)) {
        size_t ver = st->test == MT_RANDOM ? E.chunk_words : E.chunk_words / 2;
        if ((size_t)burst > ver) {
            out_fail("burst %ld is larger than the %zu words this step verifies - step not run", burst, ver);
            return;
        }
    }
    E.cross = st->test == MT_RANDOM && st->cross && E.n > 1;
    E.ring = 0;
    if (st->test == MT_RANDOM && st->cross && E.n < 2)
        snprintf(E.note, sizeof E.note, "cross-check off for this step: one worker - it checked its own area");
    if (E.cross) {
        E.bar_ok = pthread_barrier_init(&E.bar, NULL, (unsigned)E.n) == 0;   /* every worker thread takes part */
        if (!E.bar_ok) { E.cross = 0; snprintf(E.note, sizeof E.note, "cross-check off for this step: no barrier"); }
    }
    E.hang = mf_has(E.faults, "hang") && mf_param(E.faults, "hang", 0) == st->test;
    E.lead = -1;
    __atomic_store_n(&E.stop, 0, __ATOMIC_RELEASE);
    E.err_sent = 0; E.jobs = 0;
    for (int i = 0; i < E.n; i++) {
        mtk_worker *x = &E.w[i];
        if (x->live && E.lead < 0) E.lead = i;
        x->run = x->live; x->hang = x->live && E.hang && i == 0;
        __atomic_store_n(&x->in_job, x->run, __ATOMIC_RELEASE);
        x->left = LEFT_NO; x->released = 0; x->parked = 0; x->left_sent = 0;
        __atomic_store_n(&x->stale, 0, __ATOMIC_RELEASE);
        x->errs = x->rerrs = x->serrs = x->ignored = 0; memset(x->bit, 0, sizeof x->bit);
        x->prog_sent = 0; x->beat_sent = __atomic_load_n(&x->beat, __ATOMIC_RELAXED); x->hb_t = now_s();
        __atomic_store_n(&x->units_now, 0, __ATOMIC_RELAXED); __atomic_store_n(&x->holding, 0, __ATOMIC_RELEASE);
        memset(&x->res, 0, sizeof x->res);
        mtest_job *j = &x->job;
        memset(j, 0, sizeof *j);
        j->st = &E.st; j->step = m->u.step.step; j->seq = m->u.step.seq; j->cycle = m->u.step.cycle;
        j->worker = i; j->cpu = x->cpu; j->nworkers = L > 0 ? L : 1;
        j->area = x->live ? x->area : NULL; j->words = x->live ? x->words : 0;
        j->units = E.units; j->chunk_words = E.chunk_words; j->flush = E.flush; j->isa = E.isa; j->llc_bytes = E.llc;
        j->stop = &E.stop; j->barrier = E.cross ? &E.bar : NULL;
        j->gate = &E.gate; j->on_gate = on_gate;
        j->beat = &x->beat; j->on_block = on_block;
        j->on_error = on_error; j->on_chunk = on_chunk; j->hold_fn = hold_fn; j->hold_s = E.hold_s;
        j->faults = E.faults;                                /* set only from mf_from_env, at ALLOC */
        j->u = x;
    }
    if (E.cross) {                                           /* the ring: any two or more areas left */
        E.ring = ring_build();
        if (E.ring < 2) {
            for (int i = 0; i < E.n; i++) { E.w[i].job.peer = NULL; E.w[i].job.peer_words = 0; E.w[i].job.peer_owner = 0; }
            E.ring = 0;
            snprintf(E.note, sizeof E.note, "cross-check off for this step: fewer than two areas left - each worker checked its own area");
        }
    }
    E.stepping = 1;
    elog("step %d (%s): %llu units, chunk %zu words, %d workers%s", m->u.step.step, mtest_test_id[st->test],
         E.units, E.chunk_words, L, E.cross ? (E.ring ? ", cross-check" : ", cross-check off") : "");
    start_task(T_STEP);
}

static void step_end(void)
{
    mtk_msg m; mtk_init(&m, MTK_STEP_END);
    m.u.end.step = E.cur.u.step.step;
    m.u.end.rounded_up = E.rounded_up;
    m.u.end.worker_bus = -1;
    m.u.end.status = MTJ_DONE;
    unsigned long long minu = 0; int have = 0;
    for (int i = 0; i < E.n; i++) {
        mtk_worker *x = &E.w[i];
        m.u.end.errors += x->errs; m.u.end.read_errs += x->rerrs; m.u.end.stored_errs += x->serrs;
        m.u.end.not_counted += x->ignored;
        for (int b = 0; b < 64; b++) m.u.end.bit[b] += x->bit[b];
        if (!x->run) continue;
        m.u.end.flushes += x->res.flushes; m.u.end.nt_chunks += x->res.nt_chunks;
        if (x->left == LEFT_BUS && m.u.end.worker_bus < 0) m.u.end.worker_bus = i;
        if (x->left != LEFT_NO && x->left != LEFT_STOP) continue;   /* a SIGBUS or a give-back ended its part */
        if (x->hang || x->left == LEFT_STOP || x->res.status == MTJ_STOPPED) m.u.end.status = MTJ_STOPPED;
        unsigned long long u = x->hang ? 0 : x->res.units_done;
        if (!have || u < minu) minu = u;
        have = 1;
    }
    m.u.end.units_done = minu;
    m.u.end.jobs = E.jobs;
    char bw[160];
    if (mf_burst_short(E.faults, bw, sizeof bw)) {
        m.u.end.burst_short = 1;
        snprintf(m.u.end.note, sizeof m.u.end.note, "%s", bw);
    } else snprintf(m.u.end.note, sizeof m.u.end.note, "%s", E.note);
    if (E.lock_stop) m.u.end.nonresident_pages = nonresident();
    if (E.bar_ok) { pthread_barrier_destroy(&E.bar); E.bar_ok = 0; }
    E.stepping = 0;
    E.cross = 0; E.ring = 0;
    __atomic_store_n(&E.gate, 0, __ATOMIC_RELEASE);          /* a re-pair that came with the last unit: nothing left to do */
    send_buses();                                            /* any SIGBUS not sent yet goes before the end */
    elog("step %d ended: %s, %llu errors%s", m.u.end.step, m.u.end.status == MTJ_DONE ? "done" : "stopped",
         (unsigned long long)m.u.end.errors, m.u.end.not_counted ? " (reads in a dropped area not counted)" : "");
    out(&m);
    for (int i = 0; i < E.n; i++)                            /* areas a SIGBUS hit: dropped for the rest of the run */
        if (__atomic_load_n(&E.w[i].dropped, __ATOMIC_ACQUIRE) && E.w[i].area) area_drop(&E.w[i]);
}

/* ---------------------------------------------------------------- the engine main */

static void cleanup(void)
{
    if (E.w) {
        start_task(T_EXIT);
        for (int i = 0; i < E.n; i++) if (E.w[i].th_ok) pthread_join(E.w[i].th, NULL);
        for (int i = 0; i < E.n; i++) area_drop(&E.w[i]);
        free(E.w);
        E.w = NULL;
    }
    if (E.bar_ok) { pthread_barrier_destroy(&E.bar); E.bar_ok = 0; }
    mf_free(E.faults);
    E.faults = NULL;
}
/* QUIT, EOF, or STOP during the allocation: stop what runs, wait for the workers, free everything */
static int finish(int code)
{
    __atomic_store_n(&E.stop, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&E.abort_alloc, 1, __ATOMIC_RELEASE);
    pthread_mutex_lock(&E.mu);
    __atomic_store_n(&E.gate, 0, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&E.cv);
    pthread_mutex_unlock(&E.mu);
    while (E.w && E.task != T_NONE && !task_done()) nap_ms(5);
    cleanup();
    elog("ended (%d)", code);
    return code;
}

static int read_cmd(mtk_msg *m, unsigned char *acc, size_t *accn, int ms)
{
    struct pollfd pf = { 0, POLLIN, 0 };
    if (poll(&pf, 1, ms) <= 0) return 0;
    return mtk_recv(0, m, acc, accn);
}

static int do_alloc(const mtk_msg *a)
{
    char why[200];
    int n = a->u.alloc.nworkers;
    long per = (long)a->u.alloc.per_mib, gran = (long)a->u.alloc.gran_mib;
    if (E.testing && (long long)n * per > E.test_mb) {
        out_fail("tests run only on a made-up size: %lld MB asked, SRS_TEST_MEMTEST_MB is %ld", (long long)n * per, E.test_mb);
        return -1;
    }
    if (per < (E.testing ? 1 : 16)) { out_fail("memory out of range: %ld MB per worker", per); return -1; }   /* >= 1 MiB: MF_BURST_MAX */
    if (gran <= 0) gran = E.testing ? 1 : 16;
    E.faults = mf_from_env(why, sizeof why);                 /* the only place the jobs' faults come from */
    if (!E.faults && why[0]) { out_fail("SRS_TEST_MEMTEST_FAULT: %s", why); return -1; }
    const char *proto = hook("SRS_TEST_MEMTEST_PROTO");
    if (proto) {                                             /* one bad record instead of READY, then the end */
        mtk_msg m; mtk_init(&m, MTK_READY);
        if (!strcmp(proto, "short")) { if (write(1, &m, 100) < 0) {} }
        else { m.magic = 0xDEADBEEF; out(&m); }
        elog("test hook SRS_TEST_MEMTEST_PROTO=%s", proto);
        return -1;
    }
    if (mf_has(E.faults, "sigbus")) mf_on_sigbus(E.faults, bus_hook, NULL);
    const char *bd = hook("SRS_TEST_MEMTEST_BLOCK_DELAY_MS");
    E.block_delay_ms = bd ? atoi(bd) : 0;
    const char *pb = hook("SRS_TEST_MEMTEST_PEER_BUS");
    E.peer_bus = pb ? atoi(pb) : -1;
    E.peer_bus_done = 0;
    E.n = n; E.per_mib = per; E.gran_mib = gran; E.lock = a->u.alloc.lock; E.huge = a->u.alloc.huge;
    E.llc_bytes = mtest_llc_read(&E.llc_fallback);           /* never 0; the flag goes into READY and the record */
    E.w = calloc((size_t)n, sizeof *E.w);
    if (!E.w) { out_fail("out of memory"); return -1; }
    for (int i = 0; i < n; i++) {
        E.w[i].idx = i; E.w[i].cpu = a->u.alloc.cpu[i];
        E.w[i].th_ok = pthread_create(&E.w[i].th, NULL, worker_main, &E.w[i]) == 0;
        if (!E.w[i].th_ok) { E.n = i; out_fail("could not start worker %d", i); return -1; }
    }
    elog("allocating %d x %ld MiB (granule %ld MiB, lock %d, huge %d)", n, per, gran, E.lock, E.huge);
    start_task(T_ALLOC);
    unsigned char acc[MTK_LEN]; size_t accn = 0;
    while (!task_done()) {                                   /* STOP / QUIT / EOF are seen during a slow lock */
        mtk_msg m;
        int r = read_cmd(&m, acc, &accn, 20);
        if (r < 0) return -2;
        if (r == 1) {
            if (mtk_check(&m, n, 0, why, sizeof why)) { out_fail("%s", why); return -2; }
            if (m.type == MTK_STOP || m.type == MTK_QUIT) return -2;
            out_fail("the test area is still being set up");
        }
    }
    for (int i = 0; i < n; i++) if (E.w[i].alloc_fail == 2) return -2;   /* STOP first */
    if (__atomic_load_n(&E.floor_stop, __ATOMIC_ACQUIRE)) {   /* the set-up took memory only while it was safe: nothing is tested */
        out_fail("stopped to protect the desktop (%s)", E.floor_why);
        return -1;
    }
    for (int i = 0; i < n; i++) {
        if (E.w[i].alloc_fail == 2) return -2;
        if (E.w[i].alloc_fail) { out_fail("could not map the test area of worker %d: %s", i, E.w[i].alloc_why); return -1; }
        E.w[i].live = 1;
    }
    mtk_msg r; mtk_init(&r, MTK_READY);
    r.u.ready.workers = n; r.u.ready.per_mib = per;
    size_t locked = 0;
    for (int i = 0; i < n; i++) locked += E.w[i].locked;
    r.u.ready.locked_mib = (int64_t)(locked >> 20);
    r.u.ready.lock_partial = E.lock && locked < (size_t)n * ((size_t)per << 20);
    r.u.ready.huge_pct = (int32_t)huge_pct();
    r.u.ready.llc_bytes = E.llc_bytes; r.u.ready.llc_fallback = E.llc_fallback;
    snprintf(r.u.ready.version, sizeof r.u.ready.version, "%s", SRS_VERSION);
    char pins[120] = ""; int npf = 0;
    for (int i = 0; i < n; i++) {
        if (E.w[i].pin_ok) continue;
        size_t l = strlen(pins);
        if (l + 8 < sizeof pins) snprintf(pins + l, sizeof pins - l, "%s%d", npf ? ", " : "", E.w[i].cpu);
        npf++;
    }
    r.u.ready.pin_failed = npf;
    char *w = r.u.ready.why; size_t wn = sizeof r.u.ready.why;
    if (r.u.ready.lock_partial) snprintf(w, wn, "not fully locked: %s", E.lock_why[0] ? E.lock_why : "lock limit");
    if (npf) {
        size_t l = strlen(w);
        snprintf(w + l, wn - l, "%sworkers not pinned to CPU%s %s (outside the CPUs SRS may use, or refused)",
                 l ? "; " : "", npf > 1 ? "s" : "", pins);
    }
    elog("READY: %d workers, %lld of %ld MiB locked, huge pages %d %%%s%s", n, (long long)r.u.ready.locked_mib, n * per,
         r.u.ready.huge_pct, w[0] ? ", " : "", w);
    out(&r);
    return 0;
}

int mtk_engine_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    char why[200];
    memset(&E, 0, sizeof E);
    signal(SIGPIPE, SIG_IGN);                                /* the controller gone: write fails, the loop ends */
    if (env_check(why, sizeof why)) { out_fail("%s", why); return 1; }   /* M11: before anything else */
    int fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);  /* Linux kills the test, not the desktop */
    if (fd < 0 || write(fd, "1000", 4) != 4) elog("could not set oom_score_adj 1000: %s", strerror(errno));
    if (fd >= 0) close(fd);
    pthread_mutex_init(&E.mu, NULL);
    pthread_cond_init(&E.cv, NULL);
    E.have_set = sched_getaffinity(0, sizeof E.start_set, &E.start_set) == 0;
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_sigbus; sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGBUS, &sa, NULL);
    sigset_t bs; sigemptyset(&bs); sigaddset(&bs, SIGBUS);
    pthread_sigmask(SIG_UNBLOCK, &bs, NULL);
    fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
    elog("started (SRS %s)", SRS_VERSION);

    unsigned char acc[MTK_LEN]; size_t accn = 0;
    mtk_msg m;
    for (;;) {                                               /* the first record: ALLOC */
        int r = read_cmd(&m, acc, &accn, 100);
        if (r < 0) return finish(0);
        if (r == 0) continue;
        if (mtk_check(&m, 0, 0, why, sizeof why)) { out_fail("%s", why); return finish(1); }
        if (m.type == MTK_QUIT || m.type == MTK_STOP) return finish(0);
        if (m.type != MTK_ALLOC) { out_fail("the first command must be ALLOC"); return finish(1); }
        break;
    }
    int a = do_alloc(&m);
    if (a == -2) return finish(0);
    if (a) return finish(1);
    if (mf_has(E.faults, "oom")) { elog("test hook oom: SIGKILL"); raise(SIGKILL); }

    for (;;) {
        int r = read_cmd(&m, acc, &accn, 20);
        if (r < 0) return finish(0);                         /* EOF: the controller is gone */
        if (r == 1) {
            if (mtk_check(&m, E.n, (size_t)E.per_mib << 17, why, sizeof why)) { out_fail("%s", why); return finish(1); }
            switch (m.type) {
            case MTK_QUIT: return finish(0);
            case MTK_STOP:
                if (E.stepping) __atomic_store_n(&E.stop, 1, __ATOMIC_RELEASE);
                break;
            case MTK_SHRINK: {                               /* applied by try_shrink, at a chunk boundary */
                int k = m.u.shrink.keep, any = 0;
                for (int i = k; i < E.n; i++) any |= E.w[i].live;
                if (!any) { send_shrunk(); break; }          /* nothing above keep: answered at once */
                if (!E.keep || k < E.keep) E.keep = k;
                if (E.stepping) {
                    pthread_mutex_lock(&E.mu);
                    __atomic_store_n(&E.gate, 1, __ATOMIC_RELEASE);
                    pthread_mutex_unlock(&E.mu);
                }
                break;
            }
            case MTK_STEP:
                if (E.stepping) { out_fail("a step is already running"); break; }
                step_begin(&m);
                break;
            case MTK_ALLOC: out_fail("the test area is set up already"); break;
            default: out_fail("not a command: type %u", m.type); break;
            }
        }
        send_buses();
        try_gate();
        if (E.stepping) { heartbeat(); announce_left(); }
        if (E.stepping && task_done()) {
            if (E.keep) try_gate();                        /* a give-back that came with the last chunk */
            step_end();
            try_gate();
        }
    }
}

/* M-1: SRS may run with fd 0, 1 or 2 closed; then open() / pipe2() hand those out, and the child's dup2 onto 0..2 would
   overwrite one with another (stderr on the event pipe), or dup2(x, x) would keep FD_CLOEXEC. Every fd the child dups
   from is moved to 3 or above first. 0 ok, -1 (errno set) */
static int fd_above2(int *fd)
{
    if (*fd < 0 || *fd > 2) return 0;
    int nf = fcntl(*fd, F_DUPFD_CLOEXEC, 3);
    if (nf < 0) return -1;
    close(*fd);
    *fd = nf;
    return 0;
}

int mtk_spawn(int *pid, int *cmd_fd, int *ev_fd, char *why, size_t n)
{
    if (why && n) why[0] = 0;
    char dir[PATH_MAX], logp[PATH_MAX + 32];
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    int lf = -1;
    if (x && x[0] == '/') snprintf(dir, sizeof dir, "%s", x);
    else if (h && h[0] == '/') snprintf(dir, sizeof dir, "%s/.cache", h);
    else dir[0] = 0;
    if (dir[0]) {
        mkdir(dir, 0700);
        size_t l = strlen(dir);
        snprintf(dir + l, sizeof dir - l, "/srs");
        mkdir(dir, 0700);
        snprintf(logp, sizeof logp, "%s/memtest-engine.log", dir);
        struct stat sb;
        lf = open(logp, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600);   /* never through a planted link */
        if (lf >= 0 && (fstat(lf, &sb) || !S_ISREG(sb.st_mode))) { close(lf); lf = -1; }
        else if (lf >= 0 && sb.st_size > (1 << 20) && ftruncate(lf, 0)) { /* kept across engines, cut at 1 MiB: if it cannot be, it only grows */ }
    }
    if (lf < 0) lf = open("/dev/null", O_WRONLY | O_CLOEXEC);
    int c[2] = { -1, -1 }, e[2] = { -1, -1 };
    if (lf < 0 || pipe2(c, O_CLOEXEC) || pipe2(e, O_CLOEXEC) || fd_above2(&lf) || fd_above2(&c[0]) || fd_above2(&c[1]) ||
        fd_above2(&e[0]) || fd_above2(&e[1])) {
        if (why && n) snprintf(why, n, "could not make the engine's pipes: %s", strerror(errno));
        if (lf >= 0) close(lf);
        for (int i = 0; i < 2; i++) { if (c[i] >= 0) close(c[i]); if (e[i] >= 0) close(e[i]); }
        return -1;
    }
    static char a0[] = "/proc/self/exe", a1[] = "--memtest-engine";
    char *const av[] = { a0, a1, NULL };                     /* prepared before the fork */
    sigset_t none; sigemptyset(&none);
    pid_t parent = getpid();
    pid_t p = fork();
    if (p == 0) {                                            /* only async-signal-safe calls (and raw syscalls) here */
        if (prctl(PR_SET_PDEATHSIG, SIGKILL)) _exit(126);    /* SRS ends: the engine ends (the forking thread's death) */
        if (getppid() != parent) _exit(126);                 /* SRS already gone */
        setpgid(0, 0);
        if (dup2(c[0], 0) < 0 || dup2(e[1], 1) < 0 || dup2(lf, 2) < 0) _exit(126);
#ifdef SYS_close_range
        syscall(SYS_close_range, 3U, ~0U, 0U);               /* nothing of the controller's leaks in */
#endif
        sigprocmask(SIG_SETMASK, &none, NULL);               /* a blocked SIGBUS would kill the engine */
        execve(a0, av, environ);
        _exit(127);
    }
    int err = errno;
    close(c[0]); close(e[1]); close(lf);
    if (p < 0) {
        close(c[1]); close(e[0]);
        if (why && n) snprintf(why, n, "could not start the engine: %s", strerror(err));
        return -1;
    }
    fcntl(e[0], F_SETFL, fcntl(e[0], F_GETFL) | O_NONBLOCK);   /* the controller ticks; events never block it */
    *pid = (int)p; *cmd_fd = c[1]; *ev_fd = e[0];
    return 0;
}

#else   /* not x86-64 Linux: Memory Test is not available (mtest_available() is 0) */

int mtk_engine_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    mtk_msg m; mtk_init(&m, MTK_FAIL);
    snprintf(m.u.fail.why, sizeof m.u.fail.why, "Memory Test needs an x86-64 CPU");
    (void)mtk_send(1, &m);
    return 2;
}
int mtk_spawn(int *pid, int *cmd_fd, int *ev_fd, char *why, size_t n)
{
    (void)pid; (void)cmd_fd; (void)ev_fd;
    if (why && n) snprintf(why, n, "Memory Test needs an x86-64 CPU");
    return -1;
}

#endif
