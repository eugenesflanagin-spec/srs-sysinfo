/* tests/memtest_algo_unit.c - Memory Test (SRS 4.0, chain B Task 3): the generator, the 12 tests, the DRAM-not-cache
 * rule, the base rounds, units and the estimate. Every kernel runs on small in-process buffers (the largest is 2 x 32 MiB);
 * nothing here is a real memory test. Built with -DMTEST_COUNTERS (read / coverage / ISA counters in memtest_algo.c).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "memtest_algo.h"
#include "memtest_profile.h"
#include "bench_cachemem.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { checks++; unsigned long long a_ = (unsigned long long)(a), b_ = (unsigned long long)(b); \
    if (a_ != b_) { fails++; printf("FAIL %s:%d: %s = %llu (0x%llX), want %llu (0x%llX)\n", __FILE__, __LINE__, #a, a_, a_, b_, b_); } } while (0)
#define CHECK_HAS(h, n) do { checks++; if (!strstr((h), (n))) { fails++; \
    printf("FAIL %s:%d: \"%s\" lacks \"%s\"\n", __FILE__, __LINE__, (h), (n)); } } while (0)

#define MIB (1024u * 1024u)
#define SEED 0x1E5F0000ABCDULL

/* An independent fmix64 (MurmurHash3's finaliser written out from its published constants), so the generator's known
 * answers are not checked against the code under test. */
static uint64_t ofmix(uint64_t k)
{
    const uint64_t c1 = 0xff51afd7ed558ccdULL, c2 = 0xc4ceb9fe1a85ec53ULL;
    k = (k ^ (k >> 33)) * c1;
    k = (k ^ (k >> 33)) * c2;
    return k ^ (k >> 33);
}
static uint64_t okey(uint64_t seed, int step, int seq, int cycle, int rep, int pass, int worker)
{
    uint64_t k = ofmix(seed ^ 0x5352534D54455354ULL);
    k = ofmix(k ^ (uint32_t)step); k = ofmix(k ^ (uint32_t)seq); k = ofmix(k ^ (uint32_t)cycle);
    k = ofmix(k ^ (uint32_t)rep); k = ofmix(k ^ (uint32_t)pass);
    return ofmix(k ^ (uint32_t)worker);
}
static uint64_t ogen(uint64_t key, uint64_t idx) { return ofmix(key ^ (idx * 0x9E3779B97F4A7C15ULL)); }
static uint64_t orotl(uint64_t v, int r) { r &= 63; return r ? (v << r) | (v >> (64 - r)) : v; }

static uint64_t *aalloc(size_t words)
{
    size_t b = (words * 8 + 63) / 64 * 64; if (!b) b = 64;
    uint64_t *p = aligned_alloc(64, b);
    if (p) memset(p, 0, b);
    return p;
}
static mtest_step mkstep(int test)
{
    mtest_step s; memset(&s, 0, sizeof s);
    s.num = 1; s.test = test; s.enabled = 1; s.time_pct = 100; s.isa = CM_ISA_AUTO; s.rounds = 4; s.stride_s = 3;
    s.wait_s = 60; s.seed = SEED;
    return s;
}
static mtest_job mkjob(const mtest_step *st, uint64_t *a, size_t words)
{
    mtest_job j; memset(&j, 0, sizeof j);
    j.st = st; j.step = 1; j.seq = 0; j.cycle = 0; j.worker = 0; j.cpu = 0; j.nworkers = 1;
    j.area = a; j.words = words; j.units = 1; j.chunk_words = words; j.flush = 0;
    j.isa = mtest_resolve_isa(CM_ISA_AUTO, NULL, 0);
    return j;
}
static mtest_jobres run(const mtest_job *j)
{
    mtest_jobres r; memset(&r, 0xA5, sizeof r);
    int s = mtest_algo_run(j, &r);
    CHECK(s == r.status);
    return r;
}
static const char *tname(int t) { return t >= 0 && t < MT_NTESTS ? mtest_test_id[t] : "?"; }

/* ---------------------------------------------------------------- the generator */

static void t_gen_kat(void)
{
    /* the literals were computed once from ofmix above (a separate program) and are pinned here */
    CHECK_EQ(mtest_mix64(0), 0x0000000000000000ULL);
    CHECK_EQ(mtest_mix64(1), 0xB456BCFC34C2CB2CULL);
    /* key order: seed, step, seq (sequence position), cycle, rep (repetition), pass, worker */
    uint64_t k = mtest_key(SEED, 1, 0, 0, 0, 0, 0);
    CHECK_EQ(k, 0xB30612AAAF347DDAULL);
    CHECK_EQ(mtest_gen(k, 0), 0x9EBB970D50F0E2D2ULL);
    CHECK_EQ(mtest_gen(k, 1), 0x4A71FB3E86B0372BULL);
    CHECK_EQ(mtest_gen(k, 2), 0xD3B9665FF44D806BULL);
    CHECK_EQ(mtest_gen(k, 3), 0xFEB47D214F26E27DULL);
    CHECK_EQ(mtest_key(SEED, 1, 2, 0, 3, 0, 0), 0xCF242A617CF9BE34ULL);
    /* and the same values from the independent copy */
    CHECK_EQ(ofmix(1), mtest_mix64(1));
    CHECK_EQ(okey(SEED, 1, 0, 0, 0, 0, 0), k);
    for (uint64_t i = 0; i < 4; i++) CHECK_EQ(ogen(k, i), mtest_gen(k, i));
    /* the nesting keeps fields apart, and every field changes the key */
    CHECK(mtest_key(SEED, 1, 0, 0, 0, 0, 0) != mtest_key(SEED, 0, 0, 1, 0, 0, 0));
    CHECK(mtest_key(SEED, 0, 0, 0, 0, 0, 1) != mtest_key(SEED, 0, 0, 0, 0, 1, 0));
    CHECK(mtest_key(SEED, 0, 1, 0, 0, 0, 0) != mtest_key(SEED, 0, 0, 0, 0, 0, 0));      /* seq */
    CHECK(mtest_key(SEED, 0, 0, 0, 1, 0, 0) != mtest_key(SEED, 0, 0, 0, 0, 0, 0));      /* rep */
}

/* ---------------------------------------------------------------- multi-worker runs (threads) */

typedef struct { mtest_job j; mtest_jobres r; int stop_after; int *stop; } wk_t;
static void stop_cb(void *u, unsigned long long done)
{
    wk_t *w = u;
    if (w->stop_after && done == (unsigned long long)w->stop_after) __atomic_store_n(w->stop, 1, __ATOMIC_RELEASE);
}
static void *wk_main(void *arg) { wk_t *w = arg; mtest_algo_run(&w->j, &w->r); return NULL; }

/* n workers of one step over areas[] (words each), each its own thread; cross: worker w's area is verified by worker
 * (w+1) % n, so worker i gets area (i-1+n) % n as its peer (as the engine wires it) */
static void run_workers(const mtest_step *st, uint64_t **areas, int n, size_t words, unsigned long long units, size_t cw,
                        int cross, wk_t *w, int *stop)
{
    pthread_barrier_t bar; pthread_t th[8];
    if (n > 8) return;
    if (cross) pthread_barrier_init(&bar, NULL, (unsigned)n);
    for (int i = 0; i < n; i++) {
        w[i].j = mkjob(st, areas[i], words);
        w[i].j.worker = i; w[i].j.cpu = i; w[i].j.nworkers = n; w[i].j.units = units; w[i].j.chunk_words = cw;
        w[i].j.stop = stop; w[i].stop = stop;
        if (w[i].stop_after) { w[i].j.on_chunk = stop_cb; w[i].j.u = &w[i]; }
        if (cross) { w[i].j.peer = areas[(i + n - 1) % n]; w[i].j.peer_words = words; w[i].j.barrier = &bar; }
        pthread_create(&th[i], NULL, wk_main, &w[i]);
    }
    for (int i = 0; i < n; i++) pthread_join(th[i], NULL);
    if (cross) pthread_barrier_destroy(&bar);
}

static void t_algo_clean_all(void)
{
    size_t words = 32 * MIB / 8;
    uint64_t *a[2] = { aalloc(words), aalloc(words) };
    int stop = 0;
    for (int t = 0; t < MT_NTESTS; t++) {
        mtest_step st = mkstep(t); wk_t w[2]; memset(w, 0, sizeof w);
        run_workers(&st, a, 2, words, 1, words, 0, w, &stop);
        for (int i = 0; i < 2; i++) {
            if (w[i].r.errors || w[i].r.status != MTJ_DONE) printf("  %s worker %d: %llu errors, status %d\n", tname(t), i, w[i].r.errors, w[i].r.status);
            CHECK(w[i].r.errors == 0); CHECK(w[i].r.status == MTJ_DONE);
            CHECK(w[i].r.units_done == (t == MT_FADE ? 2u : 1u));
        }
    }
    /* random with the cross-check: two threads in lockstep, each verifying the other's area */
    mtest_step st = mkstep(MT_RANDOM); st.cross = 1; wk_t w[3]; memset(w, 0, sizeof w);
    run_workers(&st, a, 2, words, 2, words / 2, 1, w, &stop);
    for (int i = 0; i < 2; i++) { CHECK(w[i].r.errors == 0); CHECK(w[i].r.status == MTJ_DONE); CHECK(w[i].r.units_done == 2); }
    free(a[0]); free(a[1]);
    /* three workers: the direction matters (worker w's area is verified by worker w+1), 4 MiB each */
    size_t w3 = 4 * MIB / 8;
    uint64_t *b[3] = { aalloc(w3), aalloc(w3), aalloc(w3) };
    memset(w, 0, sizeof w);
    run_workers(&st, b, 3, w3, 4, w3 / 2, 1, w, &stop);
    for (int i = 0; i < 3; i++) {
        if (w[i].r.errors) printf("  cross, 3 workers: worker %d %llu errors\n", i, w[i].r.errors);
        CHECK(w[i].r.errors == 0); CHECK(w[i].r.status == MTJ_DONE); CHECK(w[i].r.units_done == 4);
    }
    free(b[0]); free(b[1]); free(b[2]);
}

/* the cross-check verifies the peer's area with the peer's data: alone at a 1-thread barrier, worker 0 of 3 finds a zeroed
 * peer wrong everywhere, and every record names worker 2 (the area's owner: worker 2's area is verified by worker 0) */
static int xerr_owner = -1; static unsigned long long xerr_n;
static void xerr_cb(void *u, const mtest_err *e) { (void)u; xerr_owner = e->worker; xerr_n++; }
static void t_algo_cross_peer(void)
{
    size_t words = 4096; uint64_t *a = aalloc(words), *peer = aalloc(words);
    pthread_barrier_t bar; pthread_barrier_init(&bar, NULL, 1);
    mtest_step st = mkstep(MT_RANDOM); st.cross = 1;
    mtest_job j = mkjob(&st, a, words); j.nworkers = 3; j.barrier = &bar; j.peer = peer; j.peer_words = words; j.on_error = xerr_cb;
    xerr_n = 0;
    mtest_jobres r = run(&j);
    CHECK_EQ(r.errors, 4 * words);                 /* 4 passes; the write-back repairs, the next pass's data differs */
    CHECK(xerr_owner == 2); CHECK(xerr_n == r.errors);
    j.peer = NULL; xerr_n = 0;                     /* no peer: the worker verifies its own area */
    r = run(&j);
    CHECK(r.errors == 0);
    pthread_barrier_destroy(&bar); free(a); free(peer);
}

/* ---------------------------------------------------------------- known answers */

/* mtest_area_sum after one repetition on 1 MiB, seed SEED, step 1, seq 0, cycle 0, repetition 0, worker 0, chunk = area.
 * Computed once from this implementation and pinned (re-pinned in fix round 1: the key gained seq and rep): a silent
 * change to any test's data shows here. */
static const uint64_t kat_sum[MT_NTESTS] = {
    0xD4C427BD03A97783ULL, /* own-address */
    0x356761816622C383ULL, /* walking */
    0x5C340A0E311D0383ULL, /* pattern: ends on ~0x5555... = 0xAAAA... */
    0x3965BF7A845D0383ULL, /* march */
    0x3C49BF94A93D0383ULL, /* moving-inv */
    0x78EB8E18601B5A2DULL, /* random */
    0x711A46BA52C140CEULL, /* random-inv */
    0xB23712742008555BULL, /* block-move */
    0xB23712742008555BULL, /* wide-move: the same data as block-move, written by the vector kernels */
    0x869E8AC34723FDB6ULL, /* scatter */
    0xAF30643C0FBDDEA9ULL, /* stride */
    0x5C340A0E311D0383ULL, /* fade: ends on ~0x5555..., as pattern */
};
static int print_kat;
static void t_algo_kat_sums(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    for (int t = 0; t < MT_NTESTS; t++) {
        memset(a, 0, words * 8);
        mtest_step st = mkstep(t);
        mtest_job j = mkjob(&st, a, words);
        mtest_jobres r = run(&j);
        CHECK(r.errors == 0);
        uint64_t s = mtest_area_sum(a, words);
        if (print_kat) printf("    0x%016llXULL, /* %s */\n", (unsigned long long)s, tname(t));
        if (s != kat_sum[t]) printf("  %s: sum 0x%016llX\n", tname(t), (unsigned long long)s);
        CHECK(s == kat_sum[t]);
    }
    /* wide-move at every vector width this CPU has leaves exactly block-move's data (k = 0 and k = 3 lines) */
    int best = mtest_resolve_isa(CM_ISA_AUTO, NULL, 0);
    for (long k = 0; k <= 3; k += 3) {
        mtest_step bm = mkstep(MT_BLOCK_MOVE); bm.shift_k = k;
        memset(a, 0, words * 8); mtest_job j = mkjob(&bm, a, words); run(&j);
        uint64_t want = mtest_area_sum(a, words);
        for (int isa = CM_ISA_SSE2; isa <= best; isa++) {
            mtest_step wm = mkstep(MT_WIDE_MOVE); wm.shift_k = k;
            memset(a, 0, words * 8); j = mkjob(&wm, a, words); j.isa = isa;
            mtest_jobres r = run(&j);
            CHECK(r.errors == 0); CHECK(mtest_cnt.isa_used == isa); CHECK_EQ(mtest_area_sum(a, words), want);
        }
    }
    /* the sum itself: FNV-1a 64 over the bytes, little-endian */
    uint64_t one[2] = { 0, 0x0102030405060708ULL };
    uint64_t h = 1469598103934665603ULL;
    for (int w = 0; w < 2; w++) for (int b = 0; b < 8; b++) { h ^= (one[w] >> (8 * b)) & 0xFF; h *= 1099511628211ULL; }
    CHECK_EQ(mtest_area_sum(one, 2), h);
    CHECK_EQ(mtest_area_sum(one, 0), 1469598103934665603ULL);
    free(a);
}

/* ---------------------------------------------------------------- DRAM, not cache */

static void t_algo_flush_rule(void)
{
    CHECK(mtest_flush_needed(1u << 20, 2, 32ULL << 20) == 1);
    CHECK(mtest_flush_needed(64u << 20, 2, 32ULL << 20) == 0);
    CHECK(mtest_flush_needed(16u << 20, 4, 32ULL << 20) == 0);      /* exactly 2 x LLC: not below it */
    CHECK(mtest_flush_needed(16u << 20, 4, (32ULL << 20) + 1) == 1);
    CHECK(mtest_flush_needed(64u << 20, 2, 0) == 1);               /* R3-3: an unknown LLC (0) means flush */
    CHECK(mtest_flush_needed((size_t)-1, 64, 0) == 1);
    size_t words = 4 * MIB / 8, cw = MIB / 8;
    uint64_t *a = aalloc(words);
    mtest_step st = mkstep(MT_RANDOM);
    mtest_job j = mkjob(&st, a, words); j.chunk_words = cw; j.units = 6;
    j.flush = mtest_flush_needed(cw * 8, 1, 32ULL << 20);
    CHECK(j.flush == 1);
    mtest_jobres r = run(&j);
    CHECK(r.errors == 0); CHECK_EQ(r.units_done, 6); CHECK_EQ(r.flushes, r.units_done); CHECK_EQ(r.nt_chunks, 0);
    j.flush = mtest_flush_needed(cw * 8, 1, 16u << 10);
    CHECK(j.flush == 0);
    r = run(&j);
    CHECK(r.errors == 0); CHECK_EQ(r.flushes, 0);
    /* wide-move writes non-temporally in every run, and does not flush */
    mtest_step wm = mkstep(MT_WIDE_MOVE);
    j = mkjob(&wm, a, words); j.chunk_words = cw; j.units = 4; j.flush = 1;
    r = run(&j);
    CHECK(r.errors == 0); CHECK_EQ(r.nt_chunks, 4); CHECK_EQ(r.flushes, 0);
    /* every other test flushes once per unit when the rule says so */
    for (int t = 0; t < MT_NTESTS; t++) {
        if (t == MT_WIDE_MOVE || t == MT_FADE) continue;
        mtest_step s2 = mkstep(t);
        j = mkjob(&s2, a, words); j.chunk_words = cw; j.units = 3; j.flush = 1;
        r = run(&j);
        if (r.flushes != 3) printf("  %s: %llu flushes\n", tname(t), r.flushes);
        CHECK(r.errors == 0); CHECK_EQ(r.flushes, 3);
    }
    free(a);
}

/* ---------------------------------------------------------------- base rounds, units, waits, chunks */

static void t_algo_units(void)
{
    int ru = -1;
    size_t m4 = 4u * 1024 * 1024, m2 = 2u * 1024 * 1024;   /* words */
    CHECK_EQ(mtest_units(MT_RANDOM, 100, 100, m4, m2, &ru), 12); CHECK(ru == 0);
    ru = -1;
    CHECK_EQ(mtest_units(MT_MARCH, 100, 1, m4, m2, &ru), 2); CHECK(ru == 1);
    for (int t = 0; t < MT_NTESTS; t++) {
        if (t == MT_FADE) continue;
        ru = -1;
        CHECK_EQ(mtest_units(t, 2000, 100, m4, m2, &ru), 20ULL * (unsigned)mtest_base_reps(t) * 2); CHECK(ru == 0);
    }
    ru = -1;
    CHECK_EQ(mtest_units(MT_FADE, 100, 100, m4, m2, &ru), 0); CHECK(ru == 0);
    CHECK_EQ(mtest_units(MT_RANDOM, 100, 100, 5, 2, &ru), 18);   /* 3 chunks (the last one short) x R 6 */
    CHECK_EQ(mtest_units(MT_RANDOM, 100, 100, 0, 2, &ru), 0);
    /* a stride step with no Stride= key starts at s0 = 3 */
    const char *txt = "[Profile]\nFormat=srs-memtest-1\nSequence=0\n[Step0]\nTest=stride\n";
    mtest_profile *p = calloc(1, sizeof *p); char why[200];
    CHECK(mtp_parse_srs(txt, strlen(txt), "s.srsmt", p, why, sizeof why) == 0);
    CHECK(p->nstep == 1 && p->step[0].stride_s == 3);
    mtp_free(p); free(p);
}

static void t_algo_fade_wait(void)
{
    mtest_step s = mkstep(MT_FADE);
    s.wait_s = 30; s.time_pct = 100; CHECK(mtest_fade_wait_s(&s) == 30);
    s.wait_s = 60; s.time_pct = 2000; CHECK(mtest_fade_wait_s(&s) == 600);
    s.wait_s = 60; s.time_pct = 20; CHECK(mtest_fade_wait_s(&s) == 12);
    s.wait_s = 0; s.time_pct = 100; CHECK(mtest_fade_wait_s(&s) == 60);       /* wait default 60 */
}

static void t_algo_chunk_bigger_than_area(void)
{
    int c = -1;
    size_t words = 4 * MIB / 8;
    CHECK_EQ(mtest_chunk_words(words, 512, &c), words); CHECK(c == 1);
    c = -1; CHECK_EQ(mtest_chunk_words(words, 0, &c), words); CHECK(c == 0);
    c = -1; CHECK_EQ(mtest_chunk_words(words, 1, &c), MIB / 8); CHECK(c == 0);
    c = -1; CHECK_EQ(mtest_chunk_words(words, 4, &c), words); CHECK(c == 0);   /* exactly the area: not clamped */
    c = -1; CHECK_EQ(mtest_chunk_words(words, 65536, &c), words); CHECK(c == 1);   /* 64 GiB: no 32-bit overflow */
    uint64_t *a = aalloc(words);
    mtest_step st = mkstep(MT_RANDOM); st.chunk_mb = 512;
    mtest_job j = mkjob(&st, a, words); j.chunk_words = mtest_chunk_words(words, st.chunk_mb, &c);
    j.units = mtest_units(MT_RANDOM, 100, 1, words, j.chunk_words, &c);
    CHECK_EQ(j.units, 1); CHECK(c == 1);
    mtest_jobres r = run(&j);
    CHECK(r.errors == 0); CHECK_EQ(r.units_done, 1); CHECK(r.status == MTJ_DONE);
    free(a);
}

/* M12: degenerate sizes, every test; the coverage counter proves every word written and verified once per repetition */
static void odd_one(int t, size_t words, long k, int isa, int misalign)
{
    uint64_t *buf = malloc((words + (size_t)misalign) * 8), *a = buf + misalign;
    memset(buf, 0, (words + (size_t)misalign) * 8);
    unsigned char *cw = calloc(words, 1), *cv = calloc(words, 1);
    mtest_cnt.cov_base = a; mtest_cnt.cov_words = words; mtest_cnt.cov_w = cw; mtest_cnt.cov_v = cv;
    mtest_step st = mkstep(t); st.shift_k = k;
    mtest_job j = mkjob(&st, a, words); j.isa = isa; j.flush = 1;
    mtest_jobres r = run(&j);
    mtest_cnt.cov_base = NULL;
    size_t nw = 0, nv = 0;
    for (size_t i = 0; i < words; i++) { nw += cw[i] != 0; nv += cv[i] != 0; }
    if (r.errors || nw != words || nv != words || r.status != MTJ_DONE)
        printf("  %s, %zu words, k %ld, isa %d, misalign %d: %llu errors, written %zu, verified %zu\n", tname(t), words, k, isa,
               misalign, r.errors, nw, nv);
    CHECK(r.errors == 0); CHECK(r.status == MTJ_DONE); CHECK(nw == words); CHECK(nv == words);
    free(cw); free(cv); free(buf);
}
static void t_algo_odd_sizes(void)
{
    static const size_t sizes[] = { 1, 7, 65, MIB / 8 + 1 };
    static const long ks[] = { 0, 1, 16384 };
    int best = mtest_resolve_isa(CM_ISA_AUTO, NULL, 0);
    for (size_t s = 0; s < sizeof sizes / sizeof *sizes; s++)
        for (int t = 0; t < MT_NTESTS; t++) {
            if (t == MT_BLOCK_MOVE || t == MT_WIDE_MOVE) {
                for (size_t q = 0; q < sizeof ks / sizeof *ks; q++)
                    for (int isa = CM_ISA_SSE2; isa <= (t == MT_WIDE_MOVE ? best : CM_ISA_SSE2); isa++)
                        for (int mis = 0; mis < 2; mis++) odd_one(t, sizes[s], ks[q], isa, mis);
            } else odd_one(t, sizes[s], 0, best, 0);
        }
    /* an empty area runs and does nothing */
    uint64_t one = 0; mtest_step st = mkstep(MT_BLOCK_MOVE);
    mtest_job j = mkjob(&st, &one, 0); mtest_jobres r = run(&j);
    CHECK(r.errors == 0 && r.units_done == 0 && r.status == MTJ_DONE);
}

/* M6: a forced ISA above this CPU's best runs at the best, with a note; the kernels never run above it */
static void t_algo_isa_clamp(void)
{
    char note[160];
    int real = mtest_resolve_isa(CM_ISA_AUTO, NULL, 0);
    CHECK(real >= CM_ISA_SSE2 && real <= CM_ISA_AVX512);
    setenv("SRS_TEST_MEMTEST_ISA_MAX", "avx2", 1);
    CHECK(mtest_resolve_isa(CM_ISA_AUTO, NULL, 0) == real);          /* ignored outside test mode */
    setenv("SRS_TESTING", "1", 1);
    int want = real < CM_ISA_AVX2 ? real : CM_ISA_AVX2;
    CHECK(mtest_resolve_isa(CM_ISA_AUTO, note, sizeof note) == want); CHECK(note[0] == 0);
    CHECK(mtest_resolve_isa(CM_ISA_AVX512, note, sizeof note) == want);
    char exp[96]; snprintf(exp, sizeof exp, "AVX-512 not on this CPU: run with %s", mtest_isa_name(want));
    CHECK(!strcmp(note, exp));
    if (strcmp(note, exp)) printf("  note: \"%s\"\n", note);
    CHECK(!strcmp(mtest_isa_name(CM_ISA_AVX2), "AVX2") && !strcmp(mtest_isa_name(CM_ISA_AVX512), "AVX-512") &&
          !strcmp(mtest_isa_name(CM_ISA_SSE2), "SSE2"));
    CHECK(mtest_resolve_isa(CM_ISA_SSE2, note, sizeof note) == CM_ISA_SSE2); CHECK(note[0] == 0);
    /* a wide-move job forced to AVX-512 runs at the clamped ISA, even when the caller skipped mtest_resolve_isa */
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(MT_WIDE_MOVE); st.isa = CM_ISA_AVX512;
    mtest_job j = mkjob(&st, a, words); j.isa = CM_ISA_AVX512;
    mtest_cnt.isa_used = -1;
    mtest_jobres r = run(&j);
    CHECK(r.errors == 0); CHECK(mtest_cnt.isa_used == want);
    j.isa = mtest_resolve_isa(st.isa, NULL, 0); mtest_cnt.isa_used = -1;
    r = run(&j);
    CHECK(r.errors == 0); CHECK(mtest_cnt.isa_used == want);
    /* the profile sheet shows the note and the ISA the step runs at */
    const char *txt = "[Profile]\nFormat=srs-memtest-1\nName=ISA\nSequence=0\n[Step0]\nTest=wide-move\nISA=avx512\n";
    mtest_profile *p = calloc(1, sizeof *p); char why[200], sum[4096];
    CHECK(mtp_parse_srs(txt, strlen(txt), "isa.srsmt", p, why, sizeof why) == 0);
    CHECK(p->nnote == 0);                                            /* never a parse note: it depends on the CPU */
    mtp_summary(p, 4, mtest_isa_name(want), sum, sizeof sum);
    CHECK_HAS(sum, exp);
    char wm[64]; snprintf(wm, sizeof wm, "Wide move (%s)", mtest_isa_name(want)); CHECK_HAS(sum, wm);
    mtp_free(p);
    unsetenv("SRS_TEST_MEMTEST_ISA_MAX");
    if (real == CM_ISA_AVX512) {
        CHECK(mtp_parse_srs(txt, strlen(txt), "isa.srsmt", p, why, sizeof why) == 0);
        mtp_summary(p, 4, "AVX-512", sum, sizeof sum);
        CHECK(!strstr(sum, "not on this CPU"));
        mtp_free(p);
    }
    unsetenv("SRS_TESTING");
    free(p); free(a);
}

/* M4: reverse_verify reads one more downward pass; rot changes random's data */
static unsigned long long reads_of(mtest_step *st, uint64_t *a, size_t words)
{
    mtest_job j = mkjob(st, a, words);
    mtest_cnt.reads = 0;
    mtest_jobres r = run(&j);
    CHECK(r.errors == 0);
    return mtest_cnt.reads;
}
static void t_algo_reverse_verify(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(MT_PATTERN);
    unsigned long long r0 = reads_of(&st, a, words);
    st.reverse_verify = 1;
    unsigned long long r1 = reads_of(&st, a, words);
    CHECK_EQ(r0, 2 * words); CHECK_EQ(r1, 2 * r0);
    free(a);
}
static void t_algo_reverse_verify_moving_inv(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(MT_MOVING_INV);
    unsigned long long r0 = reads_of(&st, a, words);
    st.reverse_verify = 1;
    unsigned long long r1 = reads_of(&st, a, words);
    CHECK_EQ(r0, 4 * 2 * words);                 /* 4 rounds: up verify, down verify */
    CHECK_EQ(r1, r0 + 4 * words);                /* one more downward verify per round */
    free(a);
}
static void t_algo_rot_random(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(MT_RANDOM); st.rot = 7;
    mtest_job j = mkjob(&st, a, words);
    mtest_jobres r = run(&j);
    CHECK(r.errors == 0);
    uint64_t g = ogen(okey(SEED, 1, 0, 0, 0, 3, 0), 1000);          /* the last pass (3) left its data */
    CHECK_EQ(a[1000], g ^ orotl(g, 7));
    st.rot = 0; r = run(&j);
    CHECK_EQ(a[1000], g);
    /* random-inv with rot: the final sweep leaves ~(g ^ rotl(g, rot)) of its last pass (1) */
    mtest_step ri = mkstep(MT_RANDOM_INV); ri.rot = 5;
    j = mkjob(&ri, a, words); r = run(&j);
    uint64_t g1 = ogen(okey(SEED, 1, 0, 0, 0, 1, 0), 1000);
    CHECK(r.errors == 0); CHECK_EQ(a[1000], ~(g1 ^ orotl(g1, 5)));
    /* random with reverse_verify doubles its verify reads */
    st.rot = 0; st.reverse_verify = 0;
    unsigned long long r0 = reads_of(&st, a, words);
    st.reverse_verify = 1;
    unsigned long long r1 = reads_of(&st, a, words);
    CHECK_EQ(r0, 4 * words); CHECK_EQ(r1, 2 * r0);
    free(a);
}

/* M3: the R table and the formula (rounded half down) agree */
static int r_formula(double bytes, double speed)
{
    double v = floor(50.0 * speed / bytes + 0.5 - 1e-9);
    return v < 1 ? 1 : (int)v;
}
static void t_algo_r_table(void)
{
    static const double bytes[MT_NTESTS] = { 4, 4, 4, 10, 20, 8, 8, 16, 16, 4, 9, 0 };
    static const double speed[MT_NTESTS] = { 1, 1, 1, 1, 1, 1, 1, 1, 1.25, 1.0 / 8, 1.0 / 4, 0 };
    static const int table[MT_NTESTS] = { 12, 12, 12, 5, 2, 6, 6, 3, 4, 2, 1, 0 };
    for (int t = 0; t < MT_NTESTS; t++) {
        CHECK(mtest_base_reps(t) == table[t]);
        if (t != MT_FADE) CHECK(r_formula(bytes[t], speed[t]) == table[t]);
    }
    CHECK(mtest_base_reps(MT_FADE) == 0);
    CHECK(mtest_base_reps(-1) == 0 && mtest_base_reps(MT_NTESTS) == 0);
    CHECK(r_formula(16, 1.25) == 4 && r_formula(8, 1) == 6);        /* 3.906 -> 4, 6.25 -> 6 */
    CHECK(r_formula(20, 1) == 2);                                    /* 2.5 -> 2: half rounds down */
}

static int hold_stop(void *u, double s) { (void)u; (void)s; return 1; }
static void t_algo_stop_boundary(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    int stop = 0;
    mtest_step st = mkstep(MT_RANDOM);
    wk_t w; memset(&w, 0, sizeof w);
    w.j = mkjob(&st, a, words); w.j.chunk_words = words / 4; w.j.units = 4; w.j.stop = &stop;
    w.stop_after = 1; w.stop = &stop; w.j.on_chunk = stop_cb; w.j.u = &w;
    int s = mtest_algo_run(&w.j, &w.r);
    CHECK(s == MTJ_STOPPED); CHECK(w.r.status == MTJ_STOPPED); CHECK_EQ(w.r.units_done, 1);
    /* a stop already raised: nothing runs */
    w.j.on_chunk = NULL; s = mtest_algo_run(&w.j, &w.r);
    CHECK(s == MTJ_STOPPED); CHECK_EQ(w.r.units_done, 0);
    /* fade: a hold that reports a stop ends the job without its verify */
    stop = 0;
    mtest_step fd = mkstep(MT_FADE);
    mtest_job j = mkjob(&fd, a, words); j.stop = &stop;
    j.hold_fn = hold_stop; j.hold_s = 5;
    mtest_jobres r = run(&j);
    CHECK(r.status == MTJ_STOPPED); CHECK_EQ(r.units_done, 0); CHECK(r.errors == 0);
    /* cross-check: worker 0 raises the stop after unit 1; both workers leave at the same boundary (no deadlock) */
    stop = 0;
    uint64_t *b[2] = { aalloc(words), aalloc(words) };
    mtest_step xs = mkstep(MT_RANDOM); xs.cross = 1;
    wk_t x[2]; memset(x, 0, sizeof x); x[0].stop_after = 1;
    run_workers(&xs, b, 2, words, 4, words / 4, 1, x, &stop);
    for (int i = 0; i < 2; i++) { CHECK(x[i].r.status == MTJ_STOPPED); CHECK_EQ(x[i].r.units_done, 1); CHECK(x[i].r.errors == 0); }
    /* a stand-in without work (Task 6's barrier rule) keeps the group going and leaves with it: mtest_cross_boundary at
     * each unit boundary (it may be the serial thread that latches the stop), then 8 waits */
    for (int rep = 0; rep < 20; rep++) {
        stop = 0;
        pthread_barrier_t bar; pthread_barrier_init(&bar, NULL, 2);
        wk_t real; memset(&real, 0, sizeof real);
        real.j = mkjob(&xs, b[0], words); real.j.nworkers = 2; real.j.units = 4; real.j.chunk_words = words / 4;
        real.j.barrier = &bar; real.j.stop = &stop; real.stop = &stop; real.stop_after = 2; real.j.on_chunk = stop_cb; real.j.u = &real;
        pthread_t th; pthread_create(&th, NULL, wk_main, &real);
        mtest_job idle = real.j; unsigned long long units = 0;
        for (unsigned long long un = 0; un < idle.units; un++) {
            if (mtest_cross_boundary(&idle)) break;
            for (int k = 0; k < 8; k++) pthread_barrier_wait(&bar);
            units++;
        }
        pthread_join(th, NULL); pthread_barrier_destroy(&bar);
        CHECK(real.r.status == MTJ_STOPPED); CHECK_EQ(real.r.units_done, 2); CHECK_EQ(units, 2); CHECK(real.r.errors == 0);
    }
    free(b[0]); free(b[1]); free(a);
}

/* the compare path end to end (before Task 4's fault hooks): a bit flipped during a refresh hold is found, re-read twice
 * (still wrong: stored), reported with its offset, counted per bit, and written back */
static uint64_t *flip_at; static int nrec; static mtest_err lastrec;
static int hold_flip(void *u, double s) { (void)u; (void)s; *flip_at ^= 1ULL << 46; return 0; }
static void rec_cb(void *u, const mtest_err *e) { (void)u; nrec++; lastrec = *e; }
static void t_algo_detects(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(MT_FADE);
    mtest_job j = mkjob(&st, a, words); j.hold_fn = hold_flip; j.hold_s = 1; j.on_error = rec_cb; j.step = 3; j.cpu = 5;
    flip_at = a + 1000; nrec = 0;
    mtest_jobres r = run(&j);
    CHECK_EQ(r.errors, 2); CHECK_EQ(r.stored_errs, 2); CHECK_EQ(r.read_errs, 0); CHECK_EQ(r.bit[46], 2); CHECK(nrec == 2);
    CHECK_EQ(lastrec.offset, 8000); CHECK(lastrec.kind == MTE_STORED); CHECK(lastrec.pass == 1); CHECK(lastrec.test == MT_FADE);
    CHECK(lastrec.step == 3 && lastrec.cpu == 5 && lastrec.worker == 0);
    CHECK_EQ(lastrec.read ^ lastrec.expect, 1ULL << 46); CHECK_EQ(lastrec.expect, ~0x5555555555555555ULL);
    CHECK_EQ(lastrec.vaddr, (unsigned long long)(uintptr_t)(a + 1000));
    CHECK_EQ(a[1000], ~0x5555555555555555ULL);                     /* written back */
    free(a);
}

/* R3-2: new data every repetition and at every sequence position (spec 5.2 "new seed every pass") */
static void t_algo_rep_seq_data(void)
{
    size_t words = 64 * 1024 / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(MT_RANDOM);
    mtest_job j = mkjob(&st, a, words);
    j.units = 2; run(&j);                                           /* one chunk: unit 1 = repetition 1 */
    CHECK_EQ(a[1000 % words], ogen(okey(SEED, 1, 0, 0, 1, 3, 0), 1000 % words));
    j.units = 1; j.seq = 2; run(&j);                                /* the same step at sequence position 2 */
    CHECK_EQ(a[5], ogen(okey(SEED, 1, 2, 0, 0, 3, 0), 5));
    CHECK(okey(SEED, 1, 2, 0, 0, 3, 0) != okey(SEED, 1, 0, 0, 0, 3, 0));
    /* own-address / scatter / stride / random-inv / move: repetition 1 leaves other data than repetition 0 */
    static const int keyed[] = { MT_OWN_ADDRESS, MT_RANDOM_INV, MT_BLOCK_MOVE, MT_WIDE_MOVE, MT_SCATTER, MT_STRIDE };
    for (size_t q = 0; q < sizeof keyed / sizeof *keyed; q++) {
        mtest_step s2 = mkstep(keyed[q]);
        j = mkjob(&s2, a, words); j.units = 1; run(&j);
        uint64_t s0 = mtest_area_sum(a, words);
        j.units = 2; run(&j);
        if (mtest_area_sum(a, words) == s0) printf("  %s: repetition 1 wrote the same data\n", tname(keyed[q]));
        CHECK(mtest_area_sum(a, words) != s0);
    }
    /* pattern: the rotation advances with the repetition (pass p of repetition r: rotl(P, rot * (2r + p))) */
    mtest_step pt = mkstep(MT_PATTERN); pt.rot = 7; pt.have_pattern = 1; pt.pattern = 0x0123456789ABCDEFULL;
    j = mkjob(&pt, a, words); j.units = 3;
    mtest_jobres r = run(&j);
    CHECK(r.errors == 0);
    CHECK_EQ(a[0], ~orotl(0x0123456789ABCDEFULL, 7 * (2 * 2 + 1)));
    free(a);
}

/* R3-1: with flush == 0, a sweep that reverses direction first flushes its starting end, min(n, 2 x LLC / workers) */
static void t_algo_reversal_flush(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    static const struct { int test, rv; unsigned long long per_unit; } want[] = {
        { MT_OWN_ADDRESS, 0, 0 }, { MT_WALKING, 0, 0 }, { MT_PATTERN, 0, 0 }, { MT_PATTERN, 1, 2 }, { MT_MARCH, 0, 1 },
        { MT_MOVING_INV, 0, 4 }, { MT_MOVING_INV, 1, 4 }, { MT_RANDOM, 0, 0 }, { MT_RANDOM, 1, 4 }, { MT_RANDOM_INV, 0, 0 },
        { MT_BLOCK_MOVE, 0, 0 }, { MT_WIDE_MOVE, 0, 0 }, { MT_SCATTER, 0, 0 }, { MT_STRIDE, 0, 0 } };
    for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
        mtest_step st = mkstep(want[i].test); st.reverse_verify = want[i].rv;
        mtest_job j = mkjob(&st, a, words); j.units = 2; j.chunk_words = words / 2; j.flush = 0;
        j.llc_bytes = 64 * 1024; j.nworkers = 2;                     /* share: 2 x 64 KiB / 2 = 64 KiB = 8192 words */
        mtest_cnt.rev_flushes = mtest_cnt.rev_words = 0;
        mtest_jobres r = run(&j);
        CHECK(r.errors == 0);
        if (mtest_cnt.rev_flushes != 2 * want[i].per_unit)
            printf("  %s rv %d: %llu reversal flushes, want %llu\n", tname(want[i].test), want[i].rv, mtest_cnt.rev_flushes, 2 * want[i].per_unit);
        CHECK_EQ(mtest_cnt.rev_flushes, 2 * want[i].per_unit);
        CHECK_EQ(mtest_cnt.rev_words, 2 * want[i].per_unit * 8192);
        /* an unknown LLC flushes the whole chunk; with the flush rule on, the full flush already covers it */
        j.llc_bytes = 0; mtest_cnt.rev_flushes = mtest_cnt.rev_words = 0; run(&j);
        CHECK_EQ(mtest_cnt.rev_words, 2 * want[i].per_unit * (words / 2));
        j.flush = 1; mtest_cnt.rev_flushes = 0; run(&j);
        CHECK_EQ(mtest_cnt.rev_flushes, 0);
    }
    /* block-move verifies in the order the copy wrote: Y[k-1] down to Y[0], then Y[h-1] down to Y[k] (here copy 0: Y = B) */
    size_t n = 64, h = 32, k = 8;
    uint64_t *b = aalloc(n); unsigned *ord = calloc(n, sizeof *ord); unsigned char cw[64], cv[64];
    mtest_cnt.cov_base = b; mtest_cnt.cov_words = n; mtest_cnt.cov_w = cw; mtest_cnt.cov_v = cv;
    mtest_cnt.cov_ord = ord; mtest_cnt.cov_next = 0;
    mtest_step bm = mkstep(MT_BLOCK_MOVE); bm.shift_k = 1;          /* 1 line = 8 words */
    mtest_job j = mkjob(&bm, b, n); run(&j);
    mtest_cnt.cov_ord = NULL; mtest_cnt.cov_base = NULL;
    const unsigned *B = ord + h;
    int inorder = B[k - 1] != 0;
    for (size_t t = 1; t < k; t++) inorder &= B[k - 1 - t] > B[k - t];
    inorder &= B[h - 1] > B[0];
    for (size_t t = 1; t < h - k; t++) inorder &= B[h - 1 - t] > B[h - t];
    CHECK(inorder);
    free(ord); free(b); free(a);
}

/* ---------------------------------------------------------------- the built-ins' estimates (spec 6.2) */

static void t_builtin_estimates(void)
{
    static const struct { const char *id; double lo, hi; } want[] = {
        { "quick", 60, 120 }, { "light", 150, 210 }, { "standard", 420, 540 }, { "heavy", 2400, 3600 }, { "extreme", 14400, 18000 } };
    mtest_profile *p = calloc(1, sizeof *p);
    for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
        CHECK(mtp_builtin(want[i].id, p) == 0);
        double e = mtest_estimate_s(p, 20e9, 67e9);
        printf("  %-8s %.0f s (%.0f..%.0f)\n", want[i].id, e, want[i].lo, want[i].hi);
        CHECK(e >= want[i].lo && e <= want[i].hi);
        if (!strcmp(want[i].id, "standard")) CHECK(fabs(e - 450) < 0.5);
        CHECK(fabs(mtest_estimate_s(p, 20e9, 0) - e) < 1e-6);       /* bw <= 0 = 67e9 */
        CHECK(fabs(mtest_estimate_s(p, 10e9, 134e9) - (e - (e - mtest_estimate_s(p, 0, 67e9)) * 0.75)) < 1e-3);
        mtp_free(p);
    }
    free(p);
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--print-kat")) print_kat = 1;
    alarm(600);                                    /* a barrier deadlock fails the run instead of hanging it */
    void (*const t[])(void) = { t_gen_kat, t_algo_clean_all, t_algo_cross_peer, t_algo_kat_sums, t_algo_flush_rule,
                                t_algo_units, t_algo_fade_wait, t_algo_chunk_bigger_than_area, t_algo_odd_sizes,
                                t_algo_isa_clamp, t_algo_reverse_verify, t_algo_reverse_verify_moving_inv,
                                t_algo_rot_random, t_algo_r_table, t_algo_stop_boundary, t_algo_detects, t_algo_rep_seq_data, t_algo_reversal_flush, t_builtin_estimates };
    static const char *const nm[] = { "t_gen_kat", "t_algo_clean_all", "t_algo_cross_peer", "t_algo_kat_sums",
                                      "t_algo_flush_rule", "t_algo_units", "t_algo_fade_wait", "t_algo_chunk_bigger_than_area",
                                      "t_algo_odd_sizes", "t_algo_isa_clamp", "t_algo_reverse_verify",
                                      "t_algo_reverse_verify_moving_inv", "t_algo_rot_random", "t_algo_r_table",
                                      "t_algo_stop_boundary", "t_algo_detects", "t_algo_rep_seq_data", "t_algo_reversal_flush", "t_builtin_estimates" };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) { int f0 = fails; t[i](); printf("%s %s\n", fails == f0 ? "ok  " : "FAIL", nm[i]); fflush(stdout); }
    printf("memtest-algo-unit: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
