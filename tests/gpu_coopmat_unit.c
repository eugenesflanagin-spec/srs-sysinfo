/* tests/gpu_coopmat_unit.c - 4.2 part B: the shape choice, the block layout, the host check's sample positions and the half-precision
 * conversion of gpu_coopmat.h. CPU only, no Vulkan. The 16 x 16 x 16 cases (RADV's list as the drm-shim reported it for gfx1201, the
 * pinned subgroup sizes 32 and 64) are the only automated cover of that path: lavapipe offers 8 x 8 x 8 only.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_coopmat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (c) printf("  ok    "); else { printf("  FAIL  "); fails++; } printf(__VA_ARGS__); putchar('\n'); } while (0)

#define BF16 1000141000
#define E4M3 1000491002
#define E5M2 1000491003
#define N_(a) ((int)(sizeof(a) / sizeof((a)[0])))

static gk_cm_shape S(uint32_t m, uint32_t n, uint32_t k, int a, int b, int c, int r, int scope, int sat)
{
    gk_cm_shape s = { m, n, k, a, b, c, r, scope, sat };
    return s;
}

/* RADV on gfx1201, as listed by the drm-shim (tools/vk-isa-dump --coopmat): the one SRS uses is index 18 */
static const gk_cm_shape radv[20] = {
    { 16, 16, 16, E4M3, E4M3, 1, 1, 3, 0 }, { 16, 16, 16, E4M3, E5M2, 1, 1, 3, 0 }, { 16, 16, 16, E5M2, E4M3, 1, 1, 3, 0 },
    { 16, 16, 16, E5M2, E5M2, 1, 1, 3, 0 }, { 16, 16, 16, 7, 7, 9, 9, 3, 0 }, { 16, 16, 16, 7, 7, 5, 5, 3, 0 },
    { 16, 16, 16, 7, 7, 5, 5, 3, 1 }, { 16, 16, 16, 7, 3, 9, 9, 3, 0 }, { 16, 16, 16, 7, 3, 5, 5, 3, 0 },
    { 16, 16, 16, 7, 3, 5, 5, 3, 1 }, { 16, 16, 16, 3, 7, 9, 9, 3, 0 }, { 16, 16, 16, 3, 7, 5, 5, 3, 0 },
    { 16, 16, 16, 3, 7, 5, 5, 3, 1 }, { 16, 16, 16, 3, 3, 9, 9, 3, 0 }, { 16, 16, 16, 3, 3, 5, 5, 3, 0 },
    { 16, 16, 16, 3, 3, 5, 5, 3, 1 }, { 16, 16, 16, 0, 0, 0, 0, 3, 0 }, { 16, 16, 16, BF16, BF16, BF16, BF16, 3, 0 },
    { 16, 16, 16, 0, 0, 1, 1, 3, 0 }, { 16, 16, 16, BF16, BF16, 1, 1, 3, 0 }
};

static void pick_cases(void)
{
    puts("== pick");
    {   /* the plan's short RADV list: F16 sums, F16 -> F32, BF16 -> F32, FP8 -> F32 */
        gk_cm_shape l[4] = { S(16, 16, 16, 0, 0, 0, 0, 3, 0), S(16, 16, 16, 0, 0, 1, 1, 3, 0), S(16, 16, 16, BF16, BF16, 1, 1, 3, 0),
                             S(16, 16, 16, E4M3, E4M3, 1, 1, 3, 0) };
        CHECK(gk_cm_pick(l, 4) == 1, "pick_radv (short list): index %d, want 1", gk_cm_pick(l, 4));
    }
    CHECK(gk_cm_pick(radv, N_(radv)) == 18, "pick_radv (all 20 entries as RADV lists them): index %d, want 18", gk_cm_pick(radv, N_(radv)));
    {
        gk_cm_shape l[4] = { S(8, 8, 8, 0, 0, 0, 0, 3, 0), S(8, 8, 8, 0, 0, 1, 1, 3, 0), S(8, 8, 8, 7, 7, 9, 9, 3, 0), S(8, 8, 8, 3, 3, 5, 5, 3, 0) };
        CHECK(gk_cm_pick(l, 4) == 1, "pick_lavapipe: index %d, want 1", gk_cm_pick(l, 4));
    }
    {
        gk_cm_shape l[2] = { S(16, 8, 16, 0, 0, 1, 1, 3, 0), S(16, 16, 16, 0, 0, 1, 1, 3, 0) };
        gk_cm_shape one[1] = { S(16, 8, 16, 0, 0, 1, 1, 3, 0) };
        CHECK(gk_cm_pick(l, 2) == 1, "pick_nv_style: 16x8x16 then 16x16x16 -> %d, want 1", gk_cm_pick(l, 2));
        CHECK(gk_cm_pick(one, 1) == 0, "pick_nv_style: 16x8x16 only -> %d, want 0", gk_cm_pick(one, 1));
    }
    {
        gk_cm_shape l[3] = { S(8, 8, 8, 0, 0, 1, 1, 3, 0), S(16, 8, 16, 0, 0, 1, 1, 3, 0), S(8, 16, 16, 0, 0, 1, 1, 3, 0) };
        CHECK(gk_cm_pick(l, 3) == 1, "pick_largest: 8x8x8, 16x8x16, 8x16x16 -> %d, want 1 (largest, first of the tie)", gk_cm_pick(l, 3));
        gk_cm_shape r[2] = { S(16, 16, 16, 0, 0, 1, 1, 3, 1), S(16, 16, 16, 0, 0, 1, 1, 3, 0) };
        CHECK(gk_cm_pick(r, 2) == 1, "pick_skips_saturating: -> %d, want 1", gk_cm_pick(r, 2));
        gk_cm_shape k[2] = { S(8, 8, 32, 0, 0, 1, 1, 3, 0), S(8, 8, 8, 0, 0, 1, 1, 3, 0) };
        CHECK(gk_cm_pick(k, 2) == 0, "pick_k32: 8x8x32 beats 8x8x8 -> %d, want 0", gk_cm_pick(k, 2));
    }
    {
        gk_cm_shape a[1] = { S(8, 8, 8, 0, 0, 0, 0, 3, 0) };
        gk_cm_shape w[1] = { S(16, 16, 16, 0, 0, 1, 1, 2, 0) };
        gk_cm_shape sa[1] = { S(16, 16, 16, 0, 0, 1, 1, 3, 1) };
        gk_cm_shape m32[1] = { S(32, 8, 16, 0, 0, 1, 1, 3, 0) };
        gk_cm_shape k64[1] = { S(16, 16, 64, 0, 0, 1, 1, 3, 0) };
        gk_cm_shape bf[1] = { S(16, 16, 16, BF16, BF16, 1, 1, 3, 0) };
        gk_cm_shape mixed[1] = { S(16, 16, 16, 0, 0, 1, 0, 3, 0) };
        CHECK(gk_cm_pick(a, 1) == -1, "pick_none_fp16_sums_only");
        CHECK(gk_cm_pick(w, 1) == -1, "pick_none_workgroup_scope");
        CHECK(gk_cm_pick(sa, 1) == -1, "pick_none_saturating");
        CHECK(gk_cm_pick(m32, 1) == -1, "pick_none_m32");
        CHECK(gk_cm_pick(k64, 1) == -1, "pick_none_k64");
        CHECK(gk_cm_pick(bf, 1) == -1, "pick_none_bf16_only");
        CHECK(gk_cm_pick(mixed, 1) == -1, "pick_none_result_type_differs");
        CHECK(gk_cm_pick(a, 0) == -1, "pick_none_empty_list");
        CHECK(gk_cm_pick(NULL, 0) == -1, "pick_none_null_list");
    }
}

static gk_mx_layout L;
static int lay(size_t n, uint32_t m, uint32_t nn, uint32_t k, uint32_t sg, uint32_t sgmax, uint32_t maxl)
{
    gk_cm_shape s = S(m, nn, k, 0, 0, 1, 1, 3, 0);
    memset(&L, 0xAA, sizeof L);
    return gk_mx_layout_for(n, &s, sg, sgmax, maxl, &L);
}

static void layout_cases(void)
{
    puts("== layout");
    CHECK(lay(8192, 16, 16, 16, 64, 64, 1024) == 0 && L.side == 8192 && L.bm == 64 && L.bn == 64 && L.gx == 128 && L.gy == 128 && L.local == 256,
          "layout_16_sg64_8192: side %u bm %u bn %u gx %u gy %u local %u", L.side, L.bm, L.bn, L.gx, L.gy, L.local);
    CHECK(lay(8192, 16, 16, 16, 32, 32, 1024) == 0 && L.side == 8192 && L.bm == 64 && L.bn == 64 && L.gx == 128 && L.gy == 128 && L.local == 128,
          "layout_16_sg32_8192 (pinned 32): side %u bm %u bn %u gx %u gy %u local %u", L.side, L.bm, L.bn, L.gx, L.gy, L.local);
    CHECK(lay(8192, 8, 8, 8, 8, 8, 1024) == 0 && L.bm == 32 && L.bn == 32 && L.gx == 256 && L.gy == 256 && L.local == 32,
          "layout_8_sg8_8192: bm %u bn %u gx %u gy %u local %u", L.bm, L.bn, L.gx, L.gy, L.local);
    CHECK(lay(1024, 16, 8, 16, 32, 32, 1024) == 0 && L.bm == 64 && L.bn == 32 && L.gx == 32 && L.gy == 16 && L.local == 128,
          "layout_16x8x16 at 1024: bm %u bn %u gx %u gy %u local %u", L.bm, L.bn, L.gx, L.gy, L.local);
    CHECK(lay(100, 8, 8, 8, 8, 8, 1024) == 0 && L.side == 64, "layout_round_100 -> side %u, want 64", L.side);
    CHECK(lay(1040, 16, 16, 16, 32, 32, 1024) == 0 && L.side == 1024, "layout_round_1040 -> side %u, want 1024", L.side);
    CHECK(lay(1088, 16, 16, 16, 32, 32, 1024) == 0 && L.side == 1088 && L.gx == 17 && L.gy == 17, "layout_round_1088 -> side %u gx %u gy %u, want 1088 17 17", L.side, L.gx, L.gy);
    CHECK(lay(40, 8, 8, 8, 8, 8, 1024) == 0 && L.side == 64, "layout_round_40 -> side %u, want 64", L.side);
    CHECK(lay(64, 16, 16, 16, 32, 32, 1024) == 0 && L.side == 64 && L.gx == 1 && L.gy == 1, "layout_round_64 -> side %u, want 64", L.side);
    CHECK(lay(0, 16, 16, 16, 32, 32, 1024) == 0 && L.side == 64, "layout_round_0 -> side %u, want 64 (at least 64)", L.side);
    CHECK(lay(1024, 16, 16, 16, 0, 0, 1024) == -1, "layout_bad: sg 0");
    CHECK(lay(1024, 16, 16, 16, 32, 64, 1024) == 0 && L.local == 128, "layout_bad: sg 32 with sg_max 64 (local 128) is fine");
    /* the brief said sg 48 (local 192), but 192 = 3 x 64 IS a multiple of 64, so the rule accepts it; sg 24 (local 96) is the real refusal */
    CHECK(lay(1024, 16, 16, 16, 48, 64, 1024) == 0 && L.local == 192, "layout_bad: sg 48 with sg_max 64 (local 192 = 3 x 64) is accepted by the rule");
    CHECK(lay(1024, 16, 16, 16, 24, 64, 1024) == -1, "layout_bad: sg 24 with sg_max 64 (local 96, not a multiple of 64) does not fit");
    CHECK(lay(1024, 16, 16, 16, 64, 64, 255) == -1, "layout_bad: local 256 above max_local 255");
    CHECK(lay(1024, 16, 16, 16, 64, 64, 256) == 0, "layout: local 256 at max_local 256");
    CHECK(lay(1024, 16, 16, 16, 32, 0, 1024) == -1, "layout_bad: sg_max 0");
    CHECK(lay(1024, 0, 16, 16, 32, 32, 1024) == -1, "layout_bad: m 0");
    CHECK(gk_mx_layout_for(1024, NULL, 32, 32, 1024, &L) == -1, "layout_bad: no shape");
}

static void checkpos_case(size_t n, uint32_t m, uint32_t nn, uint32_t k, uint32_t sg)
{
    uint32_t i, row, col, bad_range = 0, dup = 0, cnt;
    unsigned char *seen;
    if (lay(n, m, nn, k, sg, sg, 1024)) { CHECK(0, "checkpos: no layout for %zu %ux%ux%u", n, m, nn, k); return; }
    cnt = L.bm * L.bn;
    seen = calloc(cnt, 1);
    for (i = 0; i < cnt; i++) {
        gk_mx_check_pos(&L, i, &row, &col);
        if (row >= L.side || col >= L.side) { bad_range++; continue; }
        if (seen[(row % L.bm) * L.bn + (col % L.bn)]++) dup++;
    }
    CHECK(!bad_range && !dup, "checkpos_cover %ux%ux%u at %zu (block %u x %u): %u positions, %u outside, %u repeated", m, nn, k, n, L.bm, L.bn, cnt, bad_range, dup);
    {   /* the block moves around the matrix: more than one block row and column is visited when the matrix has more than one */
        uint32_t r0, c0, r1, c1, moved = 0;
        for (i = 0; i + 1 < cnt; i++) {
            gk_mx_check_pos(&L, i, &r0, &c0);
            gk_mx_check_pos(&L, i + 1, &r1, &c1);
            if (r0 / L.bm != r1 / L.bm || c0 / L.bn != c1 / L.bn) { moved = 1; break; }
        }
        CHECK(moved == (L.side > L.bm || L.side > L.bn), "checkpos_move at %zu: the sample block %s", n, moved ? "moves" : "stays");
    }
    free(seen);
}

/* M-1 (final review): the sample blocks are independent - the block row and the block column do not repeat together, so the
   bm x bn samples fall in many blocks, not just side / bm of them. Expected (gpu_coopmat.h: with S = side / bm = side / bn and
   7 not dividing S, min(S x S, bm x bn) blocks): 16 x 16 x 16 at 1024 = all 256 blocks, at 8192 = 4096 (each sample its own block);
   8 x 8 x 8 at 128 = all 16 blocks. The old formula reached only S: 16, 128 and 4 */
static void checkpos_blocks_case(size_t n, uint32_t m, uint32_t nn, uint32_t k, uint32_t sg, uint32_t want)
{
    uint32_t i, row, col, cnt, sr, sc, d = 0;
    unsigned char *seen;
    if (lay(n, m, nn, k, sg, sg, 1024)) { CHECK(0, "checkpos_blocks: no layout for %zu %ux%ux%u", n, m, nn, k); return; }
    cnt = L.bm * L.bn;
    sr = L.side / L.bm;
    sc = L.side / L.bn;
    seen = calloc((size_t)sr * sc, 1);
    for (i = 0; i < cnt; i++) {
        gk_mx_check_pos(&L, i, &row, &col);
        if (row >= L.side || col >= L.side) continue;   /* (checkpos_cover counts these) */
        if (!seen[(size_t)(row / L.bm) * sc + col / L.bn]) { seen[(size_t)(row / L.bm) * sc + col / L.bn] = 1; d++; }
    }
    CHECK(d == want && d > sr, "checkpos_blocks %ux%ux%u at %zu: %u different blocks of %u x %u, want %u (more than side / bm = %u)",
          m, nn, k, n, d, sr, sc, want, sr);
    free(seen);
}

static void half_cases(void)
{
    puts("== half");
    CHECK(gk_half_to_d(0x3C00) == 1.0, "half 0x3C00 = 1");
    CHECK(gk_half_to_d(0) == 0.0, "half 0 = 0");
    CHECK(gk_half_to_d(0x6400) == 1024.0, "half 0x6400 = 1024");
    CHECK(gk_half_to_d(0x66DE) == 1758.0, "half 0x66DE = 1758 (the 4.1 pattern A bound)");
    CHECK(gk_half_to_d(0x67FF) == 2047.0, "half 0x67FF = 2047");
    CHECK(gk_half_to_d(0xBC00) == -1.0, "half 0xBC00 = -1");
    CHECK(gk_half_to_d(0x0001) == 1.0 / 16777216.0, "half smallest subnormal = 2^-24");
    CHECK(gk_half_to_d(0x3800) == 0.5, "half 0x3800 = 0.5");
    CHECK(gk_half_to_d(0x7C00) > 1e300 && gk_half_to_d(0xFC00) < -1e300, "half infinities are huge, never a small number");
    CHECK(gk_half_to_d(0xFFFF) != gk_half_to_d(0xFFFF), "half NaN is not equal to itself (an untouched 0xFFFF output never matches a sum)");
    {   /* every whole number 0 .. 2048 is exact: build the half from the number */
        int v, bad = 0;
        for (v = 1; v <= 2048; v++) {
            int e = 0, t = v;
            uint16_t h;
            while (t >= 2) { t >>= 1; e++; }
            h = (uint16_t)(((e + 15) << 10) | (((v << 10) >> e) & 1023));
            if (gk_half_to_d(h) != (double)v) bad++;
        }
        CHECK(!bad, "every whole number 1 .. 2048 converts exactly (%d wrong)", bad);
    }
}

int main(void)
{
    pick_cases();
    layout_cases();
    puts("== check positions");
    checkpos_case(1024, 16, 16, 16, 32);
    checkpos_case(8192, 16, 16, 16, 32);
    checkpos_case(8192, 16, 16, 16, 64);
    checkpos_case(64, 8, 8, 8, 8);
    checkpos_case(128, 8, 8, 8, 8);
    checkpos_case(1024, 16, 8, 16, 32);
    checkpos_blocks_case(1024, 16, 16, 16, 32, 256);
    checkpos_blocks_case(8192, 16, 16, 16, 32, 4096);
    checkpos_blocks_case(128, 8, 8, 8, 8, 16);
    half_cases();
    if (fails) { printf("gpu-coopmat-unit: %d of %d checks FAILED\n", fails, checks); return 1; }
    printf("gpu-coopmat-unit: all %d checks passed\n", checks);
    return 0;
}
