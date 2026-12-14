/* gpuburn_vk.c - Vulkan back end of GPU Burnin and the GPU Compute comparison (see gpu_backend.h).
 * Own kernels only (the .comp files in shaders/gpu, SPIR-V in bench_gpu_spv.inc). Uses the shared Vulkan layer gpu_vk.c.
 * Errors are counted on the GPU: every GEMM result is compared with the first one by cmp.comp.
 * 4.1: the matrices come from gpu_fill.h (pattern A up to 4096, B above), so the comparison's large rows (4096 / 8192, FP16 too) stay
 * exact; in the comparison a large multiply is also checked against the free video memory and the time of one piece of GPU work.
 * 4.2: GV_OWN_MX, SRS's own FP16 kernel on the matrix units (shaders/gpu/gemm16mx.comp, VK_KHR_cooperative_matrix): FP16 buffers, the
 * shape and block layout of gpu_coopmat.h, a 2-D dispatch from the layout; only on a device opened for GPU Compute (want_mx).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gpu_backend.h"
#include "gpu_fill.h"
#include "gpu_vk.h"
#include "gpuburn_vram.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __linux__
#include "bench_gpu_spv.inc"

#define MEM_SEED 0x5EED1234u
#define MAXLAT 20000
/* 3.0, GPU Burnin's VRAM pattern load (GK_VRAM): the fill is cut into parts of at most 512 MiB (more than any GPU's last-
   level cache, so a part is read back from the memory chips, not from a cache), at most 64 of them */
#define VRAM_PART_MAX ((size_t)512 << 20)
#define VRAM_PARTS 64

struct gb_ctx {
    gvk_dev g;
    int kind, prec, ready;
    int fast;   /* GPU Burnin's register-blocked gemm32b / gemm64b (64 x 64 tiles), 2.4 */
    size_t n, es, bytes;
    gvk_buf a, b, c, ref, cnt, cntrb, sa, sb, rb;
    vki_Pipeline p1, p2, p3;
    vki_DescriptorSet s1, s2, s3, s4;
    uint32_t groups, seed, words;
    long prep_wrong, ticks;
    int verified;
    int cmp;          /* 4.1: opened by the GPU Compute comparison (vk_compare): FP16 up to GK_FILL_FP16_MAX, the memory and piece checks */
    double ref_s;     /* 4.1: wall seconds of the last GK_GEMM prep's reference multiply (0 = none / not known) */
    uint32_t gx, gy;  /* 4.2: the GK_GEMM grid (workgroups along x and y), set by prep_gemm for every variant */
    char note[480];   /* 4.2: gb_ops.note - GB_OWNMX_NOTE_FMT + GB_OWNMX_NOTE_SW (software renderer) or GB_OWNMX_NOTE_HW (a card) once a
                         GV_OWN_MX prep succeeded on this context, kept until close; else "". At most about 420 characters, so it fits
                         the comparison's "how it ran" line (gc_col.tune[480]) */
    char err[240];
    /* GK_VRAM: the parts of the fill, each with its set (binding 0 = the part, 1 = the counter), the pattern it holds now */
    gvk_buf vp[VRAM_PARTS];
    vki_DescriptorSet vs[VRAM_PARTS];
    uint32_t vseed[VRAM_PARTS], vmode[VRAM_PARTS];
    unsigned vchecks[VRAM_PARTS];     /* how often each part was read back (the test switch picks the pass by it) */
    int nparts, vnext, vwrong_test;   /* vwrong_test: the test switch's wrong values, put in once */
    size_t part;
};

static int vk_available(char *hint, size_t hn) { return gvk_load(hint, hn); }

static int vk_list(gb_info *out, int max, char *why, size_t wn)
{
    gpu_dev d[GPU_MAXDEV];
    int n = gpu_list(d, max < GPU_MAXDEV ? max : GPU_MAXDEV, why, wn), i;
    for (i = 0; i < n; i++) {
        gb_info *o = &out[i];
        memset(o, 0, sizeof *o);
        o->backend = GB_VULKAN;
        o->index = i;
        snprintf(o->label, sizeof o->label, "Vulkan");
        snprintf(o->device, sizeof o->device, "%.250s", d[i].name);
        snprintf(o->runtime, sizeof o->runtime, "Vulkan %s, driver %.120s", d[i].api, d[i].driver[0] ? d[i].driver : "not reported");
        snprintf(o->pci, sizeof o->pci, "%s", d[i].pci);
        snprintf(o->kind, sizeof o->kind, "%s", d[i].dtype == GPU_CPU ? "software renderer" : "GPU");
        o->mem_bytes = d[i].vram_bytes;
        o->is_cpu = d[i].dtype == GPU_CPU;
        o->discrete = d[i].dtype == GPU_DISCRETE;
        o->fp16 = d[i].fp16;
        o->fp64 = d[i].fp64;
    }
    return n;
}

static int vk_open(gb_ctx **cp, const gb_info *d, int software_only, char *why, size_t wn)
{
    gb_ctx *c = calloc(1, sizeof *c);
    if (!c) { snprintf(why, wn, "out of memory"); return -1; }
    /* (F10: the listed device, by PCI.) 4.2: cooperative matrices only for the GPU Compute comparison's copy (want_mx); GPU Burnin and
       GPU Benchmark get the device exactly as in 4.1 */
    if (gvk_open_ex(&c->g, d->index, d->pci, software_only, d->want_mx ? GVK_OPEN_COOPMAT : 0, why, wn)) { free(c); return -1; }
    *cp = c;
    return 0;
}

static void vk_release(gb_ctx *c)
{
    gvk_dev *g = &c->g;
    if (!c->ready) return;
    gvk_pipeline_free(g, c->p1); gvk_pipeline_free(g, c->p2); gvk_pipeline_free(g, c->p3);
    gvk_buf_free(g, &c->a); gvk_buf_free(g, &c->b); gvk_buf_free(g, &c->c); gvk_buf_free(g, &c->ref);
    gvk_buf_free(g, &c->cnt); gvk_buf_free(g, &c->cntrb); gvk_buf_free(g, &c->sa); gvk_buf_free(g, &c->sb); gvk_buf_free(g, &c->rb);
    {
        int i;
        for (i = 0; i < c->nparts; i++) gvk_buf_free(g, &c->vp[i]);
        c->nparts = 0;
    }
    c->p1 = c->p2 = c->p3 = 0;
    c->ready = 0;
}

static void vk_close(gb_ctx *c)
{
    if (!c) return;
    vk_release(c);
    gvk_close(&c->g);
    if (!c->g.abandoned) free(c);   /* an abandoned device may still be in use by the GPU: its memory stays */
}

static const char *vk_error(gb_ctx *c) { return c->err[0] ? c->err : c->g.err; }

static int map_rc(gb_ctx *c, int rc)
{
    if (!rc) return GBP_OK;
    snprintf(c->err, sizeof c->err, "%s", c->g.err);
    return rc == -2 ? GBP_HUNG : rc == -3 ? GBP_LOST : GBP_ERROR;
}

static uint32_t clamp_groups(gb_ctx *c, uint32_t want)
{
    if (want > c->g.max_groups) want = c->g.max_groups;
    return want ? want : 1;
}

/* ---- helpers shared by the kinds ---- */
static int new_buf(gb_ctx *c, gvk_buf *b, size_t bytes, int home)
{
    if (gvk_buf_new(&c->g, b, bytes, home)) { snprintf(c->err, sizeof c->err, "%s", c->g.err); return GBP_ERROR; }
    return GBP_OK;
}

static int new_pipe(gb_ctx *c, vki_Pipeline *p, const uint32_t *spv, size_t bytes)
{
    if (!(*p = gvk_pipeline(&c->g, spv, bytes))) { snprintf(c->err, sizeof c->err, "%s", c->g.err); return GBP_ERROR; }
    return GBP_OK;
}

static int new_set(gb_ctx *c, vki_DescriptorSet *s, gvk_buf *const *b, int n)
{
    if (!(*s = gvk_set(&c->g, b, n))) { snprintf(c->err, sizeof c->err, "%s", c->g.err); return GBP_ERROR; }
    return GBP_OK;
}

static int shot(gb_ctx *c, double *secs)
{
    return map_rc(c, gvk_submit(&c->g, secs));
}

static int begin(gb_ctx *c)
{
    if (gvk_begin(&c->g)) return map_rc(c, -1);
    return GBP_OK;
}

static double mget(const void *m, size_t idx, size_t es)
{
    if (es == 2) return gk_half_to_d(((const uint16_t *)m)[idx]);   /* 4.2: FP16 bits (gemm16mx) */
    return es == 8 ? ((const double *)m)[idx] : (double)((const float *)m)[idx];
}

/* one entry of A * B, summed on the host (the matrices in the upload buffers) */
static double host_sum(const gb_ctx *c, size_t r, size_t q)
{
    size_t k, n = c->n, es = c->es;
    double e = 0;
    for (k = 0; k < n; k++) e += mget(c->sa.map, r * n + k, es) * mget(c->sb.map, k * n + q, es);
    return e;
}

static const uint32_t k_mul[16] = { 1, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53 };

/* ---------------------------------------------------------------- prep */
/* variant: GV_OWN (gemm32 / gemm16 / gemm64), GV_FAST (GPU Burnin's register-blocked gemm32b / gemm64b) or, 4.2, GV_OWN_MX (gemm16mx on the
   matrix units: FP16 only, on a device opened with cooperative matrices; the side is rounded down to a multiple of 64 by gk_mx_layout_for) */
static int prep_gemm(gb_ctx *c, int prec, int variant, size_t n, double *work, unsigned *maxreps)
{
    static const int tests = 64;
    int fast = variant == GV_FAST, mx = variant == GV_OWN_MX;
    size_t es = mx ? 2 : prec == GP_FP64 ? 8 : 4, bytes;
    gvk_buf *abc[3], *cr[3], *ab_ref[3];
    const uint32_t *spv;
    size_t sb;
    double s, t0, ref_s;
    int rc, t;
    uint32_t pc[8];
    gk_mx_layout L;
    memset(&L, 0, sizeof L);
    if (mx) {   /* 4.2: never the vector-unit kernel under the matrix-unit name - not available, with the reason */
        if (prec != GP_FP16) { snprintf(c->err, sizeof c->err, "%s", GB_OWNMX_FP16_ONLY); return GBP_UNSUPPORTED; }
        if (!c->g.coopmat) { snprintf(c->err, sizeof c->err, "%s", c->g.cm_why); return GBP_UNSUPPORTED; }
        if (n > (size_t)GK_FILL_FP16_MAX) n = GK_FILL_FP16_MAX;   /* exact in FP16 up to there (gpu_fill.h) */
        if (gk_mx_layout_for(n, &c->g.cm, c->g.mx_sg, c->g.mx_sg_max, c->g.mx_max_local, &L)) {
            snprintf(c->err, sizeof c->err, "%s", GB_OWNMX_NA_LAYOUT);
            return GBP_UNSUPPORTED;
        }
        n = L.side;
    } else {
        if (prec == GP_FP16 && !c->g.fp16) { snprintf(c->err, sizeof c->err, "this device has no FP16 shader arithmetic"); return GBP_UNSUPPORTED; }
        if (prec == GP_FP64 && !c->g.fp64) { snprintf(c->err, sizeof c->err, "this device has no FP64 shader arithmetic"); return GBP_UNSUPPORTED; }
        if (prec == GP_INT32) return GBP_UNSUPPORTED;
        if (fast && prec != GP_FP32 && prec != GP_FP64) { snprintf(c->err, sizeof c->err, "the register-blocked kernel is for FP32 and FP64 only"); return GBP_UNSUPPORTED; }
        if (fast) { n = n / 64 * 64; if (n < 64) n = 64; }
        n = n / 16 * 16;
        if (n < 16) n = 16;
        /* whole numbers up to 2048 are exact in half precision: with gpu_fill.h's patterns every FP16 result stays below that up to
           GK_FILL_FP16_MAX (4.1, the comparison's large rows). Every other caller keeps 4.0's cap of 2048 (GPU Burnin itself runs FP32 / FP64
           only, bench_gpuburn.c) */
        if (prec == GP_FP16 && n > (c->cmp ? (size_t)GK_FILL_FP16_MAX : 2048)) n = c->cmp ? (size_t)GK_FILL_FP16_MAX : 2048;
    }
    c->fast = fast;
    bytes = n * n * es;
    if (bytes > c->g.max_storage) {
        snprintf(c->err, sizeof c->err, "not run at %zu: one %zu x %zu matrix is %.0f MiB, more than this driver allows in one buffer (%.0f MiB)",
                 n, n, n, (double)bytes / 1048576.0, (double)c->g.max_storage / 1048576.0);
        return GBP_UNSUPPORTED;
    }
    if ((c->cmp || mx) && n > 1024) {   /* 4.1, a large matrix in the comparison: four matrices in video memory (A, B, the result, the
                                           reference); ask the driver what is free first (the 1024 rows run as in 4.0). 4.2: GV_OWN_MX too */
        double fr = 0, hp = 0, need = 4.0 * (double)bytes + 16.0 * 1048576.0;
        if (gvk_vram_free(&c->g, &fr, &hp) && need > fr * 0.9) {
            snprintf(c->err, sizeof c->err, "not run at %zu: it needs about %.2f GiB of free video memory and the driver reports %.2f GiB free",
                     n, need / 1073741824.0, fr / 1073741824.0);
            return GBP_UNSUPPORTED;
        }
    }
    c->n = n; c->es = es; c->bytes = bytes; c->words = (uint32_t)(bytes / 4);
    spv = mx ? spv_gemm16mx : fast ? (prec == GP_FP64 ? spv_gemm64b : spv_gemm32b) : prec == GP_FP64 ? spv_gemm64 : prec == GP_FP16 ? spv_gemm16 : spv_gemm32;
    sb = mx ? sizeof spv_gemm16mx : fast ? (prec == GP_FP64 ? sizeof spv_gemm64b : sizeof spv_gemm32b)
              : prec == GP_FP64 ? sizeof spv_gemm64 : prec == GP_FP16 ? sizeof spv_gemm16 : sizeof spv_gemm32;
    /* the grid: gemm16mx one workgroup per bm x bn block (x along the columns, y along the rows), the others one per 16 x 16 / 64 x 64 tile */
    c->gx = mx ? L.gx : (uint32_t)(n / (fast ? 64 : 16));
    c->gy = mx ? L.gy : (uint32_t)(n / (fast ? 64 : 16));
    c->ready = 1;
    if ((rc = new_buf(c, &c->sa, bytes, GVK_UPLOAD)) || (rc = new_buf(c, &c->sb, bytes, GVK_UPLOAD)) ||
        (rc = new_buf(c, &c->a, bytes, GVK_DEVICE)) || (rc = new_buf(c, &c->b, bytes, GVK_DEVICE)) ||
        (rc = new_buf(c, &c->c, bytes, GVK_DEVICE)) || (rc = new_buf(c, &c->ref, bytes, GVK_DEVICE)) ||
        (rc = new_buf(c, &c->cnt, 64, GVK_DEVICE)) || (rc = new_buf(c, &c->cntrb, 64, GVK_READBACK)) ||
        (rc = new_buf(c, &c->rb, bytes, GVK_READBACK)) || (rc = new_pipe(c, &c->p2, spv_cmp, sizeof spv_cmp))) return rc;
    if (mx) {   /* 4.2: the shape and the workgroup size as specialization constants 0..3, full subgroups, the subgroup size pinned when it can be */
        const uint32_t spec[4] = { c->g.cm.m, c->g.cm.n, c->g.cm.k, L.local };
        if (!(c->p1 = gvk_pipeline_spec(&c->g, spv, sb, spec, 4, GVK_STAGE_FULL_SUBGROUPS, c->g.mx_pin))) {
            snprintf(c->err, sizeof c->err, "%s", c->g.err);
            return GBP_ERROR;
        }
    } else if ((rc = new_pipe(c, &c->p1, spv, sb))) return rc;
    abc[0] = &c->a; abc[1] = &c->b; abc[2] = &c->c;
    cr[0] = &c->c; cr[1] = &c->ref; cr[2] = &c->cnt;
    ab_ref[0] = &c->a; ab_ref[1] = &c->b; ab_ref[2] = &c->ref;
    if ((rc = new_set(c, &c->s1, abc, 3)) || (rc = new_set(c, &c->s2, cr, 3)) || (rc = new_set(c, &c->s3, ab_ref, 3))) return rc;
    gk_fill(c->sa.map, n, es, 0);
    gk_fill(c->sb.map, n, es, 1);
    pc[0] = (uint32_t)n;
    /* 4.1: three submissions (upload, the reference multiply, its read-back) instead of one: each piece is shorter, and the
       multiply alone is timed (gb_ops.ref_secs) */
    if ((rc = begin(c))) return rc;
    gvk_copy(&c->g, &c->sa, &c->a, bytes);
    gvk_copy(&c->g, &c->sb, &c->b, bytes);
    if (mx) {   /* 4.2: both outputs start as FP16 NaN pairs (0xFFFF 0xFFFF), in the upload, outside the timed reference: a place the
                   kernel never writes (gemm16mx.comp's subgroup-count guard, a wrong grid) stays NaN, which never equals a host sum */
        gvk_fill(&c->g, &c->ref, 0xFFFFFFFFu);
        gvk_fill(&c->g, &c->c, 0xFFFFFFFFu);
    }
    if ((rc = shot(c, &s))) return rc;
    if ((rc = begin(c))) return rc;
    gvk_dispatch2(&c->g, c->p1, c->s3, pc, sizeof pc, c->gx, c->gy);
    t0 = gvk_now();
    if ((rc = shot(c, &s))) return rc;
    ref_s = gvk_now() - t0;
    if ((rc = begin(c))) return rc;
    gvk_copy(&c->g, &c->ref, &c->rb, bytes);
    if ((rc = shot(c, &s))) return rc;
    /* 4.2 test switch (SRS_TESTING=1 on a software renderer only, GV_OWN_MX only): SRS_TEST_VK_MX_WRONG=1 puts two FP16 +infinity values,
       which no real result can be, into the reference on the device (its own submission, after the read-back: the host check below is
       unaffected), so every compare of a run counts a difference - a wrong value must come out as wrong, never as a speed */
    if (mx && c->g.info.dtype == GPU_CPU && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") &&
        getenv("SRS_TEST_VK_MX_WRONG") && !strcmp(getenv("SRS_TEST_VK_MX_WRONG"), "1")) {
        if ((rc = begin(c))) return rc;
        gvk_fill_at(&c->g, &c->ref, 0, 4, 0x7C007C00u);
        if ((rc = shot(c, &s))) return rc;
    }
    /* 4.2 test switch, same gating: SRS_TEST_VK_MX_WRONG=ref puts one FP16 +infinity into the host's copy of the reference (the read-back,
       before the host check below; the reference on the device stays right), at the last position of the block check, so the host
       check itself must count it - a wrong first result must come out as wrong, never as a speed */
    if (mx && c->g.info.dtype == GPU_CPU && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") &&
        getenv("SRS_TEST_VK_MX_WRONG") && !strcmp(getenv("SRS_TEST_VK_MX_WRONG"), "ref")) {
        uint32_t r, q;
        gk_mx_check_pos(&L, L.bm * L.bn - 1, &r, &q);
        ((uint16_t *)c->rb.map)[(size_t)r * n + q] = 0x7C00u;
    }
    /* the first result is the reference: check a spread of its entries against the host's own sums */
    for (t = 0; t < tests; t++) {
        size_t r = (size_t)t * 2654435761u % n, q = (size_t)t * 40503u % n;
        if (mget(c->rb.map, r * n + q, es) != host_sum(c, r, q)) c->prep_wrong++;
    }
    {   /* 2.4: two whole rows as well (the samples alone can miss a kernel that writes to the wrong column) */
        size_t rows[2] = { 0, n / 2 + 3 < n ? n / 2 + 3 : n - 1 }, q;
        int rr;
        for (rr = 0; rr < 2; rr++)
            for (q = 0; q < n; q++)
                if (mget(c->rb.map, rows[rr] * n + q, es) != host_sum(c, rows[rr], q)) c->prep_wrong++;
    }
    if (mx) {   /* 4.2: every position of a block once (gk_mx_check_pos: bm x bn sums, in blocks spread over the matrix, the block row and
                   column independent), so a fault tied to one place in the block - which first runs on the real card - is a wrong result, not a speed */
        uint32_t i, r, q;
        for (i = 0; i < L.bm * L.bn; i++) {
            gk_mx_check_pos(&L, i, &r, &q);
            if (mget(c->rb.map, (size_t)r * n + q, es) != host_sum(c, r, q)) c->prep_wrong++;
        }
    }
    *work = 2.0 * (double)n * (double)n * (double)n;
    *maxreps = 4096;
    /* test switch (SRS_TESTING=1 on a software renderer only): SRS_TEST_VK_REF_S=S counts a multiply above 1024 as taking S seconds */
    if (n > 1024 && c->g.info.dtype == GPU_CPU && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") &&
        getenv("SRS_TEST_VK_REF_S") && atof(getenv("SRS_TEST_VK_REF_S")) > 0) ref_s = atof(getenv("SRS_TEST_VK_REF_S"));
    c->ref_s = ref_s > 0 ? ref_s : 1e-9;
    if ((c->cmp || mx) && n > 1024) {   /* 4.1, a large matrix in the comparison: one run of maxreps multiplies (+ their compares, x 1.5)
                                           stays a piece of at most GPUCMP_PIECE_MAX_S; a single multiply slower than that is not run (the
                                           watchdog stays 5 s) */
        double per = ref_s * 1.5, m = per > 0 ? GPUCMP_PIECE_MAX_S / per : 4096;
        if (per > GPUCMP_PIECE_MAX_S) {
            snprintf(c->err, sizeof c->err, "not run at %zu: one multiply took %.2f s here, %.2f s with SRS's 1.5x safety margin; SRS keeps each piece of GPU work "
                     "under half a second", n, ref_s, per);
            return GBP_UNSUPPORTED;
        }
        *maxreps = m >= 4096 ? 4096 : (unsigned)m;
    }
    if (mx && !c->note[0]) {   /* 4.2: the note under the column, from the first GV_OWN_MX prep that succeeded; kept until close */
        snprintf(c->note, sizeof c->note, GB_OWNMX_NOTE_FMT, c->g.cm.m, c->g.cm.n, c->g.cm.k, L.local, c->g.mx_sg);
        /* a software renderer: say that its "matrix units" are the CPU; a card: that the driver decides how they run */
        snprintf(c->note + strlen(c->note), sizeof c->note - strlen(c->note), "%s",
                 c->g.info.dtype == GPU_CPU ? GB_OWNMX_NOTE_SW : GB_OWNMX_NOTE_HW);
    }
    return GBP_OK;
}

static int prep_fma(gb_ctx *c, int prec, size_t n, double *work, unsigned *maxreps)
{
    const uint32_t *spv;
    size_t sb;
    gvk_buf *o[1];
    int rc;
    double ops;
    if (prec == GP_INT32) { spv = spv_imad32; sb = sizeof spv_imad32; ops = 16; }
    else if (prec == GP_FP16) { spv = spv_fma16; sb = sizeof spv_fma16; ops = 64; }
    else if (prec == GP_FP64) { spv = spv_fma64; sb = sizeof spv_fma64; ops = 32; }
    else { spv = spv_fma32; sb = sizeof spv_fma32; ops = 32; }
    if (prec == GP_FP16 && !c->g.fp16) return GBP_UNSUPPORTED;
    if (prec == GP_FP64 && !c->g.fp64) return GBP_UNSUPPORTED;
    c->ready = 1;
    c->groups = clamp_groups(c, (uint32_t)n);
    c->words = c->groups * 64;
    if ((rc = new_buf(c, &c->rb, (size_t)c->words * 4, GVK_READBACK)) || (rc = new_pipe(c, &c->p1, spv, sb))) return rc;
    o[0] = &c->rb;
    if ((rc = new_set(c, &c->s1, o, 1))) return rc;
    *work = ops * c->words;
    *maxreps = 1u << 22;
    return GBP_OK;
}

static int prep_copy(gb_ctx *c, size_t bytes, double *work, unsigned *maxreps)
{
    gvk_buf *w[1], *cp[2], *cm[3];
    uint32_t pc[8] = { 0 };
    double s;
    int rc;
    bytes = bytes / 16384 * 16384;
    if (bytes < 16384) bytes = 16384;
    if (bytes > c->g.max_storage) bytes = (size_t)c->g.max_storage / 16384 * 16384;
    c->bytes = bytes;
    c->words = (uint32_t)(bytes / 4);
    c->groups = clamp_groups(c, (uint32_t)(bytes / 16 / 64 < 8192 ? bytes / 16 / 64 : 8192));
    if (c->g.info.dtype == GPU_CPU && c->groups > 16) c->groups = 16;
    c->ready = 1;
    if ((rc = new_buf(c, &c->a, bytes, GVK_DEVICE)) || (rc = new_buf(c, &c->b, bytes, GVK_DEVICE)) ||
        (rc = new_buf(c, &c->cnt, 64, GVK_DEVICE)) || (rc = new_buf(c, &c->cntrb, 64, GVK_READBACK)) ||
        (rc = new_pipe(c, &c->p1, spv_mem_write, sizeof spv_mem_write)) || (rc = new_pipe(c, &c->p2, spv_mem_copy, sizeof spv_mem_copy)) ||
        (rc = new_pipe(c, &c->p3, spv_cmp, sizeof spv_cmp))) return rc;
    w[0] = &c->a; cp[0] = &c->a; cp[1] = &c->b; cm[0] = &c->a; cm[1] = &c->b; cm[2] = &c->cnt;
    if ((rc = new_set(c, &c->s1, w, 1)) || (rc = new_set(c, &c->s2, cp, 2)) || (rc = new_set(c, &c->s3, cm, 3))) return rc;
    pc[0] = (uint32_t)(bytes / 16);
    pc[1] = MEM_SEED;
    if ((rc = begin(c))) return rc;
    gvk_dispatch(&c->g, c->p1, c->s1, pc, sizeof pc, c->groups);   /* the pattern into the source */
    if ((rc = shot(c, &s))) return rc;
    *work = 2.0 * (double)bytes;
    *maxreps = 256;
    return GBP_OK;
}

static int prep_xfer(gb_ctx *c, int kind, size_t bytes, double *work, unsigned *maxreps)
{
    uint32_t *w;
    size_t i;
    double s;
    int rc;
    bytes = bytes / 16384 * 16384;
    if (bytes < 16384) bytes = 16384;
    c->bytes = bytes;
    c->ready = 1;
    if ((rc = new_buf(c, &c->sa, bytes, GVK_UPLOAD)) || (rc = new_buf(c, &c->a, bytes, GVK_DEVICE)) ||
        (rc = new_buf(c, &c->rb, bytes, GVK_READBACK))) return rc;
    w = c->sa.map;
    for (i = 0; i < bytes / 4; i++) w[i] = (uint32_t)i * 2654435761u + MEM_SEED;
    if (kind == GK_DOWNLOAD) {   /* the data to bring back has to be in video memory first */
        if ((rc = begin(c))) return rc;
        gvk_copy(&c->g, &c->sa, &c->a, bytes);
        if ((rc = shot(c, &s))) return rc;
    }
    *work = (double)bytes;
    *maxreps = 256;
    return GBP_OK;
}

static uint32_t vram_groups(gb_ctx *c, size_t bytes)
{
    uint32_t g = clamp_groups(c, (uint32_t)(bytes / 16 / 64 < 8192 ? bytes / 16 / 64 : 8192));
    if (c->g.info.dtype == GPU_CPU && g > 16) g = 16;
    return g ? g : 1;
}
/* one pass over part k: check 0 = write its first pattern (the fill), 1 = compare it with its pattern and write the next
   one, 2 = compare only (the closing check: nothing written, the part keeps its pattern) */
static void vram_pass(gb_ctx *c, int k, int check)
{
    uint32_t pc[8];
    pc[0] = (uint32_t)(c->part / 16);
    pc[1] = (uint32_t)((size_t)k * (c->part / 4));   /* the part's first word over the whole fill (wraps past 16 GiB: a pattern input only) */
    pc[2] = c->vseed[k];
    pc[3] = c->vmode[k];
    if (check == 1) {   /* the next pattern of this part */
        c->vseed[k] = gb_vram_next_seed(c->vseed[k]);
        c->vmode[k] = (c->vmode[k] + 1u) & 3u;
    }
    if (check) c->vchecks[k]++;
    pc[4] = c->vseed[k];
    pc[5] = c->vmode[k];
    pc[6] = (uint32_t)check;
    pc[7] = 0;
    gvk_dispatch(&c->g, c->p1, c->vs[k], pc, sizeof pc, vram_groups(c, c->part));
}
static int prep_vram(gb_ctx *c, size_t want, double *work, unsigned *maxreps)
{
    gvk_buf *b2[2];
    double s, fr = 0, hp = 0;
    size_t part, total;
    int rc, i, n;
    {   /* most of the free video memory (gpuburn_vram.h gb_vram_fill_bytes, unit-tested): a graphics card 70 % of what the
           driver reports free, else half of the video memory; an integrated GPU or another kind of device at most
           GB_VRAM_SMALL_MB (3.0 phase 9 triple check: its "video memory" is the PC's RAM). Worked out in double and
           clamped before it becomes a size_t (3.0 phase 9: on a 32-bit build a size of several GB overflows) */
        double w, cap = (double)VRAM_PARTS * (double)VRAM_PART_MAX;
        const char *fw;
        int have = gvk_vram_free(&c->g, &fr, &hp);   /* (asked also when the size is given: the query itself is exercised) */
        if (sizeof(size_t) < 8 && cap > (double)(SIZE_MAX / 2)) cap = (double)(SIZE_MAX / 2);
        w = gb_vram_fill_bytes(c->g.info.dtype == GPU_DISCRETE, have, fr, hp, (double)want, cap, &fw);
        if (!(w > 0)) { snprintf(c->err, sizeof c->err, "%s", fw); return GBP_UNSUPPORTED; }
        want = (size_t)w;
    }
    part = VRAM_PART_MAX;
    /* test switch (SRS_TESTING=1 on a software renderer only): SRS_TEST_VRAM_PART_KB=K cuts the fill into parts of K KiB
       (a multiple of 16), so a small fill has several parts */
    if (c->g.info.dtype == GPU_CPU && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") && getenv("SRS_TEST_VRAM_PART_KB") &&
        atoi(getenv("SRS_TEST_VRAM_PART_KB")) >= 16) part = (size_t)atoi(getenv("SRS_TEST_VRAM_PART_KB")) / 16 * 16 * 1024;
    if (part > c->g.max_storage) part = (size_t)c->g.max_storage / 16384 * 16384;
    if (want / part >= VRAM_PARTS) part = (want / VRAM_PARTS + 16383) / 16384 * 16384;   /* very much memory: larger parts */
    if (part > c->g.max_storage) part = (size_t)c->g.max_storage / 16384 * 16384;
    if (part > want) part = want;
    if (part < 16384) part = 16384;
    n = (int)(want / part);
    if (n < 1) n = 1;
    if (n > VRAM_PARTS) n = VRAM_PARTS;
    c->part = part;
    c->ready = 1;
    if ((rc = new_buf(c, &c->cnt, 64, GVK_DEVICE)) || (rc = new_buf(c, &c->cntrb, 64, GVK_READBACK)) ||
        (rc = new_pipe(c, &c->p1, spv_vram_pat, sizeof spv_vram_pat))) return rc;
    for (i = 0; i < n; i++) {   /* as many parts as the driver gives: a part it refuses ends the fill (at least one) */
        if (gvk_buf_new(&c->g, &c->vp[i], part, GVK_DEVICE)) break;
        if (!c->vp[i].device_local && c->g.info.dtype != GPU_CPU) { gvk_buf_free(&c->g, &c->vp[i]); break; }   /* not video memory */
        c->nparts = i + 1;
        b2[0] = &c->vp[i]; b2[1] = &c->cnt;
        if ((rc = new_set(c, &c->vs[i], b2, 2))) return rc;
        c->vseed[i] = gb_vram_first_seed(i, MEM_SEED);
        c->vmode[i] = gb_vram_first_mode(i);
        c->vchecks[i] = 0;
    }
    if (!c->nparts) { snprintf(c->err, sizeof c->err, "%s", c->g.err[0] ? c->g.err : "no video memory could be had"); return GBP_ERROR; }
    total = (size_t)c->nparts * part;
    /* the driver can give fewer parts than asked: a graphics card still needs a fill larger than its cache (3.0 RTM L57) */
    if (c->g.info.dtype == GPU_DISCRETE && (double)total < (double)GB_VRAM_MIN_DISCRETE_MB * 1048576.0) {
        snprintf(c->err, sizeof c->err, "%s", GB_VRAM_TOO_LITTLE);
        return GBP_UNSUPPORTED;
    }
    c->bytes = total;
    /* the first fill: every part gets its first pattern, one submission per part (3.0 phase 9 triple check: one submission
       of up to 64 parts could take seconds under the 5 s watchdog and hold up the desktop) */
    for (i = 0; i < c->nparts; i++) {
        if ((rc = begin(c))) return rc;
        vram_pass(c, i, 0);
        if ((rc = shot(c, &s))) return rc;
    }
    c->vnext = 0;
    *work = 2.0 * (double)part;
    *maxreps = (unsigned)c->nparts;
    return GBP_OK;
}

static int prep_lat(gb_ctx *c, double *work, unsigned *maxreps)
{
    gvk_buf *o[1];
    double s;
    int rc;
    c->ready = 1;
    if ((rc = new_buf(c, &c->a, 64, GVK_DEVICE)) || (rc = new_buf(c, &c->cntrb, 64, GVK_READBACK)) ||
        (rc = new_pipe(c, &c->p1, spv_tick, sizeof spv_tick))) return rc;
    o[0] = &c->a;
    if ((rc = new_set(c, &c->s1, o, 1))) return rc;
    if ((rc = begin(c))) return rc;
    gvk_fill(&c->g, &c->a, 0);
    if ((rc = shot(c, &s))) return rc;
    c->ticks = 0;
    *work = 0;
    *maxreps = MAXLAT;
    return GBP_OK;
}

static int vk_prep(gb_ctx *c, int kind, int prec, int variant, size_t n, double *work, unsigned *maxreps)
{
    int rc;
    vk_release(c);
    c->kind = kind; c->prec = prec; c->prep_wrong = 0; c->verified = 0; c->seed = 0; c->err[0] = 0; c->ref_s = 0;
    *work = 0; *maxreps = 1;
    if (variant == GV_LIB) { snprintf(c->err, sizeof c->err, "Vulkan has no vendor library, only its own kernels"); return GBP_UNSUPPORTED; }
    if (variant == GV_FAST && kind != GK_GEMM) return GBP_UNSUPPORTED;
    if (variant == GV_OWN_MX && kind != GK_GEMM) { snprintf(c->err, sizeof c->err, "SRS's matrix-unit kernel is a matrix multiply only"); return GBP_UNSUPPORTED; }
    /* 4.1: no vendor library, so no library matrix-unit path; 4.2: the matrix units are reached by SRS's own kernel (GV_OWN_MX) */
    if (variant == GV_MX) { snprintf(c->err, sizeof c->err, "%s", GB_MX_NA_VULKAN); return GBP_UNSUPPORTED; }
    if (c->g.abandoned || c->g.lost) { snprintf(c->err, sizeof c->err, "%s", c->g.err); return GBP_LOST; }
    switch (kind) {
    case GK_GEMM: rc = prep_gemm(c, prec, variant, n, work, maxreps); break;   /* GV_OWN, GV_FAST or (4.2) GV_OWN_MX */
    case GK_FMA: rc = prep_fma(c, prec, n, work, maxreps); break;
    case GK_COPY: case GK_PROBE: rc = prep_copy(c, n, work, maxreps); break;
    case GK_UPLOAD: case GK_DOWNLOAD: rc = prep_xfer(c, kind, n, work, maxreps); break;
    case GK_LATENCY: rc = prep_lat(c, work, maxreps); break;
    case GK_VRAM: rc = prep_vram(c, n, work, maxreps); break;
    default: rc = GBP_UNSUPPORTED;
    }
    if (rc) { c->ref_s = 0; if (!c->g.abandoned) vk_release(c); else c->ready = 0; }
    return rc;
}

/* 4.1: opened by the GPU Compute comparison (gb_ops.compare) */
static void vk_compare(gb_ctx *c) { c->cmp = 1; }
/* 4.1: gb_ops.ref_secs - the reference multiply of the last successful GK_GEMM prep, submit to finished (host clock) */
static double vk_ref_secs(gb_ctx *c) { return c && c->ready && c->kind == GK_GEMM ? c->ref_s : 0; }
/* 4.2: gb_ops.note - how the matrix-unit kernel ran (GB_OWNMX_NOTE_FMT, + GB_OWNMX_NOTE_SW on a software renderer) once a GV_OWN_MX prep succeeded on this context, else "" */
static const char *vk_note(gb_ctx *c) { return c ? c->note : ""; }

/* ---------------------------------------------------------------- run */
static void cmp_dispatch(gb_ctx *c, vki_DescriptorSet s, uint32_t words)
{
    uint32_t pc[8] = { words };
    uint32_t g = words / 64 + 1;
    if (g > 1024) g = 1024;
    gvk_dispatch(&c->g, c->p2 && c->kind == GK_GEMM ? c->p2 : c->p3, s, pc, sizeof pc, clamp_groups(c, g));
}

static int read_count(gb_ctx *c, long *wrong)
{
    double s;
    int rc;
    if ((rc = begin(c))) return rc;
    gvk_copy(&c->g, &c->cnt, &c->cntrb, 64);
    if ((rc = shot(c, &s))) return rc;
    *wrong += gb_vram_count(((const uint32_t *)c->cntrb.map)[0], ((const uint32_t *)c->cntrb.map)[1]);   /* [1]: the carry (vram_pat; 0 for cmp) */
    return GBP_OK;
}

static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static int vk_run(gb_ctx *c, unsigned reps, double *secs, long *wrong)
{
    unsigned i;
    int rc;
    *wrong = 0;
    if (!c->ready) return GBP_ERROR;
    if (c->g.abandoned || c->g.lost) return GBP_LOST;
    switch (c->kind) {
    case GK_GEMM: {
        uint32_t pc[8] = { (uint32_t)c->n };
        if ((rc = begin(c))) return rc;
        gvk_fill(&c->g, &c->cnt, 0);
        gvk_barrier(&c->g);
        for (i = 0; i < reps; i++) {
            gvk_dispatch2(&c->g, c->p1, c->s1, pc, sizeof pc, c->gx, c->gy);
            gvk_barrier(&c->g);
            cmp_dispatch(c, c->s2, c->words);
            gvk_barrier(&c->g);
        }
        if ((rc = shot(c, secs))) return rc;
        if ((rc = read_count(c, wrong))) return rc;
        *wrong += c->prep_wrong;
        c->prep_wrong = 0;
        return GBP_OK;
    }
    case GK_FMA: {
        const uint32_t *o = c->rb.map;
        uint32_t g, k, nv = c->prec == GP_FP16 ? 16 : 8, mask = c->prec == GP_FP16 ? 63 : 255, seed = ++c->seed;
        struct { float m1, c1, m2, c2; uint32_t iters, seed, n, pad; } pf = { 2.0f, 1.0f, 0.5f, -0.5f, reps, seed, c->words, 0 };
        struct { uint32_t A, C, u2, u3, iters, seed, n, pad; } pi = { 1664525u, 1013904223u, 0, 0, reps, seed, c->words, 0 };
        if ((rc = begin(c))) return rc;
        gvk_dispatch(&c->g, c->p1, c->s1, c->prec == GP_INT32 ? (void *)&pi : (void *)&pf, 32, c->groups);
        if ((rc = shot(c, secs))) return rc;
        for (g = 0; g < c->words; g++) {
            if (c->prec == GP_INT32) {
                uint32_t an = 1, cn = 0, a = 1664525u, cc = 1013904223u, n = reps, e = 0, x;
                while (n) { if (n & 1) { cn = a * cn + cc; an = a * an; } cc = a * cc + cc; a = a * a; n >>= 1; }
                for (k = 0; k < 8; k++) { x = k ? g * k_mul[k] + k : g ^ seed; e ^= an * x + cn; }
                if (o[g] != e) (*wrong)++;
            } else {
                uint32_t sum = 0;
                for (k = 0; k < nv; k++) sum += (k ? g * k_mul[k] + k : g + seed) & mask;
                if (((const float *)o)[g] != (float)sum) (*wrong)++;
            }
        }
        return GBP_OK;
    }
    case GK_COPY: case GK_PROBE: {
        uint32_t pc[8] = { (uint32_t)(c->bytes / 16) };
        if ((rc = begin(c))) return rc;
        gvk_fill(&c->g, &c->cnt, 0);
        gvk_barrier(&c->g);
        for (i = 0; i < reps; i++) {
            gvk_dispatch(&c->g, c->p2, c->s2, pc, sizeof pc, c->groups);
            gvk_barrier(&c->g);
        }
        if (c->kind == GK_PROBE) {   /* the VRAM load's probe: only the copies are timed; the compare is a submission of its own */
            double s2;
            if ((rc = shot(c, secs))) return rc;
            if ((rc = begin(c))) return rc;
            cmp_dispatch(c, c->s3, c->words);
            if ((rc = shot(c, &s2))) return rc;
            return read_count(c, wrong);
        }
        cmp_dispatch(c, c->s3, c->words);   /* source against destination, not timed apart: tiny next to reps copies */
        if ((rc = shot(c, secs))) return rc;
        return read_count(c, wrong);
    }
    case GK_UPLOAD: case GK_DOWNLOAD: {
        if ((rc = begin(c))) return rc;
        for (i = 0; i < reps; i++) {
            if (c->kind == GK_UPLOAD) gvk_copy(&c->g, &c->sa, &c->a, c->bytes); else gvk_copy(&c->g, &c->a, &c->rb, c->bytes);
            if (i + 1 < reps) gvk_barrier(&c->g);
        }
        if ((rc = shot(c, secs))) return rc;
        if (!c->verified) {   /* once per workload: what arrived is what was sent */
            double s;
            c->verified = 1;
            if (c->kind == GK_UPLOAD) {
                if ((rc = begin(c))) return rc;
                gvk_copy(&c->g, &c->a, &c->rb, c->bytes);
                if ((rc = shot(c, &s))) return rc;
            }
            if (memcmp(c->rb.map, c->sa.map, c->bytes)) *wrong = 1;
        }
        return GBP_OK;
    }
    case GK_VRAM: {
        int only = (reps & GB_VRAM_CHECK_ONLY) != 0;
        const char *tw = getenv("SRS_TEST_VRAM_WRONG");
        reps &= ~GB_VRAM_CHECK_ONLY;
        if ((rc = begin(c))) return rc;
        gvk_fill(&c->g, &c->cnt, 0);
        gvk_barrier(&c->g);
        /* test switch (SRS_TESTING=1 on a software renderer only): SRS_TEST_VRAM_WRONG=N puts N known wrong values (the
           inverse of the pattern there) into one part, once - the check must count exactly N. Which part, words and pass
           (3.0 phase 9 triple check: not only part 0 and its first mode): SRS_TEST_VRAM_WRONG_PART=K (default: the part
           checked next), SRS_TEST_VRAM_WRONG_WORD=W (the first word in that part, default 13; the others 1024 words apart,
           wrapped inside the part), SRS_TEST_VRAM_WRONG_PASS=P (once the part was read back P times; default: before its next
           read-back; "closing" = before the closing check only) */
        if (!c->vwrong_test && c->g.info.dtype == GPU_CPU && getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") && tw && atoi(tw) > 0) {
            const char *tp = getenv("SRS_TEST_VRAM_WRONG_PART"), *tws = getenv("SRS_TEST_VRAM_WRONG_WORD"), *tps = getenv("SRS_TEST_VRAM_WRONG_PASS");
            int nw = atoi(tw), j, k = tp && *tp ? atoi(tp) : c->vnext % c->nparts, closing = tps && !strcmp(tps, "closing");
            unsigned want = tps && *tps && !closing ? (unsigned)atoi(tps) : 0;
            size_t w0 = tws && *tws ? (size_t)strtoul(tws, NULL, 10) : 13, words = c->part / 4;
            /* the part is due among the next reps, at the asked pass */
            int due = k >= 0 && k < c->nparts && (closing ? only : !only) && (tps && *tps && !closing ? c->vchecks[k] == want : 1) &&
                      (unsigned)((k - c->vnext + c->nparts) % c->nparts) < reps;
            if (nw > 16) nw = 16;
            for (j = 0; due && j < nw; j++) {
                size_t wi = (w0 + (size_t)j * 1024) % words;
                uint32_t w = (uint32_t)((size_t)k * words + wi);
                gvk_fill_at(&c->g, &c->vp[k], wi * 4, 4, ~gb_vram_pat(w, c->vseed[k], c->vmode[k]));
            }
            if (due) { c->vwrong_test = 1; gvk_barrier(&c->g); }
        }
        for (i = 0; i < reps; i++) {
            vram_pass(c, c->vnext, only ? 2 : 1);
            c->vnext = (c->vnext + 1) % c->nparts;
            gvk_barrier(&c->g);
        }
        if ((rc = shot(c, secs))) return rc;
        return read_count(c, wrong);
    }
    case GK_LATENCY: {
        double *lat = malloc((reps ? reps : 1) * sizeof *lat);
        unsigned n = 0;
        if (!lat) { snprintf(c->err, sizeof c->err, "out of memory"); return GBP_ERROR; }
        for (i = 0; i < reps; i++) {
            double s, t0;
            if ((rc = begin(c))) { free(lat); return rc; }
            gvk_dispatch(&c->g, c->p1, c->s1, NULL, 0, 1);
            t0 = gvk_now();
            if ((rc = shot(c, &s))) { free(lat); return rc; }
            lat[n++] = gvk_now() - t0;
            c->ticks++;
        }
        if (n) { qsort(lat, n, sizeof *lat, cmp_d); *secs = lat[n / 2]; }
        free(lat);
        if ((rc = begin(c))) return rc;
        gvk_copy(&c->g, &c->a, &c->cntrb, 64);
        {
            double s;
            if ((rc = shot(c, &s))) return rc;
        }
        if (((const uint32_t *)c->cntrb.map)[0] != (uint32_t)c->ticks) *wrong = 1;
        return GBP_OK;
    }
    }
    return GBP_ERROR;
}

const gb_ops gb_vulkan = { GB_VULKAN, vk_available, vk_list, vk_open, vk_close, vk_prep, vk_run, vk_release, vk_error, vk_note, vk_compare, vk_ref_secs, NULL };

#else
static int na_av(char *h, size_t n) { if (h) snprintf(h, n, "Linux only"); return 0; }
static int na_list(gb_info *o, int m, char *w, size_t n) { (void)o; (void)m; if (w) snprintf(w, n, "Linux only"); return -1; }
const gb_ops gb_vulkan = { GB_VULKAN, na_av, na_list, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
#endif
