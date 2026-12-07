/* memtest_algo.c - Memory Test (SRS 4.0): the generator, SRS's 12 memory tests, the DRAM-not-cache rule and the base
 * rounds (see memtest_algo.h for every test's data rules). SRS's own algorithms, written from the spec's descriptions
 * (spec 5.1, 5.2); memtest86(+) and stressapptest were ideas only, no code. The generator is MurmurHash3's public-domain
 * fmix64 finaliser, as burner.c's mix64.
 * x86-64 gets the vector kernels (wide-move) and the cache-line flush; other builds compile the scalar tests and stubs.
 * Fault injection (Task 4, spec 11.1): the hooks of memtest_fault.c run only when job.faults != NULL, at chunk boundaries
 * (around each write phase, before a burst's verify, in a hold) and in the compare path (the faulted twin of a kernel).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <unistd.h>
#if defined(MTEST_VERIFY_OFF) && !defined(MTEST_COUNTERS)
#error "MTEST_VERIFY_OFF (the negative-control build) needs MTEST_COUNTERS: it is a test build only"
#endif
#include "memtest_algo.h"
#include "memtest_fault.h"
#include "bench_cachemem.h"      /* cm_isa_best, CM_ISA_* */
#if defined(__x86_64__)
#include <cpuid.h>
#include <immintrin.h>
#endif

/* ---------------------------------------------------------------- the generator (pinned: Task 4's oracle restates it) */

static inline uint64_t mix(uint64_t x)
{
    x ^= x >> 33; x *= 0xff51afd7ed558ccdULL; x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ULL;
    return x ^ (x >> 33);
}
uint64_t mtest_mix64(uint64_t x) { return mix(x); }
uint64_t mtest_key(uint64_t seed, int step, int seq, int cycle, int rep, int pass, int worker)
{   /* nested, so no field can overflow into another */
    uint64_t k = mix(seed ^ 0x5352534D54455354ULL);          /* "SRSMTEST" */
    k = mix(k ^ (uint32_t)step); k = mix(k ^ (uint32_t)seq); k = mix(k ^ (uint32_t)cycle);
    k = mix(k ^ (uint32_t)rep); k = mix(k ^ (uint32_t)pass); return mix(k ^ (uint32_t)worker);
}
static inline uint64_t gen(uint64_t key, uint64_t idx) { return mix(key ^ (idx * 0x9E3779B97F4A7C15ULL)); }
uint64_t mtest_gen(uint64_t key, uint64_t idx) { return gen(key, idx); }
static inline uint64_t rotl(uint64_t v, int r) { r &= 63; return r ? (v << r) | (v >> (64 - r)) : v; }

uint64_t mtest_area_sum(const uint64_t *a, size_t words)
{
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < words; i++)
        for (int b = 0; b < 8; b++) { h ^= (a[i] >> (8 * b)) & 0xFF; h *= 1099511628211ULL; }
    return h;
}

/* ---------------------------------------------------------------- base rounds (calibration, ruling R-c) */
/* 100 % of a test = its base round = R repetitions over the worker's area, about 15 s of memory traffic on 20 GB at
 * DDR5-6000 (the first real runs measured about 21 s: see base_round_s below, which the estimate uses). Reference: the reference PC's existing Cache & Memory result (copy about 67 GB/s, DDR5-6000, runs of
 * 2026-12-03 and 12-04; read only, no new load): 15 s x 67 GB/s / 20 GB = about 50 bytes moved per byte tested per base round.
 *   R = max(1, floor(50 x speed / bytes_per_rep + 0.5 - 1e-9))     (rounded half DOWN: 2.5 -> 2)
 *   speed: 1 sequential, 1.25 wide-move (non-temporal stores), 1/8 scatter, 1/4 stride.
 *   test            own-addr walking pattern march moving-inv random random-inv block-move wide-move scatter stride
 *   bytes/byte/rep      4       4       4     10       20       8        8          16         16       4      9
 *   50 x speed/bytes  12.5    12.5    12.5     5      2.5     6.25     6.25       3.13       3.91    1.56   1.39
 *   R                  12      12      12      5        2       6        6           3          4       2      1
 * reverse_verify and rot (imported profiles, M4) add traffic only when a profile asks for them: not in the base round.
 * The gated Light run (B-1) checks these; a change needs the owner's OK. */
static const int base_reps[MT_NTESTS] = { 12, 12, 12, 5, 2, 6, 6, 3, 4, 2, 1, 0 };
/* The time estimate (mtest_estimate_s) is calibrated per TEST, from the first real runs on the reference PC (Ryzen 7 7800X3D,
 * DDR5-6000, 16 workers, 2026-12-07; the Cache & Memory copy result 67 GB/s was the same). Seconds of one base round on 20 GB:
 *   measured (Light 16.9 GB at 180 %, Standard 18.3 GB at 100 %):
 *     own address 22.3 | random 21 (19.7..23.0) | random and inverse 17.5 | block move 21.5 (21.0..21.9) | wide move 20 (19.7..20.8)
 *     random order (scatter) 41.4 | refresh hold: its Wait x 2, fixed, 41-42 s for 2 x 20 and 61-62 s for 2 x 30
 *   not measured, so from the same traffic model (R x bytes per rep / speed against own address, see above):
 *     walking and fixed pattern 22 (own address's code shape), March 22, moving inversions 18, row hopping (stride) 16.
 * So a base round is about 21 s on the reference PC, not the 15 s the first design assumed, and random order is twice that. */
static const double base_round_s[MT_NTESTS] = { 22, 22, 22, 22, 18, 21, 17.5, 21.5, 20, 41.5, 16, 0 };
#define REF_BYTES 20e9
#define REF_BW 67e9

int mtest_base_reps(int test) { return test >= 0 && test < MT_NTESTS ? base_reps[test] : 0; }

unsigned long long mtest_units(int test, int main_pct, int step_pct, size_t area_words, size_t chunk_words, int *rounded_up)
{
    if (rounded_up) *rounded_up = 0;
    if (test < 0 || test >= MT_NTESTS || test == MT_FADE || !area_words) return 0;
    size_t cw = chunk_words && chunk_words < area_words ? chunk_words : area_words;
    unsigned long long chunks = (area_words + cw - 1) / cw;
    double x = (double)base_reps[test] * main_pct * step_pct / 10000.0 * (double)chunks;
    unsigned long long prod = x > 0 ? (unsigned long long)(x + 0.5) : 0;      /* llround for x >= 0 */
    if (prod < chunks) { if (rounded_up) *rounded_up = 1; return chunks; }
    return prod;
}

int mtest_fade_wait_s(const mtest_step *s)
{
    long w = (s->wait_s > 0 ? s->wait_s : MTEST_FADE_WAIT_DEFAULT_S) * (long)s->time_pct / 100;
    return (int)(w > 600 ? 600 : w < 0 ? 0 : w);
}

size_t mtest_chunk_words(size_t area_words, long chunk_mb, int *clamped)
{
    if (clamped) *clamped = 0;
    if (chunk_mb <= 0) return area_words;
    unsigned long long w = (unsigned long long)chunk_mb * (1024ULL * 1024 / 8);    /* 64-bit: no -m32 overflow */
    if (w > area_words) { if (clamped) *clamped = 1; return area_words; }
    return (size_t)w;
}

int mtest_flush_needed(size_t chunk_bytes, int nworkers, unsigned long long llc_bytes)
{
    if (!llc_bytes) return 1;                               /* R3-3: an unknown cache size means flush */
    unsigned long long swept = (unsigned long long)chunk_bytes * (unsigned long long)(nworkers > 0 ? nworkers : 1);
    return swept / 2 < llc_bytes;                           /* swept < 2 x LLC, without overflow */
}

double mtest_estimate_s(const mtest_profile *p, double area_bytes, double bw)
{
    if (!p) return 0;
    if (bw <= 0) bw = REF_BW;
    double per = 0;
    for (int i = 0; i < p->nseq; i++) {
        const mtest_step *t = &p->step[p->seq[i]];
        if (!t->enabled || t->test < 0 || t->test >= MT_NTESTS || t->unavailable[0]) continue;
        if (t->test == MT_FADE) { per += 2.0 * mtest_fade_wait_s(t); continue; }
        double rounds = p->time_pct * (double)t->time_pct / 10000.0, one = 1.0 / base_reps[t->test];
        if (rounds < one) rounds = one;                     /* less than one repetition is rounded up to one */
        per += base_round_s[t->test] * rounds * area_bytes / REF_BYTES * REF_BW / bw;
    }
    return per * (p->cycles > 0 ? p->cycles : 1);
}

/* ---------------------------------------------------------------- vector width (M6) */

static const char *const isa_nm[4] = { "auto", "SSE2", "AVX2", "AVX-512" };
const char *mtest_isa_name(int isa) { return isa >= 0 && isa < 4 ? isa_nm[isa] : "auto"; }

/* the CPU's best, lowered by SRS_TEST_MEMTEST_ISA_MAX in test mode */
static int isa_best(void)
{
#if defined(__x86_64__)
    int b = cm_isa_best();
#else
    int b = CM_ISA_SSE2;                    /* no vector kernels here: the scalar code runs, whatever the name */
#endif
    const char *t = getenv("SRS_TESTING"), *m = getenv("SRS_TEST_MEMTEST_ISA_MAX");
    if (t && !strcmp(t, "1") && m) {
        int x = !strcasecmp(m, "sse2") ? CM_ISA_SSE2 : !strcasecmp(m, "avx2") ? CM_ISA_AVX2 :
                !strcasecmp(m, "avx512") ? CM_ISA_AVX512 : CM_ISA_AUTO;
        if (x != CM_ISA_AUTO && x < b) b = x;
    }
    return b;
}

int mtest_resolve_isa(int asked, char *note, size_t n)
{
    int best = isa_best();
    if (note && n) note[0] = 0;
    if (asked <= CM_ISA_AUTO || asked > CM_ISA_AVX512) return best;
    if (asked > best) {
        if (note && n) snprintf(note, n, "%s not on this CPU: run with %s", isa_nm[asked], isa_nm[best]);
        return best;
    }
    return asked;
}

/* ---------------------------------------------------------------- test-build counters */

#ifdef MTEST_COUNTERS
mtest_counters mtest_cnt;
static _Thread_local unsigned long long tl_reads;
static void cov_mark(int verified, const uint64_t *p, size_t n)
{
    const uint64_t *b = mtest_cnt.cov_base;
    if (!b || !n) return;
    uintptr_t lo = (uintptr_t)b, hi = lo + mtest_cnt.cov_words * 8, x = (uintptr_t)p;
    if (x < lo || x + n * 8 > hi) return;
    unsigned char *m = verified ? mtest_cnt.cov_v : mtest_cnt.cov_w;
    memset(m + (x - lo) / 8, 1, n);
}
#define CNT_READ() (tl_reads++)
#define COVW(p, n) cov_mark(0, (p), (n))
static void cov_ord(const uint64_t *p)
{
    const uint64_t *b = mtest_cnt.cov_base;
    unsigned *o = mtest_cnt.cov_ord;
    if (!b || !o) return;
    uintptr_t lo = (uintptr_t)b, x = (uintptr_t)p;
    if (x < lo || x + 8 > lo + mtest_cnt.cov_words * 8) return;
    if (!o[(x - lo) / 8]) o[(x - lo) / 8] = ++mtest_cnt.cov_next;
}
#define COVV(p) (cov_mark(1, (p), 1), cov_ord(p))
#else
#define CNT_READ() ((void)0)
#define COVW(p, n) ((void)(p), (void)(n))
#define COVV(p) ((void)(p))
#endif

/* ---------------------------------------------------------------- compare, re-read, write back (spec 5.1) */

typedef struct {
    const mtest_job *j; mtest_jobres *r;
    int test, pass, owner;                  /* owner: the worker whose area is verified */
    const uint64_t *base;                   /* that area: offsets in error records */
    mf_faults *f;                           /* job.faults (NULL in normal runs) */
    int nrf; size_t rf[MF_MAX];             /* this unit's readflip words (faulted twin only) */
} ctx_t;

static void reread_fence(const uint64_t *p);
static __attribute__((noinline, cold)) void bad(ctx_t *c, uint64_t *p, uint64_t got, uint64_t exp)
{
    volatile uint64_t *vp = p;
    reread_fence(p); uint64_t r1 = *vp;                 /* each re-read from DRAM, not from the line the first read cached */
    reread_fence(p); uint64_t r2 = *vp;
    int kind = (r1 == exp || r2 == exp) ? MTE_READ : MTE_STORED;
    mtest_jobres *r = c->r;
    r->errors++;
    if (kind == MTE_READ) r->read_errs++; else r->stored_errs++;
    for (uint64_t d = got ^ exp; d; d &= d - 1) r->bit[__builtin_ctzll(d)]++;
    const mtest_job *j = c->j;
    if (j->on_error) {
        mtest_err e; memset(&e, 0, sizeof e);
        e.step = j->step; e.seq = j->seq; e.cycle = j->cycle; e.pass = c->pass; e.worker = c->owner; e.cpu = j->cpu;
        e.kind = kind; e.test = c->test;
        e.offset = (unsigned long long)((uintptr_t)p - (uintptr_t)c->base);
        e.vaddr = (unsigned long long)(uintptr_t)p; e.read = got; e.expect = exp;
        j->on_error(j->u, &e);
    }
    *vp = exp;                              /* the write-back: not a write phase */
}
/* A fault word's read in the faulted twin: mf_on_read may flip it (readflip); memory itself stays right, so the re-reads
 * in bad() read the true value from DRAM. */
static __attribute__((noinline)) uint64_t rf_read(ctx_t *c, const uint64_t *p, uint64_t g)
{
    size_t idx = (size_t)(p - c->base);
    for (int q = 0; q < c->nrf; q++)
        if (c->rf[q] == idx) return mf_on_read(c->f, c->owner, idx, g);
    return g;
}
/* The compare. Every kernel is built twice (always_inline with a constant F): F = 0 is the normal kernel, with no fault
 * code and no per-word branch; F = 1, run only for a unit whose chunk holds a readflip word, sends each read through
 * rf_read. MTEST_VERIFY_OFF (the negative control's build, spec 11.3) skips every compare. */
#define FINL static inline __attribute__((always_inline))
FINL void chk(ctx_t *c, uint64_t *p, uint64_t exp, const int F)
{
    uint64_t g = *p;
    if (F) g = rf_read(c, p, g);
    CNT_READ(); COVV(p);
#ifdef MTEST_VERIFY_OFF
    (void)g; (void)exp; (void)bad;
#else
    if (__builtin_expect(g != exp, 0)) bad(c, p, g, exp);
#endif
}

/* ---------------------------------------------------------------- DRAM, not cache */

#define CBAR() __asm__ volatile("" ::: "memory")    /* phases never merge: every verify really reads memory */

#if defined(__x86_64__)
static int have_cfo = -1;
static int cfo(void)
{
    int v = __atomic_load_n(&have_cfo, __ATOMIC_RELAXED);
    if (v < 0) {
        unsigned a = 0, b = 0, c = 0, d = 0;
        v = __get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & (1u << 23)) ? 1 : 0;      /* CPUID.7.0:EBX[23] CLFLUSHOPT */
        __atomic_store_n(&have_cfo, v, __ATOMIC_RELAXED);
    }
    return v;
}
__attribute__((target("clflushopt"))) static void flush_opt(uintptr_t s, uintptr_t e)
{
    for (; s < e; s += 64) _mm_clflushopt((void *)s);
}
static void flush_old(uintptr_t s, uintptr_t e) { for (; s < e; s += 64) _mm_clflush((const void *)s); }
static void flush_range(const uint64_t *p, size_t n)
{
    if (!n) return;
    uintptr_t s = (uintptr_t)p & ~(uintptr_t)63, e = (uintptr_t)(p + n);
    if (cfo()) flush_opt(s, e); else flush_old(s, e);
    _mm_sfence();
}
static void reread_fence(const uint64_t *p) { _mm_clflush((const void *)p); _mm_mfence(); }
static inline void st_nt(uint64_t *p, uint64_t v) { _mm_stream_si64((long long *)p, (long long)v); }
static inline void nt_fence(void) { _mm_sfence(); }
#else
static void flush_range(const uint64_t *p, size_t n) { (void)p; (void)n; __sync_synchronize(); }
static void reread_fence(const uint64_t *p) { (void)p; __sync_synchronize(); }
static inline void st_nt(uint64_t *p, uint64_t v) { *p = v; }
static inline void nt_fence(void) { __sync_synchronize(); }
#endif

/* ---------------------------------------------------------------- the cross-check barrier */

/* Every cross-check wait goes through bwait, which counts this thread's waits. The count is bumped before anything after
 * the wait can touch memory (a compiler signal fence), so a worker whose job is cut short mid-unit by a SIGBUS (the
 * engine's siglongjmp) knows exactly how many of the unit's waits it made, and its stand-in makes the rest. */
static _Thread_local unsigned long long tl_bwaits;
static int bwait(pthread_barrier_t *b)
{
    int r = pthread_barrier_wait(b);
    tl_bwaits++;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    return r;
}
unsigned long long mtest_barrier_waits(void) { return tl_bwaits; }
#define XW_UNIT 10                                  /* waits per unit: 2 at the boundary, then 2 per pass x 4 passes */

/* ---------------------------------------------------------------- the heartbeat: sweeps in blocks of 2^20 words

 * Every sweep runs in blocks of MTEST_BEAT_WORDS words. Between two blocks of a sweep (never inside the inner loop,
 * which keeps fixed bounds and stays vectorised) the job's beat counter is bumped and on_block is called: the engine's
 * heartbeat, and its Stop / give-back point inside a unit. A sweep shorter than a block makes no beat (its unit is short
 * and on_chunk reports it). UP(J, i, lo, hi) { } replaces for (i = lo; i < hi; i++), DOWN(J, i, lo, hi) { } replaces
 * for (i = hi; i-- > lo; ). */
#define BLK ((size_t)MTEST_BEAT_WORDS)
static inline size_t blk_end(size_t b, size_t h) { return h - b > BLK ? b + BLK : h; }
static inline size_t blk_lo(size_t t, size_t l) { return t - l > BLK ? t - BLK : l; }
static __attribute__((noinline)) void blk_beat(const mtest_job *j)
{
    if (j->beat) __atomic_fetch_add(j->beat, 1, __ATOMIC_RELAXED);
    if (j->on_block) j->on_block(j->u);
}
#define BEAT_IF(J, c) ((c) ? blk_beat(J) : (void)0)
#define UP(J, i, LO, HI) \
    for (size_t i = (LO), i##_h = (HI), i##_e; i < i##_h; BEAT_IF(J, i < i##_h)) \
        for (i##_e = blk_end(i, i##_h); i < i##_e; i++)
#define DOWN(J, i, LO, HI) \
    for (size_t i##_t = (HI), i##_l = (LO), i##_e = blk_lo(i##_t, i##_l); i##_t > i##_l; \
         i##_t = i##_e, i##_e = blk_lo(i##_t, i##_l), BEAT_IF(J, i##_t > i##_l)) \
        for (size_t i = i##_t; i-- > i##_e; )

/* ---------------------------------------------------------------- one unit: one repetition over one chunk */

typedef struct {
    ctx_t c;
    const mtest_step *st;
    uint64_t *a; size_t lo, hi;             /* the worker's own area, this unit's chunk [lo, hi) */
    unsigned long long rep;
    int fl, isa, flushed, nt;               /* fl: flush before reads; flushed / nt: what this unit did */
    int cross;                              /* random cross-check: verify the peer, barrier waits */
    uint64_t *vbase; int vowner;            /* the area verified (own, or the peer's) and its owner */
} unit_t;

/* The chunk-boundary fault hooks, only with faults. A write phase over words [lo, hi) of the worker's own area: WBEG
 * before it (transition's snapshot), WEND after it (stuck, transition, coupling). BVER: before random's or a move test's
 * verify, the words about to be verified (burst). */
#define WBEG(u, lo, hi) do { if ((u)->c.f) mf_pre_write((u)->c.f, (u)->c.j->worker, (u)->a, (lo), (hi)); } while (0)
#define WEND(u, lo, hi) do { CBAR(); if ((u)->c.f) mf_post_write((u)->c.f, (u)->c.j->worker, (u)->a, (lo), (hi)); CBAR(); } while (0)
#define BVER(u, base, lo, hi) do { if ((u)->c.f) mf_before_verify((u)->c.f, (u)->c.owner, (u)->c.test, (base), (lo), (hi)); } while (0)
static void pre_read(unit_t *u, const uint64_t *p, size_t n)
{
    CBAR();
    if (u->fl) { flush_range(p, n); u->flushed = 1; }
    CBAR();
}
/* R3-1: with flush == 0, a sweep that starts where the last sweep ended (a reversal) would read the newest lines from the
 * cache. Before it, the starting end is flushed: min(n, 2 x LLC / workers) words below hi (every reversal here starts at
 * the top). An unknown LLC flushes the whole range. With flush == 1 pre_read has flushed it all already. */
static void rev_flush(unit_t *u, const uint64_t *lo, size_t n)
{
    if (u->fl || !n) return;
    const mtest_job *j = u->c.j;
    size_t m = n;
    if (j->llc_bytes) {
        unsigned long long share = 2 * j->llc_bytes / (unsigned long long)(j->nworkers > 0 ? j->nworkers : 1) / 8;
        if (share < m) m = (size_t)share;
    }
    CBAR();
    flush_range(lo + n - m, m);
    CBAR();
#ifdef MTEST_COUNTERS
    __atomic_fetch_add(&mtest_cnt.rev_flushes, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&mtest_cnt.rev_words, m, __ATOMIC_RELAXED);
    int q = __atomic_fetch_add(&mtest_cnt.rev_n, 1, __ATOMIC_RELAXED);
    if (q < 16) { mtest_cnt.rev_lo[q] = lo + n - m; mtest_cnt.rev_hi[q] = lo + n; }
#endif
}
static uint64_t K_of(const unit_t *u, int pass, int worker)
{
    return mtest_key(u->st->seed, u->c.j->step, u->c.j->seq, u->c.j->cycle, (int)u->rep, pass, worker);
}

FINL void own_(unit_t *u, const int F)
{
    uint64_t *a = u->a, K = K_of(u, 0, u->c.j->worker);
    for (int p = 0; p < 2; p++) {
        uint64_t inv = p ? ~0ULL : 0;
        u->c.pass = p;
        WBEG(u, u->lo, u->hi);
        UP(u->c.j, i, u->lo, u->hi) { a[i] = ((uint64_t)i ^ K) ^ inv; COVW(a + i, 1); }
        WEND(u, u->lo, u->hi);
        pre_read(u, a + u->lo, u->hi - u->lo);
        UP(u->c.j, i, u->lo, u->hi) chk(&u->c, a + i, ((uint64_t)i ^ K) ^ inv, F);
    }
}

FINL void walking_(unit_t *u, const int F)
{
    uint64_t *a = u->a;
    uint64_t pb = (uint64_t)(unsigned)u->st->start_bit + 7ULL * (unsigned)u->c.j->cycle + u->rep;
    for (int p = 0; p < 2; p++) {
        uint64_t inv = p ? ~0ULL : 0;
        u->c.pass = p;
        WBEG(u, u->lo, u->hi);
        UP(u->c.j, i, u->lo, u->hi) { a[i] = (1ULL << ((i + pb) & 63)) ^ inv; COVW(a + i, 1); }
        WEND(u, u->lo, u->hi);
        pre_read(u, a + u->lo, u->hi - u->lo);
        UP(u->c.j, i, u->lo, u->hi) chk(&u->c, a + i, (1ULL << ((i + pb) & 63)) ^ inv, F);
    }
}

FINL void pattern_(unit_t *u, const int F)
{
    uint64_t *a = u->a, P = u->st->have_pattern ? u->st->pattern : 0x5555555555555555ULL;
    size_t n = u->hi - u->lo;
    for (int p = 0; p < 2; p++) {
        uint64_t v = rotl(P, (int)(((uint64_t)(unsigned)u->st->rot * (2 * u->rep + (uint64_t)p)) & 63));   /* advances per repetition */
        if (p) v = ~v;
        u->c.pass = p;
        WBEG(u, u->lo, u->hi);
        UP(u->c.j, i, u->lo, u->hi) { a[i] = v; COVW(a + i, 1); }
        WEND(u, u->lo, u->hi);
        pre_read(u, a + u->lo, n);
        UP(u->c.j, i, u->lo, u->hi) chk(&u->c, a + i, v, F);
        if (u->st->reverse_verify) {
            pre_read(u, a + u->lo, n); rev_flush(u, a + u->lo, n);
            DOWN(u->c.j, i, u->lo, u->hi) chk(&u->c, a + i, v, F);
        }
    }
}

FINL void march_(unit_t *u, const int F)
{
    uint64_t *a = u->a, D = u->st->have_pattern ? u->st->pattern : 0, N = ~D;
    size_t n = u->hi - u->lo, lo = u->lo, hi = u->hi;
    u->c.pass = 0; WBEG(u, lo, hi);                                  /* up(w D) */
    UP(u->c.j, i, lo, hi) { a[i] = D; COVW(a + i, 1); }
    WEND(u, lo, hi);
    u->c.pass = 1; pre_read(u, a + lo, n); WBEG(u, lo, hi);          /* up(r D, w ~D) */
    UP(u->c.j, i, lo, hi) { chk(&u->c, a + i, D, F); a[i] = N; }
    WEND(u, lo, hi);
    u->c.pass = 2; pre_read(u, a + lo, n); WBEG(u, lo, hi);          /* up(r ~D, w D) */
    UP(u->c.j, i, lo, hi) { chk(&u->c, a + i, N, F); a[i] = D; }
    WEND(u, lo, hi);
    u->c.pass = 3; pre_read(u, a + lo, n); rev_flush(u, a + lo, n); WBEG(u, lo, hi);   /* down(r D, w ~D): a reversal */
    DOWN(u->c.j, i, lo, hi) { chk(&u->c, a + i, D, F); a[i] = N; }
    WEND(u, lo, hi);
    u->c.pass = 4; pre_read(u, a + lo, n); WBEG(u, lo, hi);          /* down(r ~D, w D) */
    DOWN(u->c.j, i, lo, hi) { chk(&u->c, a + i, N, F); a[i] = D; }
    WEND(u, lo, hi);
    u->c.pass = 5; pre_read(u, a + lo, n);                           /* down(r D) */
    DOWN(u->c.j, i, lo, hi) chk(&u->c, a + i, D, F);
}

FINL void moving_inv_(unit_t *u, const int F)
{
    uint64_t *a = u->a, P0 = rotl(u->st->have_pattern ? u->st->pattern : 1, u->st->rot);
    size_t n = u->hi - u->lo, lo = u->lo, hi = u->hi;
    int rounds = u->st->rounds > 0 ? u->st->rounds : 4;
    for (int r = 0; r < rounds; r++) {
        uint64_t P = rotl(P0, (16 * r + r / 4) & 63), NP = ~P;
        u->c.pass = r;
        WBEG(u, lo, hi);
        UP(u->c.j, i, lo, hi) { a[i] = P; COVW(a + i, 1); }
        WEND(u, lo, hi);
        pre_read(u, a + lo, n); WBEG(u, lo, hi);
        UP(u->c.j, i, lo, hi) { chk(&u->c, a + i, P, F); a[i] = NP; }
        WEND(u, lo, hi);
        pre_read(u, a + lo, n); rev_flush(u, a + lo, n); WBEG(u, lo, hi);   /* the down verify: a reversal */
        DOWN(u->c.j, i, lo, hi) { chk(&u->c, a + i, NP, F); a[i] = P; }
        WEND(u, lo, hi);
        if (u->st->reverse_verify) {
            pre_read(u, a + lo, n);
            DOWN(u->c.j, i, lo, hi) chk(&u->c, a + i, P, F);
        }
    }
}

static inline uint64_t rnd_v(uint64_t K, uint64_t i, int rot)
{
    uint64_t g = gen(K, i);
    return rot & 63 ? g ^ rotl(g, rot) : g;
}

FINL void random_(unit_t *u, const int F)
{
    uint64_t *a = u->a, *v = u->vbase;
    size_t n = u->hi - u->lo;
    int rot = u->st->rot;
    for (int p = 0; p < 4; p++) {
        uint64_t K = K_of(u, p, u->c.j->worker), Kv = u->vowner == u->c.j->worker ? K : K_of(u, p, u->vowner);
        u->c.pass = p;
        WBEG(u, u->lo, u->hi);
        UP(u->c.j, i, u->lo, u->hi) { a[i] = rnd_v(K, i, rot); COVW(a + i, 1); }
        WEND(u, u->lo, u->hi);
        if (u->cross) {                                  /* the writer flushes its own chunk, then the peer reads it */
            pre_read(u, a + u->lo, n);
            bwait(u->c.j->barrier);
        } else pre_read(u, a + u->lo, n);
        BVER(u, v, u->lo, u->hi);
        UP(u->c.j, i, u->lo, u->hi) chk(&u->c, v + i, rnd_v(Kv, i, rot), F);
        if (u->st->reverse_verify) {
            pre_read(u, v + u->lo, n); rev_flush(u, v + u->lo, n);
            DOWN(u->c.j, i, u->lo, u->hi) chk(&u->c, v + i, rnd_v(Kv, i, rot), F);
        }
        if (u->cross) bwait(u->c.j->barrier);    /* the peer is done with this chunk before it changes */
    }
}

FINL void random_inv_(unit_t *u, const int F)
{
    uint64_t *a = u->a;
    size_t n = u->hi - u->lo;
    int rot = u->st->rot;
    for (int p = 0; p < 2; p++) {
        uint64_t K = K_of(u, p, u->c.j->worker);
        u->c.pass = p;
        WBEG(u, u->lo, u->hi);
        UP(u->c.j, i, u->lo, u->hi) { a[i] = rnd_v(K, i, rot); COVW(a + i, 1); }
        WEND(u, u->lo, u->hi);
        pre_read(u, a + u->lo, n); WBEG(u, u->lo, u->hi);
        UP(u->c.j, i, u->lo, u->hi) { uint64_t x = rnd_v(K, i, rot); chk(&u->c, a + i, x, F); a[i] = ~x; }
        WEND(u, u->lo, u->hi);
        pre_read(u, a + u->lo, n);
        UP(u->c.j, i, u->lo, u->hi) chk(&u->c, a + i, ~rnd_v(K, i, rot), F);
    }
}

/* ---- the move tests: fill a half from the generator, copy it mirrored (shifted by k) into the other half */

/* both work on t in [t0, cnt): the caller passes one block at a time */
static void fill_plain(uint64_t *x, size_t t0, size_t cnt, uint64_t K)
{
    for (size_t t = t0; t < cnt; t++) { x[t] = gen(K, t); COVW(x + t, 1); }
}
/* dst for src[t] is dhi - t */
static void rcopy_plain(uint64_t *dhi, const uint64_t *s, size_t t0, size_t cnt)
{
    for (size_t t = t0; t < cnt; t++) { dhi[-(ptrdiff_t)t] = s[t]; COVW(dhi - t, 1); }
}

#if defined(__x86_64__)
__attribute__((target("avx512f"))) static size_t fill_512(uint64_t *x, size_t t, size_t cnt, uint64_t K)
{
    for (; t + 8 <= cnt; t += 8)
        _mm512_stream_si512((__m512i *)(void *)(x + t), _mm512_set_epi64((long long)gen(K, t + 7), (long long)gen(K, t + 6),
            (long long)gen(K, t + 5), (long long)gen(K, t + 4), (long long)gen(K, t + 3), (long long)gen(K, t + 2),
            (long long)gen(K, t + 1), (long long)gen(K, t)));
    return t;
}
__attribute__((target("avx2"))) static size_t fill_256(uint64_t *x, size_t t, size_t cnt, uint64_t K)
{
    for (; t + 4 <= cnt; t += 4)
        _mm256_stream_si256((__m256i *)(void *)(x + t), _mm256_set_epi64x((long long)gen(K, t + 3), (long long)gen(K, t + 2),
            (long long)gen(K, t + 1), (long long)gen(K, t)));
    return t;
}
static size_t fill_128(uint64_t *x, size_t t, size_t cnt, uint64_t K)
{
    for (; t + 2 <= cnt; t += 2)
        _mm_stream_si128((__m128i *)(void *)(x + t), _mm_set_epi64x((long long)gen(K, t + 1), (long long)gen(K, t)));
    return t;
}
/* reversed vector copies: lanes reversed, stored at dhi - t - (V - 1) (aligned by the caller) */
__attribute__((target("avx512f"))) static size_t rc_512(uint64_t *dhi, const uint64_t *s, size_t t, size_t cnt)
{
    const __m512i rv = _mm512_set_epi64(0, 1, 2, 3, 4, 5, 6, 7);
    for (; t + 8 <= cnt; t += 8)
        _mm512_stream_si512((__m512i *)(void *)(dhi - t - 7), _mm512_permutexvar_epi64(rv, _mm512_loadu_si512((const void *)(s + t))));
    return t;
}
__attribute__((target("avx2"))) static size_t rc_256(uint64_t *dhi, const uint64_t *s, size_t t, size_t cnt)
{
    for (; t + 4 <= cnt; t += 4)
        _mm256_stream_si256((__m256i *)(void *)(dhi - t - 3),
                            _mm256_permute4x64_epi64(_mm256_loadu_si256((const __m256i *)(const void *)(s + t)), 0x1B));
    return t;
}
static size_t rc_128(uint64_t *dhi, const uint64_t *s, size_t t, size_t cnt)
{
    for (; t + 2 <= cnt; t += 2)
        _mm_stream_si128((__m128i *)(void *)(dhi - t - 1), _mm_shuffle_epi32(_mm_loadu_si128((const __m128i *)(const void *)(s + t)), 0x4E));
    return t;
}
static size_t vlen(int isa) { return isa == CM_ISA_AVX512 ? 8 : isa == CM_ISA_AVX2 ? 4 : 2; }

/* the non-temporal fill: scalar (MOVNTI) until the store address is vector-aligned, whole vectors, a scalar tail */
static void fill_wide(uint64_t *x, size_t t0b, size_t cnt, uint64_t K, int isa)
{
    size_t V = vlen(isa), t = t0b;
    while (t < cnt && ((uintptr_t)(x + t) & (V * 8 - 1))) { st_nt(x + t, gen(K, t)); COVW(x + t, 1); t++; }
    size_t t0 = t;
    t = isa == CM_ISA_AVX512 ? fill_512(x, t, cnt, K) : isa == CM_ISA_AVX2 ? fill_256(x, t, cnt, K) : fill_128(x, t, cnt, K);
    COVW(x + t0, t - t0);
    for (; t < cnt; t++) { st_nt(x + t, gen(K, t)); COVW(x + t, 1); }
}
static void rcopy_wide(uint64_t *dhi, const uint64_t *s, size_t t0b, size_t cnt, int isa)
{
    size_t V = vlen(isa), t = t0b;
    while (t < cnt) {
        if (t + V <= cnt && !(((uintptr_t)(dhi - t) - 8 * (V - 1)) & (V * 8 - 1))) break;
        st_nt(dhi - t, s[t]); COVW(dhi - t, 1); t++;
    }
    size_t t0 = t;
    t = isa == CM_ISA_AVX512 ? rc_512(dhi, s, t, cnt) : isa == CM_ISA_AVX2 ? rc_256(dhi, s, t, cnt) : rc_128(dhi, s, t, cnt);
    if (t > t0) COVW(dhi - (t - 1), t - t0);
    for (; t < cnt; t++) { st_nt(dhi - t, s[t]); COVW(dhi - t, 1); }
}
#else
static void fill_wide(uint64_t *x, size_t t0, size_t cnt, uint64_t K, int isa) { (void)isa; fill_plain(x, t0, cnt, K); }
static void rcopy_wide(uint64_t *dhi, const uint64_t *s, size_t t0, size_t cnt, int isa) { (void)isa; rcopy_plain(dhi, s, t0, cnt); }
#endif

FINL void move_(unit_t *u, int wide, const int F)
{
    uint64_t *a = u->a;
    size_t n = u->hi - u->lo, h = n / 2, k = 0;
    unsigned long long sk = u->st->shift_k > 0 ? (unsigned long long)u->st->shift_k : 0;
    if (h >= 8) k = (size_t)(sk % (h / 8)) * 8;          /* k in 64-byte lines, mod the half's lines */
    else if (h > 0) k = (size_t)(sk % h);                 /* a half shorter than one line: mod its words */
    uint64_t *A = a + u->lo, *B = a + u->lo + h, *L = (n & 1) ? a + u->lo + 2 * h : NULL;
    size_t lw = u->lo + 2 * h;                            /* the leftover word's index */
    if (wide) u->nt = 1;
    for (int c = 0; c < 8; c++) {
        uint64_t K = K_of(u, c, u->c.j->worker);
        uint64_t *X = (c & 1) ? B : A, *Y = (c & 1) ? A : B;
        size_t xl = (size_t)(X - a), yl = (size_t)(Y - a);   /* the halves' first word indices: the hooks' ranges */
        u->c.pass = c;
        WBEG(u, xl, xl + h); if (c == 0 && L) WBEG(u, lw, lw + 1);   /* write phase: the fill of X (copy 0: and L) */
        for (size_t b = 0, e; b < h; b = e) {              /* in blocks: the heartbeat between them */
            e = blk_end(b, h);
            if (wide) fill_wide(X, b, e, K, u->isa); else fill_plain(X, b, e, K);
            BEAT_IF(u->c.j, e < h);
        }
        if (c == 0 && L) { if (wide) st_nt(L, gen(K, 2 * h)); else *L = gen(K, 2 * h); COVW(L, 1); }
        if (wide) nt_fence();
        WEND(u, xl, xl + h); if (c == 0 && L) WEND(u, lw, lw + 1);
        WBEG(u, yl, yl + h);                              /* write phase: the copy into Y */
        if (h) {                                          /* Y[(h - 1 - j + k) % h] = X[j]: two mirrored runs */
            for (size_t b = 0, e; b < k; b = e) {
                e = blk_end(b, k);
                if (wide) rcopy_wide(Y + k - 1, X, b, e, u->isa); else rcopy_plain(Y + k - 1, X, b, e);
                BEAT_IF(u->c.j, e < k);
            }
            for (size_t b = 0, e; b < h - k; b = e) {
                e = blk_end(b, h - k);
                if (wide) rcopy_wide(Y + h - 1, X + k, b, e, u->isa); else rcopy_plain(Y + h - 1, X + k, b, e);
                BEAT_IF(u->c.j, e < h - k);
            }
        }
        if (wide) nt_fence();                             /* the non-temporal copy is visible before a hook touches Y */
        WEND(u, yl, yl + h);
        if (wide) CBAR(); else pre_read(u, Y, h);
        BVER(u, a, yl, yl + h);
        /* verified in the order the copy wrote: run 1 (Y[k-1] down to Y[0]), then run 2 (Y[h-1] down to Y[k]), so the
         * oldest lines come first and no reversal reads freshly cached ones */
        UP(u->c.j, t, 0, k) chk(&u->c, Y + (k - 1 - t), gen(K, t), F);
        UP(u->c.j, t, 0, h - k) chk(&u->c, Y + (h - 1 - t), gen(K, k + t), F);
        if (c == 0 && L) { if (!wide) pre_read(u, L, 1); chk(&u->c, L, gen(K, 2 * h), F); }
    }
}

/* scatter: x(t+1) = (a x(t) + c) mod M, a % 4 == 1, c odd: full period, every index of [0, M) once; >= n skipped */
FINL void scatter_(unit_t *u, const int F)
{
    uint64_t *a = u->a;
    size_t n = u->hi - u->lo;
    if (!n) return;
    uint64_t M = 1;
    while (M < n) M <<= 1;
    uint64_t mask = M - 1;
    for (int p = 0; p < 2; p++) {
        uint64_t K = K_of(u, p, u->c.j->worker), K2 = mix(K ^ 2);
        uint64_t ma = (mix(K) << 2) | 1, mc = mix(K ^ 1) | 1, x = 0;
        u->c.pass = p;
        WBEG(u, u->lo, u->hi);
        UP(u->c.j, t, 0, (size_t)M) {
            x = (ma * x + mc) & mask;
            if (x < n) { size_t i = u->lo + (size_t)x; a[i] = gen(K, i); COVW(a + i, 1); }
        }
        WEND(u, u->lo, u->hi);
        pre_read(u, a + u->lo, n);
        ma = (mix(K2) << 2) | 1; mc = mix(K2 ^ 1) | 1; x = 0;
        UP(u->c.j, t, 0, (size_t)M) {
            x = (ma * x + mc) & mask;
            if (x < n) { size_t i = u->lo + (size_t)x; chk(&u->c, a + i, gen(K, i), F); }
        }
    }
}

FINL void stride_(unit_t *u, const int F)
{
    uint64_t *a = u->a, K = K_of(u, 0, u->c.j->worker);
    size_t n = u->hi - u->lo, nl = (n + 7) / 8;
    WBEG(u, u->lo, u->hi);
    UP(u->c.j, i, u->lo, u->hi) { a[i] = gen(K, i); COVW(a + i, 1); }
    WEND(u, u->lo, u->hi);
    int s0 = u->st->stride_s > 0 ? u->st->stride_s : 0;
    for (int si = 0; si < 4; si++) {
        int s = s0 + 2 * si;
        if (s > 30) s = 30;
        size_t S = (size_t)1 << s, starts = S < nl ? S : nl;
        uint64_t inv = (si & 1) ? ~0ULL : 0;            /* even strides find gen and leave ~gen; odd ones the reverse */
        u->c.pass = si;
        pre_read(u, a + u->lo, n); WBEG(u, u->lo, u->hi);
        size_t lines = 0;                                /* the heartbeat: every BLK / 8 lines visited */
        for (size_t off = 0; off < starts; off++)
            for (size_t l = off; l < nl; ) {
                size_t w0 = u->lo + l * 8, w1 = w0 + 8 < u->hi ? w0 + 8 : u->hi;
                for (size_t i = w0; i < w1; i++) { uint64_t e = gen(K, i) ^ inv; chk(&u->c, a + i, e, F); a[i] = ~e; }
                if (++lines == BLK / 8) { lines = 0; blk_beat(u->c.j); }
                if (nl - l <= S) break;
                l += S;
            }
        WEND(u, u->lo, u->hi);
    }
}

/* the twins: k_x is the normal kernel (F = 0), k_x_f the faulted one (F = 1) */
#define TWINS(x) static void k_##x(unit_t *u) { x##_(u, 0); } static void k_##x##_f(unit_t *u) { x##_(u, 1); }
TWINS(own) TWINS(walking) TWINS(pattern) TWINS(march) TWINS(moving_inv) TWINS(random) TWINS(random_inv) TWINS(scatter)
TWINS(stride)
static void k_move(unit_t *u, int wide) { move_(u, wide, 0); }
static void k_move_f(unit_t *u, int wide) { move_(u, wide, 1); }

/* fade: the whole area, two holds. The area is always flushed before a hold: the data has to sit in DRAM, not in a
 * cache, while the controller only refreshes. */
static int k_fade(const mtest_job *j, mtest_jobres *r, ctx_t *c)
{
    const mtest_step *st = j->st;
    uint64_t *a = j->area, P = st->have_pattern ? st->pattern : 0x5555555555555555ULL;
    for (int h = 0; h < 2; h++) {
        if (j->stop && __atomic_load_n(j->stop, __ATOMIC_ACQUIRE)) return MTJ_STOPPED;
        uint64_t v = h ? ~P : P;
        c->pass = h;
        if (c->f) mf_pre_write(c->f, j->worker, a, 0, j->words);
        UP(j, i, 0, j->words) { a[i] = v; COVW(a + i, 1); }
        CBAR();
        if (c->f) mf_post_write(c->f, j->worker, a, 0, j->words);
        flush_range(a, j->words); r->flushes++;
        CBAR();
        if (j->hold_fn && j->hold_fn(j->u, j->hold_s)) return MTJ_STOPPED;
        if (c->f) {                                      /* retention; this hold's readflip words */
            mf_in_hold(c->f, j->worker, a, j->words, j->hold_s);
            c->nrf = mf_read_words(c->f, j->worker, 0, j->words, c->rf, MF_MAX);
        }
        CBAR();
        if (c->nrf) UP(j, i, 0, j->words) chk(c, a + i, v, 1);
        else UP(j, i, 0, j->words) chk(c, a + i, v, 0);
        r->units_done++;
        if (j->on_chunk) j->on_chunk(j->u, r->units_done);
    }
    return MTJ_DONE;
}

/* ---------------------------------------------------------------- the job */

/* cross-check: the barrier's serial thread latches the stop flag between two waits, every worker reads the latch after
 * the second one, so the whole group leaves at the same unit. One cross-check group per process at a time. */
static int xstop_latch, xgate_latch;
int mtest_cross_boundary(const mtest_job *j)
{
    if (!j || !j->barrier) return j && j->stop ? __atomic_load_n(j->stop, __ATOMIC_ACQUIRE) : 0;
    if (bwait(j->barrier) == PTHREAD_BARRIER_SERIAL_THREAD) {
        __atomic_store_n(&xstop_latch, j->stop ? __atomic_load_n(j->stop, __ATOMIC_ACQUIRE) : 0, __ATOMIC_RELEASE);
        __atomic_store_n(&xgate_latch, j->gate ? __atomic_load_n(j->gate, __ATOMIC_ACQUIRE) : 0, __ATOMIC_RELEASE);
    }
    bwait(j->barrier);
    int stop = __atomic_load_n(&xstop_latch, __ATOMIC_ACQUIRE);
    /* the gate, decided once for the whole group: nobody can be a unit ahead waiting at a barrier for a parked worker */
    if (!stop && __atomic_load_n(&xgate_latch, __ATOMIC_ACQUIRE) && j->on_gate) j->on_gate(j->u);
    return stop;
}

/* The barrier rule: a worker out of the job keeps arriving. waits_done = the waits its job made (0 for a worker that
 * never started one). A unit is 2 boundary waits (the latch is stored between them) and 8 pass waits. */
void mtest_cross_standin(const mtest_job *j, unsigned long long waits_done)
{
    if (!j || !j->barrier) return;
    unsigned long long unit = waits_done / XW_UNIT, k = waits_done % XW_UNIT;
    if (k == 1) {                                   /* between the two boundary waits: finish it, then read the latch */
        bwait(j->barrier);
        if (__atomic_load_n(&xstop_latch, __ATOMIC_ACQUIRE)) return;
        k = 2;
    }
    if (k >= 2) {                                   /* inside a unit: the rest of its pass waits */
        for (; k < XW_UNIT; k++) bwait(j->barrier);
        unit++;
    }
    for (; unit < j->units; unit++) {
        if (mtest_cross_boundary(j)) return;        /* the group stops here: so does the stand-in */
        for (int w = 2; w < XW_UNIT; w++) bwait(j->barrier);
    }
}

int mtest_algo_run(const mtest_job *j, mtest_jobres *r)
{
    if (!r) return MTJ_DONE;
    memset(r, 0, sizeof *r);
    r->status = MTJ_DONE;
    if (!j || !j->st || j->st->test < 0 || j->st->test >= MT_NTESTS) return MTJ_DONE;
    const mtest_step *st = j->st;
    ctx_t c; memset(&c, 0, sizeof c);
    c.j = j; c.r = r; c.test = st->test; c.owner = j->worker; c.base = j->area; c.f = j->faults;
    if (c.f) mf_begin_step(c.f, j->worker);
    if (st->test == MT_FADE) {
        if (j->area && j->words) r->status = k_fade(j, r, &c);
    } else if (j->area && j->words) {
        size_t words = j->words, cw = j->chunk_words && j->chunk_words < words ? j->chunk_words : words;
        size_t nch = (words + cw - 1) / cw;
        int best = isa_best(), isa = j->isa > CM_ISA_AUTO && j->isa <= best ? j->isa : best;   /* never above the CPU */
#ifdef MTEST_COUNTERS
        if (st->test == MT_WIDE_MOVE) __atomic_store_n(&mtest_cnt.isa_used, isa, __ATOMIC_RELAXED);
#endif
        int cross = st->test == MT_RANDOM && st->cross && j->barrier;
        int peer_ok = cross && j->peer && j->peer_words == words && j->nworkers > 1;
        for (unsigned long long un = 0; un < j->units; un++) {
            int stop = cross ? mtest_cross_boundary(j) : j->stop ? __atomic_load_n(j->stop, __ATOMIC_ACQUIRE) : 0;
            if (stop) { r->status = MTJ_STOPPED; break; }
            unit_t u; memset(&u, 0, sizeof u);
            u.c = c; u.st = st; u.a = j->area; u.rep = un / nch;
            u.lo = (size_t)(un % nch) * cw; u.hi = u.lo + cw < words ? u.lo + cw : words;
            u.fl = j->flush && st->test != MT_WIDE_MOVE; u.isa = isa; u.cross = cross;
            u.vbase = j->area; u.vowner = j->worker;
            if (peer_ok) {                   /* worker w's area is verified by worker (w+1) % n: this one checks w-1's */
                u.vbase = j->peer; u.c.base = j->peer;
                u.vowner = j->peer_owner > 0 ? j->peer_owner - 1 : (j->worker + j->nworkers - 1) % j->nworkers;
                u.c.owner = u.vowner;
            }
            /* a chunk boundary: the readflip words of the chunk about to be verified pick the faulted twin */
            if (c.f) u.c.nrf = mf_read_words(c.f, u.vowner, u.lo, u.hi, u.c.rf, MF_MAX);
            if (!u.c.nrf) switch (st->test) {
            case MT_OWN_ADDRESS: k_own(&u); break;
            case MT_WALKING: k_walking(&u); break;
            case MT_PATTERN: k_pattern(&u); break;
            case MT_MARCH: k_march(&u); break;
            case MT_MOVING_INV: k_moving_inv(&u); break;
            case MT_RANDOM: k_random(&u); break;
            case MT_RANDOM_INV: k_random_inv(&u); break;
            case MT_BLOCK_MOVE: k_move(&u, 0); break;
            case MT_WIDE_MOVE: k_move(&u, 1); break;
            case MT_SCATTER: k_scatter(&u); break;
            case MT_STRIDE: k_stride(&u); break;
            default: break;
            } else switch (st->test) {
            case MT_OWN_ADDRESS: k_own_f(&u); break;
            case MT_WALKING: k_walking_f(&u); break;
            case MT_PATTERN: k_pattern_f(&u); break;
            case MT_MARCH: k_march_f(&u); break;
            case MT_MOVING_INV: k_moving_inv_f(&u); break;
            case MT_RANDOM: k_random_f(&u); break;
            case MT_RANDOM_INV: k_random_inv_f(&u); break;
            case MT_BLOCK_MOVE: k_move_f(&u, 0); break;
            case MT_WIDE_MOVE: k_move_f(&u, 1); break;
            case MT_SCATTER: k_scatter_f(&u); break;
            case MT_STRIDE: k_stride_f(&u); break;
            default: break;
            }
            if (u.flushed) r->flushes++;
            if (u.nt) r->nt_chunks++;
            r->units_done++;
            if (j->on_chunk) j->on_chunk(j->u, r->units_done);
        }
    }
#ifdef MTEST_COUNTERS
    __atomic_fetch_add(&mtest_cnt.reads, tl_reads, __ATOMIC_RELAXED); tl_reads = 0;
#endif
    return r->status;
}

/* ---------------------------------------------------------------- the area allocator */

#define AREA_ALIGN ((size_t)2 << 20)
#define AREA_PAGE ((size_t)4096)
static uint64_t *area_fail(char *why, size_t n, const char *what, int err)
{
    if (why && n) snprintf(why, n, "%s%s%s", what, err ? ": " : "", err ? strerror(err) : "");
    return NULL;
}
uint64_t *mtest_area_alloc(size_t bytes, int huge, int memfd_alias, long pa, long pb, char *why, size_t n)
{
    if (why && n) why[0] = 0;
    if (!bytes) return area_fail(why, n, "no memory asked for", 0);
    size_t len = (bytes + AREA_PAGE - 1) / AREA_PAGE * AREA_PAGE;
    if (len < bytes || len > (size_t)-1 - AREA_ALIGN) return area_fail(why, n, "area too large", 0);
    if (memfd_alias) {
        const char *tst = getenv("SRS_TESTING");
        if (!tst || strcmp(tst, "1")) return area_fail(why, n, "the alias fault runs only in test mode", 0);
        size_t pages = len / AREA_PAGE;
        if (sysconf(_SC_PAGESIZE) != (long)AREA_PAGE) return area_fail(why, n, "the alias fault needs 4 KiB pages", 0);
        if (pa < 0 || pb < 0 || pa == pb || (unsigned long)pa >= pages || (unsigned long)pb >= pages)
            return area_fail(why, n, "alias pages must differ and lie in the area", 0);
    }
    /* 2 MiB aligned: map 2 MiB more, then give back the head and the tail */
    void *r = mmap(NULL, len + AREA_ALIGN, memfd_alias ? PROT_NONE : PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | (memfd_alias ? MAP_NORESERVE : 0), -1, 0);
    if (r == MAP_FAILED) return area_fail(why, n, "mmap", errno);
    uintptr_t b = ((uintptr_t)r + AREA_ALIGN - 1) & ~(uintptr_t)(AREA_ALIGN - 1);
    size_t head = b - (uintptr_t)r, tail = AREA_ALIGN - head;
    if (head) munmap(r, head);
    if (tail) munmap((void *)(b + len), tail);
    uint64_t *a = (uint64_t *)b;
#if defined(__linux__)
    if (memfd_alias) {                       /* test runs only: one memfd, page pb mapped onto page pa's file offset */
        int fd = memfd_create("srs-memtest-alias", MFD_CLOEXEC), err = 0;
        if (fd < 0) err = errno;
        else if (ftruncate(fd, (off_t)len)) err = errno;
        else if (mmap(a, len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0) == MAP_FAILED) err = errno;
        else if (mmap((char *)a + (size_t)pb * AREA_PAGE, AREA_PAGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd,
                      (off_t)((size_t)pa * AREA_PAGE)) == MAP_FAILED) err = errno;
        if (fd >= 0) close(fd);              /* the mappings keep the file */
        if (fd < 0 || err) { munmap(a, len); return area_fail(why, n, "memfd", err); }
    }
#else
    if (memfd_alias) { munmap(a, len); return area_fail(why, n, "the alias fault needs Linux", 0); }
#endif
    if (huge) (void)madvise(a, len, MADV_HUGEPAGE);   /* transparent huge pages where the kernel allows them */
    return a;
}
void mtest_area_free(uint64_t *a, size_t bytes)
{
    if (a && bytes) munmap(a, (bytes + AREA_PAGE - 1) / AREA_PAGE * AREA_PAGE);
}
