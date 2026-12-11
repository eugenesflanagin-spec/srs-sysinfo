/* tests/gpu_fill_unit.c - 4.1: the input matrices of every matrix-multiply test (gpu_fill.h): patterns A and B, the largest result by
 * brute force for n = 1024, 4096 and 8192 (<= 2048, so FP16 stays exact) and no row of A or column of B all zero. CPU only.
 *
 * The brute force is exact but cheap: A[i][k] depends on (i mod MOD, k) and B[k][j] on (k, j mod MOD), so C[i][j] depends only on
 * (i mod MOD, j mod MOD); every one of the MOD x MOD classes is summed over the whole k = 0 .. n-1 (17 x 17 x 8192 steps at most). A full
 * n x n x n multiply of gk_fill's own output at small sides checks that shortcut (and gk_fill itself) once.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_fill.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (c) printf("  ok    "); else { printf("  FAIL  "); fails++; } printf(__VA_ARGS__); putchar('\n'); } while (0)

/* the largest result of the n x n multiply with modulus mod, by residue class; also the row / column with the fewest ones */
static long max_result(size_t n, unsigned mod, long *min_row_ones, long *min_col_ones)
{
    long best = 0, rmin = -1, cmin = -1;
    size_t i, j, k, lim = n < mod ? n : mod;
    for (i = 0; i < lim; i++) {
        long ones = 0;
        for (k = 0; k < n; k++) ones += gk_fill_at(i, k, 0, mod);
        if (rmin < 0 || ones < rmin) rmin = ones;
    }
    for (j = 0; j < lim; j++) {
        long ones = 0;
        for (k = 0; k < n; k++) ones += gk_fill_at(k, j, 1, mod);
        if (cmin < 0 || ones < cmin) cmin = ones;
    }
    for (i = 0; i < lim; i++)
        for (j = 0; j < lim; j++) {
            long s = 0;
            for (k = 0; k < n; k++) s += gk_fill_at(i, k, 0, mod) & gk_fill_at(k, j, 1, mod);
            if (s > best) best = s;
        }
    *min_row_ones = rmin;
    *min_col_ones = cmin;
    return best;
}

/* the same largest result from gk_fill's float output, a full multiply */
static long max_full(size_t n)
{
    float *a = malloc(n * n * sizeof *a), *b = malloc(n * n * sizeof *b);
    long best = -1;
    size_t i, j, k;
    if (!a || !b) { free(a); free(b); return -1; }
    gk_fill(a, n, 4, 0);
    gk_fill(b, n, 4, 1);
    best = 0;
    for (i = 0; i < n; i++)
        for (j = 0; j < n; j++) {
            float s = 0;
            for (k = 0; k < n; k++) s += a[i * n + k] * b[k * n + j];
            if ((long)s > best) best = (long)s;
        }
    free(a); free(b);
    return best;
}

static void size_case(size_t n, unsigned mod, const char *pat)
{
    long rmin, cmin, mx = max_result(n, mod, &rmin, &cmin), bound = 3 * (long)((n + mod - 1) / mod);
    CHECK(mx <= bound, "n = %zu, pattern %s (mod %u): largest result %ld <= the bound 3 * ceil(n / %u) = %ld", n, pat, mod, mx, mod, bound);
    if (mod == gk_fill_mod(n))
        CHECK(mx <= 2048, "n = %zu: the pattern gk_fill uses here keeps every result <= 2048 (exact in FP16): %ld", n, mx);
    else
        printf("  info  n = %zu, pattern %s is not the one used at this size: largest result %ld%s\n", n, pat, mx, mx > 2048 ? " (> 2048: not exact in FP16)" : "");
    CHECK(rmin > 0 && cmin > 0, "n = %zu, pattern %s: no row of A and no column of B is all zero (fewest ones: row %ld, column %ld)", n, pat, rmin, cmin);
}

int main(void)
{
    size_t n;
    unsetenv("SRS_TEST_FILL_B");
    puts("== gpu_fill.h: which pattern at which size");
    CHECK(gk_fill_mod(1024) == GK_FILL_MOD_A && gk_fill_mod(GK_FILL_A_MAX) == GK_FILL_MOD_A, "pattern A (mod 7) up to %d", GK_FILL_A_MAX);
    CHECK(gk_fill_mod(GK_FILL_A_MAX + 1) == GK_FILL_MOD_B && gk_fill_mod(GK_FILL_FP16_MAX) == GK_FILL_MOD_B, "pattern B (mod 17) above it, up to %d", GK_FILL_FP16_MAX);
    setenv("SRS_TEST_FILL_B", "1", 1);
    unsetenv("SRS_TESTING");
    CHECK(gk_fill_mod(128) == GK_FILL_MOD_A, "SRS_TEST_FILL_B=1 alone (no SRS_TESTING=1) changes nothing");
    setenv("SRS_TESTING", "1", 1);
    CHECK(gk_fill_mod(128) == GK_FILL_MOD_B, "SRS_TESTING=1 + SRS_TEST_FILL_B=1: pattern B at 128 too");
    unsetenv("SRS_TEST_FILL_B");
    unsetenv("SRS_TESTING");

    puts("== pattern A is the pattern of SRS 2.x - 4.0 (a 1024 result is the same work as before)");
    {
        int same = 1;
        size_t i, k;
        for (i = 0; i < 64; i++) for (k = 0; k < 64; k++)
            if (gk_fill_at(i, k, 0, gk_fill_mod(1024)) != (int)(((i * 5 + k * 3 + 0) % 7) < 3) || gk_fill_at(i, k, 1, gk_fill_mod(1024)) != (int)(((i * 5 + k * 3 + 1) % 7) < 3)) same = 0;
        CHECK(same, "gk_fill_at at 1024 = ((i*5 + k*3 + which) %% 7) < 3");
    }
    puts("== gk_fill: one pattern, three element sizes");
    {
        uint16_t hm[4 * 4];
        float fm[4 * 4];
        double dm[4 * 4];
        int ok = 1, i;
        gk_fill(hm, 4, 2, 1); gk_fill(fm, 4, 4, 1); gk_fill(dm, 4, 8, 1);
        for (i = 0; i < 16; i++) {
            int v = gk_fill_at((size_t)i / 4, (size_t)i % 4, 1, gk_fill_mod(4));
            if (hm[i] != (v ? 0x3C00 : 0) || fm[i] != (float)v || dm[i] != (double)v) ok = 0;
        }
        CHECK(ok, "half (0x3C00 = 1.0), float and double hold the same 0 / 1 pattern");
    }

    puts("== the largest result (brute force by residue class), cross-checked with a full multiply of gk_fill's output");
    for (n = 16; n <= 160; n += 48) {
        long rmin, cmin, a = max_result(n, gk_fill_mod(n), &rmin, &cmin), b = max_full(n);
        CHECK(a == b, "n = %zu: residue-class maximum %ld = full multiply %ld", n, a, b);
    }
    setenv("SRS_TESTING", "1", 1); setenv("SRS_TEST_FILL_B", "1", 1);
    {
        long rmin, cmin, a = max_result(128, GK_FILL_MOD_B, &rmin, &cmin), b = max_full(128);
        CHECK(a == b, "n = 128, pattern B forced (the tests' tiny large rows): residue-class maximum %ld = full multiply %ld", a, b);
    }
    unsetenv("SRS_TEST_FILL_B"); unsetenv("SRS_TESTING");

    puts("== n = 1024, 2048, 4096, 8192");
    size_case(1024, GK_FILL_MOD_A, "A");
    size_case(2048, GK_FILL_MOD_A, "A");
    size_case(4096, GK_FILL_MOD_A, "A");
    size_case(8192, GK_FILL_MOD_A, "A");
    size_case(8192, GK_FILL_MOD_B, "B");
    {
        long rmin, cmin;
        CHECK(max_result(8192, GK_FILL_MOD_A, &rmin, &cmin) > 2048, "pattern A at 8192 would NOT be exact in FP16 (why pattern B exists)");
        /* 15 is not coprime to 5 and 3: whole columns of B are zero - the weaker check the header warns about */
        CHECK(max_result(1024, 15, &rmin, &cmin) >= 0 && cmin == 0, "a modulus of 15 would leave columns of B all zero (fewest ones in a column: %ld)", cmin);
    }
    printf("gpu-fill-unit: %s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
