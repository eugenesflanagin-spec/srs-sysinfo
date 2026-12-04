/* cpu_loads.h - the checked single-core loads shared by Stress & Burnin and the Core Cycler.
 * Each pass runs about a quarter of a second (or until the run flag changes) and counts wrong results.
 * One cl_state per worker thread, used from that thread only (allocate it after pinning: the memory is then local).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_LOADS_H
#define SRS_CPU_LOADS_H

#include <stdint.h>

enum { CL_INT, CL_FP, CL_AVX2, CL_AVX512, CL_SHA, CL_STEPS, CL_N };
extern const char *const cl_id[CL_N];     /* "int", "fp", "avx2", "avx512", "sha", "steps" */
extern const char *const cl_name[CL_N];   /* "Integer", "Floating point", "AVX2", "AVX-512", "SHA-256", "Idle-to-load steps" */

/* AVX2 needs avx2 + fma, AVX-512 needs avx512f; the others run everywhere */
int cl_available(int load);

typedef struct cl_state cl_state;
cl_state *cl_new(int load, uint64_t seed);   /* NULL = not available here or out of memory */
void cl_free(cl_state *s);
/* one checked pass; returns the seconds it took and adds the wrong results to *bad.
   CL_STEPS = a 0.25 s integer burst, then 0.5 s idle (about 0.75 s). Test hook: SRS_TESTING=1 and
   SRS_TEST_CYCLER_FAULT=<load id> makes that load's next pass report exactly 1 bad result. */
double cl_pass(cl_state *s, volatile int *run, long *bad);

/* the Core Cycler's loads: a fixed seed (CL_CHECKED_SEED) and answers known when SRS is built, so a core that computes
   the SAME wrong result every time still fails (cl_new takes its reference from the first result, which that core
   computed itself). Integer and Idle-to-load steps compare every sweep, SHA-256 every digest, with the known answer
   from the very first pass; the floating-point and vector loads check themselves as with cl_new. Stress & Burnin keeps
   cl_new. Test hook: SRS_TESTING=1 and SRS_TEST_CYCLER_KAT=wrong makes the known answers wrong (a core that is always
   wrong the same way). */
#define CL_CHECKED_SEED 1
cl_state *cl_new_checked(int load);

/* the integer load's checksum for one sweep of its 64 KiB buffer (what every later sweep must equal; used by the tests) */
uint64_t cl_int_checksum(uint64_t seed);

/* the Stress & Burnin SHA-256 and square-root loads (moved here from burner.c unchanged) */
#define SHA_BLOCK 65536
#define SQRT_N 4096
double cl_sha_pass(const unsigned char *blk, const char *want, volatile int *run, long *bad, double *secs);
double cl_sqrt_pass(volatile int *run, long *bad, double *secs, long seed);

#endif
