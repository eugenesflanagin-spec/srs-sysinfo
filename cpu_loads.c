/* cpu_loads.c - checked single-core loads (see cpu_loads.h).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_loads.h"
#include "bench.h"           /* sha256_hex */
#include "bench_compute.h"   /* cp_burn_*: the floating-point and vector loads */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

const char *const cl_id[CL_N] = { "int", "fp", "avx2", "avx512", "sha", "steps" };
const char *const cl_name[CL_N] = { "Integer", "Floating point", "AVX2", "AVX-512", "SHA-256", "Idle-to-load steps" };

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* ----------------------------------------------------------------------
 * moved unchanged from burner.c: SHA-256 and square roots
 * ---------------------------------------------------------------------- */

/* SHA-256 of the same 64 KB block over and over (the CPU's SHA instructions when it has them);
   every digest must equal the first one */
double cl_sha_pass(const unsigned char *blk, const char *want, volatile int *run, long *bad, double *secs)
{
    double t0 = now_s(), t;
    long n = 0;
    char hex[65];
    do {
        sha256_hex(blk, SHA_BLOCK, hex);
        if (memcmp(hex, want, 64)) (*bad)++;
        n++;
        t = now_s();
    } while (*run == 1 && t - t0 < 0.25);
    *secs = t - t0;
    return (double)n * SHA_BLOCK;
}

/* square roots of perfect squares: sqrt is exact in IEEE double for these, so every result must be
   the whole number it started from */
double cl_sqrt_pass(volatile int *run, long *bad, double *secs, long seed)
{
    static __thread double sq[SQRT_N];
    double t0 = now_s(), t;
    long n = 0, k, base = 1 + (seed & 0xFFFFF);
    for (k = 0; k < SQRT_N; k++) sq[k] = (double)(base + k) * (double)(base + k);
    do {
        long wrong = 0;
        __asm__ __volatile__("" ::: "memory");   /* the inputs never change: make every pass really compute */
        for (k = 0; k < SQRT_N; k++)
            if (sqrt(sq[k]) != (double)(base + k)) wrong++;
        *bad += wrong;
        n += SQRT_N;
        t = now_s();
    } while (*run == 1 && t - t0 < 0.25);
    *secs = t - t0;
    return (double)n;
}

/* ----------------------------------------------------------------------
 * integer load: a xorshift / multiply mix chain over a 64 KiB buffer
 * ---------------------------------------------------------------------- */
#define INT_WORDS 8192   /* 64 KiB */

static void int_fill(uint64_t *buf, uint64_t seed)   /* splitmix64 */
{
    uint64_t s = seed;
    int i;
    for (i = 0; i < INT_WORDS; i++) {
        uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        buf[i] = z ^ (z >> 31);
    }
}

static uint64_t int_sweep(const uint64_t *buf, uint64_t seed)
{
    uint64_t x = seed ^ 0x243F6A8885A308D3ULL;
    int i;
    __asm__ __volatile__("" ::: "memory");   /* the buffer never changes: make every sweep really compute */
    for (i = 0; i < INT_WORDS; i++) {
        x ^= buf[i];
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        x *= 0x2545F4914F6CDD1DULL;
    }
    return x;
}

uint64_t cl_int_checksum(uint64_t seed)
{
    uint64_t *buf = malloc(INT_WORDS * sizeof *buf), r;
    if (!buf) return 0;
    int_fill(buf, seed);
    r = int_sweep(buf, seed);
    free(buf);
    return r;
}

/* ----------------------------------------------------------------------
 * the load objects
 * ---------------------------------------------------------------------- */
struct cl_state {
    int load;
    int fault_done;                 /* the test hook fires once */
    uint64_t seed, ref;
    int have_ref;
    uint64_t *buf;                  /* CL_INT, CL_STEPS */
    void *mm;                       /* CL_FP, CL_AVX2, CL_AVX512 */
    unsigned char *blk;             /* CL_SHA */
    char want[65];
};

int cl_available(int load)
{
    switch (load) {
    case CL_INT: case CL_SHA: case CL_STEPS: case CL_FP: return 1;
    case CL_AVX2: return cp_isa_ok(CP_ISA_AVX2);
    case CL_AVX512: return cp_isa_ok(CP_ISA_AVX512);
    default: return 0;
    }
}

void cl_free(cl_state *s)
{
    if (!s) return;
    free(s->buf);
    free(s->blk);
    cp_burn_free(s->mm);
    free(s);
}

cl_state *cl_new(int load, uint64_t seed)
{
    cl_state *s;
    size_t i;
    if (load < 0 || load >= CL_N || !cl_available(load)) return NULL;
    if (!(s = calloc(1, sizeof *s))) return NULL;
    s->load = load;
    s->seed = seed;
    switch (load) {
    case CL_INT: case CL_STEPS:
        if (!(s->buf = malloc(INT_WORDS * sizeof *s->buf))) break;
        int_fill(s->buf, seed);
        return s;
    case CL_FP: case CL_AVX2: case CL_AVX512:
        /* "Floating point" = the plain SSE2 path (the vector loads have their own); plain C where there is no SSE2 */
        s->mm = cp_burn_new_isa(load == CL_AVX2 ? CP_ISA_AVX2 : load == CL_AVX512 ? CP_ISA_AVX512 :
                                cp_isa_ok(CP_ISA_SSE2) ? CP_ISA_SSE2 : CP_ISA_C);
        if (s->mm) return s;
        break;
    case CL_SHA:
        if (!(s->blk = malloc(SHA_BLOCK))) break;
        for (i = 0; i < SHA_BLOCK; i++) s->blk[i] = (unsigned char)(i * 131 + (i >> 8) * 7 + 0x5A);
        sha256_hex(s->blk, SHA_BLOCK, s->want);
        return s;
    }
    cl_free(s);
    return NULL;
}

static double int_pass(cl_state *s, volatile int *run, long *bad)
{
    double t0 = now_s(), t;
    do {
        uint64_t r = int_sweep(s->buf, s->seed);
        if (!s->have_ref) { s->ref = r; s->have_ref = 1; }   /* the first sweep is the reference, like the SHA load */
        else if (r != s->ref) (*bad)++;
        t = now_s();
    } while (*run == 1 && t - t0 < 0.25);
    return t - t0;
}

/* sleep up to secs, in short slices so a stop is noticed quickly */
static void idle(double secs, volatile int *run)
{
    double t0 = now_s();
    while (*run == 1 && now_s() - t0 < secs) usleep(10000);
}

/* does the hook ask for a fault in this load? (SRS_TESTING=1 only; one result, once per state) */
static int fault_wanted(cl_state *s)
{
    const char *t = getenv("SRS_TESTING"), *f = getenv("SRS_TEST_CYCLER_FAULT");
    if (s->fault_done || !t || strcmp(t, "1") || !f || strcmp(f, cl_id[s->load])) return 0;
    s->fault_done = 1;
    return 1;
}

double cl_pass(cl_state *s, volatile int *run, long *bad)
{
    double secs = 0;
    long b = 0;
    if (!s) return 0;
    switch (s->load) {
    case CL_INT: secs = int_pass(s, run, &b); break;
    case CL_STEPS: {
        double t0 = now_s();
        int_pass(s, run, &b);
        idle(0.5, run);
        secs = now_s() - t0;
        break;
    }
    case CL_FP: case CL_AVX2: case CL_AVX512: {
        double t0 = now_s(), t;
        do { cp_burn_step(s->mm, &b); t = now_s(); } while (*run == 1 && t - t0 < 0.25);
        secs = t - t0;
        break;
    }
    case CL_SHA: cl_sha_pass(s->blk, s->want, run, &b, &secs); break;
    }
    if (fault_wanted(s)) b++;
    *bad += b;
    return secs;
}

/* ----------------------------------------------------------------------
 * the Core Cycler's loads: answers known when SRS is built (see cpu_loads.h)
 * ---------------------------------------------------------------------- */
/* cl_int_checksum(1): the same value tests/cycler_unit.c t_load_int_known checks against an independent Python version */
#define INT_KNOWN_SEED1 0xac9fcfeacb97bf03ULL
/* SHA-256 of the SHA load's 64 KiB block (byte i = (i * 131 + (i >> 8) * 7 + 0x5A) mod 256; the block does not depend on
   the seed), worked out with Python: hashlib.sha256(bytes((i*131+(i>>8)*7+0x5A)&0xFF for i in range(65536))).hexdigest()
   (tests/cycler_unit.c t_load_known_answers checks that sha256_hex gives the same) */
static const char sha_known[65] = "e4b122d6ffb1110d8870e7702c56e2e43ab94e537691864b565451df7b30d2d7";

cl_state *cl_new_checked(int load)
{
    const char *t = getenv("SRS_TESTING"), *k = getenv("SRS_TEST_CYCLER_KAT");
    int wrong = t && !strcmp(t, "1") && k && !strcmp(k, "wrong");
    cl_state *s = cl_new(load, CL_CHECKED_SEED);
    if (!s) return NULL;
    if (load == CL_INT || load == CL_STEPS) {
        s->ref = INT_KNOWN_SEED1 ^ (wrong ? 1u : 0u);   /* every sweep, the first one too, must give the known answer */
        s->have_ref = 1;
    } else if (load == CL_SHA) {
        memcpy(s->want, sha_known, sizeof s->want);   /* not the digest this core worked out in cl_new */
        if (wrong) s->want[0] = s->want[0] == '0' ? '1' : '0';
    }
    return s;
}
