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
#include <unistd.h>

/* --- stand-ins for everything else bench_gpucompare.c and gpu_backend.c link against: nothing here starts a GPU --- */
const gb_ops gb_vulkan = { GB_VULKAN, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
const gb_ops gb_hip = { GB_HIP, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
const gb_ops gb_cuda = { GB_CUDA, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
int gb_cuda_zluda(void) { return 0; }   /* (gpuburn_rt.c is not linked here: no ZLUDA) */
int gb_rt_bind_check(int cuda, char *d, size_t n) { (void)cuda; (void)d; (void)n; return -1; }
const char *bench_build_tag(void) { return ""; }
void bench_history_add(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
void bench_no_page_merge(void) {}
/* 4.3: the busy sampler, the run conditions and the comparison are stood in (no /proc, no /sys, no saved rows) */
void busy_begin(int k) { (void)k; }
void busy_cond_begin(srs_out *o, const char *blockdev) { (void)o; (void)blockdev; }
void bench_busy_note(srs_out *o) { (void)o; }
bench_cmp_row *bench_cmp_add(bench_cmp *c, const char *row, const char *label, double v, int dir, const char *fmt, ...) { (void)c; (void)row; (void)label; (void)v; (void)dir; (void)fmt; return NULL; }
void bench_cmp_run(bench_cmp *c, const char *test, const char *params, int save) { (void)c; (void)test; (void)params; (void)save; }
void bench_cmp_show(srs_out *o, const bench_cmp *c) { (void)o; (void)c; }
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
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1201", "AMD Radeon RX 9070 XT", -1), "ROCm + gfx1201 (RX 9070 XT)");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1200", "", -1), "ROCm + gfx1200 (RX 9060 XT)");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1201:xnack-", "", -1), "gfx id with a feature suffix");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "AMD Radeon Graphics", "AMD Radeon RX 9070", -1), "board name alone (RX 9070)");
    CHECK(gb_rocm_rdna4_match("rocm opencl", "", "", "gfx12-generic", "", -1), "platform named ROCm, generic gfx12");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1100", "AMD Radeon RX 7900 XTX", -1), "ROCm + RDNA3 (gfx1100) is not it");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1030", "AMD Radeon RX 6800", -1), "ROCm + RDNA2 is not it");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx942", "", -1), "ROCm + CDNA3 is not it");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1121", "", -1), "gfx1121 is RDNA3.5-ish, not gfx12");
    CHECK(!gb_rocm_rdna4_match("rusticl", "Mesa/X.org", "OpenCL 3.0 ", "AMD Radeon RX 9070 XT (radeonsi, gfx1201, LLVM 22)", "", -1), "Rusticl on the same card is not it");
    CHECK(!gb_rocm_rdna4_match("Clover", "Mesa", "OpenCL 1.1 Mesa 25", "gfx1201", "", -1), "Mesa Clover is not it");
    CHECK(!gb_rocm_rdna4_match("Portable Computing Language", "The pocl project", "OpenCL 3.0 PoCL", "gfx1201", "", -1), "PoCL is not it");
    CHECK(!gb_rocm_rdna4_match("NVIDIA CUDA", "NVIDIA Corporation", "OpenCL 3.0 CUDA", "NVIDIA GeForce RTX 5090", "", -1), "NVIDIA is not it");
    CHECK(!gb_rocm_rdna4_match("Intel(R) OpenCL Graphics", "Intel(R) Corporation", "OpenCL 3.0", "Intel(R) Arc(TM) B580", "", -1), "Intel is not it");
    CHECK(!gb_rocm_rdna4_match(NULL, NULL, NULL, NULL, NULL, -1), "NULL strings are not it");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "xgfx1201", "", -1), "FAIL SAFE: a name that is no gfx id (xgfx1201) on ROCm is warned about");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "", "", -1), "FAIL SAFE: no names at all on ROCm is warned about");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "AMD Radeon Graphics", "", -1), "FAIL SAFE: unknown card name on ROCm is warned about");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "AMD (gfx1201)", "", -1), "gfx id in brackets");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "", "", 12), "kernel GC major 12 decides, whatever the names");
    CHECK(gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "Mystery", "", 12), "kernel GC major 12 with an unknown name");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "gfx1201", "", 11), "kernel GC major 11 beats a gfx12 name");
    CHECK(!gb_rocm_rdna4_match(ROCM_P, ROCM_V, ROCM_VER, "", "", 9), "kernel GC major 9 (Vega / CDNA) is not it");
    CHECK(!gb_rocm_rdna4_match("rusticl", "Mesa/X.org", "OpenCL 3.0 ", "", "", 12), "Rusticl is never it, even on a GC 12 card");
    CHECK(!gb_rocm_rdna4_match("Intel(R) OpenCL Graphics", "Intel(R) Corporation", "OpenCL 3.0", "", "", -1), "other platforms are not warned about when names are empty");
}

static void mk(const char *root, const char *pci, const char *val)
{
    char d[500], f[560];
    FILE *fp;
    snprintf(d, sizeof d, "mkdir -p '%s/sys/bus/pci/devices/%s/ip_discovery/die/0/GC/0'", root, pci);
    if (system(d)) abort();
    snprintf(f, sizeof f, "%s/sys/bus/pci/devices/%s/ip_discovery/die/0/GC/0/major", root, pci);
    fp = fopen(f, "w");
    if (!fp) abort();
    fputs(val, fp);
    fclose(fp);
}

static void test_sysfs(void)
{
    char root[] = "/tmp/srs-rocm-unit-XXXXXX", cmd[300];

    puts("== the kernel's GC major from a made-up /sys tree");

    if (!mkdtemp(root)) { puts("  FAIL  mkdtemp"); fails++; return; }
    mk(root, "0000:03:00.0", "12\n");
    mk(root, "0000:0a:00.0", "11\n");
    mk(root, "0000:0b:00.0", "garbage\n");
    CHECK(gb_rocm_gc_major(root, "0000:03:00.0") == 12, "GC 12 read (RDNA4)");
    CHECK(gb_rocm_gc_major(root, "0000:0a:00.0") == 11, "GC 11 read");
    CHECK(gb_rocm_gc_major(root, "0000:0b:00.0") == -1, "a file that is no number: unknown");
    CHECK(gb_rocm_gc_major(root, "0000:09:00.0") == -1, "no such card: unknown");
    CHECK(gb_rocm_gc_major(root, "") == -1 && gb_rocm_gc_major(root, NULL) == -1, "no PCI address: unknown");
    CHECK(gb_rocm_gc_major(root, "../../x") == -1, "a PCI address with .. or / is refused");
    {
        static const char *const bad[] = { "0000:03:00.8", "0000:03:00.", "000:03:00.0", "00000:03:00.0", "0000:3:00.0", "0000-03-00.0", "0000:03:00.0/", "0000:03:00.0 ",
                                           "0000:0g:00.0", "0000:03:00.0\n", "..:..:..:.", "0000:03:00.00", "0000/03/00.0" };
        size_t k;
        int all = 1;
        for (k = 0; k < sizeof bad / sizeof *bad; k++) if (gb_rocm_gc_major(root, bad[k]) != -1) { printf("        not refused: [%s]\n", bad[k]); all = 0; }
        CHECK(all, "only xxxx:xx:xx.x (4 hex : 2 hex : 2 hex . 0-7) is accepted; 13 bad strings give -1");
        mk(root, "0000:0A:00.7", "12\n");
        CHECK(gb_rocm_gc_major(root, "0000:0A:00.7") == 12, "upper-case hex and function 7 are accepted");
    }
    CHECK(gb_rocm_gc_major("/nonexistent-srs-root", "0000:03:00.0") == -1, "no sysfs file at all: unknown");
    unsetenv("SRS_TESTING"); setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    CHECK(!strcmp(gb_rocm_sysfs_root(), ""), "the made-up root is used only with SRS_TESTING=1");
    setenv("SRS_TESTING", "1", 1);
    CHECK(!strcmp(gb_rocm_sysfs_root(), root), "SRS_TESTING=1 + absolute root: the made-up tree");
    unsetenv("SRS_TESTING"); unsetenv("SRS_TEST_SYSFS_ROOT");
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd)) puts("  (could not remove the temp tree)");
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
    char why[900];
    int rc;
    puts("== GPU Compute's gate (made-up columns)");
    memset(&x, 0, sizeof x);
    x.r = &r;
    fill(&r, 1, 1);
    gb_rocm_choice_set(GB_ROCM_ASK);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == -3 && strstr(why, "hung the GPU") && strstr(why, "--allow-rocm-rdna4") && strstr(why, "--skip-rocm-rdna4") && strstr(why, "ROCm (HIP and OpenCL)"), "no choice: -3 with the question and both flags");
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
    r.col[1].info.pci[0] = 0; r.col[2].info.pci[0] = 0;   /* two unknown PCI addresses are not "the same GPU" */
    gb_rocm_choice_set(GB_ROCM_AVOID);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == 0 && strstr(r.col[1].rocm_note, "no other OpenCL platform has this GPU"), "empty PCI addresses never match each other");
    fill(&r, 1, 1);
    gb_rocm_pending_set(0);
    gb_rocm_choice_set(GB_ROCM_ASK);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == -3 && gb_rocm_pending(), "no choice: the command line is told a question is pending");
    gb_rocm_pending_set(0);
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

/* 4.0 (owner 2026-12-10): ROCm's HIP hung the owner's RX 9070 XT after ROCm's OpenCL had been skipped: HIP is classified too, from /sys */
static void mkattr(const char *root, const char *pci, const char *name, const char *val)
{
    char d[500], f[560];
    FILE *fp;
    snprintf(d, sizeof d, "mkdir -p '%s/sys/bus/pci/devices/%s'", root, pci);
    if (system(d)) abort();
    snprintf(f, sizeof f, "%s/sys/bus/pci/devices/%s/%s", root, pci, name);
    if (!(fp = fopen(f, "w"))) abort();
    fputs(val, fp);
    fclose(fp);
}
static void test_hip(void)
{
    char root[] = "/tmp/srs-rocm-unit-XXXXXX", r2[] = "/tmp/srs-rocm-unit-XXXXXX", cmd[300];
    static gpucmp_result r;
    cx x;
    char why[900];
    int rc;
    puts("== HIP on an RDNA4 card (4.0, 2026-12-10): told from /sys, no HIP call");
    if (!mkdtemp(root) || !mkdtemp(r2)) { puts("  FAIL  mkdtemp"); fails++; return; }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    mk(root, "0000:03:00.0", "12\n"); mkattr(root, "0000:03:00.0", "vendor", "0x1002\n"); mkattr(root, "0000:03:00.0", "class", "0x030000\n");   /* RX 9070 XT */
    mk(root, "0000:0e:00.0", "10\n"); mkattr(root, "0000:0e:00.0", "vendor", "0x1002\n"); mkattr(root, "0000:0e:00.0", "class", "0x038000\n");   /* Raphael iGPU */
    mkattr(root, "0000:01:00.0", "vendor", "0x10de\n"); mkattr(root, "0000:01:00.0", "class", "0x030000\n");   /* an NVIDIA card: no GC file */
    mkattr(root, "0000:05:00.0", "vendor", "0x1002\n"); mkattr(root, "0000:05:00.0", "class", "0x030000\n");   /* AMD, no GC file */
    CHECK(gb_rocm_card_rdna4("0000:03:00.0"), "GC 12: RDNA4");
    CHECK(!gb_rocm_card_rdna4("0000:0e:00.0"), "GC 10 (an iGPU): not it");
    CHECK(!gb_rocm_card_rdna4("0000:01:00.0"), "another vendor's card without a GC file: not it");
    CHECK(gb_rocm_card_rdna4("0000:05:00.0"), "FAIL SAFE: an AMD card whose GC major cannot be read counts as RDNA4");
    CHECK(gb_rocm_card_rdna4("0000:09:00.0"), "FAIL SAFE: a PCI address with nothing readable counts as RDNA4");
    CHECK(gb_rocm_card_rdna4(NULL) && gb_rocm_card_rdna4(""), "no PCI address: any AMD display controller that is RDNA4 counts");
    mk(r2, "0000:0a:00.0", "11\n"); mkattr(r2, "0000:0a:00.0", "vendor", "0x1002\n"); mkattr(r2, "0000:0a:00.0", "class", "0x030000\n");
    mkattr(r2, "0000:01:00.0", "vendor", "0x10de\n"); mkattr(r2, "0000:01:00.0", "class", "0x030000\n");
    setenv("SRS_TEST_SYSFS_ROOT", r2, 1);
    CHECK(!gb_rocm_card_rdna4(NULL), "an RDNA3 card and an NVIDIA card only: no AMD card is RDNA4");
    {   /* (fix round 2, R-3) a device whose class or vendor cannot be read, and a PCI folder with no device: fail safe */
        char d[600];
        snprintf(d, sizeof d, "mkdir -p '%s/sys/bus/pci/devices/0000:07:00.0'", r2);
        if (system(d)) abort();
        CHECK(gb_rocm_card_rdna4(NULL), "FAIL SAFE: a device entry whose class / vendor cannot be read counts as RDNA4 (not skipped)");
        snprintf(d, sizeof d, "rm -rf '%s/sys/bus/pci/devices/'* && test -d '%s/sys/bus/pci/devices'", r2, r2);
        if (system(d)) abort();
        CHECK(gb_rocm_card_rdna4(NULL), "FAIL SAFE: a PCI folder that opens but holds no device counts as RDNA4");
    }
    setenv("SRS_TEST_SYSFS_ROOT", "/nonexistent-srs-root", 1);
    CHECK(gb_rocm_card_rdna4(NULL), "FAIL SAFE: the PCI folder cannot be read: counts as RDNA4");
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    CHECK(gb_rocm_hip_rdna4("0000:03:00.0", "AMD Radeon Graphics"), "a HIP device on the GC 12 card: marked");
    CHECK(!gb_rocm_hip_rdna4("0000:0e:00.0", "AMD Radeon Graphics"), "a HIP device on the GC 10 card: not marked");
    CHECK(gb_rocm_hip_rdna4("", "AMD Radeon RX 9070 XT"), "no PCI address: the RX 9070 name marks it");
    CHECK(!gb_rocm_hip_rdna4("", "gfx1100"), "no PCI address, a gfx1100 name: not marked");
    CHECK(gb_rocm_hip_rdna4("", "SRS test stub GPU"), "FAIL SAFE: no PCI address and a name that says nothing: marked");
    CHECK(gb_rocm_flag("--allow-rocm-rdna4") == GB_ROCM_ALLOW && gb_rocm_flag("--allow-rocm-opencl-rdna4") == GB_ROCM_ALLOW
          && gb_rocm_flag("--skip-rocm-rdna4") == GB_ROCM_AVOID && gb_rocm_flag("--skip-rocm-opencl-rdna4") == GB_ROCM_AVOID && gb_rocm_flag("--yes") == -1,
          "the new flags and the earlier -opencl- names give the same choice");
    CHECK(strstr(gb_rocm_warning(), "On RDNA4 cards (Radeon RX 9000), ROCm compute has hung the GPU and caused a full GPU reset on the author's PC") &&
          strstr(gb_rocm_warning(), "The Vulkan back end runs the same work safely on these cards."), "the warning says what happened and that Vulkan is safe");
    puts("== GPU Compute's gate with HIP");
    memset(&x, 0, sizeof x);
    x.r = &r;
    fill(&r, 0, 0);
    x.rocm_hip_ask = 1;   /* build_columns: HIP would run on an RDNA4 card, nobody chose: HIP not started */
    gb_rocm_choice_set(GB_ROCM_ASK);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == -3 && strstr(why, "hung the GPU"), "HIP not started for want of a choice: -3, the question");
    x.rocm_hip_ask = 0;
    fill(&r, 0, 0);
    {
        gpucmp_col *c = &r.col[r.ncol++];
        c->shown = 1; c->backend = GB_HIP; c->info.backend = GB_HIP; c->info.rocm_rdna4 = 1;
        snprintf(c->info.label, sizeof c->info.label, "ROCm / HIP"); snprintf(c->info.pci, sizeof c->info.pci, "0000:03:00.0");
    }
    gb_rocm_choice_set(GB_ROCM_AVOID);
    rc = rocm_gate(&x, why, sizeof why);
    CHECK(rc == 0 && r.col[1].skip && !r.col[0].skip && strstr(r.col[1].rocm_note, "was not opened") && !strstr(r.col[1].rocm_note, "OpenCL platform has"),
          "skip: a listed HIP column is skipped and its note names HIP, not OpenCL; Vulkan still runs");
    gb_rocm_choice_set(GB_ROCM_ASK);
    unsetenv("SRS_TESTING"); unsetenv("SRS_TEST_SYSFS_ROOT");
    snprintf(cmd, sizeof cmd, "rm -rf '%s' '%s'", root, r2);
    if (system(cmd)) puts("  (could not remove the temp trees)");
}

/* (fix round 5, M-6) gb_rocm_platform, gb_rocm_any_rdna4, the question's three "where" texts with and without "also" (M-4), the report
   line naming the card (M-2) and the --list suffix's source (gb_rocm_choice) */
static void test_any(void)
{
    char a[] = "/tmp/srs-rocm-unit-XXXXXX", cmd[400];
    const char *t;
    puts("== ROCm's OpenCL platform by its names (no OpenCL call)");
    CHECK(gb_rocm_platform("AMD Accelerated Parallel Processing", "Advanced Micro Devices, Inc.", "OpenCL 2.1 AMD-APP (3686.0)"), "\"AMD Accelerated Parallel Processing\": ROCm's");
    CHECK(gb_rocm_platform("", "", "OpenCL 2.1 AMD-APP.dbg (3686.0)"), "a version with AMD-APP: ROCm's");
    CHECK(gb_rocm_platform("rocm opencl", "", ""), "a platform named ROCm: ROCm's");
    CHECK(!gb_rocm_platform("rusticl", "Mesa/X.org", "OpenCL 3.0 "), "Rusticl: not ROCm's");
    CHECK(!gb_rocm_platform("Clover", "Mesa", "OpenCL 1.1 Mesa 25"), "Clover: not ROCm's");
    CHECK(!gb_rocm_platform("Portable Computing Language", "The pocl project", "OpenCL 3.0 PoCL"), "PoCL: not ROCm's");
    CHECK(!gb_rocm_platform("AMD Accelerated Parallel Processing", "Mesa", "OpenCL 3.0 AMD-APP"), "any \"Mesa\" vendor wins: not ROCm's");
    CHECK(!gb_rocm_platform("NVIDIA CUDA", "NVIDIA Corporation", "OpenCL 3.0 CUDA") && !gb_rocm_platform(NULL, NULL, NULL), "NVIDIA, and NULL names: not ROCm's");
    puts("== the whole PC (gb_rocm_any_rdna4) and the question's wording");
    if (!mkdtemp(a)) { puts("  FAIL  mkdtemp"); fails++; return; }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", a, 1);
    /* one RDNA3 card and an NVIDIA card: not asked */
    mk(a, "0000:0a:00.0", "11\n"); mkattr(a, "0000:0a:00.0", "vendor", "0x1002\n"); mkattr(a, "0000:0a:00.0", "class", "0x030000\n");
    mkattr(a, "0000:01:00.0", "vendor", "0x10de\n"); mkattr(a, "0000:01:00.0", "class", "0x030000\n");
    mkattr(a, "0000:00:14.0", "vendor", "0x1022\n"); mkattr(a, "0000:00:14.0", "class", "0x0c0500\n");   /* not a display controller */
    CHECK(!gb_rocm_any_rdna4(), "an RDNA3 card, an NVIDIA card and an AMD chipset device: no RDNA4 card");
    t = gb_rocm_warning();
    CHECK(!strstr(t, "would start on") && strstr(t, "Skip ROCm (HIP and OpenCL) for this run, or carry on with it?"), "no RDNA4 card: the question names no card");
    /* one RDNA4 card only (the owner's PC): "would start on", no "also" */
    snprintf(cmd, sizeof cmd, "rm -rf '%s/sys/bus/pci/devices/0000:0a:00.0'", a);
    if (system(cmd)) abort();
    mk(a, "0000:03:00.0", "12\n"); mkattr(a, "0000:03:00.0", "vendor", "0x1002\n"); mkattr(a, "0000:03:00.0", "class", "0x030000\n");
    CHECK(gb_rocm_any_rdna4(), "one GC 12 card: RDNA4 in the PC");
    t = gb_rocm_warning();
    CHECK(strstr(t, " ROCm would start on the card at PCI 0000:03:00.0 (RDNA4).") && !strstr(t, "also"), "one AMD card (GC 12): \"ROCm would start on the card at PCI 0000:03:00.0 (RDNA4)\", no \"also\"");
    t = gb_rocm_report_line(GB_ROCM_ALLOW);
    CHECK(strstr(t, "was used by the user's choice") && strstr(t, "asked because of the card at PCI 0000:03:00.0 (RDNA4)"), "the Allow report line names the RDNA4 card");
    t = gb_rocm_report_line(GB_ROCM_AVOID);
    CHECK(strstr(t, "was not used, by the user's choice") && strstr(t, "asked because of the card at PCI 0000:03:00.0 (RDNA4)"), "the Skip report line names the RDNA4 card");
    CHECK(!gb_rocm_report_line(GB_ROCM_ASK)[0], "no choice: no report line");
    /* an RDNA3 card beside it (the mixed PC): "also" */
    mk(a, "0000:0a:00.0", "11\n"); mkattr(a, "0000:0a:00.0", "vendor", "0x1002\n"); mkattr(a, "0000:0a:00.0", "class", "0x030000\n");
    t = gb_rocm_warning();
    CHECK(strstr(t, "ROCm starts on every AMD card in the PC, so it would also start on the card at PCI 0000:03:00.0 (RDNA4)."), "two AMD cards: \"... so it would also start on the card at PCI 0000:03:00.0 (RDNA4)\"");
    /* an AMD card whose generation cannot be read (no GC file) */
    snprintf(cmd, sizeof cmd, "rm -rf '%s/sys/bus/pci/devices/0000:03:00.0'", a);
    if (system(cmd)) abort();
    mkattr(a, "0000:05:00.0", "vendor", "0x1002\n"); mkattr(a, "0000:05:00.0", "class", "0x030000\n");
    CHECK(gb_rocm_any_rdna4(), "FAIL SAFE: an AMD card without a GC major counts");
    t = gb_rocm_warning();
    CHECK(strstr(t, "would also start on the AMD card at PCI 0000:05:00.0 (its generation cannot be read, so it counts as RDNA4)."), "the second where text: the AMD card whose generation cannot be read");
    CHECK(strstr(gb_rocm_report_line(GB_ROCM_AVOID), "asked because of the AMD card at PCI 0000:05:00.0 (its generation cannot be read"), "  ... and the report line names it");
    /* a device that cannot be read at all */
    snprintf(cmd, sizeof cmd, "rm -rf '%s/sys/bus/pci/devices/0000:05:00.0' && mkdir -p '%s/sys/bus/pci/devices/0000:07:00.0'", a, a);
    if (system(cmd)) abort();
    CHECK(gb_rocm_any_rdna4(), "FAIL SAFE: a device that cannot be read counts");
    t = gb_rocm_warning();
    CHECK(strstr(t, "the PCI device 0000:07:00.0 (it cannot be read, so it counts as RDNA4)."), "the third where text: the PCI device that cannot be read");
    puts("== gb_rocm_choice() reads back what was set (cli.c picks the --list suffix from it; the suffix text itself is checked by gpu-stub-test.sh)");
    gb_rocm_choice_set(GB_ROCM_ALLOW); CHECK(gb_rocm_choice() == GB_ROCM_ALLOW, "set ALLOW reads back ALLOW");
    gb_rocm_choice_set(GB_ROCM_AVOID); CHECK(gb_rocm_choice() == GB_ROCM_AVOID, "set AVOID reads back AVOID");
    gb_rocm_choice_set(42); CHECK(gb_rocm_choice() == GB_ROCM_ASK, "anything else reads back ASK");
    unsetenv("SRS_TESTING"); unsetenv("SRS_TEST_SYSFS_ROOT");
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", a);
    if (system(cmd)) puts("  (could not remove the temp tree)");
}

int main(void)
{
    test_match();
    test_sysfs();
    test_open();
    test_gate();
    test_hip();
    test_any();
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
