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

static int fails, checks, quiet;          /* quiet: the negative control expects failures and does not list them */
#define CHECK(c) do { checks++; if (!(c)) { fails++; if (!quiet) printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { checks++; unsigned long long a_ = (unsigned long long)(a), b_ = (unsigned long long)(b); \
    if (a_ != b_) { fails++; if (!quiet) printf("FAIL %s:%d: %s = %llu (0x%llX), want %llu (0x%llX)\n", __FILE__, __LINE__, #a, a_, a_, b_, b_); } } while (0)
#define CHECK_HAS(h, n) do { checks++; if (!strstr((h), (n))) { fails++; \
    printf("FAIL %s:%d: \"%s\" lacks \"%s\"\n", __FILE__, __LINE__, (h), (n)); } } while (0)

#define MIB (1024u * 1024u)
#define SEED 0x1E5F0000ABCDULL

/* The oracle (tests/memtest_oracle.h): an independent fmix64 (MurmurHash3's finaliser written out from its published
 * constants), key, generator and the 12 tests' data rules, so known answers and the fault matrix are not checked against
 * the code under test. */
#include "memtest_oracle.h"
#include "memtest_fault.h"

static int row_setup_failed;      /* a row's own setup broke (mf_parse / area alloc): never counted as "failed as required" */
static uint64_t *aalloc(size_t words)
{
    size_t b = (words * 8 + 63) / 64 * 64; if (!b) b = 64;
    uint64_t *p = aligned_alloc(64, b);
    if (p) memset(p, 0, b); else row_setup_failed = 1;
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
        mtest_cnt.rev_flushes = mtest_cnt.rev_words = 0; mtest_cnt.rev_n = 0;
        mtest_jobres r = run(&j);
        CHECK(r.errors == 0);
        if (mtest_cnt.rev_flushes != 2 * want[i].per_unit)
            printf("  %s rv %d: %llu reversal flushes, want %llu\n", tname(want[i].test), want[i].rv, mtest_cnt.rev_flushes, 2 * want[i].per_unit);
        CHECK_EQ(mtest_cnt.rev_flushes, 2 * want[i].per_unit);
        CHECK_EQ(mtest_cnt.rev_words, 2 * want[i].per_unit * 8192);
        /* every reversal starts at the top: the flushed range ends at its chunk's end (unit 0: words / 2, unit 1: words) */
        CHECK_EQ(mtest_cnt.rev_n, 2 * want[i].per_unit);
        for (int q = 0; q < mtest_cnt.rev_n && q < 16; q++) {
            const uint64_t *end = a + (q < (int)want[i].per_unit ? words / 2 : words);
            if (mtest_cnt.rev_hi[q] != end) printf("  %s rv %d: reversal flush %d ends at word %td, want %td\n", tname(want[i].test),
                                                  want[i].rv, q, mtest_cnt.rev_hi[q] - a, end - a);
            CHECK(mtest_cnt.rev_hi[q] == end); CHECK_EQ(mtest_cnt.rev_hi[q] - mtest_cnt.rev_lo[q], 8192);
        }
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

/* ---------------------------------------------------------------- fault injection (Task 4, spec 11.1-11.3) */

#define NREC 8192
static mtest_err recs[NREC]; static unsigned long long nrecs;
static void rec_all(void *u, const mtest_err *e) { (void)u; if (nrecs < NREC) recs[nrecs] = *e; nrecs++; }

/* a matrix row's exact-count assertion: the negative control (MTEST_VERIFY_OFF) requires it to fail in every row */
static int row_count_failed;
#define CHECK_COUNT(a, b) do { unsigned long long ca_ = (unsigned long long)(a), cb_ = (unsigned long long)(b); \
    if (ca_ != cb_) { row_count_failed = 1; } \
    CHECK_EQ(ca_, cb_); } while (0)

#define MXW 1000                    /* the site: word 1000 (byte offset 8000), bit 46; coupling B = 1001 (8008) */
#define MXB 46
static int is_move(int t) { return t == MT_BLOCK_MOVE || t == MT_WIDE_MOVE; }
static oracle_params op_of(const mtest_step *st, const mtest_job *j)
{
    oracle_params p; memset(&p, 0, sizeof p);
    p.seed = st->seed; p.step = j->step; p.seq = j->seq; p.cycle = j->cycle; p.rep = 0; p.worker = j->worker;
    p.lo = 0; p.hi = j->words; p.pattern = st->pattern; p.have_pattern = st->have_pattern; p.rot = st->rot;
    p.reverse_verify = st->reverse_verify; p.start_bit = st->start_bit; p.rounds = st->rounds; p.stride_s = st->stride_s;
    p.shift_k = st->shift_k; p.init = 0;
    return p;
}
/* one matrix job: one repetition, 1 worker, the 1 MiB area a (zeroed by the caller), chunk = area, fixed seed SEED */
static mtest_jobres mx_run(int t, const char *spec, uint64_t *a, size_t words, double hold_s, mf_faults **keep)
{
    char why[160] = "";
    mf_faults *f = mf_parse(spec, why, sizeof why);
    if (!f) { row_setup_failed = 1; printf("  %s: mf_parse(\"%s\") failed: %s\n", tname(t), spec, why); }
    CHECK(f != NULL);
    mtest_step st = mkstep(t);
    mtest_job j = mkjob(&st, a, words); j.faults = f; j.on_error = rec_all; j.hold_s = hold_s;
    nrecs = 0;
    mtest_jobres r = run(&j);
    if (keep) *keep = f; else mf_free(f);
    return r;
}

/* stuck:1000:46:v on every test. The oracle gives every expected error's offset in order: the verify reads after a write
 * phase whose expected bit 46 differs from v (a read repairs the word until the next write phase). v is the value with
 * more hits. Non-move tests: always word 1000 itself (8000). Move tests: odd copies verify A, so the stuck word shows
 * where it is (8000); even copies verify B, so it shows at the mirror word it was copied to, 65536 + (65535 - 1000) =
 * 130071 (1040568). */
static void mx_stuck(int t)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(t); mtest_job j0 = mkjob(&st, a, words); oracle_params p = op_of(&st, &j0);
    unsigned long long off[2][64]; int n[2];
    for (int v = 0; v < 2; v++) n[v] = oracle_stuck_hits(t, &p, MXW, MXB, v, off[v], 64);
    int v = n[1] >= n[0];
    CHECK(n[v] >= 1 && n[v] <= 64);
    for (int i = 0; i < n[v] && i < 64; i++) CHECK(off[v][i] == 8000 || (is_move(t) && off[v][i] == 1040568));
    char spec[64]; snprintf(spec, sizeof spec, "stuck:%d:%d:%d", MXW, MXB, v);
    mtest_jobres r = mx_run(t, spec, a, words, 0, NULL);
    if (nrecs != (unsigned long long)n[v] && !quiet) printf("  %s: %llu errors, the oracle says %d\n", tname(t), nrecs, n[v]);
    CHECK_COUNT(nrecs, n[v]); CHECK_EQ(r.errors, n[v]); CHECK_EQ(r.stored_errs, n[v]); CHECK_EQ(r.bit[MXB], n[v]);
    for (unsigned long long i = 0; i < nrecs && i < (unsigned long long)n[v] && i < NREC; i++) {
        CHECK_EQ(recs[i].offset, off[v][i]); CHECK_EQ(recs[i].read ^ recs[i].expect, 1ULL << MXB);
        CHECK(recs[i].kind == MTE_STORED);
        if (is_move(t)) CHECK_EQ(recs[i].offset, (recs[i].pass & 1) ? 8000 : 1040568);   /* the copy direction */
    }
    free(a);
}

/* transition:1000:46: the oracle counts the verify reads whose expected bit 46 is 1 while the word's post-fault bit was
 * 0 (the snapshot before each write phase; repairs included) */
static void mx_transition(int t)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(t); mtest_job j0 = mkjob(&st, a, words); oracle_params p = op_of(&st, &j0);
    unsigned long long off[64]; int n = oracle_transition_hits(t, &p, MXW, MXB, off, 64);
    CHECK(n >= 1 && n <= 64);
    char spec[64]; snprintf(spec, sizeof spec, "transition:%d:%d", MXW, MXB);
    mtest_jobres r = mx_run(t, spec, a, words, 0, NULL);
    if (nrecs != (unsigned long long)n && !quiet) printf("  %s: %llu errors, the oracle says %d\n", tname(t), nrecs, n);
    CHECK_COUNT(nrecs, n); CHECK_EQ(r.errors, n); CHECK_EQ(r.bit[MXB], n);
    for (unsigned long long i = 0; i < nrecs && i < (unsigned long long)n && i < NREC; i++) {
        CHECK_EQ(recs[i].offset, off[i]); CHECK_EQ(recs[i].read ^ recs[i].expect, 1ULL << MXB);
        CHECK_EQ(recs[i].expect >> MXB & 1, 1);                     /* a 0 -> 1 that did not happen */
        CHECK(recs[i].kind == MTE_STORED);
    }
    free(a);
}

/* coupling:1000:1001:46: every write phase writes the whole chunk, so word A; after each, bit 46 of word B is flipped,
 * and the next sweep that reads B finds it (and repairs it).
 *   march: write phases = elements 0..4 (element 5 only reads). Elements 1..5 each read B after one of them: 5.
 *   moving-inv: per round, write phases = the up write, the up read-write, the down read-write; the up and down
 *   read-writes read B after the first two; the third's flip is overwritten by the next round's write (and is never
 *   read after the last round, reverse_verify off): 2 x 4 rounds = 8. */
static void mx_coupling(int t, unsigned long long want)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_jobres r = mx_run(t, "coupling:1000:1001:46", a, words, 0, NULL);
    CHECK_COUNT(nrecs, want); CHECK_EQ(r.errors, want); CHECK_EQ(r.bit[MXB], want);
    for (unsigned long long i = 0; i < nrecs && i < NREC; i++) {
        CHECK_EQ(recs[i].offset, 8008); CHECK_EQ(recs[i].read ^ recs[i].expect, 1ULL << MXB);
        CHECK(recs[i].kind == MTE_STORED);
    }
    CHECK_EQ(r.stored_errs, want);
    free(a);
}

/* alias:4:9 (real aliasing: page 9 maps page 4's memfd page). The counts, per 512-word page pair:
 *   own-address: each pass writes ascending, so page 9's values land in page 4 too; the verify finds page 4 wrong
 *   (512), repairs it, which spoils page 9 (512): 1024 per pass, 2 passes = 2048.
 *   march (D = 0): elements 1 and 2 go up: page 4 reads right and writes, so page 9 reads page 4's new value: 512 each;
 *   elements 3 and 4 go down: page 9 first, so page 4 is wrong: 512 each; element 5 only reads (both D): 0. 2048.
 *   scatter: per pass and pair, 1 error when the word written later is verified first, else 2
 *   (oracle_scatter_alias, from its own LCG): 1586 over the 2 passes. */
static void mx_alias(int t, unsigned long long want)
{
    char why[160] = "";
    mf_faults *f = mf_parse("alias:4:9", why, sizeof why);
    CHECK(f != NULL); CHECK(mf_has(f, "alias")); CHECK(mf_param(f, "alias", 0) == 4); CHECK(mf_param(f, "alias", 1) == 9);
    size_t words = MIB / 8;
    setenv("SRS_TESTING", "1", 1);
    uint64_t *a = f ? mtest_area_alloc(MIB, 0, mf_has(f, "alias"), mf_param(f, "alias", 0), mf_param(f, "alias", 1), why, sizeof why) : NULL;
    unsetenv("SRS_TESTING");
    if (!f || !a) row_setup_failed = 1;
    if (!a) printf("  %s: no aliased area: %s\n", tname(t), why);
    CHECK(a != NULL);
    if (t == MT_SCATTER) {
        mtest_step st = mkstep(t); mtest_job j0 = mkjob(&st, a, words); oracle_params p = op_of(&st, &j0);
        CHECK_EQ(oracle_scatter_alias(&p, 4, 9), want);
    }
    nrecs = 0;
    if (a) {
        mtest_step st = mkstep(t);
        mtest_job j = mkjob(&st, a, words); j.faults = f; j.on_error = rec_all;
        mtest_jobres r = run(&j);
        CHECK_EQ(r.errors, want);
    }
    CHECK_COUNT(nrecs, want);
    for (unsigned long long i = 0; i < nrecs && i < NREC; i++) {
        unsigned long long pg = recs[i].offset / 4096;
        CHECK(pg == 4 || pg == 9); CHECK(recs[i].kind == MTE_STORED);
    }
    if (a) mtest_area_free(a, MIB);
    mf_free(f);
}

/* retention:1000:46:1 on fade with 2 s holds (no real wait: no hold_fn): one flip per hold, each found: 2, stored */
static void mx_retention(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_jobres r = mx_run(MT_FADE, "retention:1000:46:1", a, words, 2.0, NULL);
    CHECK_COUNT(nrecs, 2); CHECK_EQ(r.errors, 2); CHECK_EQ(r.stored_errs, 2);
    for (unsigned long long i = 0; i < nrecs && i < NREC; i++) {
        CHECK_EQ(recs[i].offset, 8000); CHECK_EQ(recs[i].read ^ recs[i].expect, 1ULL << MXB); CHECK(recs[i].kind == MTE_STORED);
        CHECK(recs[i].pass == (int)i);
    }
    /* a hold shorter than s: no flip */
    r = mx_run(MT_FADE, "retention:1000:46:3", a, words, 2.0, NULL);
    CHECK_EQ(r.errors, 0);
    free(a);
}

/* readflip:1000:46:1 on every test: the first compare read of word 1000 sees bit 46 flipped; memory is right, so both
 * re-reads are right: 1 read error at word 1000's first verified place (8000 in every test: the move tests verify word
 * 1000 itself in their odd copies), expecting what the oracle expects there; the area ends as a clean run's does */
static void mx_readflip(int t)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mtest_step st = mkstep(t); mtest_job j0 = mkjob(&st, a, words); oracle_params p = op_of(&st, &j0);
    mtest_jobres r = mx_run(t, "readflip:1000:46:1", a, words, 0, NULL);
    CHECK_COUNT(nrecs, 1); CHECK_EQ(r.errors, 1); CHECK_EQ(r.read_errs, 1); CHECK_EQ(r.stored_errs, 0);
    if (nrecs >= 1) {
        CHECK_EQ(recs[0].offset, 8000); CHECK(recs[0].kind == MTE_READ);
        CHECK_EQ(recs[0].read ^ recs[0].expect, 1ULL << MXB);
        CHECK_EQ(recs[0].expect, oracle_expected(t, &p, 0, MXW));
    }
    CHECK_EQ(mtest_area_sum(a, words), kat_sum[t]);
    free(a);
}

/* burst:7 on random (the chunk) and the move tests (copy 0 verifies half B): 7 errors, one per drawn word, exactly the
 * injector's list, which is the independent draw over the words verified */
static void mx_burst(int t)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mf_faults *f = NULL;
    mtest_jobres r = mx_run(t, "burst:7", a, words, 0, &f);
    CHECK_COUNT(nrecs, 7); CHECK_EQ(r.errors, 7); CHECK_EQ(r.stored_errs, 7);
    unsigned long long off[8]; int bit[8];
    int n = f ? mf_burst_list(f, off, bit, 8) : 0;
    CHECK_EQ(n, 7);
    size_t lo = is_move(t) ? words / 2 : 0, ow[8]; int ob[8];
    CHECK_EQ(oracle_burst(lo, words, 7, ow, ob), 7);
    for (int i = 0; i < n && i < 7; i++) { CHECK_EQ(off[i], ow[i] * 8); CHECK_EQ(bit[i], ob[i]); }
    for (unsigned long long i = 0; i < nrecs && i < NREC; i++) {
        int found = 0;
        for (int q = 0; q < n && q < 7; q++)
            found += recs[i].offset == off[q] && (recs[i].read ^ recs[i].expect) == 1ULL << bit[q];
        CHECK(found == 1); CHECK(recs[i].pass == 0);
    }
    mf_free(f);
    free(a);
}

#define MXROW(model, name, call) static void t_mx_##model##_##name(void) { call; }
MXROW(stuck, own_address, mx_stuck(MT_OWN_ADDRESS)) MXROW(stuck, walking, mx_stuck(MT_WALKING))
MXROW(stuck, pattern, mx_stuck(MT_PATTERN)) MXROW(stuck, march, mx_stuck(MT_MARCH))
MXROW(stuck, moving_inv, mx_stuck(MT_MOVING_INV)) MXROW(stuck, random, mx_stuck(MT_RANDOM))
MXROW(stuck, random_inv, mx_stuck(MT_RANDOM_INV)) MXROW(stuck, block_move, mx_stuck(MT_BLOCK_MOVE))
MXROW(stuck, wide_move, mx_stuck(MT_WIDE_MOVE)) MXROW(stuck, scatter, mx_stuck(MT_SCATTER))
MXROW(stuck, stride, mx_stuck(MT_STRIDE)) MXROW(stuck, fade, mx_stuck(MT_FADE))
MXROW(transition, walking, mx_transition(MT_WALKING)) MXROW(transition, pattern, mx_transition(MT_PATTERN))
MXROW(transition, march, mx_transition(MT_MARCH)) MXROW(transition, moving_inv, mx_transition(MT_MOVING_INV))
MXROW(transition, random_inv, mx_transition(MT_RANDOM_INV)) MXROW(transition, stride, mx_transition(MT_STRIDE))
MXROW(coupling, march, mx_coupling(MT_MARCH, 5)) MXROW(coupling, moving_inv, mx_coupling(MT_MOVING_INV, 8))
MXROW(alias, own_address, mx_alias(MT_OWN_ADDRESS, 2048)) MXROW(alias, march, mx_alias(MT_MARCH, 2048))
MXROW(alias, scatter, mx_alias(MT_SCATTER, 1586))
MXROW(retention, fade, mx_retention())
MXROW(readflip, own_address, mx_readflip(MT_OWN_ADDRESS)) MXROW(readflip, walking, mx_readflip(MT_WALKING))
MXROW(readflip, pattern, mx_readflip(MT_PATTERN)) MXROW(readflip, march, mx_readflip(MT_MARCH))
MXROW(readflip, moving_inv, mx_readflip(MT_MOVING_INV)) MXROW(readflip, random, mx_readflip(MT_RANDOM))
MXROW(readflip, random_inv, mx_readflip(MT_RANDOM_INV)) MXROW(readflip, block_move, mx_readflip(MT_BLOCK_MOVE))
MXROW(readflip, wide_move, mx_readflip(MT_WIDE_MOVE)) MXROW(readflip, scatter, mx_readflip(MT_SCATTER))
MXROW(readflip, stride, mx_readflip(MT_STRIDE)) MXROW(readflip, fade, mx_readflip(MT_FADE))
MXROW(burst, random, mx_burst(MT_RANDOM)) MXROW(burst, block_move, mx_burst(MT_BLOCK_MOVE))
MXROW(burst, wide_move, mx_burst(MT_WIDE_MOVE))
#define R(model, name) { "t_mx_" #model "_" #name, t_mx_##model##_##name }
static const struct { const char *name; void (*fn)(void); } mx_rows[] = {
    R(stuck, own_address), R(stuck, walking), R(stuck, pattern), R(stuck, march), R(stuck, moving_inv), R(stuck, random),
    R(stuck, random_inv), R(stuck, block_move), R(stuck, wide_move), R(stuck, scatter), R(stuck, stride), R(stuck, fade),
    R(transition, walking), R(transition, pattern), R(transition, march), R(transition, moving_inv),
    R(transition, random_inv), R(transition, stride),
    R(coupling, march), R(coupling, moving_inv),
    R(alias, own_address), R(alias, march), R(alias, scatter),
    R(retention, fade),
    R(readflip, own_address), R(readflip, walking), R(readflip, pattern), R(readflip, march), R(readflip, moving_inv),
    R(readflip, random), R(readflip, random_inv), R(readflip, block_move), R(readflip, wide_move), R(readflip, scatter),
    R(readflip, stride), R(readflip, fade),
    R(burst, random), R(burst, block_move), R(burst, wide_move) };
#define MX_NROWS ((int)(sizeof mx_rows / sizeof *mx_rows))
#define MX_WANT_ROWS 39             /* spec 11.2's "x" marks: 12 + 6 + 2 + 3 + 1 + 12 + 3 */

/* the spec parser: bad specs give NULL and say why */
static void t_mf_parse_bad(void)
{
    static const char *const bad[] = { "stuck:x", "stuck:1:64:0", "alias:3:3", "nosuch:1", "stuck:1:2:3", "stuck:1:2",
        "stuck:1:2:1:9", "readflip:1:2:0", "transition:-1:2", "coupling:5:5:1", "burst:0", "hang:nosuchtest", "oom:1", "",
        ",", "stuck:1:2:1,", "burst:200000", "burst:65537", "retention:1:2:-1",
        "stuck:1:1:1,stuck:2:1:1,stuck:3:1:1,stuck:4:1:1,stuck:5:1:1,stuck:6:1:1,stuck:7:1:1,stuck:8:1:1,stuck:9:1:1" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        char why[160] = "";
        mf_faults *f = mf_parse(bad[i], why, sizeof why);
        if (f || !why[0]) printf("  \"%s\": %s, why \"%s\"\n", bad[i], f ? "parsed" : "NULL", why);
        CHECK(f == NULL); CHECK(why[0] != 0);
        mf_free(f);
    }
    char why[160] = "x";
    mf_faults *f = mf_parse("stuck:1000:46:1,readflip:5:3:2,hang:march,oom,sigbus:7,alias:4:9,burst:65536", why, sizeof why);
    CHECK(f != NULL);
    if (!f) printf("  good spec: %s\n", why);
    CHECK(mf_has(f, "stuck") && mf_has(f, "readflip") && mf_has(f, "hang") && mf_has(f, "oom") && mf_has(f, "sigbus") &&
          mf_has(f, "alias") && mf_has(f, "burst"));
    CHECK(!mf_has(f, "coupling") && !mf_has(f, "retention") && !mf_has(f, "nosuch") && !mf_has(NULL, "stuck"));
    CHECK(mf_param(f, "stuck", 0) == 1000 && mf_param(f, "stuck", 1) == 46 && mf_param(f, "stuck", 2) == 1);
    CHECK(mf_param(f, "stuck", 3) == -1 && mf_param(f, "coupling", 0) == -1);
    CHECK(mf_param(f, "hang", 0) == MT_MARCH && mf_param(f, "sigbus", 0) == 7 && mf_param(f, "burst", 0) == 65536);
    mf_free(f);
    mf_free(NULL);
}

/* SRS_TEST_MEMTEST_FAULT is read only with SRS_TESTING=1 */
static void t_mf_inert(void)
{
    char why[160] = "x";
    unsetenv("SRS_TESTING"); setenv("SRS_TEST_MEMTEST_FAULT", "stuck:1000:46:1", 1);
    mf_faults *f = mf_from_env(why, sizeof why);
    CHECK(f == NULL); CHECK(why[0] == 0);
    mf_free(f);
    setenv("SRS_TESTING", "0", 1);
    CHECK(mf_from_env(why, sizeof why) == NULL);
    setenv("SRS_TESTING", "1", 1);
    f = mf_from_env(why, sizeof why);
    CHECK(f != NULL); CHECK(mf_param(f, "stuck", 0) == 1000);
    mf_free(f);
    setenv("SRS_TEST_MEMTEST_FAULT", "stuck:x", 1);
    CHECK(mf_from_env(why, sizeof why) == NULL); CHECK(why[0] != 0);
    unsetenv("SRS_TEST_MEMTEST_FAULT"); why[0] = 'x';
    CHECK(mf_from_env(why, sizeof why) == NULL); CHECK(why[0] == 0);
    unsetenv("SRS_TESTING");
}

/* L6: with faults == NULL no mf_* hook is ever called (the counter counts every call, NULL or not) */
static void t_mf_null_no_calls(void)
{
    mtest_cnt.mf_calls = 0;
    t_algo_clean_all();
    CHECK_EQ(mtest_cnt.mf_calls, 0);
    /* and the counter does count: one faulted job calls the hooks */
    size_t words = 64 * 1024 / 8; uint64_t *a = aalloc(words);
    char why[160];
    mf_faults *f = mf_parse("stuck:10:3:1", why, sizeof why);
    mtest_step st = mkstep(MT_MARCH); mtest_job j = mkjob(&st, a, words); j.faults = f;
    run(&j);
    CHECK(mtest_cnt.mf_calls > 0);
    mf_free(f); free(a);
}

/* M5: a burst flips distinct words, so its errors equal its count; a count above the largest range is a parse error */
static void t_mf_burst_distinct(void)
{
    size_t words = MIB / 8; uint64_t *a = aalloc(words);
    mf_faults *f = NULL;
    mtest_jobres r = mx_run(MT_RANDOM, "burst:600", a, words, 0, &f);
    static unsigned long long off[700]; static int bit[700];
    int n = f ? mf_burst_list(f, off, bit, 700) : 0;
    CHECK_EQ(n, 600); CHECK_EQ(r.errors, 600); CHECK_EQ(nrecs, 600);
    unsigned char *seen = calloc(words, 1); int dup = 0;
    for (int i = 0; i < n && i < 700; i++) { size_t w = (size_t)(off[i] / 8); if (w < words) { dup += seen[w]; seen[w] = 1; } }
    CHECK(dup == 0);
    free(seen); mf_free(f);
    char why[160] = "";
    CHECK(mf_parse("burst:200000", why, sizeof why) == NULL); CHECK(why[0] != 0);
    free(a);
}

/* coupling's word B must lie in the chunk of the write phase (the brief's "same chunk"): a B outside it is never written,
 * so a spec cannot write outside the area. Two 64 KiB chunks, one unit: only chunk 0 runs; B = 9000 is in chunk 1. */
static void t_mf_coupling_same_chunk(void)
{
    size_t words = 2 * 8192; uint64_t *a = aalloc(words);
    char why[160] = "";
    mf_faults *f = mf_parse("coupling:1000:9000:46", why, sizeof why);
    CHECK(f != NULL);
    mtest_step st = mkstep(MT_MARCH);
    mtest_job j = mkjob(&st, a, words); j.chunk_words = 8192; j.units = 1; j.faults = f;
    mtest_jobres r = run(&j);
    CHECK_EQ(r.errors, 0); CHECK_EQ(a[9000], 0);
    mf_free(f); free(a);
}

/* the area allocator: 2 MiB aligned, zero-filled; the memfd alias path maps page pb onto page pa */
static void t_area_alloc(void)
{
    char why[160] = "";
    for (int huge = 0; huge < 2; huge++) {
        uint64_t *a = mtest_area_alloc(3 * MIB, huge, 0, 0, 0, why, sizeof why);
        CHECK(a != NULL);
        if (!a) { printf("  anonymous: %s\n", why); continue; }
        CHECK(((uintptr_t)a & (2 * MIB - 1)) == 0);
        int zero = 1; for (size_t i = 0; i < 3 * MIB / 8; i++) zero &= a[i] == 0;
        CHECK(zero);
        a[0] = 1; a[3 * MIB / 8 - 1] = 2; a[9 * 512] = 3; CHECK(a[4 * 512] == 0);
        mtest_area_free(a, 3 * MIB);
    }
    unsetenv("SRS_TESTING");                       /* the alias path refuses outside test mode (M6) */
    CHECK(mtest_area_alloc(MIB, 0, 1, 4, 9, why, sizeof why) == NULL); CHECK(strstr(why, "test mode") != NULL);
    setenv("SRS_TESTING", "1", 1);
    uint64_t *m = mtest_area_alloc(MIB, 0, 1, 4, 9, why, sizeof why);
    unsetenv("SRS_TESTING");
    CHECK(m != NULL);
    if (m) {
        CHECK(((uintptr_t)m & (2 * MIB - 1)) == 0);
        m[9 * 512 + 7] = 0x1234; CHECK(m[4 * 512 + 7] == 0x1234);
        m[4 * 512 + 8] = 0x5678; CHECK(m[9 * 512 + 8] == 0x5678);
        m[5 * 512] = 1; CHECK(m[10 * 512] == 0); CHECK(m[3 * 512] == 0);
        mtest_area_free(m, MIB);
    } else printf("  memfd: %s\n", why);
    static const struct { size_t bytes; long pa, pb; } bad[] = { { MIB, 3, 3 }, { MIB, 4, 256 }, { MIB, -1, 2 }, { 0, 0, 1 } };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        why[0] = 0;
        uint64_t *b = mtest_area_alloc(bad[i].bytes, 0, 1, bad[i].pa, bad[i].pb, why, sizeof why);
        CHECK(b == NULL); CHECK(why[0] != 0);
        if (b) mtest_area_free(b, bad[i].bytes);
    }
    why[0] = 0; CHECK(mtest_area_alloc(0, 0, 0, 0, 0, why, sizeof why) == NULL); CHECK(why[0] != 0);
}

/* ---------------------------------------------------------------- the built-ins' estimates (calibrated 2026-12-07) */

/* The three real runs on the reference PC (Ryzen 7 7800X3D, DDR5-6000, 16 workers, Cache & Memory copy 67.44 GB/s), test steps
 * only (the area set-up and the up to 300 s wait for late errors are not in an estimate):
 *   Light 16128 MiB: 08:54:18 -> 08:58:14 = 236 s     Standard 17408 MiB, 3 cycles: 09:08:12 -> 09:17:02 = 530 s
 *   Quick 13824 MiB: the GUI's Time said 6 m 37 s = 397 s, and that Time includes the late-error wait (Light's said 9 m 0 s for
 *   4 m 0 s of steps + 300 s), so about 97 s of steps; its steps have no time stamps of their own, so this one is the least firm. */
static void t_builtin_estimates(void)
{
    static const struct { const char *id; double mib, measured; } real[] = {
        { "quick", 13824, 97 }, { "light", 16128, 236 }, { "standard", 17408, 530 } };
    mtest_profile *p = calloc(1, sizeof *p);
    for (size_t i = 0; i < sizeof real / sizeof *real; i++) {
        CHECK(mtp_builtin(real[i].id, p) == 0);
        double e = mtest_estimate_s(p, real[i].mib * 1048576.0, 67.442e9);
        printf("  %-8s %.0f s against %.0f s measured (x%.2f)\n", real[i].id, e, real[i].measured, e / real[i].measured);
        CHECK(e <= real[i].measured * 1.25 && e >= real[i].measured / 1.25);
        CHECK(fabs(mtest_estimate_s(p, real[i].mib * 1048576.0, 0) - mtest_estimate_s(p, real[i].mib * 1048576.0, 67e9)) < 1e-6);   /* bw <= 0 = 67e9 */
        mtp_free(p);
    }
    /* Heavy and Extreme have no measurement: they come from the calibrated step costs (an estimate), on 20 GB at 67 GB/s */
    static const struct { const char *id; double lo, hi; } est[] = { { "heavy", 3800, 4700 }, { "extreme", 21000, 25500 } };
    for (size_t i = 0; i < sizeof est / sizeof *est; i++) {
        CHECK(mtp_builtin(est[i].id, p) == 0);
        double e = mtest_estimate_s(p, 20e9, 67e9);
        printf("  %-8s %.0f s (%.0f..%.0f)\n", est[i].id, e, est[i].lo, est[i].hi);
        CHECK(e >= est[i].lo && e <= est[i].hi);
        mtp_free(p);
    }
    /* the pieces: a refresh hold is fixed time (Wait x 2 x cycles) and does not grow with the area; the rest scales with the
       area and with 1 / bandwidth; the cycles multiply once; random order costs about twice a plain pass */
    CHECK(mtp_builtin("standard", p) == 0);
    double e0 = mtest_estimate_s(p, 0, 67e9), e1 = mtest_estimate_s(p, 20e9, 67e9), e2 = mtest_estimate_s(p, 10e9, 134e9);
    CHECK(fabs(e0 - 3 * 2 * 30) < 1e-6);                                  /* 3 cycles x 2 x 30 s, nothing else with no memory */
    CHECK(fabs(e2 - (e0 + (e1 - e0) * 0.25)) < 1e-3);                      /* half the area on twice the speed: a quarter */
    p->cycles = 1; CHECK(fabs(mtest_estimate_s(p, 20e9, 67e9) - (e0 / 3 + (e1 - e0) / 3)) < 1e-6);
    mtp_free(p);
    free(p);
}

int main(int argc, char **argv)
{
    alarm(600);                                    /* a barrier deadlock fails the run instead of hanging it */
    void (*const t[])(void) = { t_gen_kat, t_algo_clean_all, t_algo_cross_peer, t_algo_kat_sums, t_algo_flush_rule,
                                t_algo_units, t_algo_fade_wait, t_algo_chunk_bigger_than_area, t_algo_odd_sizes,
                                t_algo_isa_clamp, t_algo_reverse_verify, t_algo_reverse_verify_moving_inv,
                                t_algo_rot_random, t_algo_r_table, t_algo_stop_boundary, t_algo_detects, t_algo_rep_seq_data,
                                t_algo_reversal_flush, t_builtin_estimates, t_mf_parse_bad, t_mf_inert, t_mf_null_no_calls,
                                t_mf_burst_distinct, t_mf_coupling_same_chunk, t_area_alloc };
    static const char *const nm[] = { "t_gen_kat", "t_algo_clean_all", "t_algo_cross_peer", "t_algo_kat_sums",
                                      "t_algo_flush_rule", "t_algo_units", "t_algo_fade_wait", "t_algo_chunk_bigger_than_area",
                                      "t_algo_odd_sizes", "t_algo_isa_clamp", "t_algo_reverse_verify",
                                      "t_algo_reverse_verify_moving_inv", "t_algo_rot_random", "t_algo_r_table",
                                      "t_algo_stop_boundary", "t_algo_detects", "t_algo_rep_seq_data", "t_algo_reversal_flush",
                                      "t_builtin_estimates", "t_mf_parse_bad", "t_mf_inert", "t_mf_null_no_calls",
                                      "t_mf_burst_distinct", "t_mf_coupling_same_chunk", "t_area_alloc" };
#ifdef MTEST_VERIFY_OFF
    /* The negative control (spec 11.3): built with every verify compare skipped, every matrix row must fail its exact
     * count. Any row that passes (or a missing row, or a crash) fails the build's test target. */
    (void)argc; (void)argv; (void)t; (void)nm; (void)print_kat;
    quiet = 1;
    int nfail = 0, nsetup = 0;
    for (int i = 0; i < MX_NROWS; i++) {
        row_count_failed = 0; row_setup_failed = 0; mx_rows[i].fn();
        if (row_setup_failed) { printf("SETUP FAILED (not a result) %s\n", mx_rows[i].name); nsetup++; continue; }
        printf("%s %s\n", row_count_failed ? "failed as required" : "PASSED (must fail)", mx_rows[i].name);
        nfail += row_count_failed;
    }
    if (nsetup) printf("negative control: %d rows could not be set up\n", nsetup);
    printf("negative control: %d/%d rows failed as required\n", nfail, MX_NROWS);
    return !nsetup && nfail == MX_NROWS && MX_NROWS == MX_WANT_ROWS ? 0 : 1;
#else
    if (argc > 1 && !strcmp(argv[1], "--print-kat")) print_kat = 1;
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) { int f0 = fails; t[i](); printf("%s %s\n", fails == f0 ? "ok  " : "FAIL", nm[i]); fflush(stdout); }
    /* the fault-model x test matrix (spec 11.2): one row per "x" */
    CHECK(MX_NROWS == MX_WANT_ROWS);
    for (int i = 0; i < MX_NROWS; i++) { int f0 = fails; mx_rows[i].fn(); printf("%s %s\n", fails == f0 ? "ok  " : "FAIL", mx_rows[i].name); fflush(stdout); }
    printf("memtest-algo-unit: %d checks, %d failed (%d matrix rows)\n", checks, fails, MX_NROWS);
    return fails ? 1 : 0;
#endif
}
