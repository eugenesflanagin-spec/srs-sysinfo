/* gpu_fill.h - 4.1: the input matrices of every matrix-multiply test (GPU Burnin and the GPU Compute comparison, all back ends),
 * in one place so the back ends and the fake runtime of the tests (tests/gpu_stub.c, which recomputes on the host) can never differ.
 *
 * Every element is 0 or 1, so every result is a whole number and can be checked exactly against the reference multiply.
 *   pattern A (sides up to GK_FILL_A_MAX = 4096, the pattern of SRS 2.x - 4.0; unchanged, so a 1024 result is the same work as before):
 *       m[i][k] = ((i*5 + k*3 + which) % 7) < 3
 *   pattern B (sides above 4096):
 *       m[i][k] = ((i*5 + k*3 + which) % 17) < 3
 * which = 0 for A (the left matrix), 1 for B (the right one).
 *
 * The bound (why FP16 stays exact): a result is C[i][j] = sum over k of A[i][k] * B[k][j] <= the number of ones in row i of A. Along a
 * row, k*3 runs through every residue once per MOD consecutive k (3 is coprime to 7 and to 17), and only 3 residues of MOD give a one,
 * so a row has at most 3 * ceil(n / MOD) ones. Pattern A: n = 4096 -> bound 3 * 586 = 1758 (largest result, counted: 1171); pattern
 * B: n = 8192 -> bound 3 * 482 = 1446 (counted: 482). Whole numbers up to 2048 are exact in half precision, and so is every partial
 * sum on the way (they only grow), so an FP16 multiply - with FP16 or FP32 accumulation - is exact up to GK_FILL_FP16_MAX = 8192.
 * Pattern A at 8192 has results up to 2341 (bound 3513): NOT exact, hence pattern B. MOD must be coprime to the multipliers 5 and 3: with 15,
 * 3j + 1 = 4 or 13 (mod 15) makes two of every five columns of B all zero (a much weaker check); 17 is prime.
 * tests/gpu_fill_unit.c checks the bound by brute force for n = 1024, 4096, 8192 and that no row of A and no column of B is all zero.
 *
 * Test switch: SRS_TESTING=1 + SRS_TEST_FILL_B=1 uses pattern B at every size (the tests' "tiny" large rows are 128 x 128).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_FILL_H
#define GPU_FILL_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define GK_FILL_A_MAX 4096          /* the largest side that uses pattern A */
#define GK_FILL_FP16_MAX 8192       /* the largest side an FP16 multiply stays exact at (replaces 4.0's cap of 2048) */
#define GK_FILL_MOD_A 7u
#define GK_FILL_MOD_B 17u

/* the pattern's modulus for side n: GK_FILL_MOD_A or GK_FILL_MOD_B */
static inline unsigned gk_fill_mod(size_t n)
{
    const char *t = getenv("SRS_TESTING"), *b = getenv("SRS_TEST_FILL_B");
    if (t && !strcmp(t, "1") && b && !strcmp(b, "1")) return GK_FILL_MOD_B;
    return n <= GK_FILL_A_MAX ? GK_FILL_MOD_A : GK_FILL_MOD_B;
}

/* one element (0 or 1) of matrix which (0 = A, 1 = B) at row i, column k, for the modulus gk_fill_mod(n) gave */
static inline int gk_fill_at(size_t i, size_t k, int which, unsigned mod)
{
    return ((i * 5 + k * 3 + (size_t)which) % mod) < 3;
}

/* fill the n x n matrix m (row-major) with pattern A or B. es = bytes per element: 8 double, 4 float, 2 half (IEEE binary16 bits:
   1.0 = 0x3C00). Vulkan keeps its FP16 inputs as float (es 4); the pattern depends on n only, never on es */
static inline void gk_fill(void *m, size_t n, size_t es, int which)
{
    unsigned mod = gk_fill_mod(n);
    size_t i, k;
    for (i = 0; i < n; i++)
        for (k = 0; k < n; k++) {
            int v = gk_fill_at(i, k, which, mod);
            if (es == 8) ((double *)m)[i * n + k] = v;
            else if (es == 2) ((uint16_t *)m)[i * n + k] = v ? 0x3C00 : 0;
            else ((float *)m)[i * n + k] = (float)v;
        }
}

#endif
