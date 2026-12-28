/* bench_gpucompare.c - GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL (see bench_gpucompare.h). Written for SRS.
 * Columns = installed back ends that have the chosen GPU (OpenCL: one per platform); rows = the same tests
 * with the same sizes. Per test: a warm-up, then work in pieces of about 25 ms until the chosen GPU time is
 * used up; every piece is checked (GEMM against the first result, the others against what was written).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "bench.h"
#include "bench_gpu.h"
#include "bench_gpucompare.h"
#include "burner.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* (4.1: designated initializers, each entry beside its row's name. A row added to the enum needs its entry in all three tables -
   name, unit and rows[] below: a missing one is a NULL name and a zero-filled rowdef, i.e. an FP32 own-kernel multiply) */
const char *const gpucmp_row_name[GC_N] = {
    [GC_GEMM32_OWN] = "FP32 matrix multiply, own kernel", [GC_GEMM32_LIB] = "FP32 matrix multiply, vendor library",
    [GC_GEMM16_OWN] = "FP16 matrix multiply, own kernel", [GC_GEMM16_LIB] = "FP16 matrix multiply, vendor library",
    [GC_GEMM16_MX] = "FP16 matrix multiply, vendor library, matrix units",
    [GC_GEMM16_OWNMX] = "FP16 matrix multiply, own kernel, matrix units",   /* 4.2: Vulkan only (VK_KHR_cooperative_matrix) */
    [GC_GEMM64_OWN] = "FP64 matrix multiply, own kernel", [GC_GEMM64_LIB] = "FP64 matrix multiply, vendor library",
    [GC_FMA32] = "FP32 multiply-add chain (peak)", [GC_FMA16] = "FP16 multiply-add chain, packed pairs (peak)", [GC_FMA64] = "FP64 multiply-add chain (peak)",
    [GC_COPY] = "Video memory copy", [GC_UPLOAD] = "Upload (system to video memory)", [GC_DOWNLOAD] = "Download (video to system memory)",
    [GC_LATENCY] = "Kernel launch round trip (lower is better)",
    [GC_GEMM32_OWN_L] = "FP32 matrix multiply, own kernel, large matrices", [GC_GEMM32_LIB_L] = "FP32 matrix multiply, vendor library, large matrices",
    [GC_GEMM16_OWN_L] = "FP16 matrix multiply, own kernel, large matrices", [GC_GEMM16_LIB_L] = "FP16 matrix multiply, vendor library, large matrices",
    [GC_GEMM16_MX_L] = "FP16 matrix multiply, vendor library, matrix units, large matrices",
    [GC_GEMM16_OWNMX_L] = "FP16 matrix multiply, own kernel, matrix units, large matrices"
};
const char *const gpucmp_row_unit[GC_N] = {
    [GC_GEMM32_OWN] = "GFLOPS", [GC_GEMM32_LIB] = "GFLOPS", [GC_GEMM16_OWN] = "GFLOPS", [GC_GEMM16_LIB] = "GFLOPS", [GC_GEMM16_MX] = "GFLOPS", [GC_GEMM16_OWNMX] = "GFLOPS",
    [GC_GEMM64_OWN] = "GFLOPS", [GC_GEMM64_LIB] = "GFLOPS", [GC_FMA32] = "GFLOPS", [GC_FMA16] = "GFLOPS", [GC_FMA64] = "GFLOPS",
    [GC_COPY] = "GB/s", [GC_UPLOAD] = "GB/s", [GC_DOWNLOAD] = "GB/s", [GC_LATENCY] = "µs",
    [GC_GEMM32_OWN_L] = "GFLOPS", [GC_GEMM32_LIB_L] = "GFLOPS", [GC_GEMM16_OWN_L] = "GFLOPS", [GC_GEMM16_LIB_L] = "GFLOPS", [GC_GEMM16_MX_L] = "GFLOPS",
    [GC_GEMM16_OWNMX_L] = "GFLOPS"
};

static const int large_base[GC_N - GC_N_BASE] = {
    [GC_GEMM32_OWN_L - GC_N_BASE] = GC_GEMM32_OWN, [GC_GEMM32_LIB_L - GC_N_BASE] = GC_GEMM32_LIB, [GC_GEMM16_OWN_L - GC_N_BASE] = GC_GEMM16_OWN,
    [GC_GEMM16_LIB_L - GC_N_BASE] = GC_GEMM16_LIB, [GC_GEMM16_MX_L - GC_N_BASE] = GC_GEMM16_MX,
    [GC_GEMM16_OWNMX_L - GC_N_BASE] = GC_GEMM16_OWNMX
};
int gpucmp_row_base(int row) { return row >= GC_N_BASE && row < GC_N ? large_base[row - GC_N_BASE] : row; }

const char *gpucmp_row_title(int row, double n, char *b, size_t bn)
{
    if (row < 0 || row >= GC_N) { snprintf(b, bn, "?"); return b; }
    if (row < GC_N_BASE || n <= 0) snprintf(b, bn, "%s", gpucmp_row_name[row]);
    else snprintf(b, bn, "%s, %.0f x %.0f", gpucmp_row_name[gpucmp_row_base(row)], n, n);
    return b;
}

void gpucmp_cfg_default(gpucmp_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->seconds = 1.0;
    c->device = -1;
}

/* 4.1: the "up to about N seconds" of the question before a run (command line and window): every 1024 row costs its GPU time and
   about half as much again (warm-up, the reference multiply, the checks); a large row costs the same plus its preparation (the host
   fills two matrices, two uploads and one reference multiply: about 1 s at 4096, 3 s at 8192; Auto counts as 8192) */
double gpucmp_estimate_s(int nb, double secs, int large_n)
{
    double t = GC_N_BASE * nb * secs * 1.5 + 3;
    if (large_n) t += (GC_N - GC_N_BASE) * nb * (secs * 1.5 + (large_n == 4096 ? 1 : 3));
    return t;
}

/* 4.1: the --matrix-large word: "off" 0, "4096", "8192", "auto" GPUCMP_LARGE_AUTO; -2 = not one of them */
int gpucmp_large_parse(const char *v)
{
    if (!v) return -2;
    if (!strcmp(v, "off") || !strcmp(v, "0")) return 0;
    if (!strcmp(v, "4096")) return 4096;
    if (!strcmp(v, "8192")) return 8192;
    if (!strcmp(v, "auto")) return GPUCMP_LARGE_AUTO;
    return -2;
}

#ifdef __linux__
static const char *volatile g_stage = "";
static char g_stage_buf[2][200];   /* two buffers: the GUI timer reads one while the next is written */
static int g_stage_i;

/* the stage text for the GUI timer, written into the buffer the reader is not on */
static void set_stage_text(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void set_stage_text(const char *fmt, ...)
{
    va_list ap;
    char *b = g_stage_buf[g_stage_i ^= 1];
    va_start(ap, fmt);
    vsnprintf(b, sizeof g_stage_buf[0], fmt, ap);
    va_end(ap);
    g_stage = b;
}
const char *gpucmp_stage(void) { return g_stage; }

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

typedef struct { int kind, prec, variant; } rowdef;
static const rowdef rows[GC_N] = {
    [GC_GEMM32_OWN] = { GK_GEMM, GP_FP32, GV_OWN }, [GC_GEMM32_LIB] = { GK_GEMM, GP_FP32, GV_LIB },
    [GC_GEMM16_OWN] = { GK_GEMM, GP_FP16, GV_OWN }, [GC_GEMM16_LIB] = { GK_GEMM, GP_FP16, GV_LIB }, [GC_GEMM16_MX] = { GK_GEMM, GP_FP16, GV_MX },
    [GC_GEMM16_OWNMX] = { GK_GEMM, GP_FP16, GV_OWN_MX },
    [GC_GEMM64_OWN] = { GK_GEMM, GP_FP64, GV_OWN }, [GC_GEMM64_LIB] = { GK_GEMM, GP_FP64, GV_LIB },
    [GC_FMA32] = { GK_FMA, GP_FP32, GV_OWN }, [GC_FMA16] = { GK_FMA, GP_FP16, GV_OWN }, [GC_FMA64] = { GK_FMA, GP_FP64, GV_OWN },
    [GC_COPY] = { GK_COPY, GP_FP32, GV_OWN }, [GC_UPLOAD] = { GK_UPLOAD, GP_FP32, GV_OWN }, [GC_DOWNLOAD] = { GK_DOWNLOAD, GP_FP32, GV_OWN },
    [GC_LATENCY] = { GK_LATENCY, GP_FP32, GV_OWN },
    [GC_GEMM32_OWN_L] = { GK_GEMM, GP_FP32, GV_OWN }, [GC_GEMM32_LIB_L] = { GK_GEMM, GP_FP32, GV_LIB }, [GC_GEMM16_OWN_L] = { GK_GEMM, GP_FP16, GV_OWN },
    [GC_GEMM16_LIB_L] = { GK_GEMM, GP_FP16, GV_LIB }, [GC_GEMM16_MX_L] = { GK_GEMM, GP_FP16, GV_MX },
    [GC_GEMM16_OWNMX_L] = { GK_GEMM, GP_FP16, GV_OWN_MX }
};

typedef struct {
    gpucmp_result *r;
    gpucmp_cfg c;
    double gemm_n, mem_bytes, lat_rounds, fma_groups;
    volatile int *cancel;
    int wrong, failed, stopped;
    int rocm_hip_ask;          /* 4.0: HIP would run on an RDNA4 card (from /sys) and nobody chose yet: HIP was not started at all */
    int nrows;                 /* 4.1: the rows this run takes on: GC_N_BASE, or GC_N with the large-matrix rows */
    int large;                 /* 4.1: the large size this run asks for (0 = none; the tests' tiny mode: 128) */
    char large_why[200];       /* 4.1: Auto: which size it chose and why ("" when not Auto) */
    double rep_s[GC_N];        /* 4.1: seconds of one multiply in this column's timed cell of the row (0 = not measured) */
    char when[32], fail[200];
    bench_cmp cmp;             /* 4.3 Task 20: vs last / vs best */
} cx;

static void set_cell(gpucmp_col *col, int row, int state, double v, const char *note)
{
    col->state[row] = state;
    col->v[row] = v;
    if (note) snprintf(col->note[row], sizeof col->note[row], "%.230s", note);
}

/* one test on one open GPU. Returns 0, or the GBP_* code that ends the column (GPU hung or lost) */
static int measure(cx *x, const gb_ops *ops, gb_ctx *ctx, gpucmp_col *col, int row)
{
    const rowdef *d = &rows[row];
    double work = 0, secs = 0, tot_w = 0, tot_s = 0, tot_r = 0, size = 0, t_end;
    unsigned maxreps = 1, reps = 1;
    long wrong = 0, w;
    int rc;
    switch (d->kind) {
    case GK_GEMM: size = row >= GC_N_BASE ? x->large : x->gemm_n; break;
    case GK_FMA: size = x->fma_groups; break;
    case GK_LATENCY: size = x->lat_rounds; break;
    default: size = x->mem_bytes;
    }
    rc = ops->prep(ctx, d->kind, d->prec, d->variant, (size_t)size, &work, &maxreps);
    if (rc == GBP_UNSUPPORTED) { set_cell(col, row, CS_NA, 0, ops->error(ctx)); return 0; }
    if (rc) { set_cell(col, row, CS_FAILED, 0, ops->error(ctx)); return rc == GBP_ERROR ? 0 : rc; }
    if (d->kind == GK_GEMM && work > 0) col->size[row] = floor(cbrt(work / 2) + 0.5);   /* 4.1: the side that runs (a back end may round it) */
    /* from here a run() that says "not supported" (a GEMM library that took the size in prep but not a bigger one) marks
       this one cell "not available": only GBP_HUNG / GBP_LOST end the column */
#define RUN_FAIL(rc) do { set_cell(col, row, (rc) == GBP_UNSUPPORTED ? CS_NA : CS_FAILED, 0, ops->error(ctx)); ops->release(ctx); \
                          return (rc) == GBP_ERROR || (rc) == GBP_UNSUPPORTED ? 0 : (rc); } while (0)
    if (d->kind == GK_LATENCY) {
        reps = (unsigned)x->lat_rounds;
        if (reps > maxreps) reps = maxreps;
        rc = ops->run(ctx, 4, &secs, &w);   /* warm-up: first launches pay for lazy driver set-up */
        if (!rc) { rc = ops->run(ctx, reps, &secs, &wrong); wrong += w; }
        if (rc) RUN_FAIL(rc);
        set_cell(col, row, wrong ? CS_WRONG : CS_OK, secs * 1e6, wrong ? "the kernel launches did not all run" : NULL);
        ops->release(ctx);
        return 0;
    }
    rc = ops->run(ctx, 1, &secs, &wrong);   /* warm-up, also the first check */
    while (!rc && secs < 0.020 && reps < maxreps) {   /* grow one piece to ~25 ms */
        double f = secs > 0 ? 0.025 / secs : 64;
        unsigned nr;
        if (f > 64) f = 64;
        if (f < 2) f = 2;
        nr = (unsigned)((double)reps * f);
        reps = nr > maxreps || nr < reps ? maxreps : nr;
        rc = ops->run(ctx, reps, &secs, &w);
        wrong += w;
        if (x->cancel && *x->cancel) break;
    }
    t_end = now_s() + x->c.seconds * 4 + 5;
    {
        double gpu = 0;
        while (!rc && gpu < x->c.seconds && now_s() < t_end && !(x->cancel && *x->cancel)) {
            rc = ops->run(ctx, reps, &secs, &w);
            if (rc) break;
            wrong += w;
            if (secs <= 0) secs = 1e-9;
            tot_w += work * reps;
            tot_s += secs;
            tot_r += reps;
            gpu += secs;
        }
    }
    if (rc) RUN_FAIL(rc);
#undef RUN_FAIL
    if (x->cancel && *x->cancel) { set_cell(col, row, CS_STOPPED, 0, NULL); ops->release(ctx); return 0; }
    if (wrong) set_cell(col, row, CS_WRONG, 0, "the GPU returned a wrong result");
    else if (tot_s > 0) { set_cell(col, row, CS_OK, tot_w / tot_s / 1e9, NULL); if (tot_r > 0) x->rep_s[row] = tot_s / tot_r; }
    else set_cell(col, row, CS_FAILED, 0, "no piece of work finished");
    ops->release(ctx);
    return 0;
}

/* ---------------------------------------------------------------- 4.1: large matrices */
/* tests only: a made-up number in MiB (or seconds) from the environment, else -1. These switches can turn the large rows' time and memory
   guards off, so they count only in the tests' tiny mode (SRS_TESTING=1 and SRS_TEST_GPUCMP_TINY, cli.c: the large rows are then 128
   or 256, far too small to matter on any card) - never with SRS_TESTING=1 alone, never at a real 4096 / 8192 */
static double test_mib(const cx *x, const char *name)
{
    const char *t = getenv("SRS_TESTING"), *v = getenv(name);
    if (!x->c.tiny || !t || strcmp(t, "1") || !v || !*v) return -1;
    return atof(v);
}

/* the card's video memory as the column's list said it (bytes, 0 = unknown); tests: SRS_TEST_GPUCMP_VRAM_MIB */
static double col_vram(const cx *x, const gpucmp_col *k)
{
    double t = test_mib(x, "SRS_TEST_GPUCMP_VRAM_MIB");
    return t >= 0 ? t * 1048576.0 : k->info.mem_bytes;
}

/* MemAvailable from /proc/meminfo in bytes, 0 = unknown; tests: SRS_TEST_GPUCMP_HOST_MIB */
static double host_avail(const cx *x)
{
    double t = test_mib(x, "SRS_TEST_GPUCMP_HOST_MIB"), kb = 0;
    char line[200];
    FILE *f;
    if (t >= 0) return t * 1048576.0;
    if (!(f = fopen("/proc/meminfo", "r"))) return 0;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "MemAvailable: %lf kB", &kb) == 1) break;
    fclose(f);
    return kb * 1024.0;
}

/* Auto: 8192 when every column that runs is the same graphics card of its own with 8 GiB or more (a card sold as 8 GB shows a little
   less: 7.5 counts), 4096 with 3 GiB (2.75) or more, else none - integrated and shared-memory GPUs, or memory not known, get none.
   Only Vulkan tells "a card of its own" (gb_info.discrete); tests (tiny mode only, as test_mib): SRS_TEST_GPUCMP_DISCRETE=1 */
static int large_auto(cx *x)
{
    const char *tt = getenv("SRS_TESTING"), *td = getenv("SRS_TEST_GPUCMP_DISCRETE");
    int c, any = 0, disc = x->c.tiny && tt && !strcmp(tt, "1") && td && !strcmp(td, "1"), unknown = 0;
    double low = 0;
    for (c = 0; c < x->r->ncol; c++) {
        const gpucmp_col *k = &x->r->col[c];
        double m;
        if (!k->shown || k->skip) continue;
        any = 1;
        if (k->info.discrete) disc = 1;
        m = col_vram(x, k);
        if (m <= 0) unknown = 1;
        else if (!low || m < low) low = m;
    }
    if (!any || !disc || unknown) {
        snprintf(x->large_why, sizeof x->large_why, "Auto chose none: %s", !any ? "no back end runs" : !disc ? "the GPU is not a graphics card of its own (or SRS cannot tell: only Vulkan says so)" : "the card's video memory is not known");
        return 0;
    }
    if (low >= 7.5 * 1073741824.0) { snprintf(x->large_why, sizeof x->large_why, "Auto chose 8192 (%.1f GiB of video memory)", low / 1073741824.0); return 8192; }
    if (low >= 2.75 * 1073741824.0) { snprintf(x->large_why, sizeof x->large_why, "Auto chose 4096 (%.1f GiB of video memory)", low / 1073741824.0); return 4096; }
    snprintf(x->large_why, sizeof x->large_why, "Auto chose none: %.1f GiB of video memory is less than 3 GiB", low / 1073741824.0);
    return 0;
}

/* one large row in an open column. Before anything is sent to the GPU at the new size: the row's 1024 cell must be OK, the memory must
   be there, and the size climbs one doubling at a time - the next size is tried only when 8 x (one multiply at the size before) x 1.5
   is at most GPUCMP_PIECE_MAX_S (one tenth of the 5 s watchdog, which is not raised). The time at 1024 is the timed cell's; at 2048 and
   4096 it is the reference multiply of a prep at that size (gb_ops.ref_secs; a back end without it: the estimate itself, which keeps
   the margin). Returns as measure() does */
static int measure_large(cx *x, const gb_ops *ops, gb_ctx *ctx, gpucmp_col *col, int row)
{
    const rowdef *d = &rows[row];
    int base = gpucmp_row_base(row), n = x->large, p = (int)x->gemm_n, vk = col->backend == GB_VULKAN;
    double es = d->prec == GP_FP16 && (!vk || d->variant == GV_OWN_MX) ? 2 : 4;   /* (Vulkan keeps its FP16 inputs as float; 4.2: Vulkan's own
                                                                                      matrix-unit kernel keeps real FP16 buffers) */
    double t = x->rep_s[base], vram = col_vram(x, col), avail = host_avail(x), need, hneed;
    char note[256];
    if (col->state[base] != CS_OK) {   /* nothing at 1024: nothing bigger (a "not available" keeps its reason) */
        if (col->state[base] == CS_NA) set_cell(col, row, CS_NA, 0, col->note[base]);
        else set_cell(col, row, CS_NA, 0, GPUCMP_NA_LARGE_BASE);
        return 0;
    }
    /* memory, from numbers SRS already has (no new runtime call): the device holds A, B, C and the reference (4 n^2), a library may
       make padded copies (6 n^2 in all) and needs a workspace (256 MiB; none in the tests' tiny mode); the host fills A and B and reads
       back C (3 n^2; Vulkan twice: its host-visible staging buffers) and keeps half of what is free for everything else */
    need = 6.0 * n * n * es + (x->c.tiny ? 0 : 256.0 * 1048576.0);
    hneed = 3.0 * n * n * es * (vk ? 2 : 1);
    if (vram <= 0 && x->c.large_n != 4096) { snprintf(note, sizeof note, GPUCMP_NA_LARGE_VRAM_UNKNOWN, n); set_cell(col, row, CS_NA, 0, note); return 0; }
    if (vram > 0 && need > vram * 0.5) {
        snprintf(note, sizeof note, GPUCMP_NA_LARGE_VRAM_FMT, n, need / 1073741824.0, vram / 1073741824.0);
        set_cell(col, row, CS_NA, 0, note);
        return 0;
    }
    if (avail > 0 && avail < 2 * hneed) {
        snprintf(note, sizeof note, GPUCMP_NA_LARGE_HOST_FMT, n, 2 * hneed / 1073741824.0, avail / 1073741824.0);
        set_cell(col, row, CS_NA, 0, note);
        return 0;
    }
    if (t <= 0) { set_cell(col, row, CS_NA, 0, GPUCMP_NA_LARGE_BASE); return 0; }
    while (p < n) {
        int q = p * 2 > n ? n : p * 2, rc;
        double f = (double)q / p, est = t * f * f * f * 1.5, work = 0, r;
        unsigned maxreps = 1;
        if (est > GPUCMP_PIECE_MAX_S) {
            double g = (double)n / p;
            snprintf(note, sizeof note, GPUCMP_NA_LARGE_SLOW_FMT, n, p, t, n, t * g * g * g, t * g * g * g * 1.5);
            set_cell(col, row, CS_NA, 0, note);
            return 0;
        }
        if (q == n) break;   /* the row itself is the next step */
        set_stage_text("%s: %s - checking %d x %d first", col->info.label, gpucmp_row_name[row], q, q);
        rc = ops->prep(ctx, d->kind, d->prec, d->variant, (size_t)q, &work, &maxreps);   /* its reference multiply is the timing */
        if (rc == GBP_UNSUPPORTED) { set_cell(col, row, CS_NA, 0, ops->error(ctx)); return 0; }
        if (rc) { set_cell(col, row, CS_FAILED, 0, ops->error(ctx)); return rc == GBP_ERROR ? 0 : rc; }
        r = ops->ref_secs ? ops->ref_secs(ctx) : 0;
        if (test_mib(x, "SRS_TEST_GPUCMP_REF_S") >= 0) r = test_mib(x, "SRS_TEST_GPUCMP_REF_S");   /* tests (tiny mode) only: a made-up in-between time (s) */
        ops->release(ctx);
        t = r > 0 ? r : est;
        p = q;
        if (x->cancel && *x->cancel) { set_cell(col, row, CS_STOPPED, 0, NULL); return 0; }
    }
    return measure(x, ops, ctx, col, row);
}

/* ---------------------------------------------------------------- columns */
static void add_missing(cx *x, int b, const char *hint)
{
    gpucmp_col *c;
    if (x->r->ncol >= GPUCMP_MAXCOL) return;
    c = &x->r->col[x->r->ncol++];
    memset(c, 0, sizeof *c);
    c->backend = b;
    snprintf(c->info.label, sizeof c->info.label, "%s", gb_name[b]);
    snprintf(c->hint, sizeof c->hint, "%s", hint);
}

static void add_column(cx *x, const gb_info *i)
{
    gpucmp_col *c;
    if (x->r->ncol >= GPUCMP_MAXCOL) return;
    c = &x->r->col[x->r->ncol++];
    memset(c, 0, sizeof *c);
    c->shown = 1;
    c->backend = i->backend;
    c->info = *i;
}

/* the columns: Vulkan's chosen device first (it fixes "the GPU"), then every device of the other back ends at the same PCI address */
static int build_columns(cx *x, char *why, size_t wn)
{
    gb_info vk[GB_LISTMAX], oth[GB_LISTMAX];
    int nvk = 0, vsel = -1, b, i;
    char pci[16] = "", w[200];
    unsigned mask = x->c.backends ? x->c.backends : (1u << GB_N) - 1;
    if (mask & (1u << GB_VULKAN)) {
        if (!gb_vulkan.available(w, sizeof w)) add_missing(x, GB_VULKAN, w);
        else {
            nvk = gb_vulkan.list(vk, GB_LISTMAX, w, sizeof w);
            if (nvk <= 0) add_missing(x, GB_VULKAN, w[0] ? w : "Vulkan found no device");
            else {
                vsel = x->c.device;
                if (vsel < 0) { vsel = 0; for (i = 0; i < nvk; i++) if (!vk[i].is_cpu) { vsel = i; break; } }
                if (vsel >= nvk) { snprintf(why, wn, "there is no Vulkan device %d (found %d)", vsel, nvk); return -1; }
                snprintf(pci, sizeof pci, "%s", vk[vsel].pci);
                add_column(x, &vk[vsel]);
            }
        }
    }
    for (b = GB_HIP; b < GB_N; b++) {
        int n, k, hit = 0;
        if (!(mask & (1u << b))) continue;
        /* 2.6.0: no software renderer exists for HIP / CUDA, and probing their runtimes can crash (ROCm 10.1's HIP does,
           under ZLUDA's cuInit too); the GUI's child process reads this step to name - and leave out - a back end that crashed */
        if (x->c.software_only) { add_missing(x, b, "left out: software renderers only"); continue; }
        set_stage_text("Starting the %s back end", gb_name[b]);   /* (the window's crash retry reads this to leave the right back end out) */
        if (!gb_table[b]->available(w, sizeof w)) { add_missing(x, b, w); continue; }   /* (dlopen only: no runtime start) */
        /* 4.0 (owner 2026-12-10): ROCm's HIP hung an RDNA4 card. The card is told from /sys first, so asking or skipping needs no HIP start -
           for HIP and for CUDA through ZLUDA, whose cuInit is a hipInit (fix round 2, R-1) */
        if (gb_rocm_hip_backend(b) && gb_rocm_choice() != GB_ROCM_ALLOW && gb_rocm_any_rdna4()) {   /* (F-1: hipInit reaches every AMD card) */
            const char *what = b == GB_HIP ? "ROCm's HIP was not started" : "CUDA through ZLUDA (on ROCm's HIP) was not started";
            if (gb_rocm_choice() == GB_ROCM_ASK) { x->rocm_hip_ask = 1; continue; }   /* rocm_gate asks */
            if (x->r->ncol < GPUCMP_MAXCOL) {   /* skipped by the user's choice: a column that says so, never started */
                gpucmp_col *k = &x->r->col[x->r->ncol++];
                memset(k, 0, sizeof *k);
                k->shown = k->skip = 1;
                k->backend = b;
                k->info.backend = b;
                k->info.rocm_rdna4 = 1;
                k->info.zluda = b == GB_CUDA;
                snprintf(k->info.label, sizeof k->info.label, "%s", b == GB_HIP ? gb_name[GB_HIP] : "CUDA (ZLUDA)");
                snprintf(k->info.pci, sizeof k->info.pci, "%s", pci);
                snprintf(k->info.device, sizeof k->info.device, "not used (ROCm on RDNA4: skipped by the user's choice)");
                snprintf(k->info.kind, sizeof k->info.kind, "GPU");
                snprintf(k->info.runtime, sizeof k->info.runtime, "%s", what);
                k->info.has_lib = 1;   /* (not "no vendor GEMM library": nothing was looked at) */
                snprintf(k->rocm_note, sizeof k->rocm_note, "%s; %s", gb_rocm_report_line(GB_ROCM_AVOID), what);
            }
            continue;
        }
        n = gb_table[b]->list(oth, GB_LISTMAX, w, sizeof w);
        if (n <= 0) { add_missing(x, b, w[0] ? w : "no device found"); continue; }
        for (k = 0; k < n; k++) {
            int same;
            if (vsel >= 0 && pci[0]) same = !strcmp(oth[k].pci, pci);
            else if (vsel >= 0) same = !vk[vsel].is_cpu && !oth[k].is_cpu && n == 1;
            else same = !oth[k].is_cpu;
            if (same) { add_column(x, &oth[k]); hit++; }
        }
        if (!hit) {
            if (pci[0]) add_missing(x, b, "installed, but it does not see the GPU that was chosen");
            else add_missing(x, b, "installed, but SRS cannot tell which of its devices is the chosen GPU");
        }
    }
    if (!x->r->ncol && !x->rocm_hip_ask) { snprintf(why, wn, "no back end was selected"); return -1; }   /* (HIP held back for the question: rocm_gate asks) */
    return 0;
}

/* 4.0 (owner): ROCm (HIP and OpenCL) on an RDNA4 card. Called after the lists (platform and device names only - nothing was opened; HIP
   not even started when /sys already told the card) and before the first open(). 0 = go on (columns marked with the user's choice; skipped
   columns are left out), -3 = the user has not chosen (why = the question), -1 = nothing is left to run */
static int rocm_gate(cx *x, char *why, size_t wn)
{
    gpucmp_result *r = x->r;
    int c, any = x->rocm_hip_ask, ch = gb_rocm_choice(), left = 0;
    if (x->c.software_only) return 0;   /* the test mode never opens a real device (every open() refuses it) */
    for (c = 0; c < r->ncol; c++) if (r->col[c].shown && r->col[c].info.rocm_rdna4) any = 1;
    if (!any) return 0;
    if (ch == GB_ROCM_ASK) { gb_rocm_pending_set(1); snprintf(why, wn, "%s", gb_rocm_refusal()); return -3; }
    for (c = 0; c < r->ncol; c++) {
        gpucmp_col *k = &r->col[c];
        if (!k->shown || !k->info.rocm_rdna4) continue;
        if (k->skip && k->rocm_note[0]) continue;   /* HIP skipped before it was started (build_columns) */
        snprintf(k->rocm_note, sizeof k->rocm_note, "%s", gb_rocm_report_line(ch));
        if (ch == GB_ROCM_AVOID) {
            int o2, other = 0;
            if (k->backend == GB_OPENCL) {
                for (o2 = 0; o2 < r->ncol; o2++)
                    if (o2 != c && r->col[o2].shown && r->col[o2].backend == GB_OPENCL && !r->col[o2].info.rocm_rdna4 && k->info.pci[0] && !strcmp(r->col[o2].info.pci, k->info.pci)) other = 1;
                snprintf(k->rocm_note + strlen(k->rocm_note), sizeof k->rocm_note - strlen(k->rocm_note), "; %s",
                         other ? "the other OpenCL platform's column is the OpenCL result" : "no other OpenCL platform has this GPU, so there is no OpenCL result");
            } else {   /* (the label is copied first: one snprintf from k->info into k->rocm_note trips -Wrestrict, both in one struct) */
                char tail[sizeof k->info.label + 24];
                snprintf(tail, sizeof tail, "; %s was not opened", k->info.label);
                snprintf(k->rocm_note + strlen(k->rocm_note), sizeof k->rocm_note - strlen(k->rocm_note), "%s", tail);
            }
            k->skip = 1;
        }
    }
    for (c = 0; c < r->ncol; c++) if (r->col[c].shown && !r->col[c].skip) left++;
    if (!left) { snprintf(why, wn, "not started - nothing is left to run: %s", gb_rocm_report_line(GB_ROCM_AVOID)); return -1; }
    return 0;
}

/* ---------------------------------------------------------------- result */
static void fmt_val(char *b, size_t n, int row, double v)
{
    if (row == GC_LATENCY) snprintf(b, n, v >= 100 ? "%.0f" : "%.1f", v);
    else snprintf(b, n, v >= 100 ? "%.0f" : "%.2f", v);
}

static double row_size(const cx *x, int row);
/* the column that is fastest in a row (-1 none); latency: the lowest. 4.1: a large row compares only the cells that ran at the
   size in the row's title */
static int fastest(const cx *x, int row)
{
    const gpucmp_result *r = x->r;
    int c, best = -1;
    for (c = 0; c < r->ncol; c++) {
        if (!r->col[c].shown || r->col[c].state[row] != CS_OK) continue;
        if (row >= GC_N_BASE && r->col[c].size[row] > 0 && r->col[c].size[row] != row_size(x, row)) continue;
        if (best < 0 || (row == GC_LATENCY ? r->col[c].v[row] < r->col[best].v[row] : r->col[c].v[row] > r->col[best].v[row])) best = c;
    }
    return best;
}

/* 4.1: the side a large row is titled with: the size asked for, or - when no column ran it at that size - the one most columns ran */
static double row_size(const cx *x, int row)
{
    const gpucmp_result *r = x->r;
    int c;
    if (row < GC_N_BASE) return 0;
    for (c = 0; c < r->ncol; c++) if (r->col[c].shown && r->col[c].state[row] == CS_OK && r->col[c].size[row] == x->large) return x->large;
    for (c = 0; c < r->ncol; c++) if (r->col[c].shown && r->col[c].state[row] == CS_OK && r->col[c].size[row] > 0) return r->col[c].size[row];
    return x->large;
}

static void cmp_render(srs_out *o, void *ctx)
{
    static const int tabs2[] = { 140 };
    int tabs[GPUCMP_MAXCOL + 1];
    const char *cells[GPUCMP_MAXCOL + 2];
    int colors[GPUCMP_MAXCOL + 2];
    cx *x = ctx;
    gpucmp_result *r = x->r;
    int c, row, vk = -1, first = 360, any_note = 0, fp16_ran = 0, any_lib = 0;
    char buf[GPUCMP_MAXCOL][48], tb[160];
    so_siv_header(o, "GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL on the same GPU");
    bench_busy_note(o);   /* 4.3: another program was busy - under the title */
    for (c = 0; c < r->ncol; c++) if (r->col[c].shown && r->col[c].backend == GB_VULKAN) vk = c;
    for (row = 0; row < GC_N; row++) {   /* 4.1: the first column as wide as the longest title shown (about 7 px a character) */
        int any = 0, w;
        for (c = 0; c < r->ncol; c++) if (r->col[c].shown && r->col[c].state[row] != CS_NOTRUN) any = 1;
        if (!any) continue;
        gpucmp_row_title(row, row_size(x, row), tb, sizeof tb);
        w = (int)(strlen(tb) + strlen(gpucmp_row_unit[row]) + 6) * 7;
        if (w > first) first = w;
    }
    for (c = 0; c <= r->ncol; c++) tabs[c] = first + c * 150;
    so_tabs(o, tabs, r->ncol + 1);
    cells[0] = "Test";
    colors[0] = C_LABEL;
    for (c = 0; c < r->ncol; c++) { cells[c + 1] = r->col[c].info.label; colors[c + 1] = C_LABEL; }
    so_row(o, r->ncol + 1, cells, colors);
    for (row = 0; row < GC_N; row++) {
        int best = fastest(x, row), any = 0;
        char head[200];
        for (c = 0; c < r->ncol; c++) if (r->col[c].shown && r->col[c].state[row] != CS_NOTRUN) any = 1;
        if (!any) continue;
        snprintf(head, sizeof head, "%s (%s)", gpucmp_row_title(row, row_size(x, row), tb, sizeof tb), gpucmp_row_unit[row]);
        cells[0] = head;
        colors[0] = C_TEAL;
        for (c = 0; c < r->ncol; c++) {
            const gpucmp_col *k = &r->col[c];
            char *b = buf[c];
            colors[c + 1] = C_GREEN;
            if (!k->shown) { snprintf(b, 48, "%s", strncmp(k->hint, "not installed", 13) ? "no device" : "not installed"); colors[c + 1] = C_GRAY; }
            else switch (k->state[row]) {
            case CS_OK: {
                char v[24], pc[24] = "";
                fmt_val(v, sizeof v, row, k->v[row]);
                if (vk >= 0 && c != vk && r->col[vk].state[row] == CS_OK && k->v[row] > 0 && r->col[vk].v[row] > 0
                    && (row < GC_N_BASE || k->size[row] == r->col[vk].size[row]))   /* (a large cell is compared only at the same size) */
                    snprintf(pc, sizeof pc, " (%.0f%%)", (row == GC_LATENCY ? r->col[vk].v[row] / k->v[row] : k->v[row] / r->col[vk].v[row]) * 100.0);
                snprintf(b, 48, "%s%s%s", v, pc, c == best ? " *" : "");
                break;
            }
            case CS_WRONG: snprintf(b, 48, "WRONG RESULT"); colors[c + 1] = C_RED; break;
            case CS_NA: snprintf(b, 48, "not available"); colors[c + 1] = C_GRAY; break;
            case CS_FAILED: snprintf(b, 48, "failed"); colors[c + 1] = C_RED; break;
            case CS_STOPPED: snprintf(b, 48, "stopped"); colors[c + 1] = C_ORANGE; break;
            case CS_SKIPPED: snprintf(b, 48, "not run"); colors[c + 1] = C_GRAY; break;
            default: snprintf(b, 48, "-"); colors[c + 1] = C_GRAY;
            }
            cells[c + 1] = b;
        }
        so_row(o, r->ncol + 1, cells, colors);
    }
    so_par(o);
    so_tabs(o, tabs2, 1);
    if (x->stopped) so_kv(o, "Status", C_ORANGE, "Stopped before the end - empty cells were not measured");
    if (x->wrong) so_kv(o, "Check", C_RED, "At least one result was wrong: that cell is an error, not a speed");
    if (x->failed) so_kvf(o, "Error", C_RED, "%s", x->fail);
    for (c = 0; c < r->ncol; c++) {
        const gpucmp_col *k = &r->col[c];
        if (!k->shown) { so_kvf(o, k->info.label, C_GRAY, "%s", k->hint); continue; }   /* the hint says "not installed - ..." or why there is no device */
        if (k->info.has_lib) any_lib = 1;
        if (k->state[GC_FMA16] == CS_OK) fp16_ran = 1;
        so_kvf(o, k->info.label, C_VALUE, "%s (%s)", k->info.device, k->info.kind);
        so_kvf(o, "  software", C_GRAY, "%s%s", k->info.runtime, k->info.has_lib ? "" : "; no vendor GEMM library");
        if (k->rocm_note[0]) so_kv(o, "  ROCm on RDNA4", C_ORANGE, k->rocm_note);
        if (k->tune[0]) so_kv(o, "  how it ran", C_GRAY, k->tune);
        if (k->info.lib_note[0] && !k->skip) { so_kv(o, GPUCMP_LIB_LABEL, C_GRAY, k->info.lib_note); any_note = 1; }   /* 4.1: from the library's own files */
        if (gpucmp_dbg_runtime(k->info.backend, k->info.runtime))   /* 3.1.1 (owner): Arch's ROCm OpenCL says "AMD-APP.dbg (3686.0)" */
            so_kv(o, "  note", C_GRAY, "this OpenCL runtime is built with extra checks (\".dbg\" in its version; Arch's normal ROCm OpenCL "
                                      "package, for one, is built this way); builds without them may be a little faster (not measured)");
        if (k->aborted[0]) so_kv(o, "  ended early", C_RED, k->aborted);
        for (row = 0; row < GC_N; row++) {
            int r2, again = 0;
            gpucmp_row_title(row, row_size(x, row), tb, sizeof tb);
            if ((k->state[row] == CS_FAILED || k->state[row] == CS_WRONG) && k->note[row][0]) so_kvf(o, "  problem", C_RED, "%s: %s", tb, k->note[row]);
            else if (k->state[row] == CS_NA && k->note[row][0]) {   /* why a test is not available (said once per reason) */
                for (r2 = 0; r2 < row; r2++) if (k->state[r2] == CS_NA && !strcmp(k->note[r2], k->note[row])) again = 1;
                if (!again) so_kvf(o, "  not available", C_GRAY, "%s: %s", tb, k->note[row]);
            } else if (k->state[row] == CS_OK && row >= GC_N_BASE && k->size[row] > 0 && k->size[row] != row_size(x, row))   /* 4.1: a back end that rounded or capped */
                so_kvf(o, "  size", C_GRAY, "%s: ran at %.0f x %.0f here (this back end's limit or rounding)", gpucmp_row_name[gpucmp_row_base(row)], k->size[row], k->size[row]);
        }
    }
    {   /* 4.1: the large-matrix part of the Sizes line */
        char lg[260] = "";
        if (x->large) snprintf(lg, sizeof lg, "; large matrices %d x %d%s%s%s", x->large, x->large, x->large_why[0] ? " (" : "", x->large_why, x->large_why[0] ? ")" : "");
        else if (x->large_why[0]) snprintf(lg, sizeof lg, "; large matrices: %s", x->large_why);
        so_kvf(o, "Sizes", C_VALUE, "matrices %.0f x %.0f%s; %.0f MiB memory tests; %.1f s of GPU time per test", x->gemm_n, x->gemm_n, lg, x->mem_bytes / 1048576.0, x->c.seconds);
    }
    so_kv(o, "Run", C_GRAY, x->when);
    so_kv(o, "Build", C_GRAY, bench_build_tag());
    so_note(o, "* = fastest in the row. (%) = that column's speed compared with Vulkan (above 100% = faster than Vulkan; for the launch round trip, "
               "above 100% = quicker). Own kernel = SRS's plain kernel, the same work on every back end; vendor library = hipBLAS, cuBLAS or CLBlast; "
               "matrix units = hipBLASLt or cuBLASLt, which can use the card's matrix units, and on Vulkan SRS's own kernel through the driver's "
               "cooperative matrices (VK_KHR_cooperative_matrix). Every result is checked; a wrong one is shown as an error.");
    if (fp16_ran) {   /* 4.1: what packed pairs means, and on Radeon RX 7000 / 9000 why FP16 is not twice FP32 and why it depends on the back end */
        int same = 0;
        for (c = 0; c < r->ncol; c++) {
            const gpucmp_col *k = &r->col[c];
            if (k->shown && k->state[GC_FMA16] == CS_OK && gb_fp16_same_rate(k->info.pci[0] ? gb_rocm_gc_major(gb_rocm_sysfs_root(), k->info.pci) : -1, k->info.device)) same = 1;
        }
        so_note(o, same ? GB_FP16_NOTE_CMP_SAME_RATE : GB_FP16_NOTE_PACKED);
    }
    /* 3.1.1 (owner, from a report of 2026-12-03): the FP16 vendor library rows at 1024 x 1024 were far below the card's matrix-unit peak.
       4.1: when the library's own files show it has no matrix-unit kernels for the card, the "FP16 library" line under the column says
       so instead, and this note is left out; otherwise it says what the size does (not that the size is the whole story) */
    if (any_lib && !any_note) {
        char sz[500];
        if (x->large) snprintf(sz, sizeof sz, "The 1024 x 1024 rows are enough to compare the back ends but small for a big graphics card; the "
                 "large-matrix rows show the same tests at %d x %d, where the vendor libraries can come closer to the card's rated peak.", x->large, x->large);
        else snprintf(sz, sizeof sz, "Matrix multiply uses %.0f x %.0f matrices: enough to compare the back ends, but too small to keep a big "
                 "graphics card busy, so the vendor library rows can come out well below the card's rated peak. The large-matrix rows (Large "
                 "matrices / --matrix-large) run the same tests at 4096 or 8192.", x->gemm_n, x->gemm_n);
        so_note(o, sz);
    }
    so_note(o, "Compare results only between matching SRS builds and the same GPU driver and runtime versions: an update of either can change them. "
               "1 GB = 1,000,000,000 bytes; GFLOPS = billions of floating-point operations per second (a multiply-add counts as 2).");
    bench_cmp_show(o, &x->cmp);   /* 4.3: vs last / vs best */
    so_board_footer(o);
}

/* 3.1.1 (owner): an OpenCL platform whose version names a ".dbg" build - ROCm's runtime adds ".dbg" to "AMD-APP" when it
   was built without NDEBUG (its extra checks and asserts on; rocclr/utils/versions.hpp), as Arch's package is. Only the
   platform's own version counts (the runtime text is "PLATFORM VERSION; driver ..."), never the driver's. 1 = say so */
int gpucmp_dbg_runtime(int backend, const char *runtime)
{
    const char *d, *end;
    if (backend != GB_OPENCL || !runtime) return 0;
    end = strstr(runtime, "; driver");
    d = strstr(runtime, ".dbg");
    return d && (!end || d < end);
}

int bench_gpucompare(const gpucmp_cfg *cfg, gpucmp_result *res, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    const char *who = NULL;
    cx *x;
    gpucmp_result *r;
    int c, row, rc = 0;
    time_t now = time(NULL);
    bench_no_page_merge();
    if (why && wn) why[0] = 0;
    if (burn_active() || burn_gpu_pid_set()) { if (why) snprintf(why, wn, "Stress & Burnin is running (or its GPU part is still ending); start the GPU comparison when it has finished"); return -1; }
    if (!gpu_claim("GPU Compute comparison", &who)) { if (why) gpu_claim_text(who, why, wn); return -1; }
    if (burn_active()) { gpu_release(); if (why) snprintf(why, wn, "Stress & Burnin is running; start the GPU test when it has finished"); return -1; }   /* it started at the same moment */
    x = calloc(1, sizeof *x);
    r = res ? res : calloc(1, sizeof *r);
    if (!x || !r) { free(x); if (!res) free(r); if (why) snprintf(why, wn, "out of memory"); gpu_release(); return -1; }
    memset(r, 0, sizeof *r);
    x->r = r;
    x->c = *cfg;
    x->cancel = cancel;
    if (x->c.seconds < 0.05) x->c.seconds = 0.05;
    if (x->c.seconds > 60) x->c.seconds = 60;
    x->gemm_n = x->c.tiny ? 64 : 1024;
    x->mem_bytes = x->c.tiny ? 1048576.0 : 256.0 * 1048576.0;
    x->lat_rounds = x->c.tiny ? 10 : 500;
    x->fma_groups = x->c.tiny ? 16 : 4096;
    x->nrows = GC_N_BASE;
    g_stage = "Looking for the GPU back ends";
    if (build_columns(x, why ? why : x->fail, why ? wn : sizeof x->fail)) { g_stage = ""; free(x); if (!res) free(r); gpu_release(); return -1; }
    if ((rc = rocm_gate(x, why ? why : x->fail, why ? wn : sizeof x->fail))) { g_stage = ""; free(x); if (!res) free(r); gpu_release(); return rc; }
    busy_begin(BUSY_IO_RUN);   /* 4.3: other programs busy during the run (a storage, network or GPU run) */
    busy_cond_begin(o, NULL);   /* 4.3 Task 36: the run conditions; a command-line run warns on stderr now */
    /* 4.1: the large-matrix rows (off by default, so a result stays comparable with every earlier one) */
    x->large = x->c.large_n == GPUCMP_LARGE_AUTO ? large_auto(x) : x->c.large_n == 4096 || x->c.large_n == 8192 ? x->c.large_n : 0;
    if (x->large && x->c.tiny) x->large = x->large == 8192 ? 256 : 128;   /* (tests: tiny sizes; 8192 = two doublings from 64, so the climb's in-between step runs) */
    {   /* tests only (SRS_TESTING=1): a made-up "FP16 library" line for the HIP / CUDA columns, as the library scan would write it */
        const char *tt = getenv("SRS_TESTING"), *tl = getenv("SRS_TEST_GPUCMP_LIBNOTE");
        if (tt && !strcmp(tt, "1") && tl && *tl)
            for (c = 0; c < r->ncol; c++) if (r->col[c].shown && (r->col[c].backend == GB_HIP || r->col[c].backend == GB_CUDA))
                snprintf(r->col[c].info.lib_note, sizeof r->col[c].info.lib_note, "%s", tl);
    }
    if (x->large) x->nrows = GC_N;
    for (c = 0; c < r->ncol && !(cancel && *cancel) && !x->failed; c++) {   /* a hung or lost GPU is not touched again */
        gpucmp_col *col = &r->col[c];
        const gb_ops *ops;
        gb_ctx *ctx = NULL;
        char w[240];
        double mem;
        if (!col->shown) continue;
        if (col->skip) {   /* ROCm (HIP / OpenCL) on RDNA4, "skip ROCm on this card": never opened */
            /* (fix round 5) a short line: the whole report line (with the card it names) is the column's "ROCm on RDNA4" row; a
               copy cut at 189 bytes ended in the middle of the card's name */
            snprintf(col->aborted, sizeof col->aborted, "not used: ROCm on RDNA4 was skipped by the user's choice (see the ROCm on RDNA4 line)");
            for (row = 0; row < x->nrows; row++) col->state[row] = CS_SKIPPED;
            continue;
        }
        ops = gb_table[col->backend];
        set_stage_text("%s: opening", col->info.label);
        col->info.want_mx = 1;   /* 4.2: this copy may switch on Vulkan's cooperative matrices (GPU Burnin and GPU Benchmark never set it) */
        if (ops->open(&ctx, &col->info, x->c.software_only, w, sizeof w)) {
            snprintf(col->aborted, sizeof col->aborted, "%.190s", w);
            for (row = 0; row < x->nrows; row++) col->state[row] = CS_FAILED;
            continue;
        }
        if (ops->compare) ops->compare(ctx);   /* the comparison's way of building, timing and copying (gpu_backend.h) */
        memset(x->rep_s, 0, sizeof x->rep_s);
        mem = col->info.mem_bytes;
        if (mem > 0 && x->mem_bytes * 4 > mem && !x->c.tiny) x->mem_bytes = mem / 4;
        for (row = 0; row < x->nrows; row++) {
            int rc2;
            if (cancel && *cancel) { x->stopped = 1; break; }
            {
                char tb[160];
                set_stage_text("%s: %s", col->info.label, gpucmp_row_title(row, row >= GC_N_BASE ? x->large : 0, tb, sizeof tb));
            }
            rc2 = row >= GC_N_BASE ? measure_large(x, ops, ctx, col, row) : measure(x, ops, ctx, col, row);
            if (rc2) {   /* hung or lost: this GPU is not touched again */
                snprintf(col->aborted, sizeof col->aborted, "%s", ops->error(ctx));
                snprintf(x->fail, sizeof x->fail, "%s: %s", col->info.label, col->aborted);
                x->failed = 1;
                break;
            }
        }
        if (ops->note) snprintf(col->tune, sizeof col->tune, "%s", ops->note(ctx));
        ops->close(ctx);
    }
    if (x->failed)   /* every test that did not run after the failure says so, in this column and the ones after it */
        for (c = 0; c < r->ncol; c++) {
            gpucmp_col *col = &r->col[c];
            int any = 0;
            if (!col->shown) continue;
            for (row = 0; row < x->nrows; row++) if (col->state[row] == CS_NOTRUN) { col->state[row] = CS_SKIPPED; any = 1; }
            if (any && !col->aborted[0]) snprintf(col->aborted, sizeof col->aborted, "not run: the GPU failed earlier in this run (%.150s)", x->fail);
        }
    if (cancel && *cancel) x->stopped = 1;
    for (c = 0; c < r->ncol; c++)
        for (row = 0; row < GC_N; row++) {
            if (r->col[c].state[row] == CS_WRONG) x->wrong = 1;
            if (r->col[c].state[row] == CS_STOPPED) x->stopped = 1;
        }
    g_stage = "";
    strftime(x->when, sizeof x->when, "%Y-%m-%d %H:%M:%S", localtime(&now));
    {
        char params[4096], resl[8192];   /* 4.1: room for GPUCMP_MAXCOL columns with the large results (about 330 bytes each; 4.2: about 380 with gemm16ownmx) */
        size_t pl, rl;
        snprintf(params, sizeof params, "seconds=%.1f matrix=%.0f mem=%.0fMiB", x->c.seconds, x->gemm_n, x->mem_bytes / 1048576.0);
        pl = strlen(params);   /* 4.1: only when large matrices were asked for (an old line has no large=, so it is never read as one) */
        if (x->c.large_n) snprintf(params + pl, sizeof params - pl, " large=%s%d", x->c.large_n == GPUCMP_LARGE_AUTO ? "auto:" : "", x->large);
        for (c = 0; c < r->ncol; c++) {   /* the params first: the comparison needs them before the result is rendered */
            const gpucmp_col *k = &r->col[c];
            pl = strlen(params);
            if (!k->shown) { snprintf(params + pl, sizeof params - pl, " | %s: not installed", k->info.label); continue; }
            snprintf(params + pl, sizeof params - pl, " | %s: %.60s, %.110s%s", k->info.label, k->info.device, k->info.runtime,
                     k->rocm_note[0] ? (k->skip ? " (ROCm on RDNA4: not used, user's choice)" : " (ROCm on RDNA4: used by the user's choice)") : "");
        }
        /* 4.3: D-20's rows - each column's numbers the history line keeps, "<column> <id>": gemm32, fma32, fma16, gemm16lib,
           gemm16mx, gemm16ownmx and (large matrices) "large gemm32" ... in GFLOPS, copy in GB/s (higher is better), latency in
           µs (lower is better). Only cells that measured right (CS_OK); a run where the GPU failed saves nothing */
        for (c = 0; c < r->ncol; c++) {
            static const struct { int row; const char *id, *unit; int dir, large; } hr[] = {
                { GC_GEMM32_OWN, "gemm32", "GFLOPS", BENCH_HIGHER, 0 }, { GC_FMA32, "fma32", "GFLOPS", BENCH_HIGHER, 0 },
                { GC_COPY, "copy", "GB/s", BENCH_HIGHER, 0 }, { GC_LATENCY, "latency", "\xc2\xb5s", BENCH_LOWER, 0 },
                { GC_FMA16, "fma16", "GFLOPS", BENCH_HIGHER, 0 }, { GC_GEMM16_LIB, "gemm16lib", "GFLOPS", BENCH_HIGHER, 0 },
                { GC_GEMM16_MX, "gemm16mx", "GFLOPS", BENCH_HIGHER, 0 }, { GC_GEMM16_OWNMX, "gemm16ownmx", "GFLOPS", BENCH_HIGHER, 0 },
                { GC_GEMM32_OWN_L, "large gemm32", "GFLOPS", BENCH_HIGHER, 1 }, { GC_GEMM32_LIB_L, "large gemm32lib", "GFLOPS", BENCH_HIGHER, 1 },
                { GC_GEMM16_OWN_L, "large gemm16", "GFLOPS", BENCH_HIGHER, 1 }, { GC_GEMM16_LIB_L, "large gemm16lib", "GFLOPS", BENCH_HIGHER, 1 },
                { GC_GEMM16_MX_L, "large gemm16mx", "GFLOPS", BENCH_HIGHER, 1 }, { GC_GEMM16_OWNMX_L, "large gemm16ownmx", "GFLOPS", BENCH_HIGHER, 1 } };
            const gpucmp_col *k = &r->col[c];
            size_t h;
            if (!k->shown) continue;
            for (h = 0; h < sizeof hr / sizeof hr[0]; h++) {
                char nm[48], lb[96];
                double v = k->v[hr[h].row];
                if ((hr[h].large && !x->large) || k->state[hr[h].row] != CS_OK || !(v > 0)) continue;
                snprintf(nm, sizeof nm, "%.24s %s", k->info.label, hr[h].id);
                snprintf(lb, sizeof lb, "%.24s: %s", k->info.label, gpucmp_row_name[hr[h].row]);   /* the table's column and row */
                bench_cmp_add(&x->cmp, nm, lb, v, hr[h].dir, v >= 100 ? "%.0f %s" : "%.2f %s", v, hr[h].unit);
            }
        }
        bench_cmp_run(&x->cmp, "gpucompare", params, !x->failed && !x->stopped);   /* a Stopped run is compared, never saved */
        bench_save_render("gpucompare", cmp_render, x, o);
        resl[0] = 0;
        for (c = 0; c < r->ncol; c++) {
            const gpucmp_col *k = &r->col[c];
            if (!k->shown) continue;
            rl = strlen(resl);
            snprintf(resl + rl, sizeof resl - rl, "%s%s gemm32 %.0f gflops, fma32 %.0f gflops, copy %.1f GB/s, latency %.1f us", rl ? "; " : "", k->info.label,
                     k->state[GC_GEMM32_OWN] == CS_OK ? k->v[GC_GEMM32_OWN] : 0.0, k->state[GC_FMA32] == CS_OK ? k->v[GC_FMA32] : 0.0,
                     k->state[GC_COPY] == CS_OK ? k->v[GC_COPY] : 0.0, k->state[GC_LATENCY] == CS_OK ? k->v[GC_LATENCY] : 0.0);
#define HV(row) (k->state[row] == CS_OK ? k->v[row] : 0.0)
            /* 4.1: the FP16 story in the log too - new keys only, so an old line can never be compared with a new one by mistake */
            rl = strlen(resl);
            snprintf(resl + rl, sizeof resl - rl, ", fma16 %.0f gflops, gemm16lib %.0f gflops, gemm16mx %.0f gflops, gemm16ownmx %.0f gflops",
                     HV(GC_FMA16), HV(GC_GEMM16_LIB), HV(GC_GEMM16_MX), HV(GC_GEMM16_OWNMX));   /* 4.2: gemm16ownmx (0 where not available) */
            if (x->large) {
                rl = strlen(resl);
                snprintf(resl + rl, sizeof resl - rl, ", large %d: gemm32 %.0f gflops, gemm32lib %.0f gflops, gemm16 %.0f gflops, gemm16lib %.0f gflops, gemm16mx %.0f gflops, gemm16ownmx %.0f gflops",
                         x->large, HV(GC_GEMM32_OWN_L), HV(GC_GEMM32_LIB_L), HV(GC_GEMM16_OWN_L), HV(GC_GEMM16_LIB_L), HV(GC_GEMM16_MX_L), HV(GC_GEMM16_OWNMX_L));
            }
#undef HV
        }
        rl = strlen(resl);
        snprintf(resl + rl, sizeof resl - rl, "%s", x->failed ? " FAILED" : x->stopped ? " STOPPED" : x->wrong ? " WRONG" : "");
        bench_history_add("gpucompare", params, resl);
    }
    rc = x->failed ? -2 : x->stopped ? 1 : x->wrong ? 2 : 0;
    if (x->failed && why) snprintf(why, wn, "%s", x->fail);
    free(x);
    if (!res) free(r);
    gpu_release();
    return rc;
}

#else   /* not Linux */
const char *gpucmp_stage(void) { return ""; }
int bench_gpucompare(const gpucmp_cfg *c, gpucmp_result *r, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    (void)c; (void)r; (void)o; (void)cancel;
    if (why) snprintf(why, wn, "Linux only");
    return -1;
}
#endif
