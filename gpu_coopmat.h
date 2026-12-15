/* gpu_coopmat.h - 4.2 part B: the cooperative-matrix ("matrix units") shape choice and block layout of the Vulkan GPU Compute row,
 * as pure functions with no Vulkan types, so the numbers can be unit-tested (tests/gpu_coopmat_unit.c) for shapes the automated tests
 * can never run: lavapipe offers 8 x 8 x 8 only, RADV 16 x 16 x 16 (run on a real card in the owner's tests of 2026-12-14).
 *
 * The shape: SRS multiplies FP16 inputs and keeps the sums in FP32 (A = B = FLOAT16, C = Result = FLOAT32, subgroup scope, not
 * saturating). Only FP32 sums are asked for, by choice: they are exact and the same as the vendor-library row's, and a driver need
 * not offer FP16 sums (RADV does offer them; lavapipe too). They are converted to FP16 OUTSIDE the cooperative matrix when stored.
 * The tile sizes M, N must be 8 or 16, K 8, 16 or 32, which the one shader (shaders/gpu/gemm16mx.comp) takes as specialization
 * constants. A 16 x 16 x 16 shape is preferred; otherwise the biggest tile.
 *
 * The block: one workgroup is GK_MX_SUBGROUPS = 4 subgroups in a 2 x 2 arrangement, and each subgroup computes 2 x 2 tiles of C.
 * So a workgroup's block of C is (2 x 2 x m) rows by (2 x 2 x n) columns: bm = 4m, bn = 4n (64 x 64 at 16 x 16 x 16, 32 x 32 at
 * 8 x 8 x 8). The local size is 4 x the subgroup size (128 at a pinned subgroup size of 32). The matrix side that runs is rounded
 * down to a multiple of GK_MX_SIDE_STEP = 64 (and is at least 64), so it is a whole number of blocks for every shape allowed here
 * (bm and bn are 32 or 64, and 64 is a multiple of both); the caller reports the side that actually ran.
 * A pinned subgroup size (sg_max = sg) keeps the local size a whole number of subgroups; when the size is not pinned the driver may
 * pick any size up to sg_max, so local must be a multiple of sg_max or it is refused rather than guessed.
 *
 * The host check: it cannot afford the whole n^3 sum at 8192, so gk_mx_check_pos picks bm x bn sample positions that cover every
 * position of a block once, in blocks spread over the matrix (see there).
 *
 * Static inline only; <stdint.h> and <stddef.h>. SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_COOPMAT_H
#define GPU_COOPMAT_H

#include <stddef.h>
#include <stdint.h>

#define GK_CT_F16 0                  /* VkComponentTypeKHR FLOAT16 */
#define GK_CT_F32 1                  /* FLOAT32 */
#define GK_CM_SCOPE_SUBGROUP 3       /* VkScopeKHR SUBGROUP */
#define GK_MX_SUBGROUPS 4            /* subgroups per workgroup: 2 x 2, each 2 x 2 tiles */
#define GK_MX_SIDE_STEP 64           /* the matrix side is rounded down to a multiple of this (min 64) */

typedef struct { uint32_t m, n, k; int a, b, c, r, scope, sat; } gk_cm_shape;   /* one VkCooperativeMatrixPropertiesKHR, as numbers */
typedef struct { uint32_t side, bm, bn, gx, gy, local; } gk_mx_layout;           /* side = n that runs; bm x bn = one workgroup's block */

/* index of the shape SRS uses, or -1: a = b = F16, c = r = F32, scope subgroup, not saturating, m and n in {8, 16}, k in {8, 16, 32};
   16 x 16 x 16 first, else the largest m*n*k, ties = the first listed */
static inline int gk_cm_pick(const gk_cm_shape *l, int nl)
{
    int i, best = -1;
    uint32_t bestv = 0;
    if (!l) return -1;
    for (i = 0; i < nl; i++) {
        const gk_cm_shape *s = &l[i];
        uint32_t v;
        if (s->a != GK_CT_F16 || s->b != GK_CT_F16 || s->c != GK_CT_F32 || s->r != GK_CT_F32 || s->scope != GK_CM_SCOPE_SUBGROUP || s->sat) continue;
        if ((s->m != 8 && s->m != 16) || (s->n != 8 && s->n != 16) || (s->k != 8 && s->k != 16 && s->k != 32)) continue;
        if (s->m == 16 && s->n == 16 && s->k == 16) return i;
        v = s->m * s->n * s->k;
        if (v > bestv) { bestv = v; best = i; }
    }
    return best;
}

/* 0 ok, -1 does not fit: bm = 4m, bn = 4n, side = n_req rounded down to a multiple of 64 (at least 64), gx = side / bn, gy = side / bm,
   local = GK_MX_SUBGROUPS * sg; -1 when sg == 0, local % sg_max != 0, or local > max_local. A pinned subgroup size passes sg_max = sg */
static inline int gk_mx_layout_for(size_t n_req, const gk_cm_shape *s, uint32_t sg, uint32_t sg_max, uint32_t max_local, gk_mx_layout *o)
{
    size_t side;
    uint32_t local;
    if (!s || !o || !s->m || !s->n || s->m > 16 || s->n > 16 || !sg || !sg_max || sg > 1024) return -1;
    local = GK_MX_SUBGROUPS * sg;
    if (local % sg_max || local > max_local) return -1;
    side = n_req - n_req % GK_MX_SIDE_STEP;
    if (side < GK_MX_SIDE_STEP) side = GK_MX_SIDE_STEP;
    if (side > 0x40000000u) return -1;
    o->side = (uint32_t)side;
    o->bm = 4 * s->m;
    o->bn = 4 * s->n;
    o->gx = o->side / o->bn;
    o->gy = o->side / o->bm;
    o->local = local;
    return 0;
}

/* the host check's sample positions for a matrix-unit result: i = 0 .. bm*bn-1 gives a (row, col) inside side x side whose
   (row % bm, col % bn) is position i of the block, in a block that moves around the matrix with i. With Sr = side / bm and
   Sc = side / bn: row = i / bn + bm * ((7 i) % Sr), col = i % bn + bn * ((13 i + i / Sc) % Sc). So every position of a block is
   checked once (4096 sums for a 64 x 64 block: cheap even at 8192), and a fault tied to one place in the block cannot pass.
   The "+ i / Sc" keeps the block row and the block column independent (without it both repeat every Sc steps and only Sc
   blocks are visited). Writing i = q Sc + r when Sr = Sc = S: the block row is 7 r mod S, the block column (13 r + q) mod S,
   so when 7 does not divide S the samples fall in min(S x S, bm x bn) different blocks: all 256 at 1024 and 4096 (each sample
   its own block) at 8192 for 16 x 16 x 16, all 16 at 128 for 8 x 8 x 8 (tests/gpu_coopmat_unit.c checks these). */
static inline void gk_mx_check_pos(const gk_mx_layout *L, uint32_t i, uint32_t *row, uint32_t *col)
{
    uint64_t sr = L->side / L->bm, sc = L->side / L->bn;
    uint64_t br = ((uint64_t)i * 7) % sr, bc = ((uint64_t)i * 13 + i / sc) % sc;
    *row = i / L->bn + L->bm * (uint32_t)br;
    *col = i % L->bn + L->bn * (uint32_t)bc;
}

/* IEEE binary16 bits -> double (whole numbers are exact). Infinity and NaN stay infinity and NaN, so a wrong or untouched output never
   equals a host sum (untouched = 0xFFFF, a NaN: gpuburn_vk.c fills both output buffers with it before the first multiply). */
static inline double gk_half_to_d(uint16_t h)
{
    int e = (h >> 10) & 31, s = h >> 15;
    double m = h & 1023, v;
    if (e == 0) v = m * (1.0 / 16777216.0);
    else if (e == 31) { v = m ? __builtin_nan("") : __builtin_inf(); }
    else v = (1.0 + m / 1024.0) * (e >= 15 ? (double)(1u << (e - 15)) : 1.0 / (double)(1u << (15 - e)));
    return s ? -v : v;
}

#endif
