/* tests/gpu_rocm_unit.c - ROCm OpenCL on an RDNA4 card (SRS 4.0, owner 2026-12-09) WITHOUT a GPU, without any OpenCL or Vulkan runtime:
 *   - gb_rocm_rdna4_match: only the ROCm platform + an RDNA4 (gfx12xx) device; Rusticl, Clover, PoCL, NVIDIA, Intel and older AMD
 *     generations are not it (made-up platform / device strings);
 *   - gb_opencl.open (gpuburn_cl.c) refuses such a device before it touches OpenCL at all unless the choice is ALLOW (the library
 *     is pointed at a file that does not exist, so a call past the gate cannot start anything);
 *   - bench_gpucompare.c's gate (rocm_gate) on made-up columns: no choice = -3 and nothing marked, "use another platform" = the
 *     ROCm column skipped, with the report line (and whether another OpenCL platform's column is left), "carry on" = the column
 *     stays with its report line; a run with nothing left says so.
 *
 *   tests/gpu_rocm_unit        (make test-rocm builds and runs it)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "bench_gpucompare.c"   /* rocm_gate is static there */

#include <stdlib.h>

/* --- stand-ins for everything else bench_gpucompare.c and gpu_backend.c link against: nothing here starts a GPU --- */
const gb_ops gb_vulkan = { GB_VULKAN, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
const gb_ops gb_hip = { GB_HIP, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
const gb_ops gb_cuda = { GB_CUDA, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
int gb_rt_bind_check(int cuda, char *d, size_t n) { (void)cuda; (void)d; (void)n; return -1; }
const char *bench_build_tag(void) { return ""; }
void bench_history_add(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
void bench_no_page_merge(void) {}
void bench_save_render(const char *n, void (*fn)(srs_out *, void *), void *c, srs_out *o) { (void)n; (void)fn; (void)c; (void)o; }
int burn_active(void) { return 0; }
int burn_gpu_pid_set(void) { return 0; }
int gpu_claim(const char *n, const char **w) { (void)n; (void)w; return 1; }
void gpu_claim_text(const char *w, char *b, size_t n) { (void)w; (void)b; (void)n; }
void gpu_release(void) {}
void so_board_footer(srs_out *o) { (void)o; }
void so_kv(srs_out *o, const char *k, int c, const char *v) { (void)o; (void)k; (void)c; (void)v; }
void so_kvf(srs_out *o, const char *k, int c, const char *f, ...) { (void)o; (void)k; (void)c; (void)f; }
void so_note(srs_out *o, const char *s) { (void)o; (void)s; }
void so_par(srs_out *o) { (void)o; }
void so_row(srs_out *o, int n, const char *const *c, const int *k) { (void)o; (void)n; (void)c; (void)k; }
void so_siv_header(srs_out *o, const char *w) { (void)o; (void)w; }
void so_tabs(srs_out *o, const int *p, int n) { (void)o; (void)p; (void)n; }

static int fails;
#define CHECK(c, msg) do { if (c) printf("  ok    %s\n", msg); else { printf("  FAIL  %s\n", msg); fails++; } } while (0)

static const char *ROCM_P = "AMD Accelerated Parallel Processing", *ROCM_V = "Advanced Micro Devices, Inc.", *ROCM_VER = "OpenCL 2.1 AMD-APP.dbg (3686.0)";

static void test_match(void)
{
    puts("== detection (made-up strings)");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1201", "AMD Radeon RX 9070 XT"), "ROCm + gfx1201 (RX 9070 XT)");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1200", ""), "ROCm + gfx1200 (RX 9060 XT)");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1201:xnack-", ""), "gfx id with a feature suffix");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "AMD Radeon Graphics", "AMD Radeon RX 9070"), "board name alone (RX 9070)");
    CHECK(gb_rocm_rdna4_match("rocm opencl", "", "", "gfx12-generic", ""), "platform named ROCm, generic gfx12");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1100", "AMD Radeon RX 7900 XTX"), "ROCm + RDNA3 (gfx1100) is not it");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1030", "AMD Radeon RX 6800"), "ROCm + RDNA2 is not it");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx942", ""), "ROCm + CDNA3 is not it");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1121", ""), "gfx1121 is RDNA3.5-ish, not gfx12");
    CHECK(!gb_rocm_rdna4_match("rusticl", "Mesa/X.org", "OpenCL 3.0 ", "AMD Radeon RX 9070 XT (radeonsi, gfx1201, LLVM 22)", ""), "Rusticl on the same card is not it");
    CHECK(!gb_rocm_rdna4_match("Clover", "Mesa", "OpenCL 1.1 Mesa 25", "gfx1201", ""), "Mesa Clover is not it");
    CHECK(!gb_rocm_rdna4_match("Portable Computing Language", "The pocl project", "OpenCL 3.0 PoCL", "gfx1201", ""), "PoCL is not it");
    CHECK(!gb_rocm_rdna4_match("NVIDIA CUDA", "NVIDIA Corporation", "OpenCL 3.0 CUDA", "NVIDIA GeForce RTX 5090", ""), "NVIDIA is not it");
    CHECK(!gb_rocm_rdna4_match("Intel(R) OpenCL Graphics", "Intel(R) Corporation", "OpenCL 3.0", "Intel(R) Arc(TM) B580", ""), "Intel is not it");
    CHECK(!gb_rocm_rdna4_match(NULL, NULL, NULL, NULL, NULL), "NULL strings are not it");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "xgfx1201", ""), "gfx12 inside another word is not it");
}

static void test_open(void)
{
    gb_ctx *c = NULL;
    gb_info d;
    char why[300];
    puts("== gb_opencl.open: no context before the choice");
    unsetenv("SRS_GPU_SOFTWARE_ONLY");
    setenv("SRS_OPENCL_LIB", "/nonexistent/libOpenCL-srs-test.so", 1);   /* a call past the gate finds no library and starts nothing */
    memset(&d, 0, sizeof d);
    d.backend = GB_OPENCL;
    d.rocm_rdna4 = 1;
    snprintf(d.label, sizeof d.label, "OpenCL (ROCm)");
    gb_rocm_choice_set(GB_ROCM_ASK);
    why[0] = 0;
    CHECK(gb_opencl.open(&c, &d, 0, why, sizeof why) == -1 && !c && strstr(why, "needs your choice"), "no choice: refused, nothing opened");
    gb_rocm_choice_set(GB_ROCM_AVOID);
    why[0] = 0;
    CHECK(gb_opencl.open(&c, &d, 0, why, sizeof why) == -1 && !c && strstr(why, "not used"), "\"use another platform\": refused");
    gb_rocm_choice_set(GB_ROCM_ALLOW);
    why[0] = 0;
    CHECK(gb_opencl.open(&c, &d, 0, why, sizeof why) == -1 && !c && !strstr(why, "choice"), "\"carry on\": past the gate (stops at the missing test library)");
    d.rocm_rdna4 = 0;
    gb_rocm_choice_set(GB_ROCM_ASK);
    why[0] = 0;
    CHECK(gb_opencl.open(&c, &d, 0, why, sizeof why) == -1 && !strstr(why, "choice"), "another platform's device is never held back");
    gb_rocm_choice_set(GB_ROCM_ASK);
}

static void fill(gpucmp_result *r, int rocm, int other)
{
    gpucmp_col *c;
    memset(r, 0, sizeof *r);
    c = &r->col[r->ncol++];
    c->shown = 1; c->backend = GB_VULKAN; snprintf(c->info.label, sizeof c->info.label, "Vulkan"); snprintf(c->info.pci, sizeof c->info.pci, "0000:03:00.0");
    if (rocm) {
        c = &r->col[r->ncol++];
        c->shown = 1; c->backend = GB_OPENCL; c->info.backend = GB_OPENCL; c->info.rocm_rdna4 = 1;
        snprintf(c->info.label, sizeof c->info.label, "OpenCL (ROCm)"); snprintf(c->info.pci, sizeof c->info.pci, "0000:03:00.0");
    }
    if (other) {
        c = &r->col[r->ncol++];
        c->shown = 1; c->backend = GB_OPENCL; c->info.backend = GB_OPENCL;
        snprintf(c->info.label, sizeof c->info.label, "OpenCL (Rusticl)"); snprintf(c->info.pci, sizeof c->info.pci, "0000:03:00.0");
    }
}

static void test_gate(void)
{
    static gpucmp_result r;
    cx x;
    char why[400];
    int rc;
    puts("== GPU Compute's gate (made-up columns)");
    memset(&x, 0, sizeof x);
    x.r = &r;
    fill(&r, 1, 1);
    gb_rocm_choice_set(GB_ROCM_ASK);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == -3 && strstr(why, "hung the GPU") && strstr(why, "--allow-rocm-opencl-rdna4") && strstr(why, "--skip-rocm-opencl-rdna4"), "no choice: -3 with the question and both flags");
    CHECK(!r.col[1].skip && !r.col[1].rocm_note[0], "no choice: nothing marked");
    fill(&r, 1, 1);
    gb_rocm_choice_set(GB_ROCM_AVOID);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == 0 && r.col[1].skip && !r.col[2].skip && !r.col[0].skip, "another platform: only the ROCm column is skipped");
    CHECK(strstr(r.col[1].rocm_note, "not used") && strstr(r.col[1].rocm_note, "other OpenCL platform's column"), "another platform: the report line says so, and that Rusticl's column is the result");
    fill(&r, 1, 0);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == 0 && r.col[1].skip && strstr(r.col[1].rocm_note, "no other OpenCL platform has this GPU"), "another platform, none exists: says so (Vulkan still runs)");
    fill(&r, 1, 0);
    r.col[0].shown = 0;
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == -1 && strstr(why, "nothing is left to run"), "another platform, none exists, nothing else chosen: does not run");
    fill(&r, 1, 1);
    gb_rocm_choice_set(GB_ROCM_ALLOW);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == 0 && !r.col[1].skip && strstr(r.col[1].rocm_note, "used by the user's choice"), "carry on: the column stays, the report line says it was the user's choice");
    fill(&r, 0, 1);
    gb_rocm_choice_set(GB_ROCM_ASK);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == 0 && !r.col[1].rocm_note[0], "no ROCm + RDNA4 column: no question, nothing marked");
    fill(&r, 1, 1);
    x.c.software_only = 1;
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == 0, "test mode (software renderers only): never asks");
    gb_rocm_choice_set(GB_ROCM_ASK);
}

int main(void)
{
    test_match();
    test_open();
    test_gate();
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
