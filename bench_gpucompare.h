/* bench_gpucompare.h - "GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL" (bench_gpucompare.c), new in SRS 2.2.
 * Runs the SAME workloads, with the same sizes, through every compute back end that is installed and has the
 * chosen GPU, and shows them side by side in one table: rows = tests, columns = back ends, with the fastest
 * marked per row and every column's speed as a percentage of Vulkan.
 *
 * Tests: matrix multiplication (GEMM) in FP32, FP16 and FP64, each with the back end's OWN kernel and with the
 * vendor LIBRARY (hipBLAS, cuBLAS, CLBlast) where there is one, and (4.1) FP16 through the library's matrix-unit path
 * (hipBLASLt, cuBLASLt); optional larger matrices (4096 / 8192); a plain multiply-add chain (FP32, FP16 packed pairs, FP64);
 * video-memory copy; upload and download over PCIe; kernel launch round trip. Every result is checked against
 * the same reference as GPU Burnin: a wrong result is shown as an error, never as a speed.
 * OpenCL: every platform is its own column ("OpenCL (ROCm)", "OpenCL (Rusticl)" ...); CUDA that turns out to be
 * ZLUDA is labelled "CUDA (ZLUDA)". Back ends that are not installed say "not installed" with a one-line hint.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BENCH_GPUCOMPARE_H
#define BENCH_GPUCOMPARE_H

#include "gpu_backend.h"
#include "sec.h"

#define GPUCMP_MAXCOL 16

/* the rows, in the order they run and are shown. 4.1: GC_GEMM16_MX and GC_FMA16 are new (no row was renamed or moved out of order,
   so old results read the same); the rows from GC_N_BASE on are the optional large-matrix rows (gpucmp_cfg.large_n), which run after
   the 1024 rows in the same column and are left out (CS_NOTRUN, not shown) when large_n is 0. Nothing stores these numbers: the
   history line and the report use the names.
   4.2: GC_GEMM16_OWNMX / _L new, after the vendor-library matrix-unit rows; no other row moved out of order */
enum { GC_GEMM32_OWN, GC_GEMM32_LIB, GC_GEMM16_OWN, GC_GEMM16_LIB, GC_GEMM16_MX, GC_GEMM16_OWNMX, GC_GEMM64_OWN, GC_GEMM64_LIB,
       GC_FMA32, GC_FMA16, GC_FMA64, GC_COPY, GC_UPLOAD, GC_DOWNLOAD, GC_LATENCY,
       GC_N_BASE,                                     /* rows that always run (the 1024 x 1024 set) */
       GC_GEMM32_OWN_L = GC_N_BASE, GC_GEMM32_LIB_L, GC_GEMM16_OWN_L, GC_GEMM16_LIB_L, GC_GEMM16_MX_L, GC_GEMM16_OWNMX_L,   /* 4.1: large matrices (no FP64) */
       GC_N };
extern const char *const gpucmp_row_name[GC_N];     /* "FP32 matrix multiply, own kernel" ...; a large row: "..., large matrices" */
extern const char *const gpucmp_row_unit[GC_N];     /* "GFLOPS", "GB/s", "µs" */
/* 4.1: the row's title as the report shows it: the name, and for a large row the size that ran ("FP16 matrix multiply, vendor library,
   8192 x 8192"; n <= 0 = not known: the name as it is). Returns b */
const char *gpucmp_row_title(int row, double n, char *b, size_t bn);
/* 4.1: the 1024 row a large row repeats at the bigger size (GC_GEMM16_LIB_L -> GC_GEMM16_LIB); a 1024 row: itself */
int gpucmp_row_base(int row);

/* 4.1: the agreed texts of the new rows' cells and lines (the guide quotes them) */
#define GPUCMP_LARGE_AUTO (-1)                         /* gpucmp_cfg.large_n: pick 8192 / 4096 / none from the cards' video memory */
#define GPUCMP_LARGE_MAX 8192
#define GPUCMP_LIB_LABEL "  FP16 library"              /* the line under a column that carries gb_info.lib_note */
/* the time guard's reason: the estimate at the size, then the same with the 1.5x margin the check uses (bench_gpucompare.c), so a
   plain estimate a little under half a second does not read as a contradiction (4.1 fix round 2; the guide quotes it) */
#define GPUCMP_NA_LARGE_SLOW_FMT "not run at %d: one multiply at %d already took %.2f s here, so %d would take about %.2f s, " \
                                 "%.2f s with SRS's 1.5x safety margin; SRS keeps each piece of GPU work under half a second"
#define GPUCMP_NA_LARGE_VRAM_FMT "not run at %d: it needs about %.1f GiB of video memory, more than half of the %.1f GiB this card has"
#define GPUCMP_NA_LARGE_VRAM_UNKNOWN "not run at %d: this card's video memory is not known (then only 4096 is tried, and only when asked for)"
#define GPUCMP_NA_LARGE_HOST_FMT "not run at %d: it needs about %.1f GiB of free system memory and %.1f GiB is free"
#define GPUCMP_NA_LARGE_BASE "not run: this test did not succeed at 1024 x 1024"

enum { CS_NOTRUN, CS_OK, CS_WRONG, CS_NA, CS_FAILED, CS_STOPPED, CS_SKIPPED };   /* skipped: not run because the GPU failed earlier */

typedef struct {
    unsigned backends;         /* bit (1u << GB_*); 0 = all four */
    double seconds;            /* GPU time per test (default 1.0; 0.1 .. 10) */
    int device;                /* Vulkan device index that fixes "the GPU" (other back ends are matched by PCI address); -1 = default */
    int software_only;         /* tests: only software renderers */
    int tiny;                  /* tests: tiny sizes */
    int large_n;               /* 4.1: the large-matrix rows: 0 = off (default: results stay comparable with every earlier one), 4096,
                                  8192, or GPUCMP_LARGE_AUTO (-1: 8192 when every tested card is a graphics card of its own with 8 GiB
                                  or more, 4096 with 3 GiB or more, else none). Tests (tiny): 8192 means 256, any other value but 0 means 128 */
} gpucmp_cfg;

typedef struct {
    int shown;                 /* 1 = a real column; 0 = back end not installed / no device (hint says why) */
    int backend;
    gb_info info;
    char hint[200];
    int state[GC_N];
    double v[GC_N];
    char note[GC_N][240];
    char aborted[200];         /* the GPU failed during this column */
    int skip;                  /* 4.0: not opened: ROCm (HIP or OpenCL) on RDNA4 and the user chose to skip ROCm on that card */
    char rocm_note[600];       /* 4.0: ROCm on RDNA4: the user's choice, as the report says it (gb_rocm_report_line, up to about 260 bytes with the card
                                  it names, fix round 5) and what became of the column (about 80 more); "" = not that pair */
    char tune[480];            /* how the back end built its own kernels / made its transfers, when not the plain way (gb_ops.note) */
    double size[GC_N];         /* 4.1: the matrix side that really ran in a matrix-multiply cell, from its work (n = cube root of work / 2);
                                  0 = not a matrix row or not known */
} gpucmp_col;

typedef struct {
    gpucmp_col col[GPUCMP_MAXCOL];
    int ncol;
} gpucmp_result;

void gpucmp_cfg_default(gpucmp_cfg *c);
const char *gpucmp_stage(void);      /* "ROCm / HIP: FP32 matrix multiply, library" while running, "" when idle */
/* run, render into o (may be NULL) and ~/.cache/srs/bench-gpucompare.txt, add a history line. r (may be NULL)
   receives the table. 0 ok, 1 stopped, 2 a result was wrong (shown), -1 not started (why says why),
   -2 a GPU failed during the run (table so far shown), -3 ROCm (HIP or OpenCL) would run on an RDNA4 card and the user has not
   chosen yet (gb_rocm_choice() is GB_ROCM_ASK; nothing was opened; why = the question, gb_rocm_refusal()) */
int  bench_gpucompare(const gpucmp_cfg *c, gpucmp_result *r, srs_out *o, volatile int *cancel, char *why, size_t wn);
/* 4.1: the "up to about N seconds" before a run: nb back ends, secs per test, large_n as gpucmp_cfg.large_n */
double gpucmp_estimate_s(int nb, double secs, int large_n);
/* 4.1: the --matrix-large word ("off", "4096", "8192", "auto") as gpucmp_cfg.large_n; -2 = not one of them */
int  gpucmp_large_parse(const char *v);
/* 3.1.1: 1 = an OpenCL column whose platform version names a ".dbg" build of the runtime (runtime: gb_info.runtime) */
int  gpucmp_dbg_runtime(int backend, const char *runtime);

#endif
