/* bench_gpuburn.c - GPU Burnin (see bench_gpuburn.h). Written for SRS, inspired by gpu-burn.
 * One worker thread per GPU: it opens the GPU through the chosen back end (gpu_backend.h), runs a matrix
 * multiplication over and over in short pieces and counts results that differ from the first one. The
 * calling thread reads the sensors, applies the temperature limit, calls the live callback and handles Stop.
 * Everything a back end opens is closed by the worker that opened it.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "bench.h"
#include "bench_gpu.h"
#include "bench_gpuburn.h"
#include "burner.h"
#include "burner_pulse.h"
#include "gpuburn_vram.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __linux__
#include <glob.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

#define PIECE_S 0.020        /* GPU time per piece of work */
#define PIECE_MAX_S 2.0      /* a piece this slow ends the run */
#define HANG_WAIT_S 15.0     /* after the end: how long a worker stuck in a driver call is waited for */

static const char *volatile g_stage = "";
static char g_stage_buf[2][160];   /* two buffers: the GUI timer reads one while the next is written */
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
const char *gpuburn_stage(void) { return g_stage; }

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

void gpuburn_cfg_default(gpuburn_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->backend = GPUBURN_AUTO;
    c->device = -1;
    c->prec = GP_FP32;
    c->seconds = 60;
    c->limit_c = 100;
    c->n_max = 4096;
}

/* ---------------------------------------------------------------- sensors */
#define HW_LOST_READS 4           /* a temperature that could be read before and then fails this many reads in a row is lost */
struct gpu_hw {
    char dir[320];
    int t_edge, t_junc, t_mem;     /* tempN number, 0 = none */
    int seen[3], fails[3];         /* edge, junction, memory: read at least once / failed reads in a row since (3.0 RTM L54) */
    char pow[16];                  /* power1_average / power1_input / "" */
    int freq, fan;
    int vdd;                       /* in0_input (the core voltage) is there (4.2.1) */
};

static int hw_long(const char *dir, const char *f, long *v)
{
    char p[400], b[64];
    FILE *fp;
    snprintf(p, sizeof p, "%s/%s", dir, f);
    if (!(fp = fopen(p, "r"))) return 0;
    if (!fgets(b, sizeof b, fp)) { fclose(fp); return 0; }
    fclose(fp);
    *v = atol(b);
    return 1;
}

static void hw_str(const char *dir, const char *f, char *out, size_t n)
{
    char p[400];
    FILE *fp;
    out[0] = 0;
    snprintf(p, sizeof p, "%s/%s", dir, f);
    if (!(fp = fopen(p, "r"))) return;
    if (fgets(out, (int)n, fp)) out[strcspn(out, "\n")] = 0;
    fclose(fp);
}

gpu_hw *gpu_hw_open(const char *pci)
{
    glob_t g;
    char pat[300], dir[320] = "", nm[64];
    gpu_hw *h;
    long v;
    int i;
    const char *root = getenv("SRS_TEST_SYSFS_ROOT");   /* tests: a made-up card, never the real one */
    if (!root || root[0] != '/' || strlen(root) > 150) root = "";
    if (pci && pci[0] && strlen(pci) < 16) {
        snprintf(pat, sizeof pat, "%s/sys/bus/pci/devices/%s/hwmon/hwmon*", root, pci);
        if (!glob(pat, 0, NULL, &g) && g.gl_pathc) snprintf(dir, sizeof dir, "%s", g.gl_pathv[0]);
        globfree(&g);
    } else {   /* no PCI address from the back end: use the only GPU hwmon there is */
        int found = 0;
        snprintf(pat, sizeof pat, "%s/sys/class/drm/card?/device/hwmon/hwmon*", root);
        if (!glob(pat, 0, NULL, &g)) {
            size_t k;
            for (k = 0; k < g.gl_pathc; k++) {
                hw_str(g.gl_pathv[k], "name", nm, sizeof nm);
                if (!strcmp(nm, "amdgpu") || !strcmp(nm, "i915") || !strcmp(nm, "xe") || !strcmp(nm, "nouveau")) { found++; snprintf(dir, sizeof dir, "%s", g.gl_pathv[k]); }
            }
        }
        globfree(&g);
        if (found != 1) dir[0] = 0;
    }
    if (!dir[0] || !(h = calloc(1, sizeof *h))) return NULL;
    snprintf(h->dir, sizeof h->dir, "%s", dir);
    for (i = 1; i <= 8; i++) {
        char f[24], lb[32], fp[400];
        snprintf(f, sizeof f, "temp%d_input", i);
        /* 3.0 RTM L54: a sensor whose file is there is watched also when it cannot be read at this moment (a runtime-suspended
           card can refuse hwmon reads until it wakes up): it was dropped for the whole run */
        snprintf(fp, sizeof fp, "%s/%s", h->dir, f);
        if (access(fp, F_OK)) continue;
        snprintf(f, sizeof f, "temp%d_label", i);
        hw_str(h->dir, f, lb, sizeof lb);
        if (!strcmp(lb, "edge")) h->t_edge = i;
        else if (!strcmp(lb, "junction")) h->t_junc = i;
        else if (!strcmp(lb, "mem")) h->t_mem = i;
        else if (!lb[0] && !h->t_edge) h->t_edge = i;
    }
    if (hw_long(h->dir, "power1_average", &v)) snprintf(h->pow, sizeof h->pow, "power1_average");
    else if (hw_long(h->dir, "power1_input", &v)) snprintf(h->pow, sizeof h->pow, "power1_input");
    h->freq = hw_long(h->dir, "freq1_input", &v);
    h->fan = hw_long(h->dir, "fan1_input", &v);
    {   /* 4.2.1: the core voltage - in0 on amdgpu is "vddgfx" (in1 "vddnb" is another rail); a card without labels: in0 */
        char lb[32];
        hw_str(h->dir, "in0_label", lb, sizeof lb);
        h->vdd = (!lb[0] || !strcmp(lb, "vddgfx")) && hw_long(h->dir, "in0_input", &v);
    }
    return h;
}

/* one temperature: degrees, or -1; counts the failed reads in a row of a sensor that was read before */
static double hw_temp(gpu_hw *h, int n, int k)
{
    long v;
    char f[24];
    if (!n) return -1;
    snprintf(f, sizeof f, "temp%d_input", n);
    if (hw_long(h->dir, f, &v)) { h->seen[k] = 1; h->fails[k] = 0; return (double)v / 1000.0; }
    if (h->seen[k]) h->fails[k]++;
    return -1;
}

void gpu_hw_read(gpu_hw *h, gpu_sensors *s)
{
    long v;
    s->edge_c = s->junction_c = s->mem_c = s->power_w = s->clock_mhz = s->fan_rpm = s->vddgfx_mv = -1;
    if (!h) return;
    if (h->vdd && hw_long(h->dir, "in0_input", &v)) s->vddgfx_mv = (double)v;
    s->edge_c = hw_temp(h, h->t_edge, 0);
    s->junction_c = hw_temp(h, h->t_junc, 1);
    s->mem_c = hw_temp(h, h->t_mem, 2);
    if (h->pow[0] && hw_long(h->dir, h->pow, &v)) s->power_w = (double)v / 1e6;
    if (h->freq && hw_long(h->dir, "freq1_input", &v)) s->clock_mhz = (double)v / 1e6;
    if (h->fan && hw_long(h->dir, "fan1_input", &v)) s->fan_rpm = (double)v;
}

/* 3.0 RTM L54: the name of a temperature that could be read before and has now failed HW_LOST_READS reads in a row
   ("edge", "hotspot (junction)", "memory"; the memory only when mem is set), else NULL */
static const char *gpu_hw_lost(const gpu_hw *h, int mem)
{
    static const char *const nm[3] = { "edge", "hotspot (junction)", "memory" };
    int k;
    if (!h) return NULL;
    for (k = 0; k < (mem ? 3 : 2); k++) if (h->fails[k] >= HW_LOST_READS) return nm[k];
    return NULL;
}

void gpu_hw_close(gpu_hw *h) { free(h); }

static void smax(gpu_sensors *m, const gpu_sensors *s)
{
    if (s->edge_c > m->edge_c) m->edge_c = s->edge_c;
    if (s->junction_c > m->junction_c) m->junction_c = s->junction_c;
    if (s->mem_c > m->mem_c) m->mem_c = s->mem_c;
    if (s->power_w > m->power_w) m->power_w = s->power_w;
    if (s->clock_mhz > m->clock_mhz) m->clock_mhz = s->clock_mhz;
    if (s->fan_rpm > m->fan_rpm) m->fan_rpm = s->fan_rpm;
}

/* ---------------------------------------------------------------- listing */
int gpuburn_list(int backend, gb_info *out, int max, char *why, size_t wn)
{
    char hint[200];
    if (why && wn) why[0] = 0;
    if (backend < 0 || backend >= GB_N) return -1;
    if (!gb_table[backend]->available(hint, sizeof hint)) { if (why) snprintf(why, wn, "%s", hint); return -1; }
    /* 4.0 (fix round 5, I-2): the software-only mode never starts HIP or CUDA (no software renderer exists for them; GPU Compute
       leaves them out the same way), so it can never reach hipInit / ZLUDA's cuInit without the user's choice */
    if (gb_software_only(0) && (backend == GB_HIP || backend == GB_CUDA)) {
        if (why) snprintf(why, wn, "%s", GB_SOFTWARE_ONLY_NO_RT);
        return -1;
    }
    /* 4.0 (fix round 2, R-2): HIP or CUDA through ZLUDA on an RDNA4 card is not started for a list either unless ROCm was allowed */
    if (gb_rocm_hip_backend(backend) && gb_rocm_choice() != GB_ROCM_ALLOW && gb_rocm_any_rdna4()) {
        if (why) snprintf(why, wn, "not started (ROCm on RDNA4: use %s to list it)", gb_rocm_flag_allow());
        return -1;
    }
    return gb_table[backend]->list(out, max, why, wn);
}

/* ---------------------------------------------------------------- workers */
typedef struct {
    gpuburn_dev d;
    pthread_mutex_t mu;
    gb_info info;
    const gb_ops *ops;
    const gpuburn_cfg *c;
    struct run *run;
    pthread_t t;
    gpu_hw *hw;
    double wsum, tsum;               /* all work (flop) and GPU seconds, for the average */
    double load_s;                   /* the compute load: seconds of sustained load after the set-up (opening the GPU, sizing
                                        the work); 0 when it never got there (3.0 RTM final fixes, Codex run 3 F15) */
    _Atomic int done;                /* written by the worker, read by the controller */
    int started, abandoned;          /* the thread runs / it never came back from a driver call */
    int many;                        /* one of several devices (All GPUs): a device that cannot start does not end the others */
} worker;

typedef struct run {
    _Atomic int stop;                 /* anything: user Stop, a safety rule, a failed GPU */
    _Atomic int user;                 /* stop was the user's */
    char abort_msg[240];              /* first safety message */
    int end;                          /* GBE_* of that first message */
    int soft;                         /* that first end was a temperature sensor that stopped answering (3.0 RTM L54): a GPU
                                         reset or hang makes the sensors fail first, so the GPU's own answer replaces it */
    pthread_mutex_t mu;
    double t0, deadline;
    gpuburn_cfg c;                    /* the settings the workers read; on the heap, so a worker left behind never reads freed stack */
} run_t;

static void abort_run(run_t *r, int end, const char *msg)
{
    pthread_mutex_lock(&r->mu);
    if (!r->abort_msg[0] || (r->soft && (end == GBE_HUNG || end == GBE_LOST || end == GBE_RUNTIME || end == GBE_ERRORS))) {
        snprintf(r->abort_msg, sizeof r->abort_msg, "%s", msg);
        r->end = end;
        r->soft = 0;
    }
    pthread_mutex_unlock(&r->mu);
    atomic_store(&r->stop, 1);
}
/* the end for a temperature sensor that stopped answering: kept only until the GPU itself reports something worse */
static void abort_run_sensor(run_t *r, const char *msg)
{
    pthread_mutex_lock(&r->mu);
    if (!r->abort_msg[0]) { snprintf(r->abort_msg, sizeof r->abort_msg, "%s", msg); r->end = GBE_TEMP; r->soft = 1; }
    pthread_mutex_unlock(&r->mu);
    atomic_store(&r->stop, 1);
}

/* a device's state and note; a device that read back wrong values (GBS_FAILED) keeps its state and note (3.0 RTM M11: the
   temperature branch of the controller runs again on every tick while the card is hot, and wrote "ended early" over it) */
static void w_note(worker *w, int state, const char *fmt, const char *a)
{
    pthread_mutex_lock(&w->mu);
    if (w->d.state != GBS_FAILED) {
        w->d.state = state;
        if (fmt) snprintf(w->d.note, sizeof w->d.note, fmt, a ? a : "");
    }
    pthread_mutex_unlock(&w->mu);
}

static int rc_end(int rc) { return rc == GBP_HUNG ? GBE_HUNG : rc == GBP_LOST ? GBE_LOST : GBE_RUNTIME; }

static const char *rc_text(int rc)
{
    return rc == GBP_HUNG ? "the GPU did not answer in time" : rc == GBP_LOST ? "the GPU stopped answering (device lost)" : "the GPU runtime reported an error";
}

/* ---------------------------------------------------------------- 3.0: the VRAM pattern load
   Its own path (worker_main calls it right after the GPU is open), so the matrix load stays exactly as it was. The fill
   is checked part by part in pieces of about PIECE_S. 3.0 phase 9 triple check: the first wrong value ends the run at
   once (FAIL); the time the closing check and the bandwidth probe need is kept free at the end; a run that could not read
   every part back at least once ends early without a verdict (GBE_INCOMPLETE); then the closing check reads every part's
   last pattern back (nothing written); then the bandwidth probe: GPU_BURN_PROBE_RUNS timed runs of short copies inside
   video memory, the median. Stop, a safety rule or an error ends it without a bandwidth. */
static int cmp_dbl(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double median_d(double *v, int n)
{
    if (n <= 0) return -1;
    qsort(v, (size_t)n, sizeof *v, cmp_dbl);
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}
static int vram_fail(worker *w, gb_ctx *ctx, int rc, const char *what)
{
    char why[240];
    snprintf(why, sizeof why, "%s%s%s", what, what[0] ? ": " : "", rc == GBP_UNSUPPORTED && !w->ops->error(ctx)[0] ? "this back end has no VRAM pattern load" : w->ops->error(ctx));
    w_note(w, GBS_ABORTED, "%s", why);
    if (!what[0] && w->many && rc != GBP_HUNG && rc != GBP_LOST) {   /* All GPUs: a fill this device cannot get marks it, the others go on
                                                                        (3.0 RTM L56: it ended the whole run as not started) */
        pthread_mutex_lock(&w->mu);
        w->d.not_started = 1;
        pthread_mutex_unlock(&w->mu);
        return rc;
    }
    abort_run(w->run, rc == GBP_HUNG || rc == GBP_LOST ? rc_end(rc) : rc == GBP_UNSUPPORTED || !what[0] ? GBE_NOTSTARTED : GBE_RUNTIME, why);
    return rc;
}
/* wrong values in this piece: the run ends at once, FAILED (1); 0 = none */
static int vram_wrong(worker *w, long wrong, const char *where)
{
    char m[200];
    if (wrong <= 0) return 0;
    snprintf(m, sizeof m, "%ld wrong value%s read back from video memory%s%s; the run ended at the first one", wrong, wrong == 1 ? "" : "s", where[0] ? " " : "", where);
    pthread_mutex_lock(&w->mu);
    w->d.state = GBS_FAILED;   /* (not the "ended early" that a stopped run gets in worker_main) */
    snprintf(w->d.note, sizeof w->d.note, "%s", m);
    pthread_mutex_unlock(&w->mu);
    abort_run(w->run, GBE_ERRORS, m);
    return 1;
}
/* a piece far slower than planned ends the run (the desktop and the GPU first) */
static int vram_slow(worker *w, double secs, const char *what)
{
    char m[160];
    if (secs <= PIECE_MAX_S) return 0;
    snprintf(m, sizeof m, "one %s took %.1f s (expected about %.0f ms); ended to keep the desktop and the GPU safe", what, secs, PIECE_S * 1000);
    w_note(w, GBS_ABORTED, "%s", m);
    abort_run(w->run, GBE_HUNG, m);
    return 1;
}
/* how many pieces of per_s seconds fit into target_s: 1 .. hi, worked out in double (3.0 phase 9 triple check: a
   cast of PIECE_S / a tiny time overflowed) */
static unsigned reps_for(double target_s, double per_s, unsigned hi)
{
    double q = per_s > 0 ? target_s / per_s : 1;
    if (!(q >= 1)) return 1;
    return q >= (double)hi ? hi : (unsigned)q;
}
static void worker_vram(worker *w, gb_ctx *ctx)
{
    const gpuburn_cfg *c = w->c;
    run_t *r = w->run;
    double work = 0, secs = 0, probe_s = (r->deadline - r->t0) * 0.2, runs[GPU_BURN_PROBE_RUNS], per, per_part;
    unsigned maxreps = 1, reps = 1, parts;
    long wrong = 0, checked = 0;   /* part read-backs of the pattern passes */
    size_t want, pb;
    int rc, k, nr = 0;
    if (probe_s > 5) probe_s = 5;
    if (probe_s < 0.2) probe_s = 0.2;
    if (w->info.is_cpu)   /* a software renderer's "video memory" is the PC's RAM: a small fixed fill */
        want = (size_t)(c->vram_mb > 0 && c->vram_mb < GPU_BURN_SOFT_FILL_MB ? c->vram_mb : GPU_BURN_SOFT_FILL_MB) << 20;
    else want = c->vram_mb > 0 && c->vram_mb < 1048576.0 ? (size_t)(c->vram_mb < 2048.0 || sizeof(size_t) >= 8 ? c->vram_mb * 1048576.0 : 2048.0 * 1048576.0) : 0;
    pthread_mutex_lock(&w->mu);
    w->d.bw = -1;
    pthread_mutex_unlock(&w->mu);
    if ((rc = w->ops->prep(ctx, GK_VRAM, GP_FP32, GV_OWN, want, &work, &maxreps))) { vram_fail(w, ctx, rc, ""); return; }
    parts = maxreps ? maxreps : 1;
    pthread_mutex_lock(&w->mu);
    w->d.fill_parts = (int)parts;
    w->d.fill_mb = work / 2.0 * parts / 1048576.0;
    w->d.variant = GV_OWN;
    w->d.vram_mb = w->info.mem_bytes > 0 ? w->info.mem_bytes / 1048576.0 : 0;
    w->d.partial = w->info.discrete && w->d.fill_mb < GB_VRAM_FULL_DISCRETE_MB;   /* (it said "video memory filled" for any size) */
    pthread_mutex_unlock(&w->mu);
    /* 3.0 Codex review run 3 F17: Stop, or the temperature limit, during the first fill sends no more GPU work (the fill
       itself is one bounded submission per part and is not cut short) */
    if (atomic_load(&r->stop)) return;
    /* one part first: how long one takes */
    if ((rc = w->ops->run(ctx, 1, &secs, &wrong))) { vram_fail(w, ctx, rc, rc_text(rc)); return; }
    pthread_mutex_lock(&w->mu);
    w->d.errors += wrong;
    w->d.iterations++;
    pthread_mutex_unlock(&w->mu);
    checked = 1;
    if (vram_wrong(w, wrong, "")) return;
    per_part = secs > 0 ? secs : PIECE_S;
    reps = reps_for(PIECE_S, secs, 4096);
    /* the pattern passes, until only the time the closing check (one more read of every part) and the probe need is left */
    for (;;) {
        double t = now_s(), gb, closing_s = per_part * parts * 1.25 + 0.05;
        if (atomic_load(&r->stop)) return;   /* stopped or a safety rule: no bandwidth */
        if (t >= r->deadline - probe_s - closing_s) break;
        if ((rc = w->ops->run(ctx, reps, &secs, &wrong))) { vram_fail(w, ctx, rc, rc_text(rc)); return; }
        if (vram_slow(w, secs, "piece of GPU work")) return;
        gb = secs > 0 ? work * reps / secs / 1e9 : 0;
        pthread_mutex_lock(&w->mu);
        w->d.errors += wrong;
        w->d.iterations += reps;
        w->d.passes = (checked + reps) / parts;
        w->d.gflops = gb;
        w->wsum += work * reps;
        w->tsum += secs;
        w->d.elapsed = t - r->t0;
        pthread_mutex_unlock(&w->mu);
        checked += reps;
        if (vram_wrong(w, wrong, "")) return;
        if (secs > 0) per_part = secs / reps;
        if (secs > PIECE_S * 2 && reps > 1) reps = (unsigned)((double)reps * PIECE_S / secs) + 1;
    }
    /* every part read back at least once, or no verdict (3.0 phase 9 triple check: a short run or a slow device passed with
       parts never checked) */
    if (checked < (long)parts) {
        char m[240];
        snprintf(m, sizeof m, "the run was too short to read all of the filled video memory back: %ld of %u parts checked (a longer run is "
                 "needed); no verdict and no bandwidth", checked, parts);
        w_note(w, GBS_ABORTED, "%s", m);
        abort_run(r, GBE_INCOMPLETE, m);
        return;
    }
    /* the closing check: the last pattern of every part is read back too, in pieces, nothing written */
    {
        unsigned left = parts;
        while (left) {
            unsigned n = reps < left ? reps : left;
            if (atomic_load(&r->stop)) return;
            if ((rc = w->ops->run(ctx, n | GB_VRAM_CHECK_ONLY, &secs, &wrong))) { vram_fail(w, ctx, rc, rc_text(rc)); return; }
            if (vram_slow(w, secs, "piece of the closing check")) return;
            pthread_mutex_lock(&w->mu);
            w->d.errors += wrong;
            w->d.iterations += n;
            pthread_mutex_unlock(&w->mu);
            if (vram_wrong(w, wrong, "in the closing check")) return;
            left -= n;
        }
        pthread_mutex_lock(&w->mu);
        w->d.passes = checked / parts;
        w->d.closing = 1;
        pthread_mutex_unlock(&w->mu);
    }
    if (atomic_load(&r->stop)) return;
    /* the bandwidth probe: the GPU benchmark's copy (its pattern written, copied reps times, the last copy compared with its
       source in a submission of its own - only the copies are timed: GK_PROBE) */
    pb = (size_t)(w->info.is_cpu ? 4 : GPU_BURN_PROBE_MB) << 20;
    while ((rc = w->ops->prep(ctx, GK_PROBE, GP_FP32, GV_OWN, pb, &work, &maxreps)) && rc != GBP_HUNG && rc != GBP_LOST && pb > ((size_t)16 << 20)) pb /= 2;
    if (rc) { vram_fail(w, ctx, rc, "the bandwidth probe could not be prepared"); return; }
    /* 3.0 Codex review run 3 F18: the size the back end PREPARED (work = 2 x the buffer), not the size asked for: Vulkan
       shrinks a buffer larger than the device's largest storage buffer without an error */
    if (work / 2.0 < (double)pb) pb = work > 0 ? (size_t)(work / 2.0) : 0;
    if (!w->info.is_cpu && pb < ((size_t)GPU_BURN_PROBE_MB << 20)) {   /* 3.0 RTM L57: a buffer this small can sit in the GPU's cache */
        pthread_mutex_lock(&w->mu);
        w->d.probe_small = 1;
        w->d.probe_mb = (int)(pb >> 20);
        pthread_mutex_unlock(&w->mu);
        return;   /* the verdict stands (the patterns and the closing check); no bandwidth */
    }
    if ((rc = w->ops->run(ctx, 1, &secs, &wrong))) { vram_fail(w, ctx, rc, rc_text(rc)); return; }
    pthread_mutex_lock(&w->mu);
    w->d.errors += wrong;
    pthread_mutex_unlock(&w->mu);
    if (vram_wrong(w, wrong, "in the bandwidth probe")) return;
    per = probe_s / GPU_BURN_PROBE_RUNS;
    if (per > 0.25) per = 0.25;   /* each copy run well under PIECE_MAX_S */
    if (maxreps < 1) maxreps = 1;
    /* the same count of copies in every step of a search (gpu-burn --probe-reps), else from the first copy */
    reps = c->probe_reps > 0 ? ((unsigned)c->probe_reps > maxreps ? maxreps : (unsigned)c->probe_reps) : reps_for(per, secs, maxreps);
    for (k = 0; k < GPU_BURN_PROBE_RUNS && !atomic_load(&r->stop); k++) {
        if ((rc = w->ops->run(ctx, reps, &secs, &wrong))) { vram_fail(w, ctx, rc, rc_text(rc)); return; }
        if (vram_slow(w, secs, "timed run of the bandwidth probe")) return;
        pthread_mutex_lock(&w->mu);
        w->d.errors += wrong;
        pthread_mutex_unlock(&w->mu);
        if (vram_wrong(w, wrong, "in the bandwidth probe")) return;
        if (secs > 0) runs[nr++] = work * reps / secs / 1e9;
    }
    if (atomic_load(&r->stop) || nr < GPU_BURN_PROBE_RUNS) return;   /* a whole probe or none */
    pthread_mutex_lock(&w->mu);
    w->d.bw = median_d(runs, nr);
    w->d.probe_mb = (int)(work / 2.0 / 1048576.0 + 0.5);
    w->d.probe_runs = nr;
    w->d.probe_reps = (int)reps;
    pthread_mutex_unlock(&w->mu);
}

static void *worker_main(void *arg)
{
    worker *w = arg;
    const gpuburn_cfg *c = w->c;
    run_t *r = w->run;
    gb_ctx *ctx = NULL;
    char why[240] = "";
    double work = 0, secs = 0, t_load;
    unsigned maxreps = 1, reps = 1;
    int n = 128, variant = GV_OWN, rc;
    long wrong = 0;
    if (n > c->n_max) n = c->n_max;
    if (w->ops->open(&ctx, &w->info, c->software_only, why, sizeof why)) {
        w_note(w, GBS_ABORTED, "could not open the GPU: %s", why);
        if (!w->many) abort_run(r, GBE_NOTSTARTED, why);   /* with All GPUs the others go on */
        else { pthread_mutex_lock(&w->mu); w->d.not_started = 1; pthread_mutex_unlock(&w->mu); }
        goto out;
    }
    if (c->load == GPUBURN_LOAD_VRAM) { worker_vram(w, ctx); goto out; }   /* 3.0: the VRAM pattern load (its own path) */
    /* every back end: the register-blocked kernel first (it loads the GPU far harder than gemm_r; HIP and
       ROCm's OpenCL reach only about half of Vulkan's speed with gemm_r), then gemm_r, then the vendor library */
    if ((w->info.backend == GB_HIP || w->info.backend == GB_OPENCL || w->info.backend == GB_VULKAN ||
         w->info.backend == GB_CUDA) && !getenv("SRS_GPUBURN_SIMPLE")) {
        rc = w->ops->prep(ctx, GK_GEMM, c->prec, GV_FAST, (size_t)n, &work, &maxreps);
        if (rc == GBP_OK) variant = GV_FAST;
        else if (rc == GBP_UNSUPPORTED) rc = w->ops->prep(ctx, GK_GEMM, c->prec, variant, (size_t)n, &work, &maxreps);
    } else rc = w->ops->prep(ctx, GK_GEMM, c->prec, variant, (size_t)n, &work, &maxreps);
    if (rc == GBP_UNSUPPORTED) { variant = GV_LIB; rc = w->ops->prep(ctx, GK_GEMM, c->prec, variant, (size_t)n, &work, &maxreps); }
    if (rc) {
        snprintf(why, sizeof why, "%s", rc == GBP_UNSUPPORTED && !w->ops->error(ctx)[0] ? "this GPU cannot run that precision here" : w->ops->error(ctx));
        w_note(w, GBS_ABORTED, "%s", why);
        if (!w->many || rc == GBP_HUNG || rc == GBP_LOST) abort_run(r, rc == GBP_HUNG || rc == GBP_LOST ? rc_end(rc) : GBE_NOTSTARTED, why);
        else { pthread_mutex_lock(&w->mu); w->d.not_started = 1; pthread_mutex_unlock(&w->mu); }
        goto out;
    }
    /* grow the matrix until one multiplication takes about a piece; every result counts, also these */
    for (;;) {
        double per;
        if (atomic_load(&r->stop)) break;
        rc = w->ops->run(ctx, 1, &secs, &wrong);
        if (rc) break;
        pthread_mutex_lock(&w->mu);
        w->d.errors += wrong;
        w->d.iterations++;
        w->d.n = n;
        pthread_mutex_unlock(&w->mu);
        per = secs;
        if (per < PIECE_S / 2 && n * 2 <= c->n_max) {
            rc = w->ops->prep(ctx, GK_GEMM, c->prec, variant, (size_t)n * 2, &work, &maxreps);
            if (!rc) { n *= 2; continue; }
            if (rc == GBP_HUNG || rc == GBP_LOST) break;
            /* the bigger matrix does not fit (video memory, buffer size limit): go on at the size that worked */
            rc = w->ops->prep(ctx, GK_GEMM, c->prec, variant, (size_t)n, &work, &maxreps);
            if (rc) break;
            secs = per;
        }
        reps = per > 0 ? (unsigned)(PIECE_S / per) : 1;
        if (reps < 1) reps = 1;
        if (reps > maxreps) reps = maxreps;
        break;
    }
    pthread_mutex_lock(&w->mu);
    w->d.n = n;
    w->d.variant = variant;
    pthread_mutex_unlock(&w->mu);
    t_load = now_s();   /* (F15: the sustained load starts here; the set-up before it is not counted) */
    while (!rc && !atomic_load(&r->stop) && now_s() < r->deadline) {
        double t = now_s(), gf, idle = bpl_idle_left(t - t_load, c->pulse_on_s, c->pulse_off_s);
        if (idle > 0) {   /* 4.2.1, a pulsed load: an idle part - no GPU work, in short naps so a stop or the end is seen at
                             once (the main thread's temperature checks and the caller's watches go on meanwhile) */
            struct timespec nap = { 0, 50 * 1000000L };
            pthread_mutex_lock(&w->mu);
            w->d.pulse_idle = 1;
            pthread_mutex_unlock(&w->mu);
            while (!atomic_load(&r->stop) && now_s() < r->deadline && bpl_idle_left(now_s() - t_load, c->pulse_on_s, c->pulse_off_s) > 0)
                nanosleep(&nap, NULL);
            pthread_mutex_lock(&w->mu);
            w->d.pulse_idle = 0;
            w->d.elapsed = now_s() - r->t0;
            pthread_mutex_unlock(&w->mu);
            continue;
        }
        rc = w->ops->run(ctx, reps, &secs, &wrong);
        if (rc) break;
        if (secs > PIECE_MAX_S) {
            char m[160];
            snprintf(m, sizeof m, "one piece of GPU work took %.1f s (expected about %.0f ms); ended to keep the desktop and the GPU safe", secs, PIECE_S * 1000);
            w_note(w, GBS_ABORTED, "%s", m);
            abort_run(r, GBE_HUNG, m);
            break;
        }
        gf = secs > 0 ? work * reps / secs / 1e9 : 0;
        pthread_mutex_lock(&w->mu);
        w->d.errors += wrong;
        w->d.iterations += reps;
        w->d.gflops = gf;
        w->wsum += work * reps;
        w->tsum += secs;
        w->d.elapsed = t - r->t0;
        pthread_mutex_unlock(&w->mu);
        if (secs > PIECE_S * 2 && reps > 1) reps = (unsigned)((double)reps * PIECE_S / secs) + 1;
    }
    pthread_mutex_lock(&w->mu);
    w->load_s = now_s() - t_load;
    pthread_mutex_unlock(&w->mu);
    if (rc) {
        snprintf(why, sizeof why, "%s: %s", rc_text(rc), w->ops->error(ctx));
        w_note(w, GBS_ABORTED, "%s", why);
        abort_run(r, rc_end(rc), why);
    }
out:
    pthread_mutex_lock(&w->mu);
    if (w->d.state == GBS_RUNNING) w->d.state = r->user ? GBS_STOPPED : atomic_load(&r->stop) ? GBS_ABORTED : GBS_DONE;
    if (w->d.state == GBS_ABORTED && !w->d.note[0]) snprintf(w->d.note, sizeof w->d.note, "%s", r->abort_msg);
    pthread_mutex_unlock(&w->mu);
    if (ctx) w->ops->close(ctx);
    atomic_store(&w->done, 1);
    return NULL;
}

/* ---------------------------------------------------------------- result */
typedef struct {
    gpuburn_snap s;
    gpuburn_cfg c;
    char when[32], abort_msg[240];
    char outside[300];                /* c.verdict's sentence: a failure the test's own numbers do not show ("" = none) */
    char noverdict[300];              /* why a run whose own numbers passed gets no verdict ("" = none; 3.0 RTM final fixes:
                                         the set-up ate the run, F15, or c.verdict's lost kernel-log lines, F8) */
    char pcis[GPUBURN_MAXDEV * 17];   /* every device of the run (F16) */
    char rocm[600];                   /* 4.0: ROCm (HIP and OpenCL) on RDNA4: the user's choice, as the report says it ("" = not that pair) */
    int rc;
    bench_cmp cmp;                    /* 4.3 Task 20: vs last / vs best (a PASS only) */
} bx;

static void fmt_temp(char *b, size_t n, double t) { if (t < 0) snprintf(b, n, "not available"); else snprintf(b, n, "%.0f °C", t); }

/* 3.0 RTM L57: what a fill of less than 1 GiB on a graphics card tested, in plain words */
static void gb_partial_text(const gpuburn_dev *d, char *b, size_t n)
{
    if (d->vram_mb > 0)
        snprintf(b, n, "only part of the video memory was tested: %.0f MiB of %.0f MiB (less than 1 GiB was free to fill); wrong values "
                       "elsewhere in the memory would not be seen - close programs that use video memory for a fuller test", d->fill_mb, d->vram_mb);
    else snprintf(b, n, "only part of the video memory was tested: %.0f MiB (less than 1 GiB was free to fill); wrong values elsewhere in the "
                        "memory would not be seen - close programs that use video memory for a fuller test", d->fill_mb);
}

/* 3.0: the VRAM pattern load's report */
static void gburn_render_vram(srs_out *o, bx *x)
{
    static const int tabs[] = { 200, 330, 450, 580 }, tabs2[] = { 210 };
    int i;
    so_siv_header(o, "GPU Burnin - VRAM pattern (video memory filled with patterns, read back and compared)");
    bench_busy_note(o);   /* 4.3: another program was busy - under the title */
    so_tabs(o, tabs, 4);
    so_row(o, 5, (const char *const[]){ "GPU", "Result", "Wrong values", "Parts checked", "Bandwidth" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < x->s.ndev; i++) {
        const gpuburn_dev *d = &x->s.dev[i];
        char res[48], er[24], it[24], sp[32], nm[64];
        int col = d->state == GBS_FAILED ? C_RED : d->state == GBS_ABORTED ? C_ORANGE : d->state == GBS_STOPPED ? C_ORANGE : C_GREEN;
        snprintf(res, sizeof res, "%s", d->state == GBS_FAILED ? "FAIL" : d->not_started ? "COULD NOT START" : d->state == GBS_ABORTED ? "ENDED EARLY" : d->state == GBS_STOPPED ? (d->errors ? "FAIL (stopped)" : "stopped, 0 wrong values") : x->outside[0] ? "FAIL (kernel log)" : x->noverdict[0] ? "NO VERDICT" : "PASS");
        if (x->outside[0] && col == C_GREEN) col = C_RED;
        else if (x->noverdict[0] && col == C_GREEN) col = C_ORANGE;
        if (d->partial && !strcmp(res, "PASS")) { snprintf(res, sizeof res, "PASS (only %.0f MiB)", d->fill_mb); col = C_ORANGE; }
        snprintf(er, sizeof er, "%ld", d->errors);
        snprintf(it, sizeof it, "%ld", d->iterations);
        if (d->bw > 0) snprintf(sp, sizeof sp, "%.1f GB/s", d->bw); else snprintf(sp, sizeof sp, "not measured");
        snprintf(nm, sizeof nm, "%.60s", d->device);
        so_row(o, 5, (const char *const[]){ nm, res, er, it, sp }, (const int[]){ C_TEAL, col, d->errors ? C_RED : C_GREEN, C_BLACK, C_BLACK });
    }
    so_par(o);
    so_tabs(o, tabs2, 1);
    if (x->outside[0]) { so_kvf(o, "Result of the run", C_RED, "FAIL - %s", x->outside); so_par(o); }
    else if (x->noverdict[0]) { so_kvf(o, "Result of the run", C_ORANGE, "NO VERDICT - %s", x->noverdict); so_par(o); }
    for (i = 0; i < x->s.ndev; i++) {
        const gpuburn_dev *d = &x->s.dev[i];
        char a[32], b[32], m[32], pw[32] = "not available", ck[32] = "not available", fn[32] = "not available";
        fmt_temp(a, sizeof a, d->max.edge_c);
        fmt_temp(b, sizeof b, d->max.junction_c);
        fmt_temp(m, sizeof m, d->max.mem_c);
        if (d->max.power_w >= 0) snprintf(pw, sizeof pw, "%.0f W", d->max.power_w);
        if (d->max.clock_mhz >= 0) snprintf(ck, sizeof ck, "%.0f MHz", d->max.clock_mhz);
        if (d->max.fan_rpm >= 0) snprintf(fn, sizeof fn, "%.0f rpm", d->max.fan_rpm);
        so_head(o, d->device);
        so_kv(o, "Back end", C_VALUE, d->label);
        so_kv(o, "Software", C_VALUE, d->runtime);
        so_kvf(o, "Video memory filled", d->partial ? C_ORANGE : C_VALUE, "%.0f MiB in %d part%s", d->fill_mb, d->fill_parts, d->fill_parts == 1 ? "" : "s");
        if (d->partial) {
            char pt[300];
            gb_partial_text(d, pt, sizeof pt);
            so_kv(o, "Only part tested", C_ORANGE, pt);
        }
        so_kvf(o, "Time", C_VALUE, "%.0f s of %.0f s planned", d->elapsed, x->s.total);
        so_kvf(o, "Wrong values", d->errors ? C_RED : C_GREEN, "%ld wrong value%s read back in %ld checked parts", d->errors, d->errors == 1 ? "" : "s", d->iterations);
        so_kvf(o, "Passes", d->closing ? C_VALUE : C_ORANGE, "%ld whole pass%s over the fill, %s", d->passes, d->passes == 1 ? "" : "es",
               d->closing ? "then the closing check (every part's last pattern read back)" : "no closing check");
        so_kvf(o, "Pattern speed", C_VALUE, "%.1f GB/s average (read and write)", d->gflops_avg);
        if (d->bw > 0) so_kvf(o, "Bandwidth", C_VALUE, "%.1f GB/s: the median of %d timed runs of %d copies of %d MiB inside video memory (the last copy of "
                              "each run compared with its source)", d->bw, d->probe_runs, d->probe_reps, d->probe_mb);
        else if (d->probe_small) so_kvf(o, "Bandwidth", C_ORANGE, "not measured: the copy buffer had to shrink to %d MiB (the driver refused "
                                         "%d MiB), small enough to fit in the GPU's cache, so it would not be a memory figure", d->probe_mb, GPU_BURN_PROBE_MB);
        else so_kv(o, "Bandwidth", C_ORANGE, "not measured (the run did not reach its bandwidth probe)");
        so_kvf(o, "Highest temperatures", C_VALUE, "edge %s, junction (hotspot) %s, memory %s", a, b, m);
        so_kvf(o, "Highest power, clock, fan", C_VALUE, "%s, %s, %s", pw, ck, fn);
        if (d->no_temp) so_kv(o, "Temperature limit", C_ORANGE, "not active: this GPU reports no temperature to SRS, so the run could not stop at the limit");
        if (d->note[0]) so_kv(o, d->not_started ? "Could not start" : "Ended early", C_ORANGE, d->note);
    }
    so_par(o);
    so_kvf(o, "Settings", C_VALUE, "temperature limit %.0f °C; pieces of about %.0f ms of GPU time", x->c.limit_c, PIECE_S * 1000);
    if (x->rocm[0]) so_kv(o, "ROCm on RDNA4", C_ORANGE, x->rocm);
    so_kv(o, "Run", C_GRAY, x->when);
    so_kv(o, "Build", C_GRAY, bench_build_tag());
    so_note(o, "How it works: most of the free video memory is filled with changing patterns, part by part; each part is read back, "
               "every value is compared with the pattern written there before, and the part gets a new pattern. Any difference is a "
               "wrong value, and the run ends at the first one. At the end every part is read back once more (the closing check). PASS "
               "= 0 wrong values after at least one whole pass and the closing check. Then a bandwidth probe times several runs of "
               "copies of a buffer inside video memory (the last copy of each run compared with its source) and reports the median. "
               "The temperature limit also watches the memory's own sensor when the card has one.");
    so_note(o, "Graphics memory checks its data on the wire and re-sends what arrived wrong, without an error. Memory clocked too "
               "fast can therefore pass with 0 wrong values and only get slower: compare the bandwidth between memory clocks, on the "
               "same SRS build and GPU driver.");
    bench_cmp_show(o, &x->cmp);   /* 4.3: vs last / vs best */
    so_board_footer(o);
}

static void gburn_render(srs_out *o, void *ctx)
{
    static const int tabs[] = { 200, 330, 450, 580 }, tabs2[] = { 210 };
    bx *x = ctx;
    int i;
    if (x->c.load == GPUBURN_LOAD_VRAM) { gburn_render_vram(o, x); return; }
    so_siv_header(o, "GPU Burnin (matrix multiplication stress test with a compute-error count)");
    bench_busy_note(o);   /* 4.3: another program was busy - under the title */
    so_tabs(o, tabs, 4);
    so_row(o, 5, (const char *const[]){ "GPU", "Result", "Errors found", "Multiplications", "Average speed" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < x->s.ndev; i++) {
        const gpuburn_dev *d = &x->s.dev[i];
        char res[48], er[24], it[24], sp[32], nm[64];
        int col = d->state == GBS_FAILED ? C_RED : d->state == GBS_ABORTED ? C_ORANGE : d->state == GBS_STOPPED ? C_ORANGE : C_GREEN;
        snprintf(res, sizeof res, "%s", d->state == GBS_FAILED ? "FAIL" : d->not_started ? "COULD NOT START" : d->state == GBS_ABORTED ? "ENDED EARLY" : d->state == GBS_STOPPED ? (d->errors ? "FAIL (stopped)" : "stopped, 0 errors") : x->outside[0] ? "FAIL (kernel log)" : x->noverdict[0] ? "NO VERDICT" : "PASS");
        if (x->outside[0] && col == C_GREEN) col = C_RED;   /* its own numbers were right; the kernel log says otherwise */
        else if (x->noverdict[0] && col == C_GREEN) col = C_ORANGE;   /* right numbers, but no verdict (F8, F15) */
        snprintf(er, sizeof er, "%ld", d->errors);
        snprintf(it, sizeof it, "%ld", d->iterations);
        snprintf(sp, sizeof sp, "%.0f GFLOPS", d->gflops_avg);
        snprintf(nm, sizeof nm, "%.60s", d->device);
        so_row(o, 5, (const char *const[]){ nm, res, er, it, sp }, (const int[]){ C_TEAL, col, d->errors ? C_RED : C_GREEN, C_BLACK, C_BLACK });
    }
    so_par(o);
    so_tabs(o, tabs2, 1);
    if (x->outside[0]) {   /* said before the details, in red: a saved report must never read as a pass */
        so_kvf(o, "Result of the run", C_RED, "FAIL - %s", x->outside);
        so_par(o);
    } else if (x->noverdict[0]) {   /* nor as a pass when it has no verdict */
        so_kvf(o, "Result of the run", C_ORANGE, "NO VERDICT - %s", x->noverdict);
        so_par(o);
    }
    for (i = 0; i < x->s.ndev; i++) {
        const gpuburn_dev *d = &x->s.dev[i];
        char a[32], b[32], m[32], pw[32] = "not available", ck[32] = "not available", fn[32] = "not available";
        fmt_temp(a, sizeof a, d->max.edge_c);
        fmt_temp(b, sizeof b, d->max.junction_c);
        fmt_temp(m, sizeof m, d->max.mem_c);
        if (d->max.power_w >= 0) snprintf(pw, sizeof pw, "%.0f W", d->max.power_w);
        if (d->max.clock_mhz >= 0) snprintf(ck, sizeof ck, "%.0f MHz", d->max.clock_mhz);
        if (d->max.fan_rpm >= 0) snprintf(fn, sizeof fn, "%.0f rpm", d->max.fan_rpm);
        so_head(o, d->device);
        so_kv(o, "Back end", C_VALUE, d->label);
        so_kv(o, "Software", C_VALUE, d->runtime);
        so_kvf(o, "Matrix size", C_VALUE, "%d x %d, %s", d->n, d->n, x->c.prec == GP_FP64 ? "double precision (FP64)" : "single precision (FP32)");
        so_kv(o, "Kernel", C_VALUE, d->variant == GV_FAST ? "SRS register-blocked (64 x 64 tiles, 16 results per thread)"
                                   : d->variant == GV_LIB ? "the vendor GEMM library" : "SRS tiled (16 x 16 tiles)");
        so_kvf(o, "Time", C_VALUE, "%.0f s of %.0f s planned", d->elapsed, x->s.total);
        so_kvf(o, "Compute errors", d->errors ? C_RED : C_GREEN, "%ld wrong result%s found in %ld multiplications", d->errors, d->errors == 1 ? "" : "s", d->iterations);
        so_kvf(o, "Speed", C_VALUE, "%.0f GFLOPS average, %.0f GFLOPS in the last piece of work", d->gflops_avg, d->gflops);
        so_kvf(o, "Highest temperatures", C_VALUE, "edge %s, junction (hotspot) %s, memory %s", a, b, m);
        so_kvf(o, "Highest power, clock, fan", C_VALUE, "%s, %s, %s", pw, ck, fn);
        if (d->no_temp) so_kv(o, "Temperature limit", C_ORANGE, "not active: this GPU reports no temperature to SRS, so the run could not stop at the limit");
        if (d->note[0]) so_kv(o, d->not_started ? "Could not start" : "Ended early", C_ORANGE, d->note);
    }
    so_par(o);
    so_kvf(o, "Settings", C_VALUE, "temperature limit %.0f °C; pieces of about %.0f ms of GPU time", x->c.limit_c, PIECE_S * 1000);
    if (x->c.pulse_on_s > 0 && x->c.pulse_off_s > 0)
        so_kvf(o, "Pulsed load", C_VALUE, "%.0f s of full load, then %.0f s idle, again and again (the time above includes the idle parts)",
               x->c.pulse_on_s, x->c.pulse_off_s);
    if (x->rocm[0]) so_kv(o, "ROCm on RDNA4", C_ORANGE, x->rocm);
    so_kv(o, "Run", C_GRAY, x->when);
    so_kv(o, "Build", C_GRAY, bench_build_tag());
    so_note(o, "How it works: the first matrix multiplication is the reference; every later one is compared with it on the GPU. "
               "Any difference is a compute error. 0 errors = PASS. Errors usually mean too much overclock or undervolt, too high a "
               "temperature, a weak power supply or a faulty card or memory.");
    so_note(o, "GFLOPS = billions of floating-point operations per second. Compare speeds only between alike SRS builds and the same "
               "GPU driver version.");
    bench_cmp_show(o, &x->cmp);   /* 4.3: vs last / vs best */
    so_board_footer(o);
}

/* ---------------------------------------------------------------- the run */
/* Auto: the first back end whose list has a real GPU (a list with only a software renderer such as llvmpipe does not
   count, unless the run is software_only) */
static int pick_backend(int want, int software_only, char *why, size_t wn)
{
    static const int order[GB_N] = { GB_VULKAN, GB_HIP, GB_CUDA, GB_OPENCL };
    int i, k, n;
    if (want >= 0 && want < GB_N) return want;
    for (i = 0; i < GB_N; i++) {
        gb_info l[GPUBURN_MAXDEV];
        char w[200];
        if (!gb_table[order[i]]->available(w, sizeof w)) continue;
        if (gb_software_only(software_only) && (order[i] == GB_HIP || order[i] == GB_CUDA)) continue;   /* (fix round 5, I-2) never started then */
        /* 4.0: Auto reaching HIP on an RDNA4 card (told from /sys): HIP is not started here; gpuburn_run's gate asks or skips */
        if (gb_rocm_hip_backend(order[i]) && gb_rocm_choice() != GB_ROCM_ALLOW && gb_rocm_any_rdna4()) return order[i];   /* (and ZLUDA's CUDA: R-1) */
        n = gb_table[order[i]]->list(l, GPUBURN_MAXDEV, w, sizeof w);
        for (k = 0; k < n; k++) if (software_only || !l[k].is_cpu) return order[i];
    }
    snprintf(why, wn, "no GPU compute back end found (Vulkan, ROCm / HIP, CUDA or OpenCL with a GPU)");
    return -1;
}

static int gpuburn_run(const gpuburn_cfg *cfg, srs_out *o, volatile int *cancel, char *why, size_t wn);

int bench_gpuburn(const gpuburn_cfg *cfg, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    char own[300] = "";
    int rc;
    if (!why || !wn) { why = own; wn = sizeof own; }
    if (cfg->res) { memset(cfg->res, 0, sizeof *cfg->res); cfg->res->backend = -1; }
    rc = gpuburn_run(cfg, o, cancel, why, wn);
    if (cfg->res) {
        cfg->res->rc = rc;
        if (rc == -1) {   /* nothing ran: no device, back end missing, another test owns the GPU */
            cfg->res->end = GBE_NOTSTARTED;
            snprintf(cfg->res->reason, sizeof cfg->res->reason, "%s", why);
        }
    }
    return rc;
}

static int gpuburn_run(const gpuburn_cfg *cfg, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    const char *who = NULL;
    gb_info list[GPUBURN_MAXDEV];
    worker *w;
    run_t *run;
    bx *x;
    int backend, n, nw, i, rc = 0, abandoned = 0;
    char nostartmsg[160] = "", rocmmsg[600] = "";   /* (fix round 5, M-2: the report line names the card, about 260 + 150 bytes) */
    int vk_fallback = 0;               /* 4.0: ROCm on RDNA4 skipped by the user's choice: the run went to the Vulkan back end */
    char fbwhy[100] = "";              /* ... and why ROCm's own back end could not run it */
    int pick[GPUBURN_MAXDEV];
    gpuburn_cfg c = *cfg;
    char lw[240];
    double end_at = 0;
    time_t now = time(NULL);
    if (why && wn) why[0] = 0;
    if (burn_active() || burn_gpu_pid_set()) { if (why) snprintf(why, wn, "Stress & Burnin is running (or its GPU part is still ending); start the GPU Burnin when it has finished"); return -1; }
    /* 3.0 Codex review run 3 F12: a time or a temperature limit that is no number (NaN, infinite) is refused - every
       comparison with NaN is false, so the clamps below let it through: no temperature stop, a run that never ends */
    if (!isfinite(c.seconds) || !isfinite(c.limit_c)) {
        if (why) snprintf(why, wn, "the run's %s is not a number", !isfinite(c.seconds) ? "time" : "temperature limit");
        return -1;
    }
    if (c.seconds < 1) c.seconds = 1;
    if (c.seconds > 86400) c.seconds = 86400;
    if (c.limit_c < 40 || c.limit_c > 130) c.limit_c = 100;
    if (c.prec != GP_FP64) c.prec = GP_FP32;
    if (c.n_max < 32) c.n_max = 32;
    if (c.n_max > 16384) c.n_max = 16384;
    if (!gpu_claim("GPU Burnin", &who)) { if (why) gpu_claim_text(who, why, wn); return -1; }
    if (burn_active()) { gpu_release(); if (why) snprintf(why, wn, "Stress & Burnin is running; start the GPU test when it has finished"); return -1; }   /* it started at the same moment */
    if ((backend = pick_backend(c.backend, c.software_only, lw, sizeof lw)) < 0) { if (why) snprintf(why, wn, "%s", lw); gpu_release(); return -1; }
    /* 4.0 (owner): ROCm (HIP and OpenCL) on an RDNA4 card has hung the GPU (MES hang, MODE1 reset). Without the user's choice nothing is
       opened on it. "Skip ROCm on this card" swaps an OpenCL entry for another OpenCL platform's entry of the same GPU (found by its PCI
       address) and runs everything else on the Vulkan back end (vk_fallback: the GPU is found there by its PCI address). HIP and ZLUDA's CUDA
       are gated from /sys before they are started (gb_rocm_any_rdna4: any RDNA4 card in the PC), so asking or skipping never starts them */
#define FB_FAIL(...) do { if (why) { char fb_[300]; snprintf(fb_, sizeof fb_, __VA_ARGS__); \
        if (vk_fallback) snprintf(why, wn, "not started - %s; %s, and the Vulkan back end could not take over: %s", gb_rocm_report_line(GB_ROCM_AVOID), fbwhy, fb_); \
        else snprintf(why, wn, "%s", fb_); } gpu_release(); return -1; } while (0)
again:
    if (!gb_table[backend]->available(lw, sizeof lw)) FB_FAIL("%s: %s", gb_name[backend], lw);
    /* (fix round 5, I-2) the software-only mode: HIP and CUDA are refused before anything is started, with or without the choice */
    if (gb_software_only(c.software_only) && (backend == GB_HIP || backend == GB_CUDA)) FB_FAIL("%s: %s", gb_name[backend], GB_SOFTWARE_ONLY_NO_RT);
    if (gb_rocm_hip_backend(backend) && gb_rocm_choice() != GB_ROCM_ALLOW && gb_rocm_any_rdna4()) {   /* (F-1: any card) */
        if (gb_rocm_choice() == GB_ROCM_ASK) { gb_rocm_pending_set(1); if (why) snprintf(why, wn, "%s", gb_rocm_refusal()); gpu_release(); return -1; }
        snprintf(fbwhy, sizeof fbwhy, "%s", backend == GB_HIP ? "ROCm's HIP was not started" : "CUDA through ZLUDA (on ROCm's HIP) was not started");
        snprintf(rocmmsg, sizeof rocmmsg, "%s; %s, so GPU Burnin ran on the Vulkan back end", gb_rocm_report_line(GB_ROCM_AVOID), fbwhy);
        backend = GB_VULKAN;
        vk_fallback = 1;
        if (c.device >= 0) c.device = -1;   /* a HIP list index means nothing to Vulkan: the first GPU (or the picked PCI address) */
        goto again;
    }
    n = gb_table[backend]->list(list, GPUBURN_MAXDEV, lw, sizeof lw);
    if (n <= 0) FB_FAIL("%s: %s", gb_name[backend], lw[0] ? lw : "no device found");
    nw = 0;
    if (c.device == GPUBURN_ALL) {   /* every GPU; a CPU / software device only in the test mode */
        for (i = 0; i < n && nw < GPUBURN_MAXDEV; i++) if (c.software_only || !list[i].is_cpu) pick[nw++] = i;
        if (!nw) FB_FAIL("%s lists no GPU (only a software renderer, which GPU Burnin does not burn)", gb_name[backend]);
    } else {
        int d = c.device;
        if (d < 0 && c.device_pci[0]) {   /* the GPU the user picked, found in this back end's own list by its PCI address */
            if ((d = gb_find_by_pci(list, n, c.device_pci)) < 0)
                FB_FAIL("%s does not list the GPU you picked (PCI %s); choose \"The first GPU\" or the Vulkan back end", gb_name[backend], c.device_pci);
        } else if (d < 0) {
            for (i = 0; i < n; i++) if (!list[i].is_cpu) { d = i; break; }
            if (d < 0 && c.software_only) d = 0;
            if (d < 0) FB_FAIL("%s lists no GPU (only a software renderer, which GPU Burnin does not burn)", gb_name[backend]);
        }
        if (d >= n) FB_FAIL("%s has no device %d (found %d)", gb_name[backend], d, n);
        if (list[d].is_cpu && !c.software_only) FB_FAIL("%s is a CPU / software renderer, not a GPU; GPU Burnin does not burn it", list[d].device);
        pick[nw++] = d;
    }
#undef FB_FAIL
    if (!c.software_only && !vk_fallback) {   /* the entries the list marked (ROCm's OpenCL, HIP, CUDA through ZLUDA) */
        int k2, ch = gb_rocm_choice(), seen = 0, m2 = 0;
        char skipped_pci[16] = "";
        for (i = 0; i < nw; i++) {
            const gb_info *p = &list[pick[i]];
            int alt = -1;
            if (!p->rocm_rdna4) { pick[m2++] = pick[i]; continue; }
            seen = 1;
            if (ch == GB_ROCM_ASK) { gb_rocm_pending_set(1); if (why) snprintf(why, wn, "%s", gb_rocm_refusal()); gpu_release(); return -1; }
            if (ch == GB_ROCM_ALLOW) { pick[m2++] = pick[i]; continue; }
            if (!skipped_pci[0]) snprintf(skipped_pci, sizeof skipped_pci, "%s", p->pci);
            for (k2 = 0; k2 < n && alt < 0 && backend == GB_OPENCL; k2++)
                if (!list[k2].rocm_rdna4 && !list[k2].is_cpu && p->pci[0] && !strcmp(list[k2].pci, p->pci)) alt = k2;
            if (alt >= 0) {   /* once only: two ROCm entries (or --device all with both platforms listed) must not burn one card twice */
                int dup = 0, q;
                for (q = 0; q < m2; q++) if (pick[q] == alt) dup = 1;
                for (q = i + 1; q < nw; q++) if (pick[q] == alt) dup = 1;
                if (!dup) pick[m2++] = alt;
            }
        }
        if (seen) {
            snprintf(rocmmsg, sizeof rocmmsg, "%s", gb_rocm_report_line(ch));
            if (ch == GB_ROCM_AVOID && !m2) {   /* nothing left in this back end: the same GPU on the Vulkan back end */
                snprintf(fbwhy, sizeof fbwhy, "%s", backend == GB_OPENCL ? "no other OpenCL platform has this GPU" : "ROCm was not opened");
                snprintf(rocmmsg, sizeof rocmmsg, "%s; %s, so GPU Burnin ran on the Vulkan back end", gb_rocm_report_line(GB_ROCM_AVOID), fbwhy);
                backend = GB_VULKAN;
                vk_fallback = 1;
                if (c.device != GPUBURN_ALL) { c.device = -1; snprintf(c.device_pci, sizeof c.device_pci, "%s", skipped_pci); }
                goto again;
            }
        }
        nw = m2;
    }
    w = calloc((size_t)nw, sizeof *w);
    run = calloc(1, sizeof *run);
    x = calloc(1, sizeof *x);
    if (!w || !run || !x) { free(w); free(run); free(x); if (why) snprintf(why, wn, "out of memory"); gpu_release(); return -1; }
    pthread_mutex_init(&run->mu, NULL);
    run->c = c;
    busy_begin(BUSY_IO_RUN);   /* 4.3: other programs busy during the run (a storage, network or GPU run) */
    busy_cond_begin(o, NULL);   /* 4.3 Task 36: the run conditions; a command-line run warns on stderr now */
    run->t0 = now_s();
    run->deadline = run->t0 + c.seconds;
    for (i = 0; i < nw; i++) {
        worker *k = &w[i];
        pthread_mutex_init(&k->mu, NULL);
        k->info = list[pick[i]];
        k->ops = gb_table[backend];
        k->c = &run->c;
        k->run = run;
        k->many = nw > 1;
        k->hw = k->info.is_cpu ? NULL : gpu_hw_open(k->info.pci);   /* a software renderer has no sensors */
        k->d.state = GBS_RUNNING;
        snprintf(k->d.label, sizeof k->d.label, "%s", k->info.label);
        snprintf(k->d.device, sizeof k->d.device, "%s", k->info.device);
        snprintf(k->d.runtime, sizeof k->d.runtime, "%s", k->info.runtime);
        gpu_hw_read(k->hw, &k->d.now);
        k->d.max = k->d.now;
        k->d.no_temp = !k->info.is_cpu && k->d.now.edge_c < 0 && k->d.now.junction_c < 0 && (c.load != GPUBURN_LOAD_VRAM || k->d.now.mem_c < 0);
        if (pthread_create(&k->t, NULL, worker_main, k)) {   /* never join a thread that did not start */
            k->d.state = GBS_ABORTED;
            snprintf(k->d.note, sizeof k->d.note, "could not start a worker thread");
            if (!k->many) abort_run(run, GBE_NOTSTARTED, k->d.note);
            else k->d.not_started = 1;
            atomic_store(&k->done, 1);
        } else k->started = 1;
    }
    /* controller: sensors, temperature limit, live readout, Stop */
    for (;;) {
        int alldone = 1;
        struct timespec ts = { 0, 250000000L };
        gpuburn_snap *s = &x->s;
        double tnow;
        nanosleep(&ts, NULL);
        if (cancel && *cancel && !atomic_load(&run->stop)) { atomic_store(&run->user, 1); atomic_store(&run->stop, 1); }
        tnow = now_s();
        if (!end_at && (atomic_load(&run->stop) || tnow >= run->deadline)) end_at = tnow;
        s->ndev = nw;
        s->total = c.seconds;
        s->elapsed = now_s() - run->t0;
        s->running = 1;
        for (i = 0; i < nw; i++) {
            worker *k = &w[i];
            gpu_sensors sn;
            double hot;
            gpu_hw_read(k->hw, &sn);
            hot = sn.junction_c >= 0 ? sn.junction_c : sn.edge_c;
            pthread_mutex_lock(&k->mu);
            k->d.now = sn;
            smax(&k->d.max, &sn);
            k->d.gflops_avg = k->tsum > 0 ? k->wsum / k->tsum / 1e9 : 0;
            k->d.elapsed = s->elapsed;
            k->d.iter_per_s = s->elapsed > 0 ? (double)k->d.iterations / s->elapsed : 0;   /* the live readout showed 0.0 */
            s->dev[i] = k->d;
            pthread_mutex_unlock(&k->mu);
            if (hot >= c.limit_c) {
                char m[200];
                snprintf(m, sizeof m, "the GPU's %s temperature reached %.0f °C (limit %.0f °C); ended to protect it",
                         sn.junction_c >= 0 ? "hotspot (junction)" : "edge", hot, c.limit_c);
                w_note(k, GBS_ABORTED, "%s", m);
                abort_run(run, GBE_TEMP, m);
            } else if (c.load == GPUBURN_LOAD_VRAM && sn.mem_c >= 0 && sn.mem_c >= (c.mem_limit_c > 0 ? c.mem_limit_c : c.limit_c)) {
                /* 3.0 phase 9 triple check: the VRAM load is aimed at the memory chips, so their own sensor stops it too (3.1: at
                   --mem-limit when given) */
                char m[200];
                snprintf(m, sizeof m, "the GPU's memory temperature reached %.0f °C (limit %.0f °C); ended to protect it", sn.mem_c,
                         c.mem_limit_c > 0 ? c.mem_limit_c : c.limit_c);
                w_note(k, GBS_ABORTED, "%s", m);
                abort_run(run, GBE_TEMP, m);
            } else if (!atomic_load(&run->stop) && gpu_hw_lost(k->hw, c.load == GPUBURN_LOAD_VRAM)) {
                /* 3.0 RTM L54: a sensor that worked and then fails every read: the limit cannot work any more, so the run ends
                   (a failed read gave -1, below every limit, and the run went on unwatched) */
                char m[240];
                snprintf(m, sizeof m, "a temperature sensor stopped answering (the GPU was not reported too hot): its %s temperature could not "
                         "be read %d times in a row; ended, since the temperature limit cannot work without it", gpu_hw_lost(k->hw, c.load == GPUBURN_LOAD_VRAM), HW_LOST_READS);
                w_note(k, GBS_ABORTED, "%s", m);
                abort_run_sensor(run, m);
            }
            if (k->d.no_temp && (hot >= 0 || (c.load == GPUBURN_LOAD_VRAM && sn.mem_c >= 0))) {   /* a sensor that could not be read at the start answers now */
                pthread_mutex_lock(&k->mu);
                k->d.no_temp = 0;
                pthread_mutex_unlock(&k->mu);
            }
            if (!atomic_load(&k->done)) alldone = 0;
        }
        set_stage_text("GPU Burnin: %.0f s of %.0f s", s->elapsed, c.seconds);
        if (c.cb) c.cb(s, c.ud);
        if (alldone) break;
        if (end_at && tnow - end_at > HANG_WAIT_S) {   /* a worker is stuck inside a GPU driver call: do not wait forever */
            atomic_store(&run->stop, 1);
            for (i = 0; i < nw; i++) {
                worker *k = &w[i];
                if (atomic_load(&k->done)) continue;
                k->abandoned = 1;
                abandoned = 1;
                pthread_mutex_lock(&k->mu);
                k->d.state = GBS_ABORTED;
                snprintf(k->d.note, sizeof k->d.note, "the GPU driver did not come back (no answer %.0f s after the end); the GPU was left alone - restart SRS (or the PC) before the next GPU test", HANG_WAIT_S);
                pthread_mutex_unlock(&k->mu);
                abort_run(run, GBE_HUNG, k->d.note);
            }
            break;
        }
    }
    for (i = 0; i < nw; i++) {
        if (!w[i].started) continue;
        if (w[i].abandoned) pthread_detach(w[i].t);   /* it may still come back; it then only touches w and run, which are kept */
        else pthread_join(w[i].t, NULL);
    }
    x->s.running = 0;
    x->s.elapsed = now_s() - run->t0;
    for (i = 0; i < nw; i++) {
        worker *k = &w[i];
        pthread_mutex_lock(&k->mu);   /* an abandoned worker may still write */
        x->s.dev[i] = k->d;
        x->s.dev[i].gflops_avg = k->tsum > 0 ? k->wsum / k->tsum / 1e9 : 0;
        pthread_mutex_unlock(&k->mu);
        x->s.dev[i].elapsed = x->s.elapsed;
        x->s.dev[i].iter_per_s = x->s.elapsed > 0 ? (double)x->s.dev[i].iterations / x->s.elapsed : 0;
        gpu_hw_close(k->hw);
        k->hw = NULL;
    }
    x->c = c;
    snprintf(x->rocm, sizeof x->rocm, "%s", rocmmsg);
    strftime(x->when, sizeof x->when, "%Y-%m-%d %H:%M:%S", localtime(&now));
    snprintf(x->abort_msg, sizeof x->abort_msg, "%s", run->abort_msg);
    g_stage = "";
    {
        int nostart = 0;
        for (i = 0; i < nw; i++) {
            gpuburn_dev *d = &x->s.dev[i];
            if (d->not_started) {   /* All GPUs: this one never ran; it is marked, and the verdict comes from the ones that did */
                nostart++;
                continue;
            }
            if (d->errors && d->state != GBS_ABORTED) d->state = GBS_FAILED;
            /* wrong values always win: FAIL, whichever device comes first and whatever ended the run (3.0 RTM M11: a device
               ended by the temperature limit before the one with wrong values made the run "ended early") */
            if (d->errors) rc = 2;
            else if (d->state == GBS_ABORTED && rc != 2) rc = -2;
        }
        if (nostart == nw) {   /* none of them could start: that is a failed start, with the first reason */
            rc = -2;
            if (!x->abort_msg[0]) { snprintf(x->abort_msg, sizeof x->abort_msg, "no GPU could start (%.200s)", x->s.dev[0].note); run->end = GBE_NOTSTARTED; }
        } else if (nostart) {
            snprintf(nostartmsg, sizeof nostartmsg, "%d of %d GPUs could not start (marked in the table); the verdict is from the other%s",
                     nostart, nw, nw - nostart == 1 ? "" : "s");
        }
    }
    /* the VRAM load ends every device at the first wrong value: that run FAILED, also when another device of All GPUs was
       ended by it first (3.0 phase 9 triple check) */
    if (c.load == GPUBURN_LOAD_VRAM && run->end == GBE_ERRORS) rc = 2;
    if (!rc && atomic_load(&run->user)) rc = 1;
    /* 3.0 RTM final fixes (Codex run 3 F15, the assistant's call queued for the owner): the compute load's set-up (opening
       the GPU, sizing the work) counts inside --seconds; a run whose sustained load was under half of it - the set-up ate
       the time - has no verdict (as a VRAM load too short to read its fill back), never a PASS */
    if (rc == 0 && c.load != GPUBURN_LOAD_VRAM) {
        double least = -1;
        for (i = 0; i < nw; i++) {
            double l;
            /* (a software renderer - only the tests burn one, SRS_GPU_SOFTWARE_ONLY - is left out: its set-up is the CPU
               compiling the shaders, and its result is no verdict about a GPU anyway) */
            if (!w[i].started || w[i].abandoned || x->s.dev[i].not_started || w[i].info.is_cpu) continue;
            pthread_mutex_lock(&w[i].mu);
            l = w[i].load_s;
            pthread_mutex_unlock(&w[i].mu);
            if (least < 0 || l < least) least = l;
        }
        if (least >= 0 && least < c.seconds / 2) {
            snprintf(x->noverdict, sizeof x->noverdict, "the set-up (opening the GPU, sizing the work) took most of the run: only %.1f s of the "
                     "%.0f s were sustained load, under half - run it longer", least, c.seconds);
            rc = -2;
            run->end = GBE_INCOMPLETE;
            snprintf(x->abort_msg, sizeof x->abort_msg, "%.239s", x->noverdict);
        }
    }
    x->rc = rc;
    /* the caller's last word before anything is saved (gpu-burn --watch-kernel: the kernel log, watched a few seconds
       longer). 2.6.0 saved the report and the history line first, so a run that failed on a GPU reset was kept as PASS */
    {   /* (3.0 Codex review run 3 F16: every device of the run, not only the first - All GPUs passed with a reset of the second) */
        size_t o2 = 0;
        x->pcis[0] = 0;
        for (i = 0; i < nw; i++)
            if (w[i].info.pci[0] && o2 < sizeof x->pcis) o2 += (size_t)snprintf(x->pcis + o2, sizeof x->pcis - o2, "%s%s", o2 ? "," : "", w[i].info.pci);
    }
    if (c.verdict) {
        int v = c.verdict(c.ud, rc, x->pcis, x->outside, sizeof x->outside);
        if (v == 2 && rc == 0) {   /* no verdict, said (3.0 RTM final fixes, F8: kernel-log lines lost): not a PASS */
            snprintf(x->noverdict, sizeof x->noverdict, "%s", x->outside);
            rc = x->rc = -2;
            run->end = GBE_INCOMPLETE;
            snprintf(x->abort_msg, sizeof x->abort_msg, "%.239s", x->noverdict);
        }
        if (v != 1) x->outside[0] = 0;
    }
    {
        char params[400], res[500];
        long errs = 0, its = 0;
        double gf = 0;
        for (i = 0; i < nw; i++) { errs += x->s.dev[i].errors; its += x->s.dev[i].iterations; gf += x->s.dev[i].gflops_avg; }
        if (c.load == GPUBURN_LOAD_VRAM) {   /* 3.0: the VRAM pattern load */
            snprintf(params, sizeof params, "load=vram backend=%s device=%s%s seconds=%.0f limit=%.0fC fill=%.0fMiB", gb_name[backend], x->s.dev[0].device,
                     nw > 1 ? " (+more)" : "", c.seconds, c.limit_c, x->s.dev[0].fill_mb);
            char bw[48];   /* 3.0 RTM L55: no probe = "not measured", as in the report (it said "-1.0 GB/s") */
            if (x->s.dev[0].bw > 0) snprintf(bw, sizeof bw, "%.1f GB/s", x->s.dev[0].bw);
            else snprintf(bw, sizeof bw, "%s", x->s.dev[0].probe_small ? "not measured (buffer small enough for the GPU's cache)" : "not measured");
            snprintf(res, sizeof res, "%s %ld wrong values, %ld parts checked, bandwidth %s%s%.200s", rc == 2 || x->outside[0] ? "FAIL" : rc == 0 ? "PASS" :
                     rc == 1 ? "STOPPED" : x->noverdict[0] ? "NO VERDICT" : "ENDED EARLY", errs, its, bw, x->abort_msg[0] ? "; " : "", x->abort_msg);
        } else {
        snprintf(params, sizeof params, "backend=%s device=%s%s precision=%s seconds=%.0f limit=%.0fC n=%d", gb_name[backend], x->s.dev[0].device,
                 nw > 1 ? " (+more)" : "", c.prec == GP_FP64 ? "FP64" : "FP32", c.seconds, c.limit_c, x->s.dev[0].n);
        snprintf(res, sizeof res, "%s %ld errors, %ld multiplications, %.0f GFLOPS%s%.200s", rc == 2 || x->outside[0] ? "FAIL" : rc == 0 ? "PASS" : rc == 1 ? "STOPPED" : x->noverdict[0] ? "NO VERDICT" : "ENDED EARLY",
                 errs, its, gf, x->abort_msg[0] ? "; " : "", x->abort_msg);
        }
        /* 4.3: D-20's rows, a PASS only (a stress test: a run with errors, stopped, ended early or without a verdict is no
           speed result): "GFLOPS" (the compute load, all its devices together) or "VRAM bandwidth" (GB/s, the probe's
           median; "not measured" = no row), higher is better */
        if (rc == 0 && !x->outside[0] && !x->noverdict[0]) {
            if (c.load == GPUBURN_LOAD_VRAM)   /* (no probe: bw -1, "not measured" - not in the table) */
                bench_cmp_add(&x->cmp, "VRAM bandwidth", "Video memory bandwidth (copy probe, median)", x->s.dev[0].bw, BENCH_HIGHER, "%.1f GB/s", x->s.dev[0].bw);
            else bench_cmp_add(&x->cmp, "GFLOPS", nw > 1 ? "Compute speed, all GPUs together" : "Compute speed", gf, BENCH_HIGHER, "%.0f GFLOPS", gf);
        }
        bench_cmp_run(&x->cmp, "gpuburn", params, rc == 0 && !x->outside[0] && !x->noverdict[0]);   /* a PASS only */
        bench_save_render("gpuburn", gburn_render, x, o);
        if (x->outside[0]) { size_t k = strlen(res); snprintf(res + k, sizeof res - k, "; %.200s", x->outside); }
        if (nostartmsg[0]) { size_t k = strlen(res); snprintf(res + k, sizeof res - k, "; %.150s", nostartmsg); }
        if (rocmmsg[0]) {   /* (fix round 6, m-1) a short fixed text: the long report line (it names the card) is in the saved report, never cut here */
            size_t k = strlen(res);
            snprintf(res + k, sizeof res - k, gb_rocm_choice() == GB_ROCM_ALLOW ? "; ROCm on RDNA4: used by the user's choice%s" : "; ROCm on RDNA4: not used, user's choice%s",
                     vk_fallback ? " (ran on Vulkan)" : "");
        }
        if (c.load == GPUBURN_LOAD_VRAM && x->s.dev[0].partial) {
            size_t k = strlen(res);
            snprintf(res + k, sizeof res - k, "; only %.0f MiB of the video memory tested (less than 1 GiB free)", x->s.dev[0].fill_mb);
        }
        bench_history_add("gpuburn", params, res);
    }
    if (c.res) {
        c.res->backend = backend;
        c.res->end = rc == 0 ? GBE_NONE : rc == 1 ? GBE_USER : rc == 2 ? GBE_ERRORS : run->end ? run->end : GBE_RUNTIME;
        snprintf(c.res->pci, sizeof c.res->pci, "%s", w[0].info.pci);
        snprintf(c.res->pcis, sizeof c.res->pcis, "%s", x->pcis);
        snprintf(c.res->reason, sizeof c.res->reason, "%s", x->abort_msg);
        c.res->snap = x->s;
    }
    if (rc == -2 && why) snprintf(why, wn, "%s", x->abort_msg[0] ? x->abort_msg : "the run ended early");
    else if (rc >= 0 && nostartmsg[0] && why) snprintf(why, wn, "%s", nostartmsg);   /* the GUI and CLI show it next to the verdict */
    else if (rc >= 0 && c.load == GPUBURN_LOAD_VRAM && x->s.dev[0].partial && why) gb_partial_text(&x->s.dev[0], why, wn);
    if (abandoned) {   /* a worker is still inside the driver: keep what it can touch and keep the GPU claimed */
        gpu_claim_hung();   /* the next GPU test then says what is wrong instead of "GPU Burnin is running" */
        free(x);
        return rc;
    }
    for (i = 0; i < nw; i++) pthread_mutex_destroy(&w[i].mu);
    pthread_mutex_destroy(&run->mu);
    free(w); free(run); free(x);
    gpu_release();
    return rc;
}

#else   /* not Linux */
const char *gpuburn_stage(void) { return ""; }
void gpuburn_cfg_default(gpuburn_cfg *c) { memset(c, 0, sizeof *c); }
int gpuburn_list(int b, gb_info *o, int m, char *why, size_t wn) { (void)b; (void)o; (void)m; if (why) snprintf(why, wn, "Linux only"); return -1; }
int bench_gpuburn(const gpuburn_cfg *c, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    (void)c; (void)o; (void)cancel;
    if (why) snprintf(why, wn, "Linux only");
    return -1;
}
gpu_hw *gpu_hw_open(const char *pci) { (void)pci; return NULL; }
void gpu_hw_read(gpu_hw *h, gpu_sensors *s) { (void)h; (void)s; }
void gpu_hw_close(gpu_hw *h) { (void)h; }
#endif
