/* tests/gpuburn_vram_unit.c - GPU Burnin's VRAM pattern load (SRS 3.0) WITHOUT a GPU: bench_gpuburn.c's worker_vram and
 * its controller driven through a FAKE back end in host memory (no Vulkan, no driver, no GPU or CPU load beyond a few
 * seconds of one thread), and the pure parts in gpuburn_vram.h (3.0 phase 9 triple check):
 *   - a whole run: at least one whole pass, the closing check, then the bandwidth probe;
 *   - the first wrong value ends the run at once (FAIL), also one put in just before the closing check;
 *   - a run too short to read every part back ends early without a verdict (GBE_INCOMPLETE), no bandwidth;
 *   - the memory's own temperature sensor stops the load at the limit (a made-up hwmon under SRS_TEST_SYSFS_ROOT);
 *   - the probe's copies per timed run come from gpu-burn --probe-reps when given (capped at what the back end takes);
 *   - All GPUs: a wrong value on one device FAILS the run, also when another device was ended by it first;
 *   - the pattern: the checkerboard takes both phases, the walking one all 32 places, parts i and i + 32 (the same word
 *     numbers past the 16 GiB wrap) never hold the same pattern, and the shader's pat() is the same text as the C one;
 *   - the fill size: 70 % of free on a graphics card, at most 512 MiB on an integrated GPU, half the heap without a free
 *     figure, nothing when the driver says nothing is free.
 *
 *   tests/gpuburn_vram_unit SOURCE-DIR      (make test-vram builds and runs it)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "bench.h"
#include "bench_gpu.h"
#include "bench_gpuburn.h"
#include "burner.h"
#include "gpuburn_vram.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int fails;
#define CHECK(c, ...) do { if (c) { printf("  ok    "); printf(__VA_ARGS__); putchar('\n'); } else { printf("  FAIL  "); printf(__VA_ARGS__); printf(" (line %d)\n", __LINE__); fails++; } } while (0)

/* ---------------------------------------------------------------- stubs of what bench_gpuburn.c links against */
void so_tabs(srs_out *o, const int *px, int n) { (void)o; (void)px; (void)n; }
void so_par(srs_out *o) { (void)o; }
void so_kv(srs_out *o, const char *k, int color, const char *v) { (void)o; (void)k; (void)color; (void)v; }
static char last_result[400];   /* the report's "Result of the run" line (3.0 RTM final fixes: FAIL / NO VERDICT) */
void so_kvf(srs_out *o, const char *k, int color, const char *fmt, ...)
{
    va_list ap;
    (void)o; (void)color;
    if (strcmp(k, "Result of the run")) return;
    va_start(ap, fmt);
    vsnprintf(last_result, sizeof last_result, fmt, ap);
    va_end(ap);
}
void so_row(srs_out *o, int n, const char *const *cells, const int *colors) { (void)o; (void)n; (void)cells; (void)colors; }
void so_head(srs_out *o, const char *title) { (void)o; (void)title; }
void so_note(srs_out *o, const char *s) { (void)o; (void)s; }
void so_siv_header(srs_out *o, const char *what) { (void)o; (void)what; }
void so_board_footer(srs_out *o) { (void)o; }
void bench_save_render(const char *name, void (*fn)(srs_out *, void *), void *ctx, srs_out *o) { (void)name; last_result[0] = 0; fn(o, ctx); }
static char last_hist[600];   /* the last history line (3.0 RTM L55) */
void bench_history_add(const char *test, const char *params, const char *result) { (void)test; (void)params; snprintf(last_hist, sizeof last_hist, "%s", result); }
const char *bench_build_tag(void) { return "test"; }
/* 4.3: the busy note and the comparison are stood in (busy.c itself is linked; main sets SRS_TESTING=1 and a quiet made-up /proc) */
void bench_busy_note(srs_out *o) { (void)o; }
bench_cmp_row *bench_cmp_add(bench_cmp *c, const char *row, const char *label, double v, int dir, const char *fmt, ...) { (void)c; (void)row; (void)label; (void)v; (void)dir; (void)fmt; return NULL; }
void bench_cmp_run(bench_cmp *c, const char *test, const char *params, int save) { (void)c; (void)test; (void)params; (void)save; }
void bench_cmp_show(srs_out *o, const bench_cmp *c) { (void)o; (void)c; }
int burn_active(void) { return 0; }
int burn_gpu_pid_set(void) { return 0; }
int gpu_claim(const char *name, const char **who) { (void)name; (void)who; return 1; }
void gpu_release(void) {}
void gpu_claim_hung(void) {}
void gpu_claim_text(const char *who, char *buf, size_t n) { (void)who; snprintf(buf, n, "busy"); }
int gb_find_by_pci(const gb_info *l, int n, const char *pci) { int i; for (i = 0; i < n; i++) if (!strcmp(l[i].pci, pci)) return i; return -1; }
int gb_cuda_zluda(void) { return 0; }   /* (gpuburn_rt.c is not linked here: no ZLUDA) */
int gb_software_only(int so) { return so; }   /* (gpu_backend.c is not linked here; gpuburn_list asks it) */
const char *const gb_name[GB_N] = { "Vulkan", "ROCm / HIP", "CUDA", "OpenCL" };

/* ---------------------------------------------------------------- the fake back end (host memory, the real pattern) */
#define FMAXP 64
static struct {
    int parts, ndev;
    size_t words;                 /* words per part */
    double part_ms;               /* fake (and slept) milliseconds per part read back */
    int inj_dev, inj_part, inj_closing;   /* one wrong word: on this device, in this part ... */
    unsigned inj_after;           /* ... once the part was read back this often (not with inj_closing) */
    size_t inj_word;
    int probe_reps_seen, probe_maxreps;
    int vram_calls, closing_calls;
    int delay_dev;                /* 3.0 RTM M11: this device's first piece takes delay_ms of wall time (a piece still in */
    double delay_ms;              /* flight when another device ends the run) */
    int delay_lost;               /* 3.0 RTM L54: that delayed piece answers GBP_LOST (the device was lost: a GPU reset) */
    size_t probe_max;             /* 3.0 RTM L57: the probe's prep refuses a buffer larger than this (0 = any) */
    int discrete;                 /* 3.0 RTM L57: the fake devices are graphics cards of their own (with 8 GiB) */
    int refuse_dev;               /* 3.0 RTM L56: this device's fill is refused (prep: GBP_UNSUPPORTED, as no free memory); -2 = all */
    size_t probe_clamp;           /* Codex run 3 F18: the probe's prep GIVES at most this (as Vulkan's largest storage buffer; 0 = any) */
    double prep_ms;               /* Codex run 3 F17: the first fill takes this long (wall time) */
    double gemm_prep_ms;          /* 3.0 RTM final fixes (F15): the compute load's set-up takes this long (wall time) */
} F;
struct gb_ctx {
    int dev, kind;
    uint32_t *m[FMAXP], seed[FMAXP], mode[FMAXP];
    unsigned checks[FMAXP];
    int vnext, injected, delayed;
};
static void nap(double ms) { struct timespec t = { (time_t)(ms / 1000), (long)((ms - (time_t)(ms / 1000) * 1000) * 1e6) }; nanosleep(&t, NULL); }
static int f_av(char *h, size_t n) { (void)h; (void)n; return 1; }
static int f_list(gb_info *o, int max, char *w, size_t wn)
{
    int i;
    (void)w; (void)wn;
    for (i = 0; i < F.ndev && i < max; i++) {
        memset(&o[i], 0, sizeof o[i]);
        o[i].backend = GB_VULKAN; o[i].index = i;
        snprintf(o[i].label, sizeof o[i].label, "Vulkan");
        snprintf(o[i].device, sizeof o[i].device, "Fake GPU %d", i);
        snprintf(o[i].pci, sizeof o[i].pci, i ? "0000:0d:00.0" : "0000:0c:00.0");
        snprintf(o[i].kind, sizeof o[i].kind, "GPU");
        o[i].discrete = F.discrete;
        o[i].mem_bytes = F.discrete ? 8.0 * 1073741824.0 : 0;
    }
    return F.ndev;
}
static int f_open(gb_ctx **c, const gb_info *d, int so, char *w, size_t wn) { (void)so; (void)w; (void)wn; *c = calloc(1, sizeof **c); (*c)->dev = d->index; return 0; }
static void f_release(gb_ctx *c) { int i; for (i = 0; i < FMAXP; i++) { free(c->m[i]); c->m[i] = NULL; } }
static void f_close(gb_ctx *c) { if (c) { f_release(c); free(c); } }
static const char *f_err(gb_ctx *c) { (void)c; return ""; }
static int f_prep(gb_ctx *c, int kind, int prec, int variant, size_t n, double *work, unsigned *maxreps)
{
    int i;
    size_t k;
    (void)prec; (void)variant; (void)n;
    f_release(c);
    c->kind = kind;
    if (kind == GK_VRAM && (F.refuse_dev == -2 || c->dev == F.refuse_dev)) return GBP_UNSUPPORTED;
    if (kind == GK_VRAM) {
        if (F.prep_ms > 0) nap(F.prep_ms);
        for (i = 0; i < F.parts; i++) {
            c->m[i] = malloc(F.words * 4);
            c->seed[i] = gb_vram_first_seed(i, 0x5EED1234u);
            c->mode[i] = gb_vram_first_mode(i);
            c->checks[i] = 0;
            for (k = 0; k < F.words; k++) c->m[i][k] = gb_vram_pat((uint32_t)(i * F.words + k), c->seed[i], c->mode[i]);
        }
        c->vnext = 0;
        *work = 2.0 * F.words * 4;
        *maxreps = (unsigned)F.parts;
        return GBP_OK;
    }
    if (kind == GK_GEMM) {   /* the compute load (3.0 RTM final fixes, F15): one 10 ms multiplication per rep */
        if (F.gemm_prep_ms > 0) nap(F.gemm_prep_ms);
        *work = 1e9;
        *maxreps = 64;
        return GBP_OK;
    }
    if (kind == GK_PROBE && F.probe_max && n > F.probe_max) return GBP_ERROR;
    if (kind == GK_PROBE) {   /* (the size asked for, or less with probe_clamp: work = 2 x the buffer it GAVE) */
        size_t got = F.probe_clamp && n > F.probe_clamp ? F.probe_clamp : n;
        *work = 2.0 * (double)got;
        *maxreps = (unsigned)F.probe_maxreps;
        return GBP_OK;
    }
    return GBP_UNSUPPORTED;
}
static int f_run(gb_ctx *c, unsigned reps, double *secs, long *wrong)
{
    *wrong = 0;
    if (c->kind == GK_PROBE) { F.probe_reps_seen = (int)reps; *secs = reps * 0.0001; return GBP_OK; }
    if (c->kind == GK_GEMM) { *secs = reps * 0.010; nap(reps * 10.0); return GBP_OK; }
    {
        int only = (reps & GB_VRAM_CHECK_ONLY) != 0;
        unsigned r;
        reps &= ~GB_VRAM_CHECK_ONLY;
        F.vram_calls++;
        if (only) F.closing_calls++;
        for (r = 0; r < reps; r++) {
            int k = c->vnext;
            size_t w;
            if (!c->injected && c->dev == F.inj_dev && k == F.inj_part && (F.inj_closing ? only : (!only && c->checks[k] == F.inj_after))) {
                c->m[k][F.inj_word] = ~c->m[k][F.inj_word];
                c->injected = 1;
            }
            for (w = 0; w < F.words; w++) if (c->m[k][w] != gb_vram_pat((uint32_t)(k * F.words + w), c->seed[k], c->mode[k])) (*wrong)++;
            if (!only) {
                c->seed[k] = gb_vram_next_seed(c->seed[k]);
                c->mode[k] = (c->mode[k] + 1u) & 3u;
                for (w = 0; w < F.words; w++) c->m[k][w] = gb_vram_pat((uint32_t)(k * F.words + w), c->seed[k], c->mode[k]);
            }
            c->checks[k]++;
            c->vnext = (c->vnext + 1) % F.parts;
        }
        *secs = reps * F.part_ms / 1000.0;
        nap(reps * F.part_ms);
        if (c->dev == F.delay_dev && !c->delayed) { c->delayed = 1; nap(F.delay_ms); if (F.delay_lost) return GBP_LOST; }
    }
    return GBP_OK;
}
static const gb_ops fake = { GB_VULKAN, f_av, f_list, f_open, f_close, f_prep, f_run, f_release, f_err, NULL, NULL, NULL, NULL };
const gb_ops *const gb_table[GB_N] = { &fake, &fake, &fake, &fake };

static void reset(int parts, double part_ms)
{
    memset(&F, 0, sizeof F);
    F.parts = parts; F.ndev = 1; F.words = 2048; F.part_ms = part_ms;
    F.inj_dev = F.inj_part = -1; F.probe_maxreps = 256; F.delay_dev = -1; F.refuse_dev = -1;
}
/* a made-up hwmon for the fake device at pci under root: edge and memory temperatures in millidegrees (-1 = no file) */
static int mk_hwmon(const char *root, const char *pci, long edge, long mem)
{
    char p[400], f[480], cmd[600];
    FILE *o;
    snprintf(p, sizeof p, "%s/sys/bus/pci/devices/%s/hwmon/hwmon0", root, pci);
    snprintf(cmd, sizeof cmd, "mkdir -p '%s'", p);
    if (system(cmd)) return 0;
    if (edge >= 0) {
        snprintf(f, sizeof f, "%s/temp1_input", p); if ((o = fopen(f, "w"))) { fprintf(o, "%ld\n", edge); fclose(o); }
        snprintf(f, sizeof f, "%s/temp1_label", p); if ((o = fopen(f, "w"))) { fputs("edge\n", o); fclose(o); }
    }
    if (mem >= 0) {
        snprintf(f, sizeof f, "%s/temp3_input", p); if ((o = fopen(f, "w"))) { fprintf(o, "%ld\n", mem); fclose(o); }
        snprintf(f, sizeof f, "%s/temp3_label", p); if ((o = fopen(f, "w"))) { fputs("mem\n", o); fclose(o); }
    }
    return 1;
}
static void rm_rf(const char *root)
{
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd)) printf("  (could not remove %s)\n", root);
}
static int scratch(char *root, size_t n)
{
    snprintf(root, n, "%s/srsgvu.XXXXXX", getenv("TMPDIR") && *getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    return mkdtemp(root) != NULL;
}
static gpuburn_cb g_cb;   /* the live callback of the next go() (3.0 RTM L54: it changes the made-up sensor files mid-run) */
static void *g_ud;
static volatile int g_cancel;          /* Codex run 3 F17: Stop for the next go() (set before it starts) */
static char g_vpci[GPUBURN_MAXDEV * 17];   /* Codex run 3 F16: what the kernel-log verdict was asked about */
static int g_vcalls;
static int g_vret;                    /* what verdict_rec answers (3.0 RTM final fixes: 2 = no verdict, F8) */
static int g_vrc;                     /* the rc it was asked with */
static int verdict_rec(void *ud, int rc, const char *pci, char *msg, size_t n)
{
    (void)ud;
    snprintf(g_vpci, sizeof g_vpci, "%s", pci ? pci : "(null)");
    g_vcalls++;
    g_vrc = rc;
    if (g_vret == 2 && rc == 0) { snprintf(msg, n, "kernel log lines were lost - a GPU fault could have been missed (3 lines)"); return 2; }
    if (g_vret == 1) { snprintf(msg, n, "kernel log: GPU reset"); return 1; }
    return 0;
}
/* 3.0 RTM final fixes (F15): the compute (matrix) load, one GPU */
static int go_compute(double seconds, gpuburn_result *res)
{
    gpuburn_cfg c;
    char why[300];
    gpuburn_cfg_default(&c);
    c.verdict = verdict_rec;
    c.backend = GB_VULKAN;
    c.seconds = seconds;
    c.n_max = 128;
    c.res = res;
    return bench_gpuburn(&c, NULL, &g_cancel, why, sizeof why);
}
static int go(double seconds, int probe_reps, int all, gpuburn_result *res)
{
    gpuburn_cfg c;
    char why[300];
    gpuburn_cfg_default(&c);
    c.cb = g_cb; c.ud = g_ud;
    g_cb = NULL; g_ud = NULL;
    c.verdict = verdict_rec;
    c.backend = GB_VULKAN;
    c.load = GPUBURN_LOAD_VRAM;
    c.seconds = seconds;
    c.probe_reps = probe_reps;
    if (all) c.device = GPUBURN_ALL;
    c.res = res;
    return bench_gpuburn(&c, NULL, &g_cancel, why, sizeof why);
}

/* 3.0 RTM L54: at the 2nd tick the sensor file named by ud (path|new content) is replaced: removed when the content is
   empty, else written (a folder in its place is removed first) */
static int cb_ticks;
static void cb_swap(const gpuburn_snap *s, void *ud)
{
    char p[500], cmd[700];
    const char *bar = strchr((const char *)ud, '|');
    FILE *f;
    (void)s;
    if (++cb_ticks != 2 || !bar) return;
    snprintf(p, sizeof p, "%.*s", (int)(bar - (const char *)ud), (const char *)ud);
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", p);
    if (system(cmd)) return;
    if (bar[1] && (f = fopen(p, "w"))) { fputs(bar + 1, f); fclose(f); }
}

static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

int main(int argc, char **argv)
{
    static gpuburn_result res;
    const gpuburn_dev *d = &res.snap.dev[0];
    int rc;
    double t0;
    const char *src = argc > 1 ? argv[1] : ".";
    unsetenv("SRS_TEST_SYSFS_ROOT");
    setenv("SRS_TESTING", "1", 1);   /* 4.3: under test the busy sampler and the run conditions read nothing of this PC */
    unsetenv("SRS_TEST_BUSY_PROC");

    puts("== a whole run (fake back end: 8 parts of 8 KiB, 0.5 ms each, 2 s)");
    reset(8, 0.5);
    rc = go(2, 0, 0, &res);
    CHECK(rc == 0 && res.end == GBE_NONE && d->state == GBS_DONE && d->errors == 0, "PASS, 0 wrong values");
    CHECK(d->passes >= 1 && d->closing == 1 && d->iterations >= 2L * F.parts, "at least one whole pass (%ld) and the closing check (%ld parts read back in all)", d->passes, d->iterations);
    CHECK(F.closing_calls >= 1, "the closing check compared without writing (%d check-only calls)", F.closing_calls);
    CHECK(d->bw > 0 && d->probe_runs == GPU_BURN_PROBE_RUNS && d->probe_reps >= 1 && d->probe_reps == F.probe_reps_seen,
          "then the bandwidth probe: %.1f GB/s, %d timed runs of %d copies", d->bw, d->probe_runs, d->probe_reps);
    CHECK(!strncmp(last_hist, "PASS 0 wrong values, ", 21) && strstr(last_hist, " GB/s") && !strstr(last_hist, "-1"), "the history line: %s", last_hist);

    puts("== the first wrong value ends the run at once (3.0 phase 9 triple check)");
    reset(8, 0.5);
    F.inj_dev = 0; F.inj_part = 3; F.inj_after = 2; F.inj_word = 777;
    t0 = mono();
    rc = go(10, 0, 0, &res);
    CHECK(rc == 2 && res.end == GBE_ERRORS && d->state == GBS_FAILED && d->errors == 1, "one wrong word in part 3 after its 2nd read-back: FAIL, exactly 1 wrong value");
    CHECK(mono() - t0 < 4 && d->bw < 0, "  ... ended at once (%.1f s of a 10 s run), no bandwidth", mono() - t0);
    CHECK(strstr(d->note, "ended at the first one") != NULL, "  ... its note says so: %s", d->note);
    CHECK(!strncmp(last_hist, "FAIL 1 wrong values, ", 21) && strstr(last_hist, "bandwidth not measured") && !strstr(last_hist, "GB/s"),
          "  ... the history line says the bandwidth was not measured (3.0 RTM L55): %.90s", last_hist);
    reset(8, 0.5);
    F.inj_dev = 0; F.inj_part = 6; F.inj_closing = 1; F.inj_word = 2047;
    rc = go(2, 0, 0, &res);
    CHECK(rc == 2 && d->state == GBS_FAILED && d->errors == 1 && strstr(d->note, "closing check") && !d->closing && d->bw < 0,
          "a wrong value in the LAST pattern of part 6 (put in just before the closing check): found by the closing check, FAIL");

    puts("== a run too short to read every part back: ended early, no verdict, no bandwidth");
    reset(64, 100);
    rc = go(2, 0, 0, &res);
    CHECK(rc == -2 && res.end == GBE_INCOMPLETE && d->state == GBS_ABORTED && d->passes == 0 && !d->closing && d->bw < 0,
          "64 parts of 100 ms in a 2 s run: GBE_INCOMPLETE (%ld parts checked), no bandwidth", d->iterations);
    CHECK(strstr(d->note, "too short") && strstr(d->note, "of 64 parts"), "  ... its note: %s", d->note);

    puts("== the memory's own temperature stops the load (a made-up hwmon: edge 50 C, mem 101 C, limit 100 C)");
    {
        char root[300], p[400], cmd[600];
        snprintf(root, sizeof root, "%s/srsgvu.XXXXXX", getenv("TMPDIR") && *getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
        if (mkdtemp(root)) {
            FILE *f;
            snprintf(p, sizeof p, "%s/sys/bus/pci/devices/0000:0c:00.0/hwmon/hwmon0", root);
            snprintf(cmd, sizeof cmd, "mkdir -p '%s'", p);
            if (!system(cmd)) {
                snprintf(cmd, sizeof cmd, "%s/temp1_input", p); if ((f = fopen(cmd, "w"))) { fputs("50000\n", f); fclose(f); }
                snprintf(cmd, sizeof cmd, "%s/temp1_label", p); if ((f = fopen(cmd, "w"))) { fputs("edge\n", f); fclose(f); }
                snprintf(cmd, sizeof cmd, "%s/temp3_input", p); if ((f = fopen(cmd, "w"))) { fputs("101000\n", f); fclose(f); }
                snprintf(cmd, sizeof cmd, "%s/temp3_label", p); if ((f = fopen(cmd, "w"))) { fputs("mem\n", f); fclose(f); }
            }
            setenv("SRS_TEST_SYSFS_ROOT", root, 1);
            reset(8, 0.5);
            rc = go(5, 0, 0, &res);
            CHECK(rc == -2 && res.end == GBE_TEMP && strstr(d->note, "memory temperature reached 101") && d->bw < 0, "GBE_TEMP: %s", d->note);
            unsetenv("SRS_TEST_SYSFS_ROOT");
            snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
            if (system(cmd)) printf("  (could not remove %s)\n", root);
        } else CHECK(0, "a scratch folder for the made-up hwmon");
    }

    puts("== a probe buffer that had to shrink below 256 MiB gives no bandwidth (3.0 RTM L57)");
    reset(8, 0.5);
    F.probe_max = (size_t)64 << 20;
    rc = go(2, 0, 0, &res);
    CHECK(rc == 0 && d->state == GBS_DONE && d->closing && d->bw < 0 && d->probe_small && d->probe_mb == 64 && strstr(last_hist, "bandwidth not measured (buffer small enough"),
          "the driver refuses 256 and 128 MiB: PASS stands, no bandwidth (probe %d MiB): %.120s", d->probe_mb, last_hist);

    puts("== a graphics card with less than 1 GiB filled: the result says only part was tested, and how much (3.0 RTM L57)");
    reset(8, 0.5);
    F.words = 65536; F.discrete = 1;   /* 8 parts of 256 KiB = 2 MiB of an 8 GiB card */
    rc = go(2, 0, 0, &res);
    CHECK(rc == 0 && d->partial && d->fill_mb > 1.9 && d->fill_mb < 2.1 && strstr(last_hist, "; only 2 MiB of the video memory tested (less than 1 GiB free)"),
          "PASS, partial, the history line says so: %.140s", last_hist);
    reset(8, 0.5);
    rc = go(2, 0, 0, &res);
    CHECK(rc == 0 && !d->partial && !strstr(last_hist, "only"), "  ... an integrated GPU or another kind of device (not a graphics card of its own): no such note");

    puts("== the probe's copies per timed run (gpu-burn --probe-reps)");
    reset(8, 0.5);
    rc = go(2, 37, 0, &res);
    CHECK(rc == 0 && d->probe_reps == 37 && F.probe_reps_seen == 37, "--probe-reps 37: every timed run copies 37 times (%d)", d->probe_reps);
    reset(8, 0.5);
    F.probe_maxreps = 100;
    rc = go(2, 200, 0, &res);
    CHECK(rc == 0 && d->probe_reps == 100, "  ... 200 where the back end takes at most 100: 100");

    puts("== All GPUs: a wrong value on one device FAILS the run");
    reset(8, 0.5);
    F.ndev = 2; F.inj_dev = 1; F.inj_part = 2; F.inj_after = 1; F.inj_word = 5;
    rc = go(4, 0, 1, &res);
    CHECK(rc == 2 && res.end == GBE_ERRORS && res.snap.ndev == 2 && res.snap.dev[1].state == GBS_FAILED && res.snap.dev[1].errors == 1,
          "device 1 FAILED with 1 wrong value; the run's result is FAIL (device 0: state %d)", res.snap.dev[0].state);

    puts("== All GPUs: a fill one device cannot get marks only that device (3.0 RTM L56)");
    reset(8, 0.5);
    F.ndev = 2; F.refuse_dev = 1;
    rc = go(2, 0, 1, &res);
    CHECK(rc == 0 && res.snap.dev[1].not_started && !res.snap.dev[0].not_started && res.snap.dev[0].state == GBS_DONE && res.snap.dev[0].bw > 0,
          "device 1 refused its fill: COULD NOT START; device 0 ran to the end and PASSED (rc %d, device 0 state %d)", rc, res.snap.dev[0].state);
    reset(8, 0.5);
    F.ndev = 2; F.refuse_dev = -2;
    rc = go(2, 0, 1, &res);
    CHECK(rc == -2 && res.end == GBE_NOTSTARTED && res.snap.dev[0].not_started && res.snap.dev[1].not_started, "both refused: not started (rc %d, end %d)", rc, res.end);

    puts("== a temperature sensor that stops answering ends the run; one that answers late is watched (3.0 RTM L54)");
    {
        char root[300], hw[400], ud[600];
        if (scratch(root, sizeof root) && mk_hwmon(root, "0000:0c:00.0", 50000, -1)) {
            snprintf(hw, sizeof hw, "%s/sys/bus/pci/devices/0000:0c:00.0/hwmon/hwmon0/temp1_input", root);
            setenv("SRS_TEST_SYSFS_ROOT", root, 1);
            snprintf(ud, sizeof ud, "%s|", hw);   /* the edge sensor (50 C, read at the start) is gone from the 2nd tick on */
            reset(8, 0.5);
            cb_ticks = 0; g_cb = cb_swap; g_ud = ud;
            t0 = mono();
            rc = go(10, 0, 0, &res);
            CHECK(rc == -2 && res.end == GBE_TEMP && strstr(d->note, "a temperature sensor stopped answering (the GPU was not reported too hot): its edge temperature could not be read 4 times in a row") && mono() - t0 < 4,
                  "the edge sensor fails every read from the 2nd tick on: ended (GBE_TEMP) after %.1f s: %s", mono() - t0, d->note);
            /* the sensor stops answering because the GPU was lost (a reset): the device's own answer, 2 s in, replaces the
               sensor stop - a reset must not read as a temperature stop (exit 15, "not a verdict") */
            mk_hwmon(root, "0000:0c:00.0", 50000, -1);
            snprintf(ud, sizeof ud, "%s|", hw);
            reset(8, 0.5);
            F.delay_dev = 0; F.delay_ms = 2000; F.delay_lost = 1;
            cb_ticks = 0; g_cb = cb_swap; g_ud = ud;
            rc = go(10, 0, 0, &res);
            CHECK(rc == -2 && res.end == GBE_LOST && !strstr(res.reason, "could not be read"),
                  "sensor lost at about 1.5 s, the GPU answers \"lost\" at 2 s: the run's end is the lost device (end %d: %.80s)", res.end, res.reason);
            /* unreadable at the start (a folder where the file is: reads fail, as on a card asleep), 101 C from the 2nd tick on */
            snprintf(ud, sizeof ud, "rm -f '%s' && mkdir '%s'", hw, hw);
            if (!system(ud)) {
                snprintf(ud, sizeof ud, "%s|101000\n", hw);
                reset(8, 0.5);
                cb_ticks = 0; g_cb = cb_swap; g_ud = ud;
                rc = go(10, 0, 0, &res);
                CHECK(rc == -2 && res.end == GBE_TEMP && strstr(d->note, "edge temperature reached 101") && !d->no_temp,
                      "a sensor unreadable at the start and 101 C later: watched, ended at the limit (%s)", d->note);
            } else CHECK(0, "the unreadable sensor fixture");
            unsetenv("SRS_TEST_SYSFS_ROOT");
        } else CHECK(0, "a scratch folder for the made-up hwmon");
        rm_rf(root);
    }

    puts("== wrong values always win (3.0 RTM M11)");
    {
        char root[300];
        if (scratch(root, sizeof root) && mk_hwmon(root, "0000:0c:00.0", 101000, -1) && mk_hwmon(root, "0000:0d:00.0", 50000, -1)) {
            setenv("SRS_TEST_SYSFS_ROOT", root, 1);
            /* device 0 is at the temperature limit (ended at the first tick, 250 ms); device 1's first piece is still in flight
               (700 ms) and reads back a wrong value */
            reset(8, 0.5);
            F.ndev = 2; F.inj_dev = 1; F.inj_part = 0; F.inj_after = 0; F.inj_word = 9; F.delay_dev = 1; F.delay_ms = 700;
            rc = go(5, 0, 1, &res);
            CHECK(rc == 2 && res.end == GBE_ERRORS && res.snap.dev[1].state == GBS_FAILED && res.snap.dev[1].errors == 1 && res.snap.dev[0].state == GBS_ABORTED,
                  "All GPUs: temperature stop on device 0, a wrong value on device 1 after it: FAIL (rc %d, end %d; device 1 state %d)", rc, res.end, res.snap.dev[1].state);
            /* one device, hot, with a wrong value in its piece in flight: the temperature branch (every tick) keeps FAILED */
            reset(8, 0.5);
            F.inj_dev = 0; F.inj_part = 0; F.inj_after = 0; F.inj_word = 9; F.delay_dev = 0; F.delay_ms = 700;
            rc = go(5, 0, 0, &res);
            CHECK(rc == 2 && d->state == GBS_FAILED && strstr(d->note, "wrong value") && !strstr(d->note, "temperature"),
                  "one hot device with a wrong value read back after the stop: FAIL, its note stays the wrong value (state %d: %s)", d->state, d->note);
            unsetenv("SRS_TEST_SYSFS_ROOT");
        } else CHECK(0, "a scratch folder for the made-up hwmon");
        rm_rf(root);
    }

    puts("== Codex review run 3");
    reset(8, 0.5);
    F.probe_clamp = (size_t)128 << 20;   /* 256 MiB asked, 128 MiB given without an error (Vulkan's largest storage buffer) */
    rc = go(2, 0, 0, &res);
    CHECK(rc == 0 && d->bw < 0 && d->probe_small && d->probe_mb == 128, "F18: the probe was GIVEN 128 MiB for 256 asked: no bandwidth (probe %d MiB, %.1f GB/s)", d->probe_mb, d->bw);
    reset(8, 0.5);
    rc = go(2, 0, 0, &res);
    CHECK(rc == 0 && d->bw > 0 && d->probe_mb == 256, "  ... the full 256 MiB given: a bandwidth (%.1f GB/s, %d MiB)", d->bw, d->probe_mb);
    reset(8, 0.5);
    F.prep_ms = 700;
    g_cancel = 1;   /* Stop before the first fill has ended */
    rc = go(5, 0, 0, &res);
    g_cancel = 0;
    CHECK(rc == 1 && F.vram_calls == 0, "F17: Stop during the first fill: no part is read back after it (%d GPU pieces, rc %d)", F.vram_calls, rc);
    reset(8, 0.5);
    F.ndev = 2;
    g_vcalls = 0;
    rc = go(2, 0, 1, &res);
    CHECK(g_vcalls == 1 && !strcmp(g_vpci, "0000:0c:00.0,0000:0d:00.0") && !strcmp(res.pcis, g_vpci),
          "F16: All GPUs - the kernel-log verdict covers both devices (%s)", g_vpci);
    reset(8, 0.5);
    rc = go(2, 0, 0, &res);
    CHECK(!strcmp(g_vpci, "0000:0c:00.0"), "  ... one GPU: that one (%s)", g_vpci);

    puts("== no verdict instead of a PASS (3.0 RTM final fixes: Codex run 3 F8 and F15)");
    reset(8, 0.5);
    rc = go_compute(2, &res);
    CHECK(rc == 0 && res.end == GBE_NONE && !strncmp(last_hist, "PASS ", 5) && !last_result[0], "the compute load, a quick set-up: PASS (%s)", last_hist);
    reset(8, 0.5);
    F.gemm_prep_ms = 1500;   /* the set-up takes 1.5 s of a 2 s run */
    rc = go_compute(2, &res);
    CHECK(rc == -2 && res.end == GBE_INCOMPLETE && strstr(res.reason, "set-up") && strstr(res.reason, "under half") && g_vrc == -2,
          "F15: a set-up of 1.5 s in a 2 s run: no verdict (rc %d, end %d: %s)", rc, res.end, res.reason);
    CHECK(!strncmp(last_hist, "NO VERDICT ", 11) && !strncmp(last_result, "NO VERDICT - the set-up", 23), "  ... the history line and the saved report say NO VERDICT, never PASS (%s | %s)", last_hist, last_result);
    reset(8, 0.5);
    g_vret = 2;
    rc = go_compute(2, &res);
    CHECK(rc == -2 && res.end == GBE_INCOMPLETE && strstr(res.reason, "kernel log lines were lost") && !strncmp(last_hist, "NO VERDICT ", 11) &&
          strstr(last_result, "NO VERDICT - kernel log lines were lost"), "F8: the verdict says lines were lost on a run that passed: no verdict (rc %d, end %d; %s)", rc, res.end, last_hist);
    reset(8, 0.5);
    F.inj_dev = 0; F.inj_part = 3; F.inj_after = 2; F.inj_word = 777;
    rc = go(10, 0, 0, &res);
    CHECK(rc == 2 && res.end == GBE_ERRORS && !strncmp(last_hist, "FAIL ", 5), "  ... wrong values with lost lines: FAIL stays (rc %d)", rc);
    reset(8, 0.5);
    g_vret = 1;
    rc = go(2, 0, 0, &res);
    CHECK(rc == 0 && !strncmp(last_hist, "FAIL ", 5) && !strncmp(last_result, "FAIL - kernel log", 17), "  ... a reset in the kernel log: FAIL as before (%s)", last_hist);
    g_vret = 0;
    {   /* F12: no number as the time or the temperature limit is refused (alarm: before the fix the run never ended) */
        gpuburn_cfg c;
        char why[300] = "";
        gpuburn_cfg_default(&c);
        c.backend = GB_VULKAN; c.load = GPUBURN_LOAD_VRAM;
        reset(8, 0.5);
        alarm(30);
        c.seconds = NAN;
        rc = bench_gpuburn(&c, NULL, NULL, why, sizeof why);
        CHECK(rc == -1 && strstr(why, "time is not a number") && F.vram_calls == 0, "F12: --seconds NaN: refused, nothing ran (%s)", why);
        c.seconds = 2; c.limit_c = NAN;
        rc = bench_gpuburn(&c, NULL, NULL, why, sizeof why);
        CHECK(rc == -1 && strstr(why, "temperature limit is not a number") && F.vram_calls == 0, "  ... --limit NaN: refused, nothing ran (%s)", why);
        c.limit_c = INFINITY;
        rc = bench_gpuburn(&c, NULL, NULL, why, sizeof why);
        CHECK(rc == -1 && F.vram_calls == 0, "  ... an infinite limit: refused");
        alarm(0);
    }

    puts("== the pattern (gpuburn_vram.h, the same as shaders/gpu/vram_pat.comp)");
    {
        uint32_t s = 0x12345678u, m = 2;
        int ph[2] = { 0, 0 }, pl[32] = { 0 }, i, n32 = 0, k, r, same = 0, samemode = 0;
        for (i = 0; i < 4 * 400; i++) {   /* a part meets each mode every 4th pass */
            if (m == 2) ph[gb_vram_pat(0, s, 2) == 0xAAAAAAAAu]++;
            if (m == 3) { uint32_t v = gb_vram_pat(0, s, 3); for (k = 0; k < 32; k++) if (v == 1u << k) pl[k] = 1; }
            s = gb_vram_next_seed(s);
            m = (m + 1) & 3;
        }
        for (k = 0; k < 32; k++) n32 += pl[k];
        CHECK(ph[0] > 50 && ph[1] > 50, "the checkerboard of word 0 takes both phases over 400 of its passes (%d / %d)", ph[0], ph[1]);
        CHECK(n32 == 32, "the walking one of word 0 reaches all 32 bit places (%d)", n32);
        {   /* 64 parts round robin: parts i and i + 32 see the same word numbers (the 16 GiB wrap) */
            uint32_t sd[64], md[64];
            for (i = 0; i < 64; i++) { sd[i] = gb_vram_first_seed(i, 0x5EED1234u); md[i] = gb_vram_first_mode(i); }
            for (r = 0; r < 300; r++)
                for (i = 0; i < 64; i++) {
                    for (k = 0; k < 32; k++) {
                        int w;
                        if (md[k] == md[k + 32]) samemode++;
                        for (w = 0; w < 8; w++) if (gb_vram_pat((uint32_t)w, sd[k], md[k]) != gb_vram_pat((uint32_t)w, sd[k + 32], md[k + 32])) break;
                        if (w == 8) same++;
                    }
                    sd[i] = gb_vram_next_seed(sd[i]);
                    md[i] = (md[i] + 1) & 3;
                }
        }
        CHECK(!samemode && !same, "parts i and i + 32 never hold the same mode or the same data at any moment of 300 rounds (%d, %d)", samemode, same);
    }
    {   /* the shader's pat() is the same text as the C function */
        static const char *const want[] = {
            "if (mode == 0u) return w * 2654435761u + seed;", "if (mode == 1u) return ~(w * 2654435761u + seed);",
            "if (mode == 2u) return ((w ^ (seed >> 31)) & 1u) != 0u ? 0xAAAAAAAAu : 0x55555555u;", "return 1u << ((w + (seed >> 27)) & 31u);",
            "if (pc.check != 2u) m[i] = pat4(w, pc.seed1, pc.mode1);",
            "if (prev + bad < prev) atomicAdd(cnt[1], 1u);" };
        char p[600], *t = NULL, *h = NULL;
        size_t n = 0;
        FILE *f;
        int i, ok = 1;
        snprintf(p, sizeof p, "%s/shaders/gpu/vram_pat.comp", src);
        if ((f = fopen(p, "r"))) { t = calloc(1, 65536); n = fread(t, 1, 65535, f); fclose(f); }
        snprintf(p, sizeof p, "%s/gpuburn_vram.h", src);
        if ((f = fopen(p, "r"))) { h = calloc(1, 65536); if (fread(h, 1, 65535, f) == 0) ok = 0; fclose(f); }
        for (i = 0; t && h && i < 6; i++) if (!strstr(t, want[i]) || (i < 4 && !strstr(h, want[i]))) { ok = 0; printf("        not in both: %s\n", want[i]); }
        CHECK(t && h && n && ok, "shaders/gpu/vram_pat.comp and gpuburn_vram.h have the same four pattern lines; the shader writes nothing with check 2; "
              "it carries the counter's overflow into cnt[1] (3.0 RTM L58)");
        free(t); free(h);
    }

    puts("== the wrong-value count of one submission (gb_vram_count, 3.0 RTM L58)");
    CHECK(gb_vram_count(5, 0) == 5 && gb_vram_count(0xFFFFFFFFu, 0) == 4294967295L, "one word: as it is (4294967295 stays 4294967295)");
    CHECK(gb_vram_count(0, 1) == (sizeof(long) >= 8 ? 4294967296L : LONG_MAX) && gb_vram_count(3, 2) > 0,
          "a wrapped count with its carry: 2^32 (not 0, which read as no wrong value)");

    puts("== the fill size (gb_vram_fill_bytes)");
    {
        const char *why;
        double G = 1073741824.0, cap = 64.0 * 512 * 1048576;
        CHECK(gb_vram_fill_bytes(1, 1, 10 * G, 16 * G, 0, cap, &why) == (double)((unsigned long long)(7 * G / 16384)) * 16384, "a graphics card with 10 GiB free: 70 %% (7 GiB)");
        CHECK(gb_vram_fill_bytes(0, 1, 10 * G, 16 * G, 0, cap, &why) == 512.0 * 1048576, "an integrated GPU (or another kind) with 10 GiB free: at most 512 MiB");
        CHECK(gb_vram_fill_bytes(0, 1, 100.0 * 1048576, 16 * G, 0, cap, &why) == (double)((unsigned long long)(70.0 * 1048576 / 16384)) * 16384, "  ... with 100 MiB free: 70 MiB");
        CHECK(gb_vram_fill_bytes(1, 0, 0, 16 * G, 0, cap, &why) == 8 * G, "no free figure from the driver: half of the 16 GiB heap");
        CHECK(gb_vram_fill_bytes(1, 1, 0, 16 * G, 0, cap, &why) == 0 && strstr(why, "no free video memory"), "the driver says nothing is free: refused");
        CHECK(gb_vram_fill_bytes(0, 1, 10 * G, 16 * G, 2 * G, cap, &why) == 2 * G, "a size the caller names is taken (2 GiB, also on an integrated GPU)");
        CHECK(gb_vram_fill_bytes(1, 1, 100 * G, 128 * G, 0, cap, &why) == cap, "never more than the load holds (64 parts of 512 MiB)");
        CHECK(gb_vram_fill_bytes(1, 1, 700.0 * 1048576, 16 * G, 0, cap, &why) == 0 && strstr(why, "less than 512 MiB") && strstr(why, "cache"),
              "a graphics card with 700 MiB free (70 %% = 490 MiB): refused, the GPU's cache could hold it (3.0 RTM L57)");
        CHECK(gb_vram_fill_bytes(1, 1, 120.0 * 1048576, 16 * G, 0, cap, &why) == 0, "  ... with 120 MiB free (a game holding the rest): refused");
        CHECK(gb_vram_fill_bytes(1, 1, 800.0 * 1048576, 16 * G, 0, cap, &why) >= 512.0 * 1048576 && gb_vram_fill_bytes(1, 0, 0, 1 * G, 0, cap, &why) == 512.0 * 1048576 &&
              gb_vram_fill_bytes(1, 1, 1.2 * G, 16 * G, 0, cap, &why) > 0,
              "  ... 800 MiB free: 560 MiB; a 1 GiB card without a free figure: 512 MiB (just enough); 1.2 GiB free: 0.84 GiB taken (run as a part)");
        CHECK(gb_vram_fill_bytes(1, 1, 1000, 16 * G, 0, cap, &why) == 0 && strstr(why, "nothing") == NULL && strstr(why, "to fill"), "less than 16 KiB: nothing to fill");
    }
    printf(fails ? "gpuburn_vram_unit: %d FAILED\n" : "gpuburn_vram_unit: all ok\n", fails);
    return fails != 0;
}
