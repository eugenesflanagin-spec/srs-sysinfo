/* burner.c - CPU Stress / CPU Burnin engine (see burner.h).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burner.h"
#include "load_gate.h"   /* lg_blocked: not beside a heavy load (4.0) */
#include "bench_gpu.h"   /* gpu_busy(): the CPU burner does not start while a GPU burn-in / benchmark runs */
#include "sec.h"
#include "srs.h"           /* plat_test_path (tests on a made-up "/") */
#include "bench.h"           /* sha256_hex, crypto_have_shani: the SHA-256 load */
#include "bench_compute.h"   /* cp_burn_*: the Matrix multiply load */
#include "live_note.h"      /* 4.0 chain D: srs_live_note() */
#include "cpu_loads.h"       /* cl_sha_pass, cl_sqrt_pass, SHA_BLOCK: the checked SHA-256 and square-root loads */

#include <errno.h>
#include <fcntl.h>
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#define SRS_X86 1
#endif
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <stdint.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int burn_ncpu(void)
{
    long n = sysconf(_SC_NPROCESSORS_CONF);
    return n < 1 ? 1 : n > BURN_MAXCPU ? BURN_MAXCPU : (int)n;
}

/* ======================================================================
 * Whetstone (H.J. Curnow & B.A. Wichmann, 1976; double precision, MWIPS)
 * ====================================================================== */
static volatile double g_sink;

static void pa(double e[5], double t, double t2)
{
    int j;
    for (j = 0; j < 6; j++) {
        e[1] = (e[1] + e[2] + e[3] - e[4]) * t;
        e[2] = (e[1] + e[2] - e[3] + e[4]) * t;
        e[3] = (e[1] - e[2] + e[3] + e[4]) * t;
        e[4] = (-e[1] + e[2] + e[3] + e[4]) / t2;
    }
}

static void p3(double x, double y, double *z, double t, double t2)
{
    double x1 = x, y1 = y;
    x1 = t * (x1 + y1);
    y1 = t * (x1 + y1);
    *z = (x1 + y1) / t2;
}

static void p0(double e[5], int j, int k, int l) { e[j] = e[k]; e[k] = e[l]; e[l] = e[j]; }

double whetstone_mwips(long loop, double *secs)
{
    double t = 0.499975, t1 = 0.50025, t2 = 2.0, x1, x2, x3, x4, x, y, z, e1[5];
    long i, n2 = 12 * loop, n3 = 14 * loop, n4 = 345 * loop, n6 = 210 * loop, n7 = 32 * loop,
         n8 = 899 * loop, n9 = 616 * loop, n11 = 93 * loop;
    volatile int j, k, l;   /* volatile: keep gcc from folding the integer modules away */
    double t0 = now_s(), dt;

    x1 = 1.0; x2 = -1.0; x3 = -1.0; x4 = -1.0;
    for (i = 1; i <= n2; i++) {                       /* module 2: array elements */
        x1 = (x1 + x2 + x3 - x4) * t;
        x2 = (x1 + x2 - x3 + x4) * t;
        x3 = (x1 - x2 + x3 + x4) * t;
        x4 = (-x1 + x2 + x3 + x4) * t;
    }
    e1[1] = 1.0; e1[2] = -1.0; e1[3] = -1.0; e1[4] = -1.0;
    for (i = 1; i <= n3; i++) pa(e1, t, t2);          /* module 3: array as parameter */
    j = 1;
    for (i = 1; i <= n4; i++) {                       /* module 4: conditional jumps */
        j = j == 1 ? 2 : 3;
        j = j > 2 ? 0 : 1;
        j = j < 1 ? 1 : 0;
    }
    j = 1; k = 2; l = 3;
    for (i = 1; i <= n6; i++) {                       /* module 6: integer arithmetic */
        j = j * (k - j) * (l - k);
        k = l * k - (l - j) * k;
        l = (l - k) * (k + j);
        e1[l - 1 >= 1 && l - 1 <= 4 ? l - 1 : 1] = j + k + l;
        e1[k - 1 >= 1 && k - 1 <= 4 ? k - 1 : 1] = j * k * l;
    }
    x = 0.5; y = 0.5;
    for (i = 1; i <= n7; i++) {                       /* module 7: trig functions */
        x = t * atan(t2 * sin(x) * cos(x) / (cos(x + y) + cos(x - y) - 1.0));
        y = t * atan(t2 * sin(y) * cos(y) / (cos(x + y) + cos(x - y) - 1.0));
    }
    x = 1.0; y = 1.0; z = 1.0;
    for (i = 1; i <= n8; i++) p3(x, y, &z, t, t2);    /* module 8: procedure calls */
    j = 1; k = 2; l = 3;
    e1[1] = 1.0; e1[2] = 2.0; e1[3] = 3.0;
    for (i = 1; i <= n9; i++) p0(e1, j, k, l);        /* module 9: array references */
    x = 0.75;
    for (i = 1; i <= n11; i++) x = sqrt(exp(log(x) / t1)); /* module 11: standard functions */
    g_sink = x1 + x2 + x3 + x4 + e1[1] + e1[4] + x + y + z + j + k + l;
    dt = now_s() - t0;
    if (secs) *secs = dt;
    return dt > 0 ? 100.0 * (double)loop / dt / 1000.0 : 0;   /* KIPS = 100*LOOP/t, MWIPS = KIPS/1000 */
}

/* ======================================================================
 * APIC IDs from /proc/cpuinfo, checked against CPUID in the worker
 * ====================================================================== */
static int g_apic[BURN_MAXCPU];

static void load_apic_map(void)
{
    char *txt, *p;
    int cpu = -1;
    memset(g_apic, -1, sizeof g_apic);
    if (rd_all("/proc/cpuinfo", &txt) < 0) return;
    for (p = strtok(txt, "\n"); p; p = strtok(NULL, "\n")) {
        if (!strncmp(p, "processor", 9)) cpu = atoi(strchr(p, ':') ? strchr(p, ':') + 1 : "0");
        else if (!strncmp(p, "apicid", 6) && cpu >= 0 && cpu < BURN_MAXCPU)
            g_apic[cpu] = atoi(strchr(p, ':') ? strchr(p, ':') + 1 : "-1");
    }
    free(txt);
}

static int cpuid_apic(void)
{
#ifdef SRS_X86
    unsigned a, b, c, d;
    if (__get_cpuid_count(0x0B, 0, &a, &b, &c, &d) && b) return (int)d;   /* x2APIC id */
    if (__get_cpuid(1, &a, &b, &c, &d)) return (int)(b >> 24);
#endif
    return -1;   /* non-x86: the sched_getcpu() check still applies */
}

/* ======================================================================
 * workers
 * ====================================================================== */
typedef struct {
    pthread_t tid;
    int idx, cpu, started;
    volatile int run;          /* 1 = busy, 0 = idle (cooling), -1 = exit */
    volatile int oom;          /* the workload could not get its memory */
    burn_thread st;
    double sum;
    pthread_mutex_t mu;
} worker;

const char *const burn_wl_id[BURN_NWL] = { "whetstone", "matmul", "sha256", "sqrt" };
const char *const burn_wl_name[BURN_NWL] = { "Whetstone", "Matrix multiply", "SHA-256", "Square root" };
const char *const burn_wl_unit[BURN_NWL] = { "MWIPS", "GFLOPS", "MB/s", "M/s" };

/* the checked SHA-256 and square-root loads live in cpu_loads.c (shared with the Core Cycler) */
static worker g_w[BURN_MAXCPU];
static int g_nw;
static burn_cfg g_cfg;
static int g_cpus[BURN_MAXCPU], g_ncpus;
static int g_active;   /* read and written only through the __atomic builtins (seq_cst): it pairs with gpu_claim() in the GPU tests */

static int pin(int cpu)
{
    cpu_set_t s;
    CPU_ZERO(&s);
    CPU_SET(cpu, &s);
    return pthread_setaffinity_np(pthread_self(), sizeof s, &s);
}

static void *worker_main(void *arg)
{
    worker *w = arg;
    int swap_i = w->idx, wl = g_cfg.workload;
    void *mm = NULL;
    unsigned char *blk = NULL;
    char want[65] = "";
    long bad_total = 0;
    pin(w->cpu);
    if (wl == BURN_WL_MATMUL && !(mm = cp_burn_new())) w->oom = 1;   /* allocated after pin(): the memory is local to the CPU */
    if (wl == BURN_WL_SHA256) {
        if (!(blk = malloc(SHA_BLOCK))) w->oom = 1;
        else {
            size_t i;
            for (i = 0; i < SHA_BLOCK; i++) blk[i] = (unsigned char)(i * 131 + (i >> 8) * 7 + 0x5A);
            sha256_hex(blk, SHA_BLOCK, want);
        }
    }
    while (w->run != -1) {
        double secs = 0, r;
        long bad = 0;
        int target = w->cpu, here;
        if (w->run == 0 || w->oom) { usleep(100000); continue; }
        if (g_cfg.mode == BURN_SWAP && g_ncpus > 1) {   /* keep moving between enabled CPUs */
            swap_i = (swap_i + 1) % g_ncpus;
            target = g_cpus[swap_i];
            pin(target);
        }
        switch (wl) {
        case BURN_WL_MATMUL: {
            double t0 = now_s(), fl = 0;
            do fl += cp_burn_step(mm, &bad); while (w->run == 1 && (secs = now_s() - t0) < 0.25);
            secs = now_s() - t0;
            r = secs > 0 ? fl / secs / 1e9 : 0;   /* GFLOPS */
            break;
        }
        case BURN_WL_SHA256: r = cl_sha_pass(blk, want, &w->run, &bad, &secs); r = secs > 0 ? r / secs / 1e6 : 0; break;   /* MB/s */
        case BURN_WL_SQRT: r = cl_sqrt_pass(&w->run, &bad, &secs, w->idx * 7919L + w->st.passes); r = secs > 0 ? r / secs / 1e6 : 0; break;
        default: r = whetstone_mwips(2000, &secs);
        }
        bad_total += bad;
        here = sched_getcpu();
        pthread_mutex_lock(&w->mu);
        w->st.errors = bad_total;
        w->st.cur_cpu = here;
        w->st.passes++;
        w->st.mwips_last = r;
        w->sum += r;
        w->st.mwips_avg = w->sum / (double)w->st.passes;
        if (w->st.passes == 1 || r < w->st.mwips_min) w->st.mwips_min = r;
        if (r > w->st.mwips_max) w->st.mwips_max = r;
        {   /* affinity check: still on the pinned CPU, and CPUID APIC matches that CPU */
            int apic = cpuid_apic(), ok = here == target && (g_apic[target] < 0 || apic < 0 ||
                       apic == g_apic[target] || (apic & 0xFF) == g_apic[target]);
            w->st.apic_ok = ok;
            if (!ok) w->st.apic_errors++;
        }
        pthread_mutex_unlock(&w->mu);
    }
    cp_burn_free(mm);
    free(blk);
    return NULL;
}

/* ======================================================================
 * side loads: memory, sync and disk write (after s-tui's stress options, written for SRS). They are
 * not pinned, follow the burn / cool phases like the CPU workers and check the run flag at least
 * every few milliseconds, so Stop and the temperature cutoff end them quickly (a disk or sync worker first
 * finishes the write or flush it is in).
 * ====================================================================== */
enum { AUX_MEM, AUX_SYNC, AUX_DISK };
#define BURN_MAXAUX 64
typedef struct {
    pthread_t tid;
    int kind, idx, started;
    volatile int run;
    volatile int bad;          /* could not start (no memory / cannot write the file) */
    long passes, errors;
    double gb;
    pthread_mutex_t mu;
} auxw;
static auxw g_aux[BURN_MAXAUX];
static int g_naux;
static char g_disk_dir[256];   /* the folder of the last run that started (side_check fills it only when the run can start) */
static double g_side_t;        /* seconds the side loads have been running (burn phases only) */

static inline uint64_t mix64(uint64_t x)   /* a different-looking value for every word and pass */
{
    x ^= x >> 33; x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ULL;
    return x ^ (x >> 33);
}

static void *mem_main(void *arg)
{
    auxw *a = arg;
    const size_t n = ((size_t)g_cfg.mem_mb << 20) / 8, chunk = ((size_t)1 << 20) / 8;   /* 1 MB at a time */
    uint64_t *p = malloc(n * 8), pass = 0;
    if (!p) { a->bad = 1; return NULL; }
    while (a->run != -1) {
        uint64_t key = mix64((uint64_t)a->idx * 0x9E3779B97F4A7C15ULL + pass++);
        size_t i = 0, e;
        long wrong = 0;
        if (a->run == 0) { usleep(100000); continue; }
        while (i < n && a->run == 1) {
            for (e = i + chunk < n ? i + chunk : n; i < e; i++) p[i] = mix64(i ^ key);
        }
        if (i < n) continue;   /* stopped or cooling halfway: the next pass writes everything again (never check a half-written block) */
        i = 0;
        while (i < n && a->run == 1) {
            for (e = i + chunk < n ? i + chunk : n; i < e; i++) if (p[i] != mix64(i ^ key)) wrong++;
        }
        pthread_mutex_lock(&a->mu);
        a->errors += wrong;
        if (i >= n) { a->passes++; a->gb += 2.0 * (double)g_cfg.mem_mb / 1024.0; }
        pthread_mutex_unlock(&a->mu);
    }
    free(p);
    return NULL;
}

/* a file with no name in the folder (O_TMPFILE), or one deleted right after it is made: nothing is
   left behind, even when SRS is killed */
static int nameless_file(void)
{
    char t[300];
    int fd = open(g_disk_dir, O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
    if (fd >= 0) return fd;
    snprintf(t, sizeof t, "%s/srs-burn-XXXXXX", g_disk_dir);
    if ((fd = mkostemp(t, O_CLOEXEC)) >= 0) unlink(t);   /* not inherited by the GPU part's process */
    return fd;
}

static void fill_random(unsigned char *b, size_t n, uint64_t seed)   /* data the file system cannot compress */
{
    size_t i;
    for (i = 0; i + 8 <= n; i += 8) { uint64_t v = mix64(seed + i); memcpy(b + i, &v, 8); }
}

static void *io_main(void *arg)
{
    auxw *a = arg;
    const size_t blk = a->kind == AUX_DISK ? (size_t)1 << 20 : 65536;
    unsigned char *b = malloc(blk);
    int fd = nameless_file();
    long done = 0;
    if (!b || fd < 0) { a->bad = 1; free(b); if (fd >= 0) close(fd); return NULL; }
    fill_random(b, blk, (uint64_t)a->idx * 0x9E3779B97F4A7C15ULL + 1);
    while (a->run != -1) {
        if (a->run == 0) { usleep(100000); continue; }
        if (a->kind == AUX_SYNC) {   /* rewrite 64 KB and flush it to the disk */
            b[(size_t)(done % 8191)] ^= 1;
            if (pwrite(fd, b, blk, 0) != (ssize_t)blk || fdatasync(fd)) { a->bad = 2; break; }
            done++;
            pthread_mutex_lock(&a->mu);
            a->passes++;
            pthread_mutex_unlock(&a->mu);
        } else {                     /* 1 MB at a time, flushed every 16 MB, then from the start again */
            off_t off = (off_t)(done % g_cfg.disk_mb) << 20;
            memcpy(b, &done, sizeof done);   /* every MB differs from the last pass's */
            if (pwrite(fd, b, blk, off) != (ssize_t)blk) { a->bad = 2; break; }
            done++;
            if (done % 16 == 0 || done % g_cfg.disk_mb == 0) if (fdatasync(fd)) { a->bad = 2; break; }   /* short flushes: Stop waits less on slow drives */
            pthread_mutex_lock(&a->mu);
            a->gb += 1.0 / 1024.0;
            if (done % g_cfg.disk_mb == 0) a->passes++;
            pthread_mutex_unlock(&a->mu);
        }
    }
    close(fd);   /* the file goes with it */
    free(b);
    return NULL;
}

/* "" = fine, otherwise why the side loads cannot run (not enough memory / disk space, bad folder) */
static void side_check(const burn_cfg *c, char *why, size_t n)
{
    why[0] = 0;
    if (c->mem_workers > 0) {
        char *txt = NULL, *m;
        double avail = 0, want = (double)c->mem_workers * c->mem_mb;
        if (rd_all("/proc/meminfo", &txt) >= 0 && (m = strstr(txt, "MemAvailable:"))) avail = atof(m + 13) / 1024.0;
        free(txt);
        if (c->mem_mb < 1 || c->mem_mb > BURN_MEM_MB_MAX || (sizeof(size_t) < 8 && c->mem_mb > 2047)) {
            snprintf(why, n, "memory size must be 1..%d MB per worker", sizeof(size_t) < 8 ? 2047 : BURN_MEM_MB_MAX);
            return;
        }
        if (avail > 0 && want > avail * 0.75) {
            snprintf(why, n, "the memory load needs %.0f MB, but only %.0f MB is free - keep it under %.0f MB (75 %%)", want, avail, avail * 0.75);
            return;
        }
    }
    if (c->sync_workers > 0 || c->disk_workers > 0) {
        const char *h = getenv("HOME");
        struct statvfs v;
        char dir[sizeof g_disk_dir];
        if (c->disk_dir && *c->disk_dir) {
            if (strlen(c->disk_dir) >= sizeof dir) { snprintf(why, n, "the folder name is too long (at most %d characters)", (int)sizeof dir - 1); return; }
            snprintf(dir, sizeof dir, "%s", c->disk_dir);
        } else if (h && *h && strlen(h) + 12 < sizeof dir) {
            snprintf(dir, sizeof dir, "%s/.cache", h); mkdir(dir, 0755);
            snprintf(dir, sizeof dir, "%s/.cache/srs", h); mkdir(dir, 0755);
        } else { snprintf(why, n, "no folder for the disk files (HOME is not set)"); return; }
        if (statvfs(dir, &v)) { snprintf(why, n, "%s - cannot use the folder %s", strerror(errno), dir); return; }
        if (c->disk_workers > 0) {
            double free_mb = (double)v.f_bavail * (double)v.f_frsize / 1048576.0, want = (double)c->disk_workers * c->disk_mb;
            if (c->disk_mb < 1 || c->disk_mb > BURN_DISK_MB_MAX || (sizeof(off_t) < 8 && c->disk_mb > 2047)) {
                snprintf(why, n, "disk file size must be 1..%d MB per worker", sizeof(off_t) < 8 ? 2047 : BURN_DISK_MB_MAX);
                return;
            }
            if (want + 1024 > free_mb) { snprintf(why, n, "the disk load needs %.0f MB plus 1 GB to spare, only %.0f MB is free in %s", want, free_mb, dir); return; }
        }
        snprintf(g_disk_dir, sizeof g_disk_dir, "%s", dir);   /* only now: a refused start leaves the last run's folder alone */
    }
}

static int side_start(void)   /* the number of side workers asked for that could not start */
{
    int k, i, missing = 0;
    const int count[3] = { g_cfg.mem_workers, g_cfg.sync_workers, g_cfg.disk_workers };
    g_naux = 0;
    g_side_t = 0;
    for (k = 0; k < 3; k++)
        for (i = 0; i < count[k]; i++) {
            if (g_naux >= BURN_MAXAUX) { missing += count[k] - i; break; }   /* more than the table holds: counted, never silent */
            auxw *a = &g_aux[g_naux];
            memset(a, 0, sizeof *a);
            pthread_mutex_init(&a->mu, NULL);
            a->kind = k;
            a->idx = g_naux;
            a->run = 1;
            if (pthread_create(&a->tid, NULL, k == AUX_MEM ? mem_main : io_main, a)) { missing += count[k] - i; break; }
            a->started = 1;
            g_naux++;
        }
    return missing;
}

/* ======================================================================
 * sensor sampling (read-only sysfs/proc)
 * ====================================================================== */
typedef struct { unsigned long long user, sys, idle, total; } cpustat;
static cpustat g_prev[BURN_MAXCPU + 1];
static int g_have_prev;

static int read_stat(cpustat *out, int max)
{
    char *txt, *p;
    int n = 0;
    if (rd_all("/proc/stat", &txt) < 0) return 0;
    for (p = strtok(txt, "\n"); p && n < max; p = strtok(NULL, "\n")) {
        unsigned long long u, ni, s, id, io, irq, sirq, st;
        int idx;
        if (strncmp(p, "cpu", 3)) break;
        idx = p[3] == ' ' ? 0 : atoi(p + 3) + 1;   /* "cpu" total line, then "cpuN" */
        if (sscanf(strchr(p, ' '), " %llu %llu %llu %llu %llu %llu %llu %llu", &u, &ni, &s, &id, &io, &irq, &sirq, &st) < 4) continue;
        if (idx < max) {
            out[idx].user = u + ni;
            out[idx].sys = s + irq + sirq;
            out[idx].idle = id + io;
            out[idx].total = u + ni + s + id + io + irq + sirq + st;
            if (idx + 1 > n) n = idx + 1;
        }
    }
    free(txt);
    return n;
}

/* SRSDEF.ini [SRSDEF] "SIO Sensors=nct6799:AUXTIN1,..." re-enables inputs that are really wired */
static int sio_allowed(const char *chip, const char *label)
{
    static char list[512];
    static int loaded;
    char want[160];
    if (!loaded) {
        char *ini = NULL, *p;
        const char *cfg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
        char path[1024];
        loaded = 1;
        if (cfg) snprintf(path, sizeof path, "%s/srs/SRSDEF.ini", cfg);
        else snprintf(path, sizeof path, "%s/.config/srs/SRSDEF.ini", home ? home : "");
        if (rd_all(path, &ini) >= 0 && (p = strstr(ini, "SIO Sensors="))) {
            size_t l = strcspn(p + 12, "\r\n");
            snprintf(list, sizeof list, ",%.*s,", (int)l, p + 12);
        }
        free(ini);
    }
    snprintf(want, sizeof want, ",%s:%s,", chip, label);
    return *list && strstr(list, want) != NULL;
}

/* the hottest input of the CPU's own chips (cpu_c, its name in cpu_nm) and of the board's Super-I/O / EC chips (sio_c, sio_nm),
   -1000 = none: one walk of /sys/class/hwmon for both. Nothing is kept between calls */
static void hottest_hwmon(const char *const *names, double *cpu_c, char *cpu_nm, size_t cpu_sz, double *sio_c, char *sio_nm, size_t sio_sz)
{
    char **hw;
    int n = dir_list("/sys/class/hwmon", &hw), i;
    *cpu_c = *sio_c = -1000;
    for (i = 0; i < n; i++) {
        char nm[64], path[512], **f;
        int nf, j, k, match = 0;
        double *best;
        snprintf(path, sizeof path, "/sys/class/hwmon/%s/name", hw[i]);
        if (!rd_str(path, nm, sizeof nm)) continue;
        for (k = 0; names[k]; k++) if (!strncmp(nm, names[k], strlen(names[k]))) match = 1;
        best = match ? cpu_c : sio_c;
        if (!match) {   /* "SIO sensor" = Super-I/O / board EC chips only */
            static const char *const sio[] = { "nct", "it87", "it86", "it88", "w83", "f71", "f81", "sch5", "dme1737",
                                               "asus", "asusec", "gigabyte_wmi", "dell_smm", "thinkpad", "lm78", NULL };
            int ok = 0, q;
            for (q = 0; sio[q]; q++) if (!strncmp(nm, sio[q], strlen(sio[q]))) ok = 1;
            if (!ok) continue;
        }
        snprintf(path, sizeof path, "/sys/class/hwmon/%s", hw[i]);
        nf = dir_list(path, &f);
        for (j = 0; j < nf; j++) {
            long v;
            char p2[600];
            if (strncmp(f[j], "temp", 4) || !strstr(f[j], "_input")) continue;
            snprintf(p2, sizeof p2, "/sys/class/hwmon/%s/%s", hw[i], f[j]);
            if (rd_long(p2, &v) && v > 5000 && v < 110000 && v / 1000.0 > *best) {   /* the label only of an input that can win */
                char lab[64] = "", lp[600];
                snprintf(lp, sizeof lp, "/sys/class/hwmon/%s/%.*slabel", hw[i], (int)(strstr(f[j], "_input") - f[j] + 1), f[j]);
                rd_str(lp, lab, sizeof lab);
                /* Super-I/O chips expose floating thermistor inputs (AUXTINn read 80+ C when unconnected on ASUS
                   boards), CPU copies (PECI/TSI) and dead PCH channels: only real board sensors count */
                if (!match && (!strncmp(lab, "AUXTIN", 6) || !strncmp(lab, "PECI", 4) || !strncmp(lab, "TSI", 3) ||
                               !strncmp(lab, "PCH", 3)) && !sio_allowed(nm, lab))
                    continue;
                *best = v / 1000.0;
                snprintf(match ? cpu_nm : sio_nm, match ? cpu_sz : sio_sz, "%s %s", nm, *lab ? lab : f[j]);
            }
        }
        dir_free(f, nf);
    }
    dir_free(hw, n);
}

static void gpu_sample(burn_sample *s)
{
    char **c;
    int n = dir_list("/sys/class/drm", &c), i;
    s->gpu_temp = s->gpu_load = s->gpu_mhz = 0;
    for (i = 0; i < n; i++) {
        char p[512], buf[4096], **h;
        long v;
        int nh, j;
        if (strncmp(c[i], "card", 4) || strchr(c[i], '-')) continue;
        {   /* (3.0 phase 10 triple check) a card the kernel powered down is not read: reading it would wake it */
            char rs[32] = "";
            int fd;
            ssize_t r;
            snprintf(p, sizeof p, "/sys/class/drm/%s/device/power/runtime_status", c[i]);
            char tp[1200];
            if ((fd = open(plat_test_path(p, tp, sizeof tp), O_RDONLY | O_CLOEXEC | O_NONBLOCK)) >= 0) {
                r = read(fd, rs, sizeof rs - 1);
                close(fd);
                rs[r > 0 ? r : 0] = 0;
                if (strncmp(rs, "active", 6) && strncmp(rs, "unsupported", 11)) continue;
            }
        }
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/gpu_busy_percent", c[i]);
        if (!rd_long(p, &v)) continue;
        s->gpu_load = (double)v;
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/pp_dpm_sclk", c[i]);
        {
            char *txt, *line;
            if (rd_all(p, &txt) >= 0) {
                for (line = strtok(txt, "\n"); line; line = strtok(NULL, "\n"))
                    if (strchr(line, '*')) { char *m = strchr(line, ':'); if (m) s->gpu_mhz = atof(m + 1); }
                free(txt);
            }
        }
        snprintf(p, sizeof p, "/sys/class/drm/%s/device/hwmon", c[i]);
        nh = dir_list(p, &h);
        for (j = 0; j < nh; j++) {
            snprintf(buf, sizeof buf, "/sys/class/drm/%s/device/hwmon/%s/temp2_input", c[i], h[j]);   /* junction */
            if (!rd_long(buf, &v)) {
                snprintf(buf, sizeof buf, "/sys/class/drm/%s/device/hwmon/%s/temp1_input", c[i], h[j]);
                if (!rd_long(buf, &v)) continue;
            }
            s->gpu_temp = v / 1000.0;
        }
        dir_free(h, nh);
        break;
    }
    dir_free(c, n);
}

void burn_sample_now(burn_sample *s)
{
    static const char *const cpu_names[] = { "k10temp", "coretemp", "zenpower", NULL };
    cpustat cur[BURN_MAXCPU + 1];
    int n = read_stat(cur, BURN_MAXCPU + 1), i, nc = burn_ncpu();   /* asked once: each call reads /sys/devices/system/cpu/possible */
    double mhz = 0;
    memset(s, 0, sizeof *s);
    if (g_have_prev && n) {
        unsigned long long dt = cur[0].total - g_prev[0].total, di = cur[0].idle - g_prev[0].idle;
        s->cpu_load = dt ? 100.0 * (double)(dt - di) / (double)dt : 0;
    }
    for (i = 0; i < nc; i++) {
        long v;
        char p[256];
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);
        if (rd_long(p, &v) && v / 1000.0 > mhz) mhz = v / 1000.0;
    }
    s->cpu_mhz = mhz;
    hottest_hwmon(cpu_names, &s->cpu_temp, s->cpu_temp_name, sizeof s->cpu_temp_name, &s->sio_temp, s->sio_name, sizeof s->sio_name);
    if (s->cpu_temp < -999) s->cpu_temp = 0;
    if (s->sio_temp < -999) s->sio_temp = 0;
    gpu_sample(s);
    if (n) { memcpy(g_prev, cur, sizeof(cpustat) * (size_t)n); g_have_prev = 1; }
}

/* ======================================================================
 * run control
 * ====================================================================== */
static double g_t0, g_phase_t0, g_last_tick;
static int g_state = BURN_IDLE, g_cycle, g_nsamp;
static burn_sample g_sum, g_max, g_roll;
static char g_status[400] = "Idle";
static char g_saved[1100];   /* where this run's summary was saved ("" = not yet) */
static pid_t g_gpu_pid;
static double g_gpu_t0, g_gpu_stop_t;   /* g_gpu_stop_t: when Stop asked the GPU part to end (0 = not stopping) */
static char g_gpu_msg[300], g_gpu_log[600];
static int g_gpu_bad, g_gpu_killed, g_gpu_cooling;
static int g_gpu_want;   /* a burn phase began while the last GPU run was still ending: start it once that one is reaped */
static int g_gpu_exit = -1;   /* the built-in GPU Burnin's last exit code (GPUB_EXIT_*), -1 = none yet */

/* the GPU part's own output goes to ~/.cache/srs/gpu-load.log so errors are not lost */
static void gpu_log_path(void)
{
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    char dir[560];
    if (x && *x) snprintf(dir, sizeof dir, "%s", x);
    else snprintf(dir, sizeof dir, "%s/.cache", h && *h ? h : "/tmp");
    mkdir(dir, 0755);
    strncat(dir, "/srs", sizeof dir - strlen(dir) - 1);
    mkdir(dir, 0755);
    snprintf(g_gpu_log, sizeof g_gpu_log, "%s/gpu-load.log", dir);
}

static const char *gpu_name(void) { return g_cfg.gpu_label && *g_cfg.gpu_label ? g_cfg.gpu_label : "GPU load command"; }
static int gpu_configured(void) { return g_cfg.gpu_argv ? g_cfg.gpu_argv[0] != NULL : g_cfg.gpu_cmd && *g_cfg.gpu_cmd; }

/* reap the GPU part if it ended and say why. Never blocks: a GPU program stuck in a driver call must not
   freeze the window. A part asked to stop gets SIGKILL when it has not ended after a grace time. */
static void gpu_check(void)
{
    int ws;
    pid_t r;
    if (!g_gpu_pid) return;
    r = waitpid(g_gpu_pid, &ws, WNOHANG);
    if (r != g_gpu_pid) {
        if (g_gpu_stop_t > 0 && !g_gpu_killed && now_s() - g_gpu_stop_t > (g_cfg.gpu_argv ? 20 : 5)) {
            kill(-g_gpu_pid, SIGKILL);
            g_gpu_killed = 1;
            snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s did not end after Stop and was killed  - see %s", gpu_name(), g_gpu_log);
            g_gpu_bad = 1;
        }
        return;
    }
    __atomic_store_n(&g_gpu_pid, 0, __ATOMIC_SEQ_CST);   /* read from other threads by burn_gpu_pid_set */
    if (g_gpu_stop_t > 0 && !g_gpu_killed) {   /* asked to stop: that is the expected end */
        g_gpu_stop_t = 0;
        if (g_cfg.gpu_argv && WIFEXITED(ws)) g_gpu_exit = WEXITSTATUS(ws);
        if (g_cfg.gpu_argv && g_gpu_exit == GPUB_EXIT_FAIL) {
            g_gpu_bad = 1;
            snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s: FAIL - compute errors found (see the GPU result below)", gpu_name());
        } else if (g_gpu_cooling)
            snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s paused for the cool phase; it starts again with the next burn phase", gpu_name());
        else snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s stopped with the CPU load", gpu_name());
        return;
    }
    g_gpu_stop_t = 0;
    if (g_gpu_killed) return;   /* the message was set when it was killed */
    if (WIFEXITED(ws)) {
        int rc = WEXITSTATUS(ws);
        double secs = now_s() - g_gpu_t0;
        if (g_cfg.gpu_argv) {   /* the built-in GPU Burnin: its exit code says how the run ended */
            g_gpu_exit = rc;
            g_gpu_bad = rc != GPUB_EXIT_PASS && rc != GPUB_EXIT_STOPPED;
            switch (rc) {
            case GPUB_EXIT_PASS: snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s finished after %.0f s: PASS - no compute errors", gpu_name(), secs); break;
            case GPUB_EXIT_STOPPED: snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s stopped after %.0f s - no compute errors so far", gpu_name(), secs); break;
            case GPUB_EXIT_FAIL: snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s: FAIL - compute errors found (see the GPU result below)", gpu_name()); break;
            case GPUB_EXIT_NOTSTARTED: snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s could not start (the reason is below)", gpu_name()); break;
            case GPUB_EXIT_EARLY: snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s ended early by a safety rule after %.0f s (the reason is below)", gpu_name(), secs); break;
            default: snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s ended with exit code %d after %.0f s  - see %s", gpu_name(), rc, secs, g_gpu_log);
            }
            return;
        }
        g_gpu_bad = rc != 0;
        if (rc == 127) snprintf(g_gpu_msg, sizeof g_gpu_msg, "GPU load command not found (exit 127): %s  - see %s", g_cfg.gpu_cmd, g_gpu_log);
        else if (rc == 126) snprintf(g_gpu_msg, sizeof g_gpu_msg, "GPU load command is not executable (exit 126): %s  - see %s", g_cfg.gpu_cmd, g_gpu_log);
        else if (rc) snprintf(g_gpu_msg, sizeof g_gpu_msg, "GPU load command failed (exit %d) after %.0f s  - see %s", rc, secs, g_gpu_log);
        else snprintf(g_gpu_msg, sizeof g_gpu_msg, "GPU load command finished (exit 0) after %.0f s; the CPU run continues", secs);
    } else if (WIFSIGNALED(ws)) {
        g_gpu_bad = 1;
        snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s was killed by signal %d  - see %s", gpu_name(), WTERMSIG(ws), g_gpu_log);
    }
}

int burn_active(void) { return __atomic_load_n(&g_active, __ATOMIC_SEQ_CST); }
int burn_gpu_running(void) { gpu_check(); return g_gpu_pid != 0; }
/* any thread: is a GPU part process still there? Reads only (no reaping; burn_tick on the main thread reaps it) */
int burn_gpu_pid_set(void) { return __atomic_load_n(&g_gpu_pid, __ATOMIC_SEQ_CST) != 0; }

void burn_cfg_default(burn_cfg *c)
{
    int i;
    memset(c, 0, sizeof *c);
    c->ncpu = burn_ncpu();
    for (i = 0; i < c->ncpu; i++) c->enabled[i] = 1;
    c->mode = BURN_SAME;
    c->burn_s = 15 * 60;
    c->cool_s = 60;
    c->cycles = 1;
    c->temp_limit_c = 90;
    c->cap_s = 750.0 * 3600;
    c->gpu_follow = 1;
}

static void set_run(int v)
{
    int i;
    for (i = 0; i < g_nw; i++) g_w[i].run = v;
    for (i = 0; i < g_naux; i++) g_aux[i].run = v;
}

/* start (on) or stop the GPU part: the custom command through /bin/sh, the built-in GPU Burnin run directly.
   It gets its own process group, so Stop reaches everything it started, and it ends when SRS ends. */
static void gpu_load(int on)
{
    if (on && gpu_configured() && g_gpu_pid) { g_gpu_want = 1; return; }   /* retried by burn_tick */
    if (!on) g_gpu_want = 0;
    if (on && gpu_configured() && !g_gpu_pid) {
        pid_t p, parent = getpid();
        gpu_log_path();
        p = fork();
        if (p == 0) {
            int fd = open(g_gpu_log, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
            setpgid(0, 0);
            prctl(PR_SET_PDEATHSIG, SIGTERM);   /* SRS closed or crashed: the GPU load ends too */
            if (getppid() != parent) _exit(GPUB_EXIT_STOPPED);
            if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); }
            if (g_cfg.gpu_argv) execv(g_cfg.gpu_argv[0], (char *const *)g_cfg.gpu_argv);
            else execl("/bin/sh", "sh", "-c", g_cfg.gpu_cmd, (char *)NULL);
            _exit(127);
        }
        if (p > 0) {
            __atomic_store_n(&g_gpu_pid, p, __ATOMIC_SEQ_CST);
            g_gpu_t0 = now_s();
            g_gpu_bad = g_gpu_killed = g_gpu_cooling = 0;
            g_gpu_stop_t = 0;
            if (g_cfg.gpu_argv) snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s running (pid %d)", gpu_name(), (int)p);
            else snprintf(g_gpu_msg, sizeof g_gpu_msg, "GPU load command running (pid %d): %s", (int)p, g_cfg.gpu_cmd);
        } else {
            g_gpu_bad = 1;
            snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s could not be started: %s", gpu_name(), strerror(errno));
        }
    } else if (!on && g_gpu_pid) {
        gpu_check();   /* it may already have ended by itself */
        if (g_gpu_pid && g_gpu_stop_t <= 0) {
            /* the built-in one ends its run cleanly on SIGTERM (result file and history line); gpu_check
               reaps it later and kills it if it hangs */
            kill(-g_gpu_pid, SIGTERM);
            g_gpu_stop_t = now_s();
            g_gpu_cooling = g_state == BURN_COOLING;
            snprintf(g_gpu_msg, sizeof g_gpu_msg, "%s stopping...", gpu_name());
            gpu_check();
        }
    }
}

static void finish(int state, const char *why);

static int side_configured(const burn_cfg *c) { return c->mem_workers > 0 || c->sync_workers > 0 || c->disk_workers > 0; }

/* 4.0 chain D: the run's live-CPU-settings samples. The service answer takes a round trip, so it is asked on a short-lived helper thread (one at a time),
   never on the window's thread: at the start, every 10 s while it runs, and when it ends. burn_tick copies the first and the last answer into the status */
static pthread_mutex_t g_live_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_live_first[600], g_live_last[600];
static int g_live_have, g_live_gen, g_live_busy;
static double g_live_at;
static void *live_thr(void *a)
{
    char t[600];
    int gen = (int)(long)a;
    snprintf(t, sizeof t, "%s", srs_live_note());
    pthread_mutex_lock(&g_live_mu);
    if (gen == g_live_gen) {
        if (!g_live_have) { snprintf(g_live_first, sizeof g_live_first, "%s", t); g_live_have = 1; }
        snprintf(g_live_last, sizeof g_live_last, "%s", t);
    }
    g_live_busy = 0;
    pthread_mutex_unlock(&g_live_mu);
    return NULL;
}
static void live_ask(double t)
{
    pthread_t th;
    int gen;
    pthread_mutex_lock(&g_live_mu);
    if (g_live_busy) { pthread_mutex_unlock(&g_live_mu); return; }
    g_live_busy = 1;
    gen = g_live_gen;
    g_live_at = t;
    pthread_mutex_unlock(&g_live_mu);
    if (pthread_create(&th, NULL, live_thr, (void *)(long)gen) == 0) pthread_detach(th);
    else { pthread_mutex_lock(&g_live_mu); g_live_busy = 0; pthread_mutex_unlock(&g_live_mu); }
}

int burn_start(const burn_cfg *c)
{
    int i;
    if (burn_active()) return -1;
    if (gpu_busy()) {   /* not while a GPU burn-in / benchmark runs: both together are too much heat and power */
        char t[120];
        gpu_claim_text(gpu_claim_holder(), t, sizeof t);
        snprintf(g_status, sizeof g_status, "[CPU Burnin] not started: %s", t);
        return -1;
    }
    {   /* 4.0: not while a heavy load runs (Core Cycler, CO search, Memory Test, CPU check, Burner search) in any SRS process */
        char t[300];
        if (lg_blocked(LG_STRESS, t, sizeof t)) { snprintf(g_status, sizeof g_status, "[CPU Burnin] not started: %s", t); return -1; }
    }
    gpu_check();
    if (g_gpu_pid) {   /* the GPU part of the last run has not ended yet (it gets killed after a grace time) */
        snprintf(g_status, sizeof g_status, "Not started: the GPU part of the last run is still stopping - try again in a few seconds");
        return -1;
    }
    {
        char why[400];
        side_check(c, why, sizeof why);
        if (why[0]) { snprintf(g_status, sizeof g_status, "[CPU Burnin] not started: %s", why); return -1; }
    }
    g_cfg = *c;
    if (g_cfg.workload < 0 || g_cfg.workload >= BURN_NWL) g_cfg.workload = BURN_WL_WHETSTONE;
    if (g_cfg.cycles < 1) g_cfg.cycles = 1;
    load_apic_map();
    g_ncpus = 0;
    for (i = 0; i < c->ncpu && i < BURN_MAXCPU; i++)
        if (c->enabled[i]) g_cpus[g_ncpus++] = i;
    if (!g_ncpus && !gpu_configured() && !side_configured(c)) return -1;   /* no CPU is fine when the GPU part or a side load runs on its own */
    g_gpu_exit = -1;
    g_naux = 0;      /* 2.7: no stale side threads from the last run for finish() to join */
    g_side_t = 0;
    g_nw = g_ncpus;
    for (i = 0; i < g_nw; i++) {
        memset(&g_w[i], 0, sizeof g_w[i]);
        pthread_mutex_init(&g_w[i].mu, NULL);
        g_w[i].idx = i;
        g_w[i].cpu = g_cpus[i];
        g_w[i].st.cpu = g_cpus[i];
        g_w[i].st.busy = 1;
        g_w[i].run = 1;
        if (pthread_create(&g_w[i].tid, NULL, worker_main, &g_w[i])) { g_nw = i; break; }
        g_w[i].started = 1;
    }
    memset(&g_sum, 0, sizeof g_sum);
    memset(&g_max, 0, sizeof g_max);
    memset(&g_roll, 0, sizeof g_roll);
    g_nsamp = 0;
    g_saved[0] = 0;
    g_cycle = 1;
    g_gpu_msg[0] = 0;
    g_gpu_bad = 0;
    g_t0 = g_phase_t0 = g_last_tick = now_s();
    g_state = BURN_RUNNING;
    pthread_mutex_lock(&g_live_mu);   /* 4.0 chain D: a new run, a new note */
    g_live_gen++; g_live_have = 0; g_live_first[0] = g_live_last[0] = 0;
    pthread_mutex_unlock(&g_live_mu);
    live_ask(g_t0);
    __atomic_store_n(&g_active, 1, __ATOMIC_SEQ_CST);
    if (gpu_busy()) {   /* a GPU test took the GPU at the same moment (it checks burn_active() after its claim): it wins */
        finish(BURN_IDLE, "[CPU Burnin] not started: a GPU test is running");
        return -1;
    }
    if (side_start()) {   /* 2.7: never report a run whose side loads did not all start */
        finish(BURN_FAIL, "Not run - the memory / sync / disk loads could not all be started (out of threads or memory)");
        return -1;
    }
    gpu_load(1);
    if (!g_nw) snprintf(g_status, sizeof g_status, "[Stress & Burnin] %s - no CPU load", g_naux ? "side loads" : "GPU only");
    else snprintf(g_status, sizeof g_status, "[CPU Burnin] %s on %d worker thread%s", burn_wl_name[g_cfg.workload], g_nw, g_nw == 1 ? "" : "s");
    return 0;
}

static void finish(int state, const char *why)
{
    int i;
    set_run(-1);
    gpu_load(0);
    if (g_cfg.gpu_argv) {   /* give the built-in GPU Burnin up to 3 s to end cleanly, so its verdict counts in this run's result */
        for (i = 0; i < 60 && g_gpu_pid; i++) { usleep(50000); gpu_check(); }
        if (g_gpu_exit == GPUB_EXIT_FAIL && state != BURN_FAIL) { state = BURN_FAIL; why = "Fail - GPU Burnin found compute errors"; }
    }
    for (i = 0; i < g_nw; i++) if (g_w[i].started) { pthread_join(g_w[i].tid, NULL); g_w[i].started = 0; }
    for (i = 0; i < g_naux; i++) if (g_aux[i].started) { pthread_join(g_aux[i].tid, NULL); g_aux[i].started = 0; }
    g_state = state;
    __atomic_store_n(&g_active, 0, __ATOMIC_SEQ_CST);
    live_ask(now_s());   /* 4.0 chain D: the end's sample (the helper thread; the summary of this tick uses the last one in) */
    snprintf(g_status, sizeof g_status, "%s", why);
}

void burn_stop(void)
{
    if (burn_active()) finish(BURN_STOPPED, "Stopped by user");
}

#define ROLL(a, b) ((a) = (g_nsamp <= 1 ? (b) : (a) * 0.9 + (b) * 0.1))
#define MAXV(a, b) do { if ((b) > (a)) (a) = (b); } while (0)

void burn_tick(burn_status *st)
{
    double t = now_s();
    burn_sample s;
    int i, apic_bad = 0, oom = 0, calc_cpu = -1, side_bad = 0;
    long calc_bad = 0, mem_bad = 0;
    burn_sample_now(&s);
    memset(st, 0, sizeof *st);
    gpu_check();
    if (burn_active()) {
        if (!g_live_have || t - g_live_at >= 10.0) live_ask(t);   /* 4.0 chain D: every 10 s, on a helper thread */
        g_nsamp++;
        g_sum.cpu_load += s.cpu_load; g_sum.cpu_mhz += s.cpu_mhz; g_sum.cpu_temp += s.cpu_temp;
        g_sum.sio_temp += s.sio_temp; g_sum.gpu_temp += s.gpu_temp; g_sum.gpu_load += s.gpu_load; g_sum.gpu_mhz += s.gpu_mhz;
        ROLL(g_roll.cpu_load, s.cpu_load); ROLL(g_roll.cpu_temp, s.cpu_temp); ROLL(g_roll.sio_temp, s.sio_temp);
        ROLL(g_roll.gpu_temp, s.gpu_temp); ROLL(g_roll.gpu_load, s.gpu_load); ROLL(g_roll.cpu_mhz, s.cpu_mhz);
        ROLL(g_roll.gpu_mhz, s.gpu_mhz);
        MAXV(g_max.cpu_load, s.cpu_load); MAXV(g_max.cpu_mhz, s.cpu_mhz); MAXV(g_max.cpu_temp, s.cpu_temp);
        MAXV(g_max.sio_temp, s.sio_temp); MAXV(g_max.gpu_temp, s.gpu_temp); MAXV(g_max.gpu_load, s.gpu_load);
        MAXV(g_max.gpu_mhz, s.gpu_mhz);
        for (i = 0; i < g_nw; i++) {
            apic_bad += g_w[i].st.apic_errors;
            oom |= g_w[i].oom;
            pthread_mutex_lock(&g_w[i].mu);
            if (g_w[i].st.errors && calc_cpu < 0) calc_cpu = g_w[i].st.cur_cpu;
            calc_bad += g_w[i].st.errors;
            pthread_mutex_unlock(&g_w[i].mu);
        }
        for (i = 0; i < g_naux; i++) {
            pthread_mutex_lock(&g_aux[i].mu);
            mem_bad += g_aux[i].errors;
            pthread_mutex_unlock(&g_aux[i].mu);
            if (g_aux[i].bad) side_bad = g_aux[i].kind + 1;
        }
        if (g_state == BURN_RUNNING && g_naux) g_side_t += t - g_last_tick;
        /* safety first */
        if (g_cfg.gpu_argv && g_gpu_exit == GPUB_EXIT_FAIL) {
            finish(BURN_FAIL, "Fail - GPU Burnin found compute errors");
        } else if (g_cfg.gpu_argv && g_gpu_exit == GPUB_EXIT_EARLY) {
            finish(BURN_FAIL, "Fail - GPU Burnin ended early by a safety rule (temperature, driver error or a GPU that stopped answering)");
        } else if (calc_bad) {
            char why[400];
            snprintf(why, sizeof why, "Fail - %ld calculation error%s in the %s load (first on CPU-%d): the CPU, its cooling or its "
                     "settings are not stable", calc_bad, calc_bad == 1 ? "" : "s", burn_wl_name[g_cfg.workload], calc_cpu);
            finish(BURN_FAIL, why);
        } else if (mem_bad) {
            char why[400];
            snprintf(why, sizeof why, "Fail - the memory load read back %ld wrong value%s: the memory or its settings are not stable",
                     mem_bad, mem_bad == 1 ? "" : "s");
            finish(BURN_FAIL, why);
        } else if (oom) {
            finish(BURN_FAIL, "Not run - not enough memory for the CPU load");
        } else if (side_bad) {
            char why[400];
            if (side_bad == AUX_MEM + 1) snprintf(why, sizeof why, "Not run - not enough memory for the memory load");
            else snprintf(why, sizeof why, "Fail - the %s load could not write to %s", side_bad == AUX_SYNC + 1 ? "sync" : "disk", g_disk_dir);
            finish(BURN_FAIL, why);
        } else if (!g_nw && !g_naux && !g_gpu_pid) {   /* GPU only: the run is over when the GPU part has ended */
            if (!g_cfg.gpu_argv) finish(g_gpu_bad ? BURN_FAIL : BURN_PASS, g_gpu_bad ? "Fail - the GPU load command failed" : "Pass - the GPU load command finished");
            else if (g_gpu_exit == GPUB_EXIT_PASS) finish(BURN_PASS, "Pass - GPU Burnin finished with no compute errors");
            else if (g_gpu_exit == GPUB_EXIT_STOPPED) finish(BURN_STOPPED, "Stopped - GPU Burnin was stopped");
            else finish(BURN_FAIL, g_gpu_exit == GPUB_EXIT_NOTSTARTED ? "Not run - GPU Burnin could not start" : "Fail - GPU Burnin ended with an error");
        } else if (g_cfg.temp_limit_c > 0 && s.cpu_temp >= g_cfg.temp_limit_c) {
            char why[400];
            snprintf(why, sizeof why, "Fail - %s %.1f C reached the %.0f C limit", s.cpu_temp_name, s.cpu_temp, g_cfg.temp_limit_c);
            finish(BURN_FAIL, why);
        } else if (apic_bad) {
            finish(BURN_FAIL, "Fail - a worker thread ran on the wrong CPU (affinity / APIC check)");
        } else if (t - g_t0 >= g_cfg.cap_s) {
            finish(BURN_PASS, "Pass - time cap reached");
        } else if (g_state == BURN_RUNNING && g_cfg.burn_s > 0 && t - g_phase_t0 >= g_cfg.burn_s) {
            if (g_cycle >= g_cfg.cycles) finish(BURN_PASS, "Pass - Finished");
            else { g_state = BURN_COOLING; g_phase_t0 = t; set_run(0); if (g_cfg.gpu_follow) gpu_load(0); snprintf(g_status, sizeof g_status, "Cooling"); }
        } else if (g_state == BURN_COOLING && t - g_phase_t0 >= g_cfg.cool_s) {
            g_state = BURN_RUNNING; g_phase_t0 = t; g_cycle++; set_run(1); if (g_cfg.gpu_follow) gpu_load(1);
            snprintf(g_status, sizeof g_status, "Burning, cycle %d of %d", g_cycle, g_cfg.cycles);
        }
    }
    if (g_gpu_want && !g_gpu_pid && g_state == BURN_RUNNING) { g_gpu_want = 0; gpu_load(1); }   /* short Cool Time */
    else if (g_gpu_want && g_state != BURN_RUNNING) g_gpu_want = 0;
    st->state = g_state;
    st->cycle = g_cycle;
    st->elapsed = g_nsamp ? t - g_t0 : 0;
    st->phase_left = g_state == BURN_RUNNING ? (g_cfg.burn_s > 0 ? g_cfg.burn_s - (t - g_phase_t0) : -1)
                   : g_state == BURN_COOLING ? g_cfg.cool_s - (t - g_phase_t0) : 0;
    st->remaining = g_cfg.burn_s > 0 && (g_state == BURN_RUNNING || g_state == BURN_COOLING)
                  ? (g_cfg.cycles - g_cycle) * (g_cfg.burn_s + g_cfg.cool_s) + st->phase_left : 0;
    st->cur = s;
    if (g_nsamp) {
        double n = g_nsamp;
        st->avg.cpu_load = g_sum.cpu_load / n; st->avg.cpu_mhz = g_sum.cpu_mhz / n; st->avg.cpu_temp = g_sum.cpu_temp / n;
        st->avg.sio_temp = g_sum.sio_temp / n; st->avg.gpu_temp = g_sum.gpu_temp / n; st->avg.gpu_load = g_sum.gpu_load / n;
        st->avg.gpu_mhz = g_sum.gpu_mhz / n;
    }
    st->roll = g_roll;
    st->max = g_max;
    snprintf(st->status, sizeof st->status, "%s", g_status);
    snprintf(st->gpu_msg, sizeof st->gpu_msg, "%s", g_gpu_msg);
    st->gpu_bad = g_gpu_bad;
    st->gpu_running = g_gpu_pid != 0;
    st->gpu_exit = g_gpu_exit;
    st->workload = g_cfg.workload;
    st->load_note[0] = 0;
    if (g_cfg.workload == BURN_WL_MATMUL) snprintf(st->load_note, sizeof st->load_note, "%s", cp_isa_name(cp_isa_best()));
    else if (g_cfg.workload == BURN_WL_SHA256) snprintf(st->load_note, sizeof st->load_note, "%s", crypto_have_shani() ? "SHA-NI" : "plain C");
    st->mem_workers = g_cfg.mem_workers; st->sync_workers = g_cfg.sync_workers; st->disk_workers = g_cfg.disk_workers;
    st->mem_mb = g_cfg.mem_mb; st->disk_mb = g_cfg.disk_mb;
    snprintf(st->disk_dir, sizeof st->disk_dir, "%s", g_cfg.sync_workers > 0 || g_cfg.disk_workers > 0 ? g_disk_dir : "");
    st->side_s = g_side_t;
    for (i = 0; i < g_naux; i++) {
        pthread_mutex_lock(&g_aux[i].mu);
        if (g_aux[i].kind == AUX_MEM) { st->mem_passes += g_aux[i].passes; st->mem_errors += g_aux[i].errors; st->mem_gb += g_aux[i].gb; }
        else if (g_aux[i].kind == AUX_SYNC) st->sync_count += g_aux[i].passes;
        else { st->disk_passes += g_aux[i].passes; st->disk_gb += g_aux[i].gb; }
        pthread_mutex_unlock(&g_aux[i].mu);
    }
    st->nthreads = g_nw;
    for (i = 0; i < g_nw; i++) {
        pthread_mutex_lock(&g_w[i].mu);
        st->th[i] = g_w[i].st;
        st->th[i].busy = g_w[i].run == 1;
        pthread_mutex_unlock(&g_w[i].mu);
    }
    {   /* per-CPU user / kernel % and clock, like SIV's "CPU-n User x% Kernel y% @ f" */
        static cpustat pc[BURN_MAXCPU + 1];
        static int havepc;
        cpustat cc[BURN_MAXCPU + 1];
        int n = read_stat(cc, BURN_MAXCPU + 1);
        for (i = 1; i < n && i - 1 < BURN_MAXCPU; i++) {
            unsigned long long dt = cc[i].total - pc[i].total;
            char p[256];
            long v;
            if (havepc && dt) {
                st->per_cpu_user[i - 1] = 100.0 * (double)(cc[i].user - pc[i].user) / (double)dt;
                st->per_cpu_sys[i - 1] = 100.0 * (double)(cc[i].sys - pc[i].sys) / (double)dt;
            }
            snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i - 1);
            if (rd_long(p, &v)) st->per_cpu_mhz[i - 1] = v / 1000.0;
        }
        if (n) { memcpy(pc, cc, sizeof(cpustat) * (size_t)n); havepc = 1; }
    }
    pthread_mutex_lock(&g_live_mu);   /* 4.0 chain D: the run's note, as the helper thread has it (no service call here) */
    if (g_live_have) srs_live_merge(st->live_note, sizeof st->live_note, g_live_first, g_live_last);
    pthread_mutex_unlock(&g_live_mu);
    g_last_tick = t;
}

/* ======================================================================
 * summary text (srs-gui's Burnin / Stress window, its Copy button and the saved file)
 * ====================================================================== */
static void fmt_hms(double s, char *b, size_t n)
{
    long t = s < 0 ? 0 : (long)s;
    snprintf(b, n, "%02ld:%02ld:%02ld", t / 3600, (t / 60) % 60, t % 60);
}

/* The Burnin / Stress summary: status, the Current / Overall Average / Rolling Average / Maximum
   table and the per-thread table. srs-gui shows it live; burn_save_summary writes it to a file. */
void burn_render(srs_out *o, const burn_status *st)
{
    static const int tabs[] = { 200, 330, 460, 590, 720 };
    static const int t2[] = { 70, 130, 200, 270, 350, 440, 530, 620, 710, 790 };
    static const char *const states[] = { "Idle", "Burning", "Cooling", "Pass", "Fail", "Stopped" };
    static const char *const rows[7] = { "CPU Load", "CPU Frequency", "Hottest Core Temp", "Hottest SIO Sensor Temp", "GPU Load", "GPU Temp", "GPU Frequency" };
    static const char *const fmt[7] = { "%.1f%%", "%.0f MHz", "%.1f°C", "%.1f°C", "%.0f%%", "%.1f°C", "%.0f MHz" };
    char a[64], b[64];
    int i;
    const char *ln = st->state >= BURN_PASS ? st->live_note : "";   /* 4.0 chain D: the run's own note (never asked at draw time) */
    double vs[7][4] = {
        { st->cur.cpu_load, st->avg.cpu_load, st->roll.cpu_load, st->max.cpu_load },
        { st->cur.cpu_mhz, st->avg.cpu_mhz, st->roll.cpu_mhz, st->max.cpu_mhz },
        { st->cur.cpu_temp, st->avg.cpu_temp, st->roll.cpu_temp, st->max.cpu_temp },
        { st->cur.sio_temp, st->avg.sio_temp, st->roll.sio_temp, st->max.sio_temp },
        { st->cur.gpu_load, st->avg.gpu_load, st->roll.gpu_load, st->max.gpu_load },
        { st->cur.gpu_temp, st->avg.gpu_temp, st->roll.gpu_temp, st->max.gpu_temp },
        { st->cur.gpu_mhz, st->avg.gpu_mhz, st->roll.gpu_mhz, st->max.gpu_mhz } };
    so_tabs(o, tabs, 5);
    fmt_hms(st->elapsed, a, sizeof a);
    fmt_hms(st->remaining > 0 ? st->remaining : 0, b, sizeof b);
    so_t(o, C_LABEL, "Status"); so_tab(o);
    so_b(o, st->state == BURN_FAIL ? C_RED : st->state == BURN_PASS ? C_GREEN : C_ORANGE, st->state == BURN_PASS && srs_live_kind(ln) == 1 ? "Pass" SRS_LIVE_WITH : states[st->state >= 0 && st->state <= 5 ? st->state : 0]);
    so_tab(o); so_t(o, C_LABEL, "Elapsed"); so_tab(o); so_t(o, C_BLACK, a); so_tab(o); so_t(o, C_LABEL, "Remaining  "); so_t(o, C_BLACK, b); so_par(o);
    so_t(o, C_GRAY, st->status); so_par(o);
    if (st->gpu_msg[0]) { so_t(o, C_LABEL, "GPU Load  "); so_t(o, st->gpu_bad ? C_RED : C_GRAY, st->gpu_msg); so_par(o); }
    if (st->nthreads) {
        long e = 0;
        for (i = 0; i < st->nthreads; i++) e += st->th[i].errors;
        so_t(o, C_LABEL, "CPU Load  ");
        so_f(o, C_GRAY, "%s%s%s%s", burn_wl_name[st->workload >= 0 && st->workload < BURN_NWL ? st->workload : 0],
             st->load_note[0] ? " (" : "", st->load_note, st->load_note[0] ? ")" : "");
        if (st->workload != BURN_WL_WHETSTONE) { so_t(o, C_GRAY, ", results checked: "); so_f(o, e ? C_RED : C_GREEN, "%ld wrong", e); }
        so_par(o);
    }
    if (st->mem_workers > 0) {
        so_t(o, C_LABEL, "Memory Load  ");
        so_f(o, C_GRAY, "%d x %d MB: %ld pass%s, %.1f GB written and read back, ", st->mem_workers, st->mem_mb, st->mem_passes,
             st->mem_passes == 1 ? "" : "es", st->mem_gb);
        if (st->side_s > 1) so_f(o, C_GRAY, "%.0f MB/s, ", st->mem_gb * 1024.0 / st->side_s);
        so_f(o, st->mem_errors ? C_RED : C_GREEN, "%ld wrong", st->mem_errors);
        so_par(o);
    }
    if (st->sync_workers > 0) {
        so_t(o, C_LABEL, "Sync Load  ");
        so_f(o, C_GRAY, "%d worker%s: %ld flushes to the disk", st->sync_workers, st->sync_workers == 1 ? "" : "s", st->sync_count);
        if (st->side_s > 1) so_f(o, C_GRAY, ", %.0f per second", st->sync_count / st->side_s);
        so_f(o, C_GRAY, " (in %s)", st->disk_dir);
        so_par(o);
    }
    if (st->disk_workers > 0) {
        so_t(o, C_LABEL, "Disk Write Load  ");
        so_f(o, C_GRAY, "%d x %d MB: %.1f GB written", st->disk_workers, st->disk_mb, st->disk_gb);
        if (st->side_s > 1) so_f(o, C_GRAY, ", %.0f MB/s", st->disk_gb * 1024.0 / st->side_s);
        so_f(o, C_GRAY, " (in %s)", st->disk_dir);
        so_par(o);
    }
    so_par(o);
    so_row(o, 5, (const char *const[]){ "", "Current", "Overall Average", "Rolling Average", "Maximum" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (i = 0; i < 7; i++) {
        char c[4][48];
        int k;
        for (k = 0; k < 4; k++) snprintf(c[k], 48, fmt[i], vs[i][k]);
        so_row(o, 5, (const char *const[]){ rows[i], c[0], c[1], c[2], c[3] }, (const int[]){ C_VALUE, C_BLACK, C_TEAL, C_TEAL, C_RED });
    }
    so_f(o, C_GRAY, "Hottest sensors: %s / %s", st->cur.cpu_temp_name, st->cur.sio_name);
    so_par(o); so_par(o);
    so_tabs(o, t2, 10);
    {
        static char head[40];
        int wl = st->workload >= 0 && st->workload < BURN_NWL ? st->workload : 0;
        snprintf(head, sizeof head, "%s", wl == BURN_WL_WHETSTONE ? "Whetstone" : burn_wl_unit[wl]);
        so_row(o, 11, (const char *const[]){ "Thread", "CPU", "On CPU", "User", "Kernel", "Clock", head, "Average", "Min", "Max", "Affinity" },
           (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    }
    for (i = 0; i < st->nthreads; i++) {
        const burn_thread *t = &st->th[i];
        int cc = t->cur_cpu >= 0 && t->cur_cpu < BURN_MAXCPU ? t->cur_cpu : 0;
        char c[11][32];
        snprintf(c[0], 32, "%d", i);
        snprintf(c[1], 32, "CPU-%d", t->cpu);
        snprintf(c[2], 32, "CPU-%d", t->cur_cpu);
        snprintf(c[3], 32, "%.0f%%", st->per_cpu_user[cc]);
        snprintf(c[4], 32, "%.0f%%", st->per_cpu_sys[cc]);
        snprintf(c[5], 32, "%.0f MHz", st->per_cpu_mhz[cc]);
        {   /* GFLOPS and M/s are small numbers: one decimal */
            const char *f = st->workload == BURN_WL_MATMUL || st->workload == BURN_WL_SQRT ? "%.1f" : "%.0f";
            snprintf(c[6], 32, f, t->mwips_last);
            snprintf(c[7], 32, f, t->mwips_avg);
            snprintf(c[8], 32, f, t->mwips_min);
            snprintf(c[9], 32, f, t->mwips_max);
        }
        if (t->errors) snprintf(c[10], 32, "%ld wrong", t->errors);
        else snprintf(c[10], 32, "%s", t->apic_errors ? "FAIL" : t->passes ? "ok" : "-");
        so_row(o, 11, (const char *const[]){ c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], c[10] },
               (const int[]){ C_GRAY, C_LABEL, C_PURPLE, C_BLACK, C_GRAY, C_BLACK, C_BLACK, C_TEAL, C_GRAY, C_GRAY, t->apic_errors || t->errors ? C_RED : C_GREEN });
    }
    if (ln[0]) { so_par(o); so_t(o, C_ORANGE, ln); so_par(o); }   /* 4.0 chain D (IR-10): live CPU settings, one line at the end */
}


/* Save a finished run's summary to ~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt so runs can be compared. */
int burn_save_summary(const burn_status *st, char *path, size_t n)
{
    const char *h = getenv("HOME");
    char d[1024], name[64];
    time_t now = time(NULL);
    FILE *f;
    srs_out o;
    if (g_saved[0]) { snprintf(path, n, "%s", g_saved); return 0; }   /* once per run, however many windows */
    if (!h || !*h) return -1;
    snprintf(d, sizeof d, "%s/.cache", h);
    mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/.cache/srs", h);
    mkdir(d, 0755);
    strftime(name, sizeof name, "burnin-%Y%m%d-%H%M%S.txt", localtime(&now));
    snprintf(path, n, "%s/%s", d, name);
    if (!(f = fopen(path, "w"))) return -1;
    so_text_init(&o, f);
    burn_render(&o, st);
    if (o.col) fputc('\n', f);
    if (fclose(f)) return -1;
    snprintf(g_saved, sizeof g_saved, "%s", path);
    {
        size_t k = strlen(g_status);
        snprintf(g_status + k, sizeof g_status - k, " - saved to ~/.cache/srs/%s", name);
    }
    return 0;
}
