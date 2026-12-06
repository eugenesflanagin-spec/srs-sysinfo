/* tests/memtest_oracle.h - Memory Test (SRS 4.0) test oracle: the 12 tests' data rules restated from memtest_algo.h's
 * description, independently of memtest_algo.c (its own fmix64, key, generator and LCG; it never calls mtest_*), so the
 * fault-model x test matrix (spec 11.2) checks the kernels against the rules, not against themselves.
 * Used by tests/memtest_algo_unit.c (Task 4) and tests/memtest_unit.c (Tasks 6-7). Static inline, header only.
 *
 * The model: for one word, a test's repetition is a list of events in order:
 *   OR_W   a write phase stores `write`;
 *   OR_V   a verify sweep reads and expects `expect`;
 *   OR_RW  a read-check-write sweep reads (expects `expect`), then stores `write` in the same phase.
 * A read that differs is one error at that word, and the word is repaired to `expect` (the write-back, not a write phase).
 * A fault model then acts after each write phase that touched the word (stuck, transition: the snapshot is taken at the
 * phase start, before a read-check-write's repair). A "verify phase" of a word is the n-th sweep that reads it (from 0).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MEMTEST_ORACLE_H
#define SRS_MEMTEST_ORACLE_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "memtest_profile.h"

/* MurmurHash3's fmix64 written out from its published constants; the key nests seed, step, seq, cycle, rep, pass, worker */
static inline uint64_t ofmix(uint64_t k)
{
    const uint64_t c1 = 0xff51afd7ed558ccdULL, c2 = 0xc4ceb9fe1a85ec53ULL;
    k = (k ^ (k >> 33)) * c1;
    k = (k ^ (k >> 33)) * c2;
    return k ^ (k >> 33);
}
static inline uint64_t okey(uint64_t seed, int step, int seq, int cycle, int rep, int pass, int worker)
{
    uint64_t k = ofmix(seed ^ 0x5352534D54455354ULL);
    k = ofmix(k ^ (uint32_t)step); k = ofmix(k ^ (uint32_t)seq); k = ofmix(k ^ (uint32_t)cycle);
    k = ofmix(k ^ (uint32_t)rep); k = ofmix(k ^ (uint32_t)pass);
    return ofmix(k ^ (uint32_t)worker);
}
static inline uint64_t ogen(uint64_t key, uint64_t idx) { return ofmix(key ^ (idx * 0x9E3779B97F4A7C15ULL)); }
static inline uint64_t orotl(uint64_t v, int r) { r &= 63; return r ? (v << r) | (v >> (64 - r)) : v; }

typedef struct {
    uint64_t seed; int step, seq, cycle, rep, worker;
    size_t lo, hi;                         /* the chunk, as word indices in the area */
    uint64_t pattern; int have_pattern, rot, reverse_verify, start_bit, rounds, stride_s; long shift_k;
    uint64_t init;                         /* the words' value before the job (the matrix zeroes the area) */
} oracle_params;

enum { OR_W, OR_V, OR_RW };
typedef struct { int kind; uint64_t expect, write; } or_ev;
#define OR_MAXEV 64
enum { OR_STUCK, OR_TRANSITION };

static inline uint64_t or_K(const oracle_params *p, int pass)
{
    return okey(p->seed, p->step, p->seq, p->cycle, p->rep, pass, p->worker);
}
static inline int or_w(or_ev *e, int n, uint64_t w) { e[n].kind = OR_W; e[n].expect = 0; e[n].write = w; return n + 1; }
static inline int or_v(or_ev *e, int n, uint64_t x) { e[n].kind = OR_V; e[n].expect = x; e[n].write = 0; return n + 1; }
static inline int or_rw(or_ev *e, int n, uint64_t x, uint64_t w) { e[n].kind = OR_RW; e[n].expect = x; e[n].write = w; return n + 1; }

/* ---- one short function per test: word i's events over one repetition */

static inline int or_own(const oracle_params *p, size_t i, or_ev *e)
{   /* pass 0 writes i ^ K and verifies; pass 1 the complement; K from pass 0 */
    uint64_t v = (uint64_t)i ^ or_K(p, 0); int n = 0;
    n = or_w(e, n, v); n = or_v(e, n, v); n = or_w(e, n, ~v); return or_v(e, n, ~v);
}
static inline int or_walking(const oracle_params *p, size_t i, or_ev *e)
{   /* b = start_bit + 7 x cycle + repetition; 1 << ((i + b) & 63), then the complement */
    uint64_t b = (uint64_t)(unsigned)p->start_bit + 7ULL * (unsigned)p->cycle + (unsigned)p->rep;
    uint64_t v = 1ULL << ((i + b) & 63); int n = 0;
    n = or_w(e, n, v); n = or_v(e, n, v); n = or_w(e, n, ~v); return or_v(e, n, ~v);
}
static inline int or_pattern(const oracle_params *p, size_t i, or_ev *e)
{   /* pass q of repetition r: rotl(P, rot x (2r + q)), pass 1 complemented; reverse_verify reads it once more */
    (void)i;
    uint64_t P = p->have_pattern ? p->pattern : 0x5555555555555555ULL; int n = 0;
    for (int q = 0; q < 2; q++) {
        uint64_t v = orotl(P, (int)(((uint64_t)(unsigned)p->rot * (2ULL * (unsigned)p->rep + (unsigned)q)) & 63));
        if (q) v = ~v;
        n = or_w(e, n, v); n = or_v(e, n, v);
        if (p->reverse_verify) n = or_v(e, n, v);
    }
    return n;
}
static inline int or_march(const oracle_params *p, size_t i, or_ev *e)
{   /* up(w D); up(r D, w ~D); up(r ~D, w D); down(r D, w ~D); down(r ~D, w D); down(r D) */
    (void)i;
    uint64_t D = p->have_pattern ? p->pattern : 0, N = ~D; int n = 0;
    n = or_w(e, n, D); n = or_rw(e, n, D, N); n = or_rw(e, n, N, D); n = or_rw(e, n, D, N); n = or_rw(e, n, N, D);
    return or_v(e, n, D);
}
static inline int or_moving_inv(const oracle_params *p, size_t i, or_ev *e)
{   /* P0 = rotl(pattern or 1, rot); round r: P = rotl(P0, (16r + r/4) & 63): w P; (r P, w ~P) up; (r ~P, w P) down;
     * reverse_verify: r P down */
    (void)i;
    uint64_t P0 = orotl(p->have_pattern ? p->pattern : 1, p->rot); int n = 0, rounds = p->rounds > 0 ? p->rounds : 4;
    for (int r = 0; r < rounds && n + 4 <= OR_MAXEV; r++) {
        uint64_t P = orotl(P0, (16 * r + r / 4) & 63);
        n = or_w(e, n, P); n = or_rw(e, n, P, ~P); n = or_rw(e, n, ~P, P);
        if (p->reverse_verify) n = or_v(e, n, P);
    }
    return n;
}
static inline uint64_t or_rnd(uint64_t K, size_t i, int rot)
{
    uint64_t g = ogen(K, i);
    return (rot & 63) ? g ^ orotl(g, rot) : g;
}
static inline int or_random(const oracle_params *p, size_t i, or_ev *e)
{   /* 4 passes: write v = gen(K_pass, i) (^ rotl(g, rot)), verify; reverse_verify verifies again */
    int n = 0;
    for (int q = 0; q < 4; q++) {
        uint64_t v = or_rnd(or_K(p, q), i, p->rot);
        n = or_w(e, n, v); n = or_v(e, n, v);
        if (p->reverse_verify) n = or_v(e, n, v);
    }
    return n;
}
static inline int or_random_inv(const oracle_params *p, size_t i, or_ev *e)
{   /* 2 passes: write v; (r v, w ~v); r ~v */
    int n = 0;
    for (int q = 0; q < 2; q++) {
        uint64_t v = or_rnd(or_K(p, q), i, p->rot);
        n = or_w(e, n, v); n = or_rw(e, n, v, ~v); n = or_v(e, n, ~v);
    }
    return n;
}
static inline int or_scatter(const oracle_params *p, size_t i, or_ev *e)
{   /* 2 passes: gen(K_pass, i) written and verified (the order does not matter for one word) */
    int n = 0;
    for (int q = 0; q < 2; q++) { uint64_t v = ogen(or_K(p, q), i); n = or_w(e, n, v); n = or_v(e, n, v); }
    return n;
}
static inline int or_stride(const oracle_params *p, size_t i, or_ev *e)
{   /* fill gen(K, i); 4 strides, each reads, checks and writes the complement (even strides find gen, odd ~gen) */
    uint64_t g = ogen(or_K(p, 0), i); int n = or_w(e, 0, g);
    for (int s = 0; s < 4; s++) { uint64_t x = (s & 1) ? ~g : g; n = or_rw(e, n, x, ~x); }
    return n;
}
static inline int or_fade(const oracle_params *p, size_t i, or_ev *e)
{   /* the whole area: fill P, hold, verify; fill ~P, hold, verify */
    (void)i;
    uint64_t P = p->have_pattern ? p->pattern : 0x5555555555555555ULL; int n = 0;
    n = or_w(e, n, P); n = or_v(e, n, P); n = or_w(e, n, ~P); return or_v(e, n, ~P);
}

/* the move tests: halves A = [lo, lo+h), B = [lo+h, lo+2h); k in lines (x 8 words) mod the half's lines, or words when
 * h < 8. Copy c fills X (even: A, odd: B) with gen(K_c, t) and copies X[t] to Y[mirror(t)], mirror(t) = (h - 1 - t + k) % h
 * (its own inverse), then verifies Y. An odd leftover word lo + 2h: copy 0 writes and verifies gen(K_0, 2h). */
static inline void or_move_geom(const oracle_params *p, size_t *h, size_t *k)
{
    size_t n = p->hi - p->lo; unsigned long long sk = p->shift_k > 0 ? (unsigned long long)p->shift_k : 0;
    *h = n / 2; *k = 0;
    if (*h >= 8) *k = (size_t)(sk % (*h / 8)) * 8;
    else if (*h > 0) *k = (size_t)(sk % *h);
}
static inline size_t or_mirror(size_t t, size_t h, size_t k) { return (h - 1 - t + k) % h; }
static inline int or_move(const oracle_params *p, size_t i, or_ev *e)
{   /* the word's own events, assuming every source word is right */
    size_t h, k; or_move_geom(p, &h, &k);
    size_t r = i - p->lo; int n = 0;
    if (r == 2 * h) { uint64_t v = ogen(or_K(p, 0), 2 * h); n = or_w(e, n, v); return or_v(e, n, v); }
    int inB = r >= h; size_t t = inB ? r - h : r;
    for (int c = 0; c < 8; c++) {
        uint64_t K = or_K(p, c);
        if ((c & 1) == inB) n = or_w(e, n, ogen(K, t));                    /* this half is filled */
        else { uint64_t v = ogen(K, or_mirror(t, h, k)); n = or_w(e, n, v); n = or_v(e, n, v); }   /* copied into, verified */
    }
    return n;
}

static inline int oracle_events(int test, const oracle_params *p, size_t i, or_ev *e)
{
    switch (test) {
    case MT_OWN_ADDRESS: return or_own(p, i, e);
    case MT_WALKING: return or_walking(p, i, e);
    case MT_PATTERN: return or_pattern(p, i, e);
    case MT_MARCH: return or_march(p, i, e);
    case MT_MOVING_INV: return or_moving_inv(p, i, e);
    case MT_RANDOM: return or_random(p, i, e);
    case MT_RANDOM_INV: return or_random_inv(p, i, e);
    case MT_BLOCK_MOVE: case MT_WIDE_MOVE: return or_move(p, i, e);
    case MT_SCATTER: return or_scatter(p, i, e);
    case MT_STRIDE: return or_stride(p, i, e);
    case MT_FADE: return or_fade(p, i, e);
    default: return 0;
    }
}

/* the value test expects at word idx in its verify phase `phase` (the phase-th sweep that reads idx); 0 if none */
static inline uint64_t oracle_expected(int test, const oracle_params *p, int phase, size_t idx)
{
    or_ev e[OR_MAXEV]; int n = oracle_events(test, p, idx, e);
    for (int q = 0; q < n; q++)
        if (e[q].kind != OR_W && phase-- == 0) return e[q].expect;
    return 0;
}

static inline uint64_t or_fault(int model, uint64_t s, uint64_t snap, int b, int v)
{
    uint64_t bit = 1ULL << b;
    if (model == OR_STUCK) return v ? s | bit : s & ~bit;
    if (!(snap & bit) && (s & bit)) s &= ~bit;                        /* transition: no 0 -> 1 on bit b */
    return s;
}
static inline void or_hit(unsigned long long *off, int *n, int max, size_t word)
{
    if (*n < max) off[*n] = (unsigned long long)word * 8;
    (*n)++;
}
/* the move tests: a bad word in the source half shows at the destination word it was copied to */
static inline int or_move_hits(const oracle_params *p, int model, size_t w, int b, int v, unsigned long long *off, int max)
{
    size_t h, k; or_move_geom(p, &h, &k);
    size_t r = w - p->lo; int n = 0;
    uint64_t s = p->init;
    if (r == 2 * h) {                                                 /* the leftover: written and verified once */
        uint64_t x = ogen(or_K(p, 0), 2 * h), snap = s;
        s = or_fault(model, x, snap, b, v);
        if (s != x) or_hit(off, &n, max, w);
        return n;
    }
    int inB = r >= h; size_t t = inB ? r - h : r, m = or_mirror(t, h, k);
    for (int c = 0; c < 8; c++) {
        uint64_t K = or_K(p, c), snap = s;
        if ((c & 1) == inB) {                                         /* w is the source: filled, then copied to m */
            uint64_t x = ogen(K, t);
            s = or_fault(model, x, snap, b, v);
            if (s != x) or_hit(off, &n, max, p->lo + (inB ? 0 : h) + m);   /* verified there; repaired there only */
        } else {                                                      /* w is the destination: copied into, verified */
            uint64_t x = ogen(K, m);
            s = or_fault(model, x, snap, b, v);
            if (s != x) or_hit(off, &n, max, w);
            s = x;
        }
    }
    return n;
}
static inline int or_hits(int test, const oracle_params *p, int model, size_t w, int b, int v, unsigned long long *off, int max)
{
    if (w < p->lo || w >= p->hi) return 0;
    if (test == MT_BLOCK_MOVE || test == MT_WIDE_MOVE) return or_move_hits(p, model, w, b, v, off, max);
    or_ev e[OR_MAXEV]; int ne = oracle_events(test, p, w, e), n = 0;
    uint64_t s = p->init;
    for (int q = 0; q < ne; q++) {
        uint64_t snap = s;                                            /* the phase start */
        if (e[q].kind != OR_W) { if (s != e[q].expect) or_hit(off, &n, max, w); s = e[q].expect; }
        if (e[q].kind != OR_V) s = or_fault(model, e[q].write, snap, b, v);
    }
    return n;
}
/* stuck:w:b:v - the byte offset of every expected error, in order; the count (may exceed max) */
static inline int oracle_stuck_hits(int test, const oracle_params *p, size_t w, int b, int v, unsigned long long *off, int max)
{
    return or_hits(test, p, OR_STUCK, w, b, v, off, max);
}
/* transition:w:b - the same */
static inline int oracle_transition_hits(int test, const oracle_params *p, size_t w, int b, unsigned long long *off, int max)
{
    return or_hits(test, p, OR_TRANSITION, w, b, 0, off, max);
}

/* alias:pa:pb on scatter: pages pa and pb (512 words each) share memory. Per pass, a pair of words (pa's j, pb's j) holds
 * the value of the one written later (the winner). Verified in another order: the first read is right when it is the
 * winner's (then the loser's read is wrong: 1 error) and wrong when it is the loser's (it is repaired to the loser's value,
 * so the winner's read is wrong too: 2 errors). The orders: x(t+1) = (a x(t) + c) mod M from x(0) = 0, visiting
 * x(1)..x(M), a = (fmix(K) << 2) | 1, c = fmix(K ^ 1) | 1; the verify order uses K' = fmix(K ^ 2); x >= n skipped. */
static inline unsigned long long oracle_scatter_alias(const oracle_params *p, size_t pa, size_t pb)
{
    size_t n = p->hi - p->lo; unsigned long long tot = 0;
    if (!n) return 0;
    uint64_t M = 1; while (M < n) M <<= 1;
    uint64_t mask = M - 1;
    uint64_t *pos = malloc(2 * 1024 * sizeof *pos);                  /* [order][slot]: slots 0..511 pa, 512..1023 pb */
    if (!pos) return 0;
    for (int q = 0; q < 2; q++) {
        uint64_t K = or_K(p, q), keys[2] = { K, ofmix(K ^ 2) };
        for (int o = 0; o < 2; o++) {
            uint64_t a = (ofmix(keys[o]) << 2) | 1, c = ofmix(keys[o] ^ 1) | 1, x = 0;
            for (uint64_t t = 0; t < M; t++) {
                x = (a * x + c) & mask;
                if (x >= n) continue;
                size_t i = p->lo + (size_t)x;
                if (i / 512 == pa) pos[o * 1024 + i % 512] = t;
                else if (i / 512 == pb) pos[o * 1024 + 512 + i % 512] = t;
            }
        }
        for (int j = 0; j < 512; j++) {
            int winner_b = pos[512 + j] > pos[j];                    /* pb's word written later */
            int first_b = pos[1024 + 512 + j] < pos[1024 + j];       /* pb's word verified first */
            tot += winner_b == first_b ? 1 : 2;
        }
    }
    free(pos);
    return tot;
}

/* burst:count over [lo, hi): word lo + g % (hi - lo), bit g >> 58, g = gen(0xB0B5, k), k = 0, 1, ...; a word already
 * drawn is drawn again. Fills word[] / bit[] (count entries); the count drawn. */
static inline int oracle_burst(size_t lo, size_t hi, int count, size_t *word, int *bit)
{
    size_t n = hi - lo; int got = 0;
    if (!n) return 0;
    unsigned char *used = calloc(n, 1);
    if (!used) return 0;
    for (uint64_t k = 0; got < count && got < (int)(n < 0x7fffffff ? n : 0x7fffffff); k++) {
        uint64_t g = ogen(0xB0B5, k);
        size_t x = (size_t)(g % n);
        if (used[x]) continue;
        used[x] = 1; word[got] = lo + x; bit[got] = (int)(g >> 58); got++;
    }
    free(used);
    return got;
}

#endif
