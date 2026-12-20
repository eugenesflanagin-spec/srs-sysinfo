/* memtest_sys.c - Memory Test (SRS 4.0): sizing, the desktop safety net, EDAC and the read-only system readers
 * (see memtest_sys.h). Pure decisions plus readers; nothing here writes to /sys, /proc or any register.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "memtest_sys.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "busy.h"          /* BUSY_TOTAL_WARN_PCT / BUSY_CORE_WARN_PCT only (the history's busy columns): no call into busy.c */
#include "cpu_topo.h"
#include "mem_timings.h"
#include "sec.h"

/* ---------------------------------------------------------------- the test root and hooks */

static int ms_testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* the made-up root: honoured only with SRS_TESTING=1; "/" is the real root (as cpu_topo.c) */
static const char *ms_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    if (!ms_testing() || !r || r[0] != '/' || !r[1] || strlen(r) >= 200) return "";
    if (realpath(r, rp) && !strcmp(rp, "/")) return "";
    return r;
}

static const char *ms_hook(const char *name)
{
    const char *v;
    if (!ms_testing()) return NULL;
    v = getenv(name);
    return v && *v ? v : NULL;
}

/* the first line of a file, without its newline and trailing blanks; 0 = read */
static int ms_line(const char *path, char *b, size_t n)
{
    FILE *f = fopen(path, "r");
    size_t l;
    if (!f) return -1;
    if (!fgets(b, (int)n, f)) { fclose(f); return -1; }
    fclose(f);
    l = strlen(b);
    while (l && (b[l - 1] == '\n' || b[l - 1] == '\r' || b[l - 1] == ' ' || b[l - 1] == '\t')) b[--l] = 0;
    return 0;
}

static int ms_path(char *p, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static int ms_path(char *p, size_t n, const char *fmt, ...)
{
    char rel[400];
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(rel, sizeof rel, fmt, ap);
    va_end(ap);
    if (r < 0 || r >= (int)sizeof rel) { p[0] = 0; return -1; }
    r = snprintf(p, n, "%s%s", ms_root(), rel);
    return r < 0 || (size_t)r >= n ? -1 : 0;
}

static int ms_cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* the numbers N of the entries "<prefix>N" of a directory, ascending; returns how many (at most max), -1 = no directory */
static int ms_numbered(const char *dir, const char *prefix, int *out, int max)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    size_t pl = strlen(prefix);
    int n = 0;
    if (!d) return -1;
    while ((e = readdir(d))) {
        char *end;
        long v;
        if (strncmp(e->d_name, prefix, pl) || !isdigit((unsigned char)e->d_name[pl])) continue;
        v = strtol(e->d_name + pl, &end, 10);
        if (*end || v < 0 || v > 100000000) continue;
        if (n < max) out[n++] = (int)v;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof *out, ms_cmp_int);
    return n;
}

/* ---------------------------------------------------------------- sizing (spec 10.2) */

static void ms_warn(mtest_size_out *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void ms_warn(mtest_size_out *o, const char *fmt, ...)
{
    va_list ap;
    if (o->warn_n >= 8) return;
    va_start(ap, fmt);
    vsnprintf(o->warn[o->warn_n++], sizeof o->warn[0], fmt, ap);
    va_end(ap);
}

static void ms_gb(char *b, size_t n, long mib)
{
    if (mib % 1024 == 0) snprintf(b, n, "%ld GB", mib / 1024);
    else snprintf(b, n, "%.1f GB", (double)mib / 1024.0);
}

void mtest_size(const mtest_size_in *in, mtest_size_out *out)
{
    long gran = in->gran_mib > 0 ? in->gran_mib : 16, minper = 16, headroom, autot, want, per, total;
    long hook = 0;
    int lim = in->ncpu_allowed > 0 ? in->ncpu_allowed : 1, w, asked_user = 0;
    const char *h = ms_hook("SRS_TEST_MEMTEST_MB");
    memset(out, 0, sizeof *out);
    if (h && atol(h) > 0) { hook = atol(h); gran = 1; minper = 1; }

    /* workers: the allowed CPUs (less one for the desktop), at most MTEST_MAX_WORKERS */
    if (in->leave_one && lim > 1) lim--;
    w = in->workers_asked > 0 ? in->workers_asked : lim;
    if (w > lim) {
        if (in->workers_asked > in->ncpu_allowed)
            ms_warn(out, "using %d workers: only %d CPUs are allowed here (%d asked for)", lim,
                    in->ncpu_allowed > 0 ? in->ncpu_allowed : 1, in->workers_asked);
        else
            ms_warn(out, "using %d workers: one thread is left to the desktop (%d asked for)", lim, in->workers_asked);
        w = lim;
    }
    if (w > MTEST_MAX_WORKERS) {
        ms_warn(out, "using %d workers, the most SRS runs", MTEST_MAX_WORKERS);
        w = MTEST_MAX_WORKERS;
    }
    out->workers = w;

    headroom = 2048;
    if (in->total_mib / 10 > headroom) headroom = in->total_mib / 10;
    if (in->profile_headroom_mib > headroom) headroom = in->profile_headroom_mib;
    autot = in->avail_mib - headroom;
    if (hook) { headroom = 0; want = hook; }
    else if (in->user_total_mib > 0) { want = in->user_total_mib; asked_user = 1; }
    else if (in->user_per_worker_mib > 0) { want = in->user_per_worker_mib * w; asked_user = 1; }
    else want = autot;
    out->headroom_mib = headroom;

    per = want > 0 ? want / w : 0;
    if (in->per_worker_max_mib > 0 && per > in->per_worker_max_mib) per = in->per_worker_max_mib;
    per = per / gran * gran;
    if (per < minper) {
        out->refuse = 1;
        snprintf(out->why, sizeof out->why,
                 "memory out of range: %ld MB for %d workers leaves less than %ld MB each (free %ld MB, kept for the desktop %ld MB)",
                 want > 0 ? want : 0, w, minper, in->avail_mib, headroom);
        return;
    }
    total = per * w;
    out->per_mib = per;
    out->total_mib = total;

    if (asked_user && total > autot) {
        long left = in->avail_mib - total;
        ms_warn(out, "this leaves only %ld MB for the desktop - it may freeze or close programs. Start anyway?", left > 0 ? left : 0);
    }
    if (!hook && in->total_mib > 0 && total * 2 < in->total_mib) {
        char a[32], b[32];
        ms_gb(a, sizeof a, total);
        ms_gb(b, sizeof b, in->total_mib);
        ms_warn(out, "Only %s of %s installed RAM will be tested (%ld %%): the rest is kept free for the desktop and the system. A smaller area finds fewer faults.",
                a, b, total * 100 / in->total_mib);
    }
}

/* ---------------------------------------------------------------- the safety net (spec 10.3) */

void mtest_guard_init(mtest_guard_st *g, long start_mib)
{
    memset(g, 0, sizeof *g);
    g->start_mib = g->now_mib = start_mib;
}

int mtest_guard(mtest_guard_st *g, long avail_mib, double psi_full_avg10, long per_mib)
{
    /* a negative avail_mib = not readable (mtest_memavail_mib): not a trigger by itself (the pressure still counts), but
       recorded, and MTEST_GUARD_UNREADABLE_MAX misses in a row stop the run */
    if (avail_mib < 0) {
        g->unreadable++;
        g->unreadable_seen++;
        if (g->unreadable >= MTEST_GUARD_UNREADABLE_MAX) {
            snprintf(g->why, sizeof g->why, "free memory could not be read for %d s - stopped to protect the desktop",
                     g->unreadable);
            return MTG_STOP;
        }
    } else g->unreadable = 0;
    int trigger = (avail_mib >= 0 && avail_mib < 512) || psi_full_avg10 > 10.0;
    if (!trigger && (!g->shrinking || avail_mib < 0 || avail_mib > 1536)) {
        g->shrinking = 0;
        return MTG_OK;
    }
    g->shrinking = 1;
    if (per_mib <= 0 || (g->now_mib - per_mib) * 4 < g->start_mib) {
        snprintf(g->why, sizeof g->why, "the area would fall below 25 %% of its start size - stopped to protect the desktop");
        return MTG_STOP;
    }
    g->now_mib -= per_mib;
    return MTG_SHRINK;
}

int mtest_mce_poll(mce_watch *w, mtest_mce_sample *s)
{
    memset(s, 0, sizeof *s);
    if (!w) return -1;
    s->nev = mce_poll(w, s->ev, (int)(sizeof s->ev / sizeof *s->ev));
    s->nmf = mce_memfail(w, s->pfn, s->t_us, (int)(sizeof s->pfn / sizeof *s->pfn));   /* right after the poll: all of it */
    s->log_lost = mce_lost(w);
    s->mf_lost = mce_memfail_lost(w);
    return 0;
}

/* ---------------------------------------------------------------- EDAC */

/* a counter: >= 0, or -1 = not readable (fail-closed: never read as 0) */
static long ms_count(const char *path)
{
    char b[64], *e;
    long v;
    if (ms_line(path, b, sizeof b)) return -1;
    v = strtol(b, &e, 10);
    return e == b || v < 0 ? -1 : v;
}

static void ms_edac_lost(mtest_edac *e, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void ms_edac_lost(mtest_edac *e, const char *fmt, ...)
{
    va_list ap;
    if (e->lost) return;                                      /* the first reason is kept */
    e->lost = 1;
    va_start(ap, fmt);
    vsnprintf(e->why, sizeof e->why, fmt, ap);
    va_end(ap);
}

int mtest_edac_read(mtest_edac *e, int baseline)
{
    char dir[400], p[500], lab[64];
    int mcs[64], nmc, i, n = 0, rose = 0, total = 0;
    if (!e->present) baseline = 1;
    if (baseline) memset(e, 0, sizeof *e);
    if (ms_path(dir, sizeof dir, "/sys/devices/system/edac/mc") ||
        (nmc = ms_numbered(dir, "mc", mcs, 64)) <= 0) {
        if (baseline) e->present = 0;
        else ms_edac_lost(e, "the EDAC folder can no longer be read");   /* present at the start: a watch lost */
        return 0;
    }
    e->present = 1;
    for (i = 0; i < nmc; i++) {
        int dims[64], nd, j;
        char sub[500];
        snprintf(sub, sizeof sub, "%s/mc%d", dir, mcs[i]);
        nd = ms_numbered(sub, "dimm", dims, 64);
        for (j = 0; j < nd; j++, total++) {
            long ce, ue;
            if (n >= MTEST_EDAC_MAX) continue;                /* counted in total, not watched */
            snprintf(p, sizeof p, "%s/dimm%d/dimm_ce_count", sub, dims[j]);
            ce = ms_count(p);
            snprintf(p, sizeof p, "%s/dimm%d/dimm_ue_count", sub, dims[j]);
            ue = ms_count(p);
            if (baseline) {
                snprintf(p, sizeof p, "%s/dimm%d/dimm_label", sub, dims[j]);
                if (ms_line(p, lab, sizeof lab) || !lab[0]) snprintf(lab, sizeof lab, "mc%d/dimm%d", mcs[i], dims[j]);
                snprintf(e->label[n], sizeof e->label[n], "%s", lab);
                if (ce < 0 || ue < 0) ms_edac_lost(e, "the counts of %s could not be read", lab);
                e->ce0[n] = ce < 0 ? 0 : ce;
                e->ue0[n] = ue < 0 ? 0 : ue;
            } else if (n >= e->n) {
                n++;
                continue;                                     /* a DIMM that appeared after the baseline: no baseline for it */
            }
            if (!baseline && (ce < 0 || ue < 0)) ms_edac_lost(e, "the counts of %s can no longer be read", e->label[n]);
            else if (!baseline && (ce < e->ce0[n] || ue < e->ue0[n]))
                ms_edac_lost(e, "the counts of %s went down (%ld -> %ld corrected, %ld -> %ld uncorrected): the counter was reset",
                             e->label[n], e->ce0[n], ce, e->ue0[n], ue);
            e->ce[n] = ce < 0 ? e->ce0[n] : ce;
            e->ue[n] = ue < 0 ? e->ue0[n] : ue;
            if (ce > e->ce0[n] || ue > e->ue0[n]) rose = 1;
            n++;
        }
    }
    if (baseline) { e->n = n; e->total = total; }
    else if (n < e->n) ms_edac_lost(e, "%d of the %d modules watched can no longer be found", e->n - n, e->n);
    return rose;
}

/* ---------------------------------------------------------------- memory, pressure, cache, sensors, power */

static long ms_meminfo_kb(const char *key)
{
    char p[300], l[200];
    size_t kl = strlen(key);
    FILE *f;
    long v = -1;
    if (ms_path(p, sizeof p, "/proc/meminfo")) return -1;
    f = fopen(p, "r");
    if (!f) return -1;
    while (fgets(l, sizeof l, f))
        if (!strncmp(l, key, kl) && l[kl] == ':') { v = atol(l + kl + 1); break; }
    fclose(f);
    return v;
}

long mtest_memavail_mib(void)
{
    const char *h = ms_hook("SRS_TEST_MEMTEST_MEMAVAIL");
    long kb;
    if (h) {
        char b[64], *e;
        if (ms_line(h, b, sizeof b)) return -1;
        kb = strtol(b, &e, 10);
        return e == b || kb < 0 ? -1 : kb / 1024;
    }
    kb = ms_meminfo_kb("MemAvailable");
    return kb < 0 ? -1 : kb / 1024;
}

long mtest_memtotal_mib(void)
{
    long kb = ms_meminfo_kb("MemTotal");
    return kb < 0 ? -1 : kb / 1024;
}

int mtest_psi_full10(double *v)
{
    const char *h = ms_hook("SRS_TEST_MEMTEST_PSI");
    char p[300], l[300];
    FILE *f;
    int r = -1;
    if (h) snprintf(p, sizeof p, "%s", h);
    else if (ms_path(p, sizeof p, "/proc/pressure/memory")) return -1;
    f = fopen(p, "r");
    if (!f) return -1;
    while (fgets(l, sizeof l, f)) {
        const char *a;
        if (strncmp(l, "full ", 5) || !(a = strstr(l, "avg10="))) continue;
        if (v) *v = atof(a + 6);
        r = 0;
        break;
    }
    fclose(f);
    return r;
}

/* "96M", "32768K", "1G", "512" (kB) -> bytes; 0 = not a size or too large */
static unsigned long long ms_size(const char *s)
{
    char *e;
    unsigned long long v;
    int sh = 10;
    errno = 0;
    v = strtoull(s, &e, 10);
    if (e == s || errno) return 0;
    if (*e == 'M' || *e == 'm') sh = 20;
    else if (*e == 'G' || *e == 'g') sh = 30;
    if (v > (ULLONG_MAX >> sh)) return 0;
    return v << sh;
}

unsigned long long mtest_llc_read(int *fallback)
{
    char dir[400], p[500], b[64];
    int idx[32], n, i;
    unsigned long long best = 0;
    if (!ms_path(dir, sizeof dir, "/sys/devices/system/cpu/cpu0/cache") && (n = ms_numbered(dir, "index", idx, 32)) > 0)
        for (i = 0; i < n; i++) {
            unsigned long long v;
            snprintf(p, sizeof p, "%s/index%d/size", dir, idx[i]);
            if (ms_line(p, b, sizeof b)) continue;
            v = ms_size(b);
            if (v > best) best = v;
        }
    if (fallback) *fallback = best == 0;
    return best ? best : MTEST_LLC_FALLBACK;
}

unsigned long long mtest_llc_bytes(void)
{
    return mtest_llc_read(NULL);
}

int mtest_dimm_count(void)
{
    char dir[300], p[500], b[64];
    int idx[64], n, i, k = 0;
    if (ms_path(dir, sizeof dir, "/sys/class/hwmon") || (n = ms_numbered(dir, "hwmon", idx, 64)) <= 0) return -1;
    for (i = 0; i < n; i++) {
        snprintf(p, sizeof p, "%s/hwmon%d/name", dir, idx[i]);
        if (!ms_line(p, b, sizeof b) && !strcmp(b, "spd5118")) k++;
    }
    return k;
}

int mtest_dimm_temp_c(void)
{
    char dir[300], p[500], b[64];
    int idx[64], n, i;
    long best = -1;
    if (ms_path(dir, sizeof dir, "/sys/class/hwmon") || (n = ms_numbered(dir, "hwmon", idx, 64)) <= 0) return -1;
    for (i = 0; i < n; i++) {
        char *e;
        long t;
        snprintf(p, sizeof p, "%s/hwmon%d/name", dir, idx[i]);
        if (ms_line(p, b, sizeof b) || strcmp(b, "spd5118")) continue;
        snprintf(p, sizeof p, "%s/hwmon%d/temp1_input", dir, idx[i]);
        if (ms_line(p, b, sizeof b)) continue;
        t = strtol(b, &e, 10);
        if (e == b) continue;
        if (t > best) best = t;
    }
    return best < 0 ? -1 : (int)((best + 500) / 1000);
}

int mtest_on_battery(void)
{
    char dir[300], p[500], b[64];
    DIR *d;
    struct dirent *e;
    int r = 0;
    if (ms_path(dir, sizeof dir, "/sys/class/power_supply") || !(d = opendir(dir))) return 0;
    while ((e = readdir(d)) && !r) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%.100s/type", dir, e->d_name);
        if (ms_line(p, b, sizeof b) || strcmp(b, "Battery")) continue;
        snprintf(p, sizeof p, "%s/%.100s/status", dir, e->d_name);
        if (!ms_line(p, b, sizeof b) && !strcmp(b, "Discharging")) r = 1;
    }
    closedir(d);
    return r;
}

/* ---------------------------------------------------------------- memory-heavy programs */

typedef struct { char name[32]; long kb; int kind; } ms_prog;   /* kind: 1 other memory tester (any size), 2 loader (listed from 100 MB), 3 browser (listed only above 4 GiB) */

static int ms_kind(const char *comm, char *group, size_t gn)
{
    static const char *const moz[] = { "firefox", "firefox-bin", "floorp", "librewolf", "zen", "zen-bin", "Web Content",
                                       "Isolated Web Co", "WebExtensions", "Privileged Cont" };
    static const char *const chr[] = { "chrome", "chromium", "brave", "vivaldi-bin", "opera", "msedge", "google-chrome",
                                       "chromium-browse" };
    size_t i;
    snprintf(group, gn, "%s", comm);
    if (!strcmp(comm, "memtester") || !strcmp(comm, "stressapptest")) return 1;
    if (!strncmp(comm, "qemu", 4) || !strncmp(comm, "steam", 5) || !strncmp(comm, "wine", 4)) return 2;
    for (i = 0; i < sizeof moz / sizeof *moz; i++)
        if (!strcmp(comm, moz[i])) { snprintf(group, gn, "firefox"); return 3; }
    for (i = 0; i < sizeof chr / sizeof *chr; i++)
        if (!strcmp(comm, chr[i])) return 3;
    return 0;
}

static int ms_cmp_prog(const void *a, const void *b)
{
    const ms_prog *x = a, *y = b;
    return x->kb < y->kb ? 1 : x->kb > y->kb ? -1 : strcmp(x->name, y->name);
}

int mtest_heavy_programs(char (*lines)[120], int max)
{
    char dir[300], p[400], b[256], grp[32];
    int pids[8192], np, i, n = 0, out = 0;
    ms_prog prog[128];
    if (max <= 0 || ms_path(dir, sizeof dir, "/proc") || (np = ms_numbered(dir, "", pids, 8192)) <= 0) return 0;
    for (i = 0; i < np; i++) {
        FILE *f;
        char l[200];
        long kb = -1;
        int k, j, kind;
        snprintf(p, sizeof p, "%s/%d/comm", dir, pids[i]);
        if (ms_line(p, b, sizeof b) || !b[0]) continue;
        kind = ms_kind(b, grp, sizeof grp);
        if (!kind) continue;
        snprintf(p, sizeof p, "%s/%d/status", dir, pids[i]);
        if (!(f = fopen(p, "r"))) continue;
        while (fgets(l, sizeof l, f))
            if (!strncmp(l, "VmRSS:", 6)) { kb = atol(l + 6); break; }
        fclose(f);
        if (kb <= 0) continue;
        for (j = 0, k = -1; j < n; j++) if (!strcmp(prog[j].name, grp)) { k = j; break; }
        if (k < 0) {
            if (n >= 128) continue;
            k = n++;
            snprintf(prog[k].name, sizeof prog[k].name, "%s", grp);
            prog[k].kb = 0;
            prog[k].kind = kind;
        }
        prog[k].kb += kb;
    }
    qsort(prog, (size_t)n, sizeof *prog, ms_cmp_prog);
    for (i = 0; i < n && out < max; i++) {
        long kb = prog[i].kb;
        if (prog[i].kind == 3 && kb <= 4L * 1024 * 1024) continue;
        if (prog[i].kind == 2 && kb < 100L * 1024) continue;     /* a name match alone is no load: an idle steamos-manager is 13 MB */
        if (kb >= 1024L * 1024) snprintf(lines[out], 120, "%s (%.1f GB)", prog[i].name, (double)kb / (1024.0 * 1024.0));
        else snprintf(lines[out], 120, "%s (%ld MB)", prog[i].name, kb / 1024);
        out++;
    }
    return out;
}

/* ---------------------------------------------------------------- CPUs, CPU line, timings line */

int mtest_cpus_allowed(int *cpus, int max)
{
    ct_core *cores;
    cpu_set_t set;
    const char *root = ms_root();
    int have = !ms_hook("SRS_TEST_MEMTEST_NOAFFINITY") && sched_getaffinity(0, sizeof set, &set) == 0, nc, k, i, n = 0;
    if (max <= 0) return 0;
    cores = calloc(CT_MAX_CORES, sizeof *cores);           /* not static: callable from any thread */
    nc = cores ? ct_cores_at(root, cores, CT_MAX_CORES) : 0;
    if (nc <= 0) {                                         /* no topology: the allowed CPUs, ascending */
        free(cores);
        if (have) {
            for (i = 0; i < CPU_SETSIZE && n < max; i++) if (CPU_ISSET(i, &set)) cpus[n++] = i;
            return n;
        }
        long on = sysconf(_SC_NPROCESSORS_ONLN);           /* neither readable: the online count, never 0..1023 */
        for (i = 0; on > 0 && i < on && n < max; i++) cpus[n++] = i;
        return n;                                          /* 0: no CPU could be found, the caller refuses */
    }
    if (root[0]) have = 0;                                 /* a made-up topology is never filtered by the real affinity */
    for (k = 0; k < CT_MAX_SMT; k++)
        for (i = 0; i < nc; i++) {
            int c;
            if (k >= cores[i].ncpu) continue;
            c = cores[i].cpu[k];
            if (n < max && (!have || (c >= 0 && c < CPU_SETSIZE && CPU_ISSET(c, &set)))) cpus[n++] = c;
        }
    free(cores);
    return n;
}

void mtest_cpu_line(char *b, size_t n)
{
    char p[300], l[300], name[128] = "";
    int fam = -1, mod = -1, step = -1, any = 0;
    FILE *f;
    if (n) b[0] = 0;
    if (!n || ms_path(p, sizeof p, "/proc/cpuinfo") || !(f = fopen(p, "r"))) return;
    while (fgets(l, sizeof l, f)) {
        char *c = strchr(l, ':'), *k = l;
        size_t kl;
        if (!c) { if (any) break; else continue; }        /* a blank line ends the first CPU */
        any = 1;
        *c++ = 0;
        while (*c == ' ' || *c == '\t') c++;
        kl = strlen(k);
        while (kl && (k[kl - 1] == ' ' || k[kl - 1] == '\t')) k[--kl] = 0;
        c[strcspn(c, "\r\n")] = 0;
        if (!strcmp(k, "model name") && !name[0]) snprintf(name, sizeof name, "%s", c);
        else if (!strcmp(k, "cpu family") && fam < 0) fam = atoi(c);
        else if (!strcmp(k, "model") && mod < 0) mod = atoi(c);
        else if (!strcmp(k, "stepping") && step < 0) step = atoi(c);
    }
    fclose(f);
    if (!name[0] && fam < 0) return;
    snprintf(b, n, "%s (family %d, model %d, stepping %d)", name[0] ? name : "CPU", fam, mod, step);
}

void mtest_timings_line(char *b, size_t n)
{
    static mt_umc ch[MT_NCH];
    const char *path = so_root_file("umc.txt");
    char *txt = NULL;
    int i, cl, rcd, rp, ras, rfc, rfc2, rfcsb, mts;
    if (!n) return;
    b[0] = 0;
    if (!path || rd_all(path, &txt) <= 0) { free(txt); return; }
    memset(ch, 0, sizeof ch);
    if (mt_umc_parse(txt, ch) <= 0) { free(txt); return; }
    free(txt);
    for (i = 0; i < MT_NCH && !ch[i].present; i++) {}
    if (i == MT_NCH) return;
    cl = mt_field(&ch[i], 0x50204, 5, 0);
    rcd = mt_field(&ch[i], 0x50204, 21, 16);
    rp = mt_field(&ch[i], 0x50208, 21, 16);
    ras = mt_field(&ch[i], 0x50204, 14, 8);
    mt_umc_rfc(&ch[i], &rfc, &rfc2, &rfcsb);
    mts = mt_umc_mts(&ch[i]);
    if (cl < 0 || rcd < 0 || rp < 0 || ras < 0) return;
    snprintf(b, n, "CL%d tRCD%d tRP%d tRAS%d", cl, rcd, rp, ras);
    if (rfc >= 0) snprintf(b + strlen(b), n - strlen(b), " tRFC %d", rfc);
    if (mts > 0) snprintf(b + strlen(b), n - strlen(b), " (DDR5-%d)", mts);
}

/* ---------------------------------------------------------------- the engine child, reference bandwidth */

int mtest_child_mem(int pid, long *swap_kb, long *lck_kb, int *huge_pct)
{
    char p[300], l[200];
    FILE *f;
    long swap = 0, lck = 0, rss = -1, huge = -1;
    if (pid <= 0 || ms_path(p, sizeof p, "/proc/%d/status", pid) || !(f = fopen(p, "r"))) return -1;
    while (fgets(l, sizeof l, f)) {
        if (!strncmp(l, "VmSwap:", 7)) swap = atol(l + 7);
        else if (!strncmp(l, "VmLck:", 6)) lck = atol(l + 6);
    }
    fclose(f);
    if (swap_kb) *swap_kb = swap;
    if (lck_kb) *lck_kb = lck;
    if (huge_pct) {
        *huge_pct = -1;                                         /* -1 = smaps_rollup not readable */
        if (!ms_path(p, sizeof p, "/proc/%d/smaps_rollup", pid) && (f = fopen(p, "r"))) {
            while (fgets(l, sizeof l, f)) {
                if (!strncmp(l, "Rss:", 4)) rss = atol(l + 4);
                else if (!strncmp(l, "AnonHugePages:", 14)) huge = atol(l + 14);
            }
            fclose(f);
            if (rss >= 0 && huge >= 0) *huge_pct = rss > 0 ? (int)(huge * 100 / rss) : 0;
        }
    }
    return 0;
}

int mtest_ref_bw(double *bytes_s)
{
    char p[1100], *l = NULL;
    size_t cap = 0;
    const char *h = getenv("HOME");
    FILE *f;
    double best = -1;
    /* exactly where bench.c's bench_history_add writes (its cache_dir): $HOME/.cache/srs, /tmp when HOME is unset;
       XDG_CACHE_HOME is not used there, so it is not used here */
    snprintf(p, sizeof p, "%s/.cache/srs/bench-history.tsv", h ? h : "/tmp");
    if (!(f = fopen(p, "r"))) return -1;
    while (getline(&l, &cap, f) >= 0) {   /* a whole line however long (4.3 lines carry up to 11 columns) */
        /* time test settings result build other_cpu_pct busiest busiest_core_pct mem_mts mb_bytes (conditions): a line from
           before 4.3 has the first 5 */
        char *col[10] = { l, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL }, *t = l;
        double r, w, c, unit = 1e6;
        int k = 0;
        l[strcspn(l, "\r\n")] = 0;
        while (k < 9 && (t = strchr(t, '\t'))) { *t++ = 0; col[++k] = t; }
        if (k < 3 || strcmp(col[1], "cachemem")) continue;
        if (k == 9) col[9][strcspn(col[9], "\t")] = 0;   /* the conditions column after it */
        t = col[3];
        /* a Stopped run, and one whose RAM figures are not valid (4.3's " RAM-NOT-VALID"), is no reference */
        if (strncmp(t, "mem ", 4) || strstr(t, "STOPPED") || strstr(t, "NOT-VALID")) continue;
        /* a run pinned to one CCD (4.3's Run on: " ccd=N" in the settings) used fewer threads: not this PC's memory speed */
        if (!strncmp(col[2], "ccd=", 4) || strstr(col[2], " ccd=")) continue;
        /* a run on a busy PC (bench.c's bench_mem_usual has the same rule: the result line's own; "-" = not measured) */
        if (k >= 5 && strcmp(col[5], "-") && atof(col[5]) >= BUSY_TOTAL_WARN_PCT) continue;
        if (k >= 7 && strcmp(col[7], "-") && atof(col[7]) >= BUSY_CORE_WARN_PCT) continue;
        /* the figures are in MB/s of mb_bytes (column 10): 1048576 for a run with --mib. A line from before 4.3 has no
           unit column and is read as MB/s, as it always was (its unit cannot be known) */
        if (k == 9 && !strcmp(col[9], "1048576")) unit = 1048576;
        if (sscanf(t + 4, "%lf %lf %lf", &r, &w, &c) == 3 && c > 0) best = c * unit;   /* later rows win: the file is appended to */
    }
    free(l);
    fclose(f);
    if (best <= 0) return -1;
    if (bytes_s) *bytes_s = best;
    return 0;
}

