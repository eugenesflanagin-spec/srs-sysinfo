/* bench_storage.c - Storage benchmark: sequential and random read / write speed of the drive that
 * holds a folder you choose (see bench.h). Written for SRS.
 *
 * Safe by design:
 *  - works only on its own test file in the chosen folder: created with O_EXCL and unlinked at once,
 *    so it has no name while the test runs and the space comes back as soon as the test ends -
 *    also after a crash, a kill or Stop. Existing files are never opened.
 *  - refuses folders in RAM (tmpfs), on network or FUSE file systems and read-only media; USB drives
 *    only when allowed; needs twice the test size free.
 *  - O_DIRECT (no page cache) where the file system allows it; otherwise buffered I/O with the cache
 *    dropped before reads, and the result says so.
 * Queue depth: Linux native AIO (io_submit), Q requests in flight per thread, T threads.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "bench.h"
#include "burner.h"
#include "slc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <linux/aio_abi.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>

/* mountinfo writes space, tab, newline and backslash as \040 \011 \012 \134 */
static void mi_unescape(char *s)
{
    char *o = s;
    for (; *s; s++, o++) {
        if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] >= '0' && s[2] <= '7' && s[3] >= '0' && s[3] <= '7') {
            *o = (char)((s[1] - '0') * 64 + (s[2] - '0') * 8 + (s[3] - '0'));
            s += 3;
        } else
            *o = *s;
    }
    *o = 0;
}

static const char *volatile g_st_stage = "";
const char *storage_stage(void) { return g_st_stage; }

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* ======================================================================
 * where is the folder: mount, file system, drive, transport, temperature
 * ====================================================================== */
static void rd1(const char *path, char *out, size_t n)
{
    FILE *f = fopen(path, "r");
    out[0] = 0;
    if (!f) return;
    if (fgets(out, (int)n, f)) out[strcspn(out, "\n")] = 0;
    fclose(f);
    while (*out && out[strlen(out) - 1] == ' ') out[strlen(out) - 1] = 0;
}

/* /dev/mapper/x, /dev/dm-3, /dev/nvme0n1p2 -> the whole disk's name in /sys/block ("nvme0n1") */
static int disk_of(const char *dev, char *disk, size_t dn, int depth)
{
    char real[PATH_MAX], sys[PATH_MAX + 64], sreal[PATH_MAX];
    const char *b;
    if (depth > 4 || !realpath(dev, real) || strncmp(real, "/dev/", 5)) return 0;
    b = strrchr(real, '/') + 1;
    snprintf(sys, sizeof sys, "/sys/class/block/%s", b);
    if (!realpath(sys, sreal)) return 0;
    if (!strncmp(b, "dm-", 3) || !strncmp(b, "md", 2)) {   /* device mapper / md RAID: follow the first member */
        glob_t g;
        int ok = 0;
        snprintf(sys, sizeof sys, "/sys/class/block/%s/slaves/*", b);
        if (glob(sys, 0, NULL, &g) == 0 && g.gl_pathc) {
            char d2[PATH_MAX + 8];
            snprintf(d2, sizeof d2, "/dev/%s", strrchr(g.gl_pathv[0], '/') + 1);
            ok = disk_of(d2, disk, dn, depth + 1);
        }
        globfree(&g);
        return ok;
    }
    snprintf(sys, sizeof sys, "%s/partition", sreal);
    if (access(sys, F_OK) == 0) {   /* a partition: the disk is the parent directory */
        char *s = strrchr(sreal, '/');
        if (s) *s = 0;
        b = strrchr(sreal, '/') ? strrchr(sreal, '/') + 1 : sreal;
    }
    snprintf(disk, dn, "%s", b);
    return 1;
}

static void add_member(storage_where *w, const char *disk)
{
    int i;
    if (!disk[0] || w->nmembers >= 4) return;
    for (i = 0; i < w->nmembers; i++) if (!strcmp(w->member[i], disk)) return;
    snprintf(w->member[w->nmembers++], sizeof w->member[0], "%s", disk);
}

/* 4.2: the whole disks under the file system: every btrfs device, every dm / md slave, else just w->disk (at most 4) */
static void probe_members(storage_where *w)
{
    char real[PATH_MAX], dev[PATH_MAX + 8], d[64];
    const char *b;
    int i;
    w->nmembers = 0;
    if (w->source[0] == '/' && realpath(w->source, real) && !strncmp(real, "/dev/", 5)) {
        b = strrchr(real, '/') + 1;
        if (!strcmp(w->fstype, "btrfs")) {
            char m[16][64];
            int n = slc_btrfs_members("/sys/fs/btrfs", b, m, 16);
            for (i = 0; i < n; i++) {
                snprintf(dev, sizeof dev, "/dev/%s", m[i]);
                if (disk_of(dev, d, sizeof d, 0)) add_member(w, d);
            }
        } else if (!strncmp(b, "dm-", 3) || !strncmp(b, "md", 2)) {
            glob_t g;
            char pat[PATH_MAX + 64];
            snprintf(pat, sizeof pat, "/sys/class/block/%s/slaves/*", b);
            if (glob(pat, 0, NULL, &g) == 0)
                for (i = 0; i < (int)g.gl_pathc; i++) {
                    snprintf(dev, sizeof dev, "/dev/%s", strrchr(g.gl_pathv[i], '/') + 1);
                    if (disk_of(dev, d, sizeof d, 0)) add_member(w, d);
                }
            globfree(&g);
        }
    }
    if (!w->nmembers) add_member(w, w->disk);
}

/* 4.3 Task 36: the tested drive's /sys/block name for the run conditions (its I/O scheduler): only when the file system is on
   one known drive. Several drives (a btrfs, md or dm set: disk_of follows only the first member) or none: NULL, never a guess */
static const char *cond_drive(const storage_where *w) { return w->disk[0] && w->nmembers <= 1 ? w->disk : NULL; }

/* 4.3: " dev=nvme1n1" for a run's settings when they name the drive by its model. Two drives of one model (a pair of the
   same NVMe is common) on the same file system type would otherwise share one settings text, and a run on the second
   would be compared with the first ("vs best" = the better drive, for ever). The kernel's name of the one tested drive
   (cond_drive's rule; nothing for a file system on several drives): not private, no serial. If the kernel gives the drive
   another name after a restart, its comparison starts afresh. "" when the settings already name the drive that way */
static void dev_word(const storage_where *w, char *out, size_t n)
{
    const char *d = cond_drive(w);
    if (n) out[0] = 0;
    if (w->model[0] && d) snprintf(out, n, " dev=%s", d);
}

int storage_probe(const char *dir, storage_where *w)
{
    char real[PATH_MAX], l[4096], best[PATH_MAX] = "";
    FILE *f;
    struct statvfs sv;
    size_t bl = 0;
    memset(w, 0, sizeof *w);
    if (!realpath(dir, real)) { snprintf(w->problem, sizeof w->problem, "the folder does not exist"); return 0; }
    snprintf(w->folder, sizeof w->folder, "%s", real);
    if ((f = fopen("/proc/self/mountinfo", "r"))) {
        while (fgets(l, sizeof l, f)) {   /* id parent maj:min root mountpoint opts ... - fstype source superopts */
            char mp[PATH_MAX], fs[64], src[PATH_MAX], *dash = strstr(l, " - ");
            size_t ml;
            if (!dash || sscanf(l, "%*s %*s %*s %*s %4095s", mp) != 1 || sscanf(dash + 3, "%63s %4095s", fs, src) != 2) continue;
            mi_unescape(mp);
            mi_unescape(src);
            ml = strlen(mp);
            if (strncmp(real, mp, ml) || (real[ml] && real[ml] != '/' && strcmp(mp, "/"))) continue;
            if (ml >= bl) {
                bl = ml;
                snprintf(best, sizeof best, "%s", mp);
                snprintf(w->fstype, sizeof w->fstype, "%s", fs);
                snprintf(w->source, sizeof w->source, "%s", src);
            }
        }
        fclose(f);
    }
    snprintf(w->mount, sizeof w->mount, "%s", best);
    if (statvfs(real, &sv) == 0) {
        w->free_bytes = (double)sv.f_bavail * sv.f_frsize;
        w->size_bytes = (double)sv.f_blocks * sv.f_frsize;
        w->used_bytes = (double)(sv.f_blocks - sv.f_bfree) * sv.f_frsize;
        w->readonly = (sv.f_flag & ST_RDONLY) != 0;
    }
    {
        static const char *const bad[] = { "tmpfs", "ramfs", "devtmpfs", "proc", "sysfs", "overlay", "squashfs", "iso9660", "udf",
                                           "nfs", "nfs4", "cifs", "smb3", "smbfs", "9p", "afs", "ceph", "sshfs", "davfs", NULL };
        int i;
        for (i = 0; bad[i]; i++) if (!strcmp(w->fstype, bad[i])) w->not_a_drive = 1;
        if (!strncmp(w->fstype, "fuse", 4)) w->not_a_drive = 1;
        if (!strcmp(w->fstype, "tmpfs") || !strcmp(w->fstype, "ramfs")) w->in_ram = 1;
    }
    if (disk_of(w->source, w->disk, sizeof w->disk, 0)) {
        char p[PATH_MAX + 128], sreal[PATH_MAX], v[64];
        glob_t g;
        snprintf(p, sizeof p, "/sys/block/%s/device/model", w->disk);
        rd1(p, w->model, sizeof w->model);
        if (!w->model[0]) { snprintf(p, sizeof p, "/sys/block/%s/device/name", w->disk); rd1(p, w->model, sizeof w->model); }
        snprintf(p, sizeof p, "/sys/block/%s", w->disk);
        if (realpath(p, sreal) && strstr(sreal, "/usb")) w->usb = 1;
        snprintf(p, sizeof p, "/sys/block/%s/queue/rotational", w->disk);
        rd1(p, v, sizeof v);
        w->rotational = v[0] == '1';
        snprintf(p, sizeof p, "/sys/block/%s/removable", w->disk);
        rd1(p, v, sizeof v);
        w->removable = v[0] == '1';
        snprintf(w->transport, sizeof w->transport, "%s", w->usb ? "USB" : !strncmp(w->disk, "nvme", 4) ? "NVMe" :
                 !strncmp(w->disk, "mmcblk", 6) ? "SD / eMMC" : w->rotational ? "SATA/SAS hard disk" : "SATA/SAS SSD");
        /* temperature: NVMe has hwmon under the controller; SATA through the drivetemp driver */
        snprintf(p, sizeof p, "/sys/block/%s/device/hwmon*/temp1_input", w->disk);
        if (glob(p, 0, NULL, &g) || !g.gl_pathc) {
            globfree(&g);
            snprintf(p, sizeof p, "/sys/block/%s/device/hwmon/hwmon*/temp1_input", w->disk);
            if (glob(p, 0, NULL, &g)) g.gl_pathc = 0;
        }
        if (g.gl_pathc) snprintf(w->temp_path, sizeof w->temp_path, "%s", g.gl_pathv[0]);
        globfree(&g);
    }
    probe_members(w);
    if (w->not_a_drive && !strcmp(w->fstype, "fuseblk"))
        snprintf(w->problem, sizeof w->problem, "this folder is on a drive used through a FUSE driver (fuseblk, e.g. NTFS-3G or exFAT); "
                 "the result would measure the driver, not the drive");
    else if (w->not_a_drive) snprintf(w->problem, sizeof w->problem, w->in_ram ? "this folder is in RAM (%s), not on a drive" :
                                 "this folder is on a %s file system (network, FUSE or read-only image), not directly on a drive", w->fstype);
    else if (w->readonly) snprintf(w->problem, sizeof w->problem, "this folder is on a read-only file system");
    else if (access(real, W_OK)) snprintf(w->problem, sizeof w->problem, "you cannot write to this folder");
    return !w->problem[0];
}

double storage_temp_c(const storage_where *w)
{
    char v[32];
    if (!w->temp_path[0]) return 0;
    rd1(w->temp_path, v, sizeof v);
    return atof(v) / 1000.0;
}

/* ======================================================================
 * Linux native AIO (raw system calls: no library needed)
 * ====================================================================== */
static long io_setup_(unsigned n, aio_context_t *c) { return syscall(__NR_io_setup, n, c); }
static long io_destroy_(aio_context_t c) { return syscall(__NR_io_destroy, c); }
static long io_submit_(aio_context_t c, long n, struct iocb **b) { return syscall(__NR_io_submit, c, n, b); }
static long io_getevents_(aio_context_t c, long mn, long mx, struct io_event *e, struct timespec *t)
{
    return syscall(__NR_io_getevents, c, mn, mx, e, t);
}

static uint64_t xs64(uint64_t *s) { *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17; return *s; }

typedef struct {
    int fd, write, random, qd, idx, nthreads;
    size_t bs;
    uint64_t file_bytes;
    double secs;
    volatile int *cancel;
    _Atomic uint64_t *done_bytes;
    _Atomic int *stop;
    double *lat;              /* Q1T1: per-request latency samples (us), may be NULL */
    size_t nlat, maxlat;
    int err;
    pthread_t t;
} sjob;

static void *st_worker(void *arg)
{
    sjob *j = arg;
    aio_context_t ctx = 0;
    struct iocb *cb = calloc((size_t)j->qd, sizeof *cb), **cbp = calloc((size_t)j->qd, sizeof *cbp);
    struct io_event *ev = calloc((size_t)j->qd, sizeof *ev);
    double *t_sub = calloc((size_t)j->qd, sizeof *t_sub);
    unsigned char *busy = calloc((size_t)j->qd, 1);   /* request slot in flight */
    unsigned char *buf = NULL;
    uint64_t seed = 0x9E3779B97F4A7C15ull ^ ((uint64_t)j->idx * 0x100000001B3ull), blocks = j->file_bytes / j->bs;
    uint64_t seqpos = (blocks / (uint64_t)j->nthreads) * (uint64_t)j->idx;   /* threads start at different places */
    int i, inflight = 0, pm = 0;
    errno = 0;
    if (!cb || !cbp || !ev || !t_sub || !busy || (pm = posix_memalign((void **)&buf, 4096, j->bs * (size_t)j->qd)) || io_setup_((unsigned)j->qd, &ctx)) {
        j->err = pm ? pm : errno ? errno : ENOMEM;   /* posix_memalign returns its error, it does not set errno */
        goto out;
    }
    for (i = 0; i < (int)(j->bs * (size_t)j->qd); i++) buf[i] = (unsigned char)xs64(&seed);   /* incompressible */
    for (i = 0; i < j->qd; i++) {
        cb[i].aio_fildes = (uint32_t)j->fd;
        cb[i].aio_lio_opcode = j->write ? IOCB_CMD_PWRITE : IOCB_CMD_PREAD;
        cb[i].aio_buf = (uint64_t)(uintptr_t)(buf + (size_t)i * j->bs);
        cb[i].aio_nbytes = j->bs;
        cb[i].aio_data = (uint64_t)i;
        cbp[i] = &cb[i];
    }
    for (;;) {
        long n, k;
        int stop = atomic_load(j->stop) || (j->cancel && *j->cancel);
        /* keep qd requests in flight until told to stop */
        for (i = 0; !stop && i < j->qd; i++) {
            if (busy[i]) continue;
            cb[i].aio_offset = (int64_t)((j->random ? xs64(&seed) % blocks : seqpos++ % blocks) * j->bs);
            t_sub[i] = now_s();
            if (io_submit_(ctx, 1, &cbp[i]) != 1) { j->err = errno ? errno : EIO; stop = 1; break; }
            busy[i] = 1;
            inflight++;
        }
        if (!inflight) break;
        n = io_getevents_(ctx, 1, j->qd, ev, NULL);
        if (n < 0) { if (errno == EINTR) continue; j->err = errno; break; }
        for (k = 0; k < n; k++) {
            int slot = (int)ev[k].data;
            if (ev[k].res < 0) j->err = (int)-ev[k].res;
            else atomic_fetch_add(j->done_bytes, (uint64_t)ev[k].res);
            if (j->lat && j->nlat < j->maxlat) j->lat[j->nlat++] = (now_s() - t_sub[slot]) * 1e6;
            busy[slot] = 0;
            inflight--;
        }
        if (j->err) atomic_store(j->stop, 1);
    }
out:
    if (ctx) io_destroy_(ctx);
    free(buf); free(cb); free(cbp); free(ev); free(t_sub); free(busy);
    return NULL;
}

/* ======================================================================
 * one test: T threads x Q requests of bs bytes for secs seconds; MB/s average and peak
 * ====================================================================== */
typedef struct { double mbs, peak, iops, lat_mean, lat_p50, lat_p95, lat_p99, lat_max; int err; } st_res;

static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static void run_test(int fd, uint64_t fbytes, int write, int random, size_t bs, int qd, int nt, double secs, int want_lat,
                     volatile int *cancel, st_res *r)
{
    sjob js[64];
    _Atomic uint64_t done = 0;
    _Atomic int stop = 0;
    double t0, t_end, last_t, peak = 0, el;
    uint64_t last_b = 0, total;
    int i;
    memset(r, 0, sizeof *r);
    if (nt > 64) nt = 64;
    for (i = 0; i < nt; i++) {
        memset(&js[i], 0, sizeof js[i]);
        js[i].fd = fd; js[i].write = write; js[i].random = random; js[i].qd = qd; js[i].idx = i; js[i].nthreads = nt;
        js[i].bs = bs; js[i].file_bytes = fbytes; js[i].secs = secs; js[i].cancel = cancel; js[i].done_bytes = &done; js[i].stop = &stop;
        if (want_lat) { js[i].maxlat = 2000000; js[i].lat = malloc(js[i].maxlat * sizeof(double)); }
    }
    t0 = last_t = now_s();
    for (i = 0; i < nt; i++) pthread_create(&js[i].t, NULL, st_worker, &js[i]);
    for (;;) {   /* sample the progress every 50 ms: peak = best 250 ms window */
        struct timespec d = { 0, 50000000L };
        double t;
        uint64_t b;
        nanosleep(&d, NULL);
        t = now_s();
        b = atomic_load(&done);
        if (t - last_t >= 0.25) {
            double v = (double)(b - last_b) / (t - last_t) / 1e6;
            if (v > peak) peak = v;
            last_t = t;
            last_b = b;
        }
        if (t - t0 >= secs || (cancel && *cancel) || atomic_load(&stop)) break;
    }
    atomic_store(&stop, 1);
    for (i = 0; i < nt; i++) pthread_join(js[i].t, NULL);
    if (write) fdatasync(fd);   /* the writes count only once they are on the drive */
    t_end = now_s();
    el = t_end - t0;
    total = atomic_load(&done);
    r->mbs = el > 0 ? (double)total / el / 1e6 : 0;
    r->peak = peak > r->mbs ? peak : r->mbs;
    r->iops = el > 0 ? (double)total / (double)bs / el : 0;
    for (i = 0; i < nt; i++) if (js[i].err && !r->err) r->err = js[i].err;
    if (want_lat) {
        size_t n = 0, k;
        double *all, sum = 0;
        for (i = 0; i < nt; i++) n += js[i].nlat;
        if (n && (all = malloc(n * sizeof *all))) {
            n = 0;
            for (i = 0; i < nt; i++) { memcpy(all + n, js[i].lat, js[i].nlat * sizeof *all); n += js[i].nlat; }
            qsort(all, n, sizeof *all, cmp_d);
            for (k = 0; k < n; k++) sum += all[k];
            r->lat_mean = sum / (double)n;
            r->lat_p50 = all[n / 2];
            r->lat_p95 = all[(size_t)((double)n * 0.95)];
            r->lat_p99 = all[(size_t)((double)n * 0.99) < n ? (size_t)((double)n * 0.99) : n - 1];
            r->lat_max = all[n - 1];
            free(all);
        }
    }
    for (i = 0; i < nt; i++) free(js[i].lat);
}

/* ======================================================================
 * the benchmark
 * ====================================================================== */
typedef struct { const char *name, *code; size_t bs; int qd, nt, random; } st_def;
/* profiles: Standard = the usual three loads; Light = the same with at most 4 threads */
static const st_def st_std[3] = { { "Sequential 1 MiB", "Q8T1", 1 << 20, 8, 1, 0 }, { "4K random", "Q32T16", 4096, 32, 16, 1 },
                                  { "4K random", "Q1T1", 4096, 1, 1, 1 } };
static const st_def st_light[3] = { { "Sequential 1 MiB", "Q8T1", 1 << 20, 8, 1, 0 }, { "4K random", "Q8T4", 4096, 8, 4, 1 },
                                    { "4K random", "Q1T1", 4096, 1, 1, 1 } };

typedef struct {
    storage_where w;
    const st_def *def;
    st_res r[3][2];           /* [test][read, write] */
    int direct, profile, cancelled, err;
    double secs, size_mb, t_before, t_after;
    char when[32];
    bench_cmp cmp;   /* 4.3 Task 20: vs last / vs best */
} stctx;

static void fmt_mbs(char *b, size_t n, double v) { if (v <= 0) snprintf(b, n, "-"); else snprintf(b, n, v >= 100 ? "%.0f MB/s" : "%.1f MB/s", v); }

static void st_render(srs_out *o, void *c)
{
    static const int tabs[] = { 190, 300, 420, 540, 660 }, tabs2[] = { 210 };
    stctx *x = c;
    int t, k;
    so_siv_header(o, "Storage benchmark (read and write speed of the drive that holds the test folder)");
    bench_busy_note(o);   /* 4.3: another program was busy - under the title */
    so_tabs(o, tabs, 5);
    so_row(o, 6, (const char *const[]){ "Test", "", "Average", "Peak", "IOPS", "" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL, C_LABEL });
    for (t = 0; t < 3; t++)
        for (k = 0; k < 2; k++) {
            char name[64], a[32], p[32], io[32];
            st_res *r = &x->r[t][k];
            snprintf(name, sizeof name, "%s (%s)", x->def[t].name, x->def[t].code);
            fmt_mbs(a, sizeof a, r->mbs);
            fmt_mbs(p, sizeof p, r->peak);
            if (x->def[t].bs == 4096 && r->iops > 0) snprintf(io, sizeof io, "%.0f", r->iops); else snprintf(io, sizeof io, " ");
            so_row(o, 6, (const char *const[]){ k ? "" : name, k ? "Write" : "Read", a, p, io, "" },
                   (const int[]){ C_LABEL, C_TEAL, C_GREEN, C_BLACK, C_BLACK, C_BLACK });
        }
    so_par(o);
    so_tabs(o, tabs2, 1);
    for (k = 0; k < 2; k++) {
        st_res *r = &x->r[2][k];
        if (r->lat_mean > 0)
            so_kvf(o, k ? "Write latency (4K Q1T1)" : "Read latency (4K Q1T1)", C_VALUE,
                   "mean %.0f us, median %.0f us, 95%% under %.0f us, 99%% under %.0f us, slowest %.0f us",
                   r->lat_mean, r->lat_p50, r->lat_p95, r->lat_p99, r->lat_max);
    }
    if (x->cancelled) so_kv(o, "Status", C_ORANGE, "Stopped before the end - the empty rows were not measured");
    if (x->err) so_kvf(o, "Error", C_RED, "%s", strerror(x->err));
    so_kv(o, "Drive", C_VALUE, x->w.model[0] ? x->w.model : x->w.disk[0] ? x->w.disk : "unknown");
    so_kvf(o, "Connection", C_VALUE, "%s%s", x->w.transport[0] ? x->w.transport : "unknown", x->w.removable ? ", removable" : "");
    so_kvf(o, "Folder", C_VALUE, "%s (%s, mounted at %s)", x->w.folder, x->w.fstype, x->w.mount);
    so_kvf(o, "Test file", C_VALUE, "%.0f MB, %s; %.1f s per test, %s profile", x->size_mb,
           x->direct ? "direct I/O (O_DIRECT, no page cache)" : "buffered I/O (this file system refused O_DIRECT; the page cache was dropped before reads)",
           x->secs, x->profile ? "Light" : "Standard");
    if (x->t_before > 0) so_kvf(o, "Drive temperature", C_VALUE, "%.0f °C before, %.0f °C after", x->t_before, x->t_after);
    so_kv(o, "Run", C_GRAY, x->when);
    so_kv(o, "Build", C_GRAY, bench_build_tag());
    so_note(o, "1 MB = 1,000,000 bytes. Q = requests in flight per thread, T = threads. Average = the whole test, peak = the best "
               "quarter second. Drive health (SMART) is on the Storage page.");
    bench_cmp_show(o, &x->cmp);   /* 4.3: vs last / vs best */
    so_board_footer(o);
}

int bench_storage(const storage_cfg *cfg, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    stctx *x;
    char path[PATH_MAX + 64];
    int fd, t, k, rc = 0;
    uint64_t bytes;
    unsigned char *buf;
    time_t now = time(NULL);
    char params[300], res[256], dev[72];   /* (params: a 127-character model, the drive's name and the rest, whole) */
    if (why && wn) why[0] = 0;
    if (!(x = calloc(1, sizeof *x))) return -1;
    if (!storage_probe(cfg->dir, &x->w)) { if (why) snprintf(why, wn, "%s", x->w.problem); free(x); return -1; }
    if (x->w.usb && !cfg->allow_usb) {
        if (why) snprintf(why, wn, "the folder is on a USB drive; allow USB drives to test it");
        free(x);
        return -1;
    }
    bytes = (uint64_t)cfg->size_mb * 1000000ull / (1u << 20) * (1u << 20);   /* whole MiB */
    if (bytes < (8u << 20)) bytes = 8u << 20;
    if (x->w.free_bytes < (double)bytes * 2 + 512e6) {
        if (why) snprintf(why, wn, "not enough free space: the test needs %.1f GB free, there are %.1f GB", ((double)bytes * 2 + 512e6) / 1e9, x->w.free_bytes / 1e9);
        free(x);
        return -1;
    }
    x->def = cfg->profile ? st_light : st_std;
    x->profile = cfg->profile;
    x->secs = cfg->secs;
    x->size_mb = (double)bytes / 1e6;
    /* the test file: our own, created new (O_EXCL), unlinked at once so nothing is ever left behind */
    {
        int tries;
        fd = -1;
        for (tries = 0; tries < 20 && fd < 0; tries++) {
            snprintf(path, sizeof path, "%s/.srs-storage-test-%d-%d.tmp", x->w.folder, (int)getpid(), tries);
            fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_DIRECT | O_CLOEXEC, 0600);
            x->direct = fd >= 0;
            if (fd < 0 && errno == EINVAL) { fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600); x->direct = 0; }
            if (fd < 0 && errno != EEXIST) break;
        }
        if (fd < 0) { if (why) snprintf(why, wn, "cannot create the test file: %s", strerror(errno)); free(x); return -1; }
        unlink(path);
    }
    x->t_before = storage_temp_c(&x->w);
    /* fill the file once with incompressible data (reads must not hit unwritten, all-zero extents) */
    g_st_stage = "Creating the test file";
    if (posix_memalign((void **)&buf, 4096, 1u << 20)) { close(fd); free(x); return -1; }
    busy_begin(BUSY_IO_RUN);   /* 4.3: other programs busy during the run (a storage, network or GPU run) */
    busy_cond_begin(o, cond_drive(&x->w));   /* 4.3 Task 36: the run conditions with the tested drive (its I/O scheduler); stderr warning (CLI) */
    {
        uint64_t s = 0x243F6A8885A308D3ull, off;
        size_t i;
        for (off = 0; off < bytes && !(cancel && *cancel); off += 1u << 20) {
            for (i = 0; i < (1u << 20) / 8; i++) ((uint64_t *)buf)[i] = xs64(&s);
            if (pwrite(fd, buf, 1u << 20, (off_t)off) != (ssize_t)(1u << 20)) { x->err = errno; break; }
        }
        fdatasync(fd);
    }
    free(buf);
    for (t = 0; t < 3 && !x->err; t++)
        for (k = 0; k < 2 && !x->err; k++) {
            static char st[96];
            if (cancel && *cancel) { x->cancelled = 1; break; }
            snprintf(st, sizeof st, "%s (%s) %s", x->def[t].name, x->def[t].code, k ? "write" : "read");
            g_st_stage = st;
            if (!k && !x->direct) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
            run_test(fd, bytes, k, x->def[t].random, x->def[t].bs, x->def[t].qd, x->def[t].nt, cfg->secs, x->def[t].qd == 1 && x->def[t].nt == 1,
                     cancel, &x->r[t][k]);
            if (x->r[t][k].err) x->err = x->r[t][k].err;
            if (cancel && *cancel) { x->cancelled = 1; memset(&x->r[t][k], 0, sizeof x->r[t][k]); }
        }
    x->t_after = storage_temp_c(&x->w);
    close(fd);   /* the unlinked file's space is freed here */
    g_st_stage = "";
    strftime(x->when, sizeof x->when, "%Y-%m-%d %H:%M:%S", localtime(&now));
    dev_word(&x->w, dev, sizeof dev);
    snprintf(params, sizeof params, "drive=%s%s fs=%s size=%.0fMB seconds=%.1f profile=%s%s", x->w.model[0] ? x->w.model : x->w.disk, dev,
             x->w.fstype, x->size_mb, x->secs, x->profile ? "light" : "standard", x->direct ? "" : " buffered");
    {   /* 4.3: the average MB/s of each test (D-20's rows: "seq read", "seq write", "4K queued read" (Q32T16, Light Q8T4: the
           profile is in the options), "4K queued write", "4K Q1T1 read", "4K Q1T1 write"); a test a Stop cut short is 0
           (never saved); a run that ended in an I/O error saves nothing (its last test is cut short) */
        static const char *const tn[3] = { "seq", "4K queued", "4K Q1T1" };
        for (t = 0; t < 3; t++)
            for (k = 0; k < 2; k++) {
                char nm[48], lb[96], v[32];
                if (!(x->r[t][k].mbs > 0)) continue;
                snprintf(nm, sizeof nm, "%s %s", tn[t], k ? "write" : "read");
                snprintf(lb, sizeof lb, "%s (%s), %s", x->def[t].name, x->def[t].code, k ? "write" : "read");   /* the table's words */
                fmt_mbs(v, sizeof v, x->r[t][k].mbs);
                bench_cmp_add(&x->cmp, nm, lb, x->r[t][k].mbs, BENCH_HIGHER, "%s", v);
            }
        bench_cmp_run(&x->cmp, "storage", params, !x->err && !x->cancelled);   /* a Stopped run is compared, never saved */
    }
    bench_save_render("storage", st_render, x, o);
    snprintf(res, sizeof res, "seq %.0f/%.0f, 4K-%s %.0f/%.0f, 4K-Q1T1 %.1f/%.1f MB/s (read/write)%s", x->r[0][0].mbs, x->r[0][1].mbs,
             x->def[1].code, x->r[1][0].mbs, x->r[1][1].mbs, x->r[2][0].mbs, x->r[2][1].mbs, x->cancelled ? " STOPPED" : x->err ? " ERROR" : "");
    bench_history_add("storage", params, res);
    rc = x->cancelled ? 1 : x->err ? -2 : 0;
    if (x->err && why) snprintf(why, wn, "I/O error: %s", strerror(x->err));
    free(x);
    return rc;
}

/* ======================================================================
 * 4.2: SLC cache size - one long sequential write until the speed drops
 * ======================================================================
 * Safety (every rule is checked again by the run itself, not only by the question):
 *  - under tests (SRS_TESTING or SRS_TEST_BENCH_AUTO set) it refuses unless a test hook is active (a made-up speed
 *    trace that writes nothing, or a real write of at most 256 MiB);
 *  - the file system keeps 5 % of its size free (at least 20 GB, at most 50 GB): the most it writes is free - that margin (and 512 GB, and
 *    the user's own limit); free space is read again every second and the run stops when it falls below the margin;
 *  - the file is new (O_EXCL), unlinked at once (no name while it runs; the space comes back at the end, also after
 *    Stop, a crash or a kill), O_DIRECT (refused when the file system does not allow it: no buffered fallback) and
 *    NOCOW on btrfs (refused when the flag does not stick: compression or copy-on-write would fake the result);
 *  - the data is random (a pool seeded per run) with the file offset in every 4 KiB sector: nothing can be compressed
 *    or de-duplicated. */
enum { SR_DROP, SR_LIMIT, SR_LOW, SR_STOP, SR_ERR, SR_EOT, SR_MAXS };

typedef struct {
    storage_where w;
    slc_plan plan;
    int trace, trace_ms;           /* SRS_TEST_SLC_TRACE active; ms to sleep per virtual second */
    char trace_path[PATH_MAX];
    long max_mb;                   /* SRS_TEST_SLC_MAX_MB: a real write of at most this many MiB (0 = not set) */
    char disk_hook[64];            /* SRS_TEST_SLC_DISK */
    char model_hook[64];           /* SRS_TEST_SLC_MODEL: with the disk hook, the made-up drive's model (two drives of one model) */
} slc_run;

static int slc_testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

/* a whole, finite number >= 0 from a test variable; -1 = not set or not a number */
static double env_num(const char *name)
{
    const char *v = getenv(name);
    char *e;
    double d;
    if (!v || !*v) return -1;
    d = strtod(v, &e);
    return e != v && !*e && isfinite(d) && d >= 0 ? d : -1;
}

#define SLC_REFUSE(...) do { if (why && wn) snprintf(why, wn, __VA_ARGS__); return 0; } while (0)

/* the one step the question and the run share, so they always agree: 1 = ready, 0 = refused (why) */
static int slc_resolve(const slc_cfg *c, slc_run *r, char *why, size_t wn)
{
    const char *tr = NULL, *mx = NULL;
    double fs, fr, us, user_max, min_b = SLC_MIN_B;
    int ok;
    memset(r, 0, sizeof *r);
    if (why && wn) why[0] = 0;
    /* 1. fail closed: under tests nothing real runs unless a test hook is active (a hook needs SRS_TESTING=1) */
    if (slc_testing()) {
        tr = getenv("SRS_TEST_SLC_TRACE");
        mx = getenv("SRS_TEST_SLC_MAX_MB");
        if (tr && !*tr) tr = NULL;
        if (mx && !*mx) mx = NULL;
    }
    if ((getenv("SRS_TESTING") || getenv("SRS_TEST_BENCH_AUTO")) && !tr && !mx)
        SLC_REFUSE("test mode: a full SLC run is not allowed here");
    if (!c || !c->dir || !c->dir[0]) SLC_REFUSE("choose a folder on the drive to test");
    if (c->max_gb != 0 && !(c->max_gb >= 4 && c->max_gb <= 512)) SLC_REFUSE("the most to write must be 4 to 512 GB");
    /* 2. the hooks: a broken hook refuses, it never falls through to a real run */
    if (tr) {
        FILE *f = fopen(tr, "r");
        if (!f) SLC_REFUSE("cannot read the test trace %s", tr);
        fclose(f);
        r->trace = 1;
        snprintf(r->trace_path, sizeof r->trace_path, "%s", tr);
        fs = env_num("SRS_TEST_SLC_FS_GB");
        fr = env_num("SRS_TEST_SLC_FREE_GB");
        us = env_num("SRS_TEST_SLC_USED_GB");
        if (fs < 0 || fr < 0) SLC_REFUSE("a test trace needs SRS_TEST_SLC_FS_GB and SRS_TEST_SLC_FREE_GB (a made-up file system, in GB)");
        if (us < 0) us = fs > fr ? fs - fr : 0;
        {
            double ms = env_num("SRS_TEST_SLC_TRACE_MS");
            r->trace_ms = ms > 0 && ms <= 10000 ? (int)ms : 0;
        }
        {
            const char *dk = getenv("SRS_TEST_SLC_DISK");
            if (dk && *dk && strlen(dk) < sizeof r->disk_hook && strspn(dk, "abcdefghijklmnopqrstuvwxyz0123456789_-") == strlen(dk))
                snprintf(r->disk_hook, sizeof r->disk_hook, "%s", dk);
            dk = getenv("SRS_TEST_SLC_MODEL");
            if (dk && *dk && strlen(dk) < sizeof r->model_hook && strspn(dk, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _-") == strlen(dk))
                snprintf(r->model_hook, sizeof r->model_hook, "%s", dk);
        }
    } else if (mx) {
        char *e;
        long v = strtol(mx, &e, 10);
        if (e == mx || *e || v < 1 || v > 256) SLC_REFUSE("SRS_TEST_SLC_MAX_MB must be a whole number from 1 to 256");
        r->max_mb = v;
        fs = fr = us = 0;
    } else
        fs = fr = us = 0;
    /* 3. the probe (in trace mode only the names count: the folder has to exist, the drive check is not needed) */
    ok = storage_probe(c->dir, &r->w);
    if (r->trace) {
        if (!r->w.folder[0]) SLC_REFUSE("%s", r->w.problem[0] ? r->w.problem : "the folder does not exist");
        if (r->disk_hook[0]) {
            snprintf(r->w.disk, sizeof r->w.disk, "%s", r->disk_hook);
            snprintf(r->w.model, sizeof r->w.model, "%s", r->model_hook);   /* "" without the model hook */
            r->w.nmembers = 1;
            snprintf(r->w.member[0], sizeof r->w.member[0], "%s", r->disk_hook);
        }
    } else if (!ok)
        SLC_REFUSE("%s", r->w.problem[0] ? r->w.problem : "this folder cannot be tested");
    /* 4. USB only when allowed. O_DIRECT is checked when the file is created (refused there, before any byte is
       written, with no buffered fallback): only a real file can tell, and the question creates nothing. */
    if (r->w.usb && !c->allow_usb) SLC_REFUSE("the folder is on a USB drive; allow USB drives to test it");
    /* 5. the free space */
    if (!r->trace) {
        struct statvfs sv;
        if (statvfs(r->w.folder, &sv)) SLC_REFUSE("cannot read the free space of this folder: %s", strerror(errno));
        fs = (double)sv.f_blocks * sv.f_frsize;
        fr = (double)sv.f_bavail * sv.f_frsize;
        us = (double)(sv.f_blocks - sv.f_bfree) * sv.f_frsize;
    } else {
        fs *= 1e9; fr *= 1e9; us *= 1e9;
    }
    /* 6. the plan: margin, the most it may write */
    user_max = c->max_gb > 0 ? c->max_gb * 1e9 : 0;
    if (r->max_mb) { min_b = (double)r->max_mb * 1048576.0; user_max = min_b; }
    if (!slc_plan_make(fs, fr, us, user_max, min_b, &r->plan, why, wn)) return 0;
    r->plan.write_b = floor(r->plan.write_b / 1048576.0) * 1048576.0;   /* whole MiB: direct I/O needs aligned sizes */
    if (!(r->plan.write_b >= 1048576.0)) SLC_REFUSE("not enough free space for this test");
    return 1;
}

static void fmt_gb(char *b, size_t n, double bytes) { snprintf(b, n, bytes >= 10e9 ? "%.0f GB" : "%.1f GB", bytes / 1e9); }
/* the free-space margin in whole GB, rounded DOWN, for "at least N GB free" (25.6 GB -> 25); the 1e-6 keeps a whole number
   that floating point made a hair smaller, such as 24.999999999999996, from going down */
static double slc_margin_gb_down(double margin_b) { return floor(margin_b / 1e9 + 1e-6); }

/* 6000 -> "6,000" */
static void fmt_commas(char *b, size_t n, double v)
{
    char t[32];
    long long x = llround(v > 0 ? v : 0);
    int len, i, o = 0;
    snprintf(t, sizeof t, "%lld", x);
    len = (int)strlen(t);
    for (i = 0; i < len && o + 2 < (int)n; i++) {
        if (i && (len - i) % 3 == 0) b[o++] = ',';
        b[o++] = t[i];
    }
    b[o] = 0;
}

static void disk_model(const char *disk, char *out, size_t n)
{
    char p[PATH_MAX];
    snprintf(p, sizeof p, "/sys/block/%s/device/model", disk);
    rd1(p, out, n);
    if (!out[0]) { snprintf(p, sizeof p, "/sys/block/%s/device/name", disk); rd1(p, out, n); }
}

/* "<model> (nvme0n1), <model> (nvme1n1)": models and kernel names only, never a serial number */
static void members_text(const storage_where *w, char *out, size_t n)
{
    int i;
    size_t l = 0;
    out[0] = 0;
    for (i = 0; i < w->nmembers && l + 1 < n; i++) {
        char m[128];
        disk_model(w->member[i], m, sizeof m);
        if (m[0]) snprintf(out + l, n - l, "%s%s (%s)", i ? ", " : "", m, w->member[i]);
        else snprintf(out + l, n - l, "%s%s", i ? ", " : "", w->member[i]);
        l = strlen(out);
    }
}

static const char *slc_drive_name(const storage_where *w) { return w->model[0] ? w->model : w->disk[0] ? w->disk : "this drive"; }

/* 4.2: DRAM or DRAM-less, from the srs-root cache only (no root needed here, nothing is run). For an NVMe drive: the HMPRE line
   of nvme-idctrl-<disk>.txt or nvme-idctrl-<ctrl>.txt (ctrl = the disk without its "n<ns>" suffix), else the last
   "allocated N MiB host memory buffer" line of dmesg.txt, else unknown. Those files hold the drive's serial number: only
   the one number is read from them and nothing of them is ever printed or kept. */
static int dram_read_file(const char *name, char **txt)
{
    const char *p = so_root_file(name);
    char path[1200];
    if (!p) return 0;
    snprintf(path, sizeof path, "%s", p);   /* so_root_file has one static buffer */
    return rd_all(path, txt) >= 0 && *txt;
}

static void dram_facts(const char *disk, int *nvme, long *hmpre, long *hmb_mib)
{
    char ctrl[64], name[96], *t = NULL;
    const char *n;
    *nvme = 0; *hmpre = -1; *hmb_mib = -1;
    if (!disk || strncmp(disk, "nvme", 4)) return;
    *nvme = 1;
    snprintf(ctrl, sizeof ctrl, "%s", disk);
    for (n = disk + 4; *n >= '0' && *n <= '9'; n++) ;
    if (n > disk + 4 && *n == 'n' && (size_t)(n - disk) < sizeof ctrl) ctrl[n - disk] = 0;   /* nvme9n1 -> nvme9 */
    snprintf(name, sizeof name, "nvme-idctrl-%s.txt", disk);
    if (dram_read_file(name, &t)) { *hmpre = slc_parse_hmpre(t); free(t); t = NULL; }
    if (*hmpre < 0 && strcmp(ctrl, disk)) {
        snprintf(name, sizeof name, "nvme-idctrl-%s.txt", ctrl);
        if (dram_read_file(name, &t)) { *hmpre = slc_parse_hmpre(t); free(t); t = NULL; }
    }
    if (*hmpre < 0 && dram_read_file("dmesg.txt", &t)) { *hmb_mib = slc_parse_hmb_log(t, ctrl); free(t); }
}

/* "Drive memory (DRAM)" value for one disk */
static void storage_dram_line(const char *disk, char *out, size_t n)
{
    int nvme;
    long hmpre, hmb;
    dram_facts(disk, &nvme, &hmpre, &hmb);
    slc_dram_line(nvme, hmpre, hmb, out, n);
}

/* the short form for the history: "DRAM likely" (HMPRE = 0: no HMB asked for), "DRAM no (HMB 64 MiB)", "DRAM unknown",
   "DRAM not checked" */
static void storage_dram_short(const char *disk, char *out, size_t n)
{
    int nvme;
    long hmpre, hmb;
    dram_facts(disk, &nvme, &hmpre, &hmb);
    if (!nvme) snprintf(out, n, "DRAM not checked");
    else if (hmpre == 0) snprintf(out, n, "DRAM likely");
    else if (hmpre > 0 || hmb > 0) {
        char mib[32];
        if (hmpre > 0) {
            if (hmpre % 256 == 0) snprintf(mib, sizeof mib, "%ld MiB", hmpre / 256);
            else snprintf(mib, sizeof mib, "%.1f MiB", hmpre / 256.0);
        } else snprintf(mib, sizeof mib, "%ld MiB", hmb);
        snprintf(out, n, "DRAM no (HMB %s)", mib);
    } else snprintf(out, n, "DRAM unknown");
}

static void storage_dram_short_all(const storage_where *w, char *out, size_t n)
{
    int i;
    size_t l = 0;
    out[0] = 0;
    if (w->nmembers <= 1) { storage_dram_short(w->nmembers ? w->member[0] : w->disk, out, n); return; }
    for (i = 0; i < w->nmembers && l + 1 < n; i++) {
        char s[96];
        storage_dram_short(w->member[i], s, sizeof s);
        snprintf(out + l, n - l, "%s%s: %s", i ? "; " : "", w->member[i], s);
        l = strlen(out);
    }
}

int slc_ask_text(const slc_cfg *c, char *title, size_t tn, char *body, size_t bn)
{
    slc_run *r = calloc(1, sizeof *r);
    char why[512], wb[32], fb[32], mb[32];
    size_t l;
    if (title && tn) title[0] = 0;
    if (body && bn) body[0] = 0;
    if (!r) { if (body && bn) snprintf(body, bn, "out of memory"); return 0; }
    if (!slc_resolve(c, r, why, sizeof why)) {
        if (body && bn) snprintf(body, bn, "%s", why);
        free(r);
        return 0;
    }
    if (title && tn) snprintf(title, tn, "Start the SLC cache test on %s?", slc_drive_name(&r->w));
    if (!body || !bn) { free(r); return 1; }
    fmt_gb(wb, sizeof wb, r->plan.write_b);
    fmt_gb(fb, sizeof fb, r->plan.free_b);
    snprintf(mb, sizeof mb, "%.0f GB", slc_margin_gb_down(r->plan.margin_b));   /* "at least": rounded down */
    snprintf(body, bn,
             "SRS writes one long new file in %s on %s (%s, file system %s) until the drive's write speed drops, to find how "
             "much it writes at full speed (its SLC cache). It writes at most %s.\n\n"
             "This is a real write load: tens of GB written once means a little SSD wear. It needs that much free space while "
             "it runs (minutes, or longer on a slow drive): %s are free now, and at least %s always stay free.\n\n"
             "The file has no name while it runs and is gone at the end, also if the test is stopped or SRS crashes. Your files "
             "are not touched.\n\n"
             "It stops by itself about 15 s after the speed drops. Let the drive rest a few minutes afterwards. Until the next TRIM "
             "(fstrim, often once a week, unless the file system trims as it goes) the drive still counts the test's space as used, "
             "so a run soon after can find a smaller cache.",
             r->w.folder, slc_drive_name(&r->w), r->w.transport[0] ? r->w.transport : "unknown connection",
             r->w.fstype[0] ? r->w.fstype : "unknown", wb, fb, mb);
    l = strlen(body);
    if (r->w.nmembers > 1 && l + 1 < bn) {
        char m[600];
        members_text(&r->w, m, sizeof m);
        snprintf(body + l, bn - l, "\n\nThis folder's file system spreads over %d drives: %s. The result may mix them.", r->w.nmembers, m);
        l = strlen(body);
    }
    if (l + 1 < bn) {
        int i, nm = r->w.nmembers > 0 ? r->w.nmembers : 1;
        for (i = 0; i < nm && l + 1 < bn; i++) {
            const char *dk = r->w.nmembers > 0 ? r->w.member[i] : r->w.disk;
            char dl[300];
            storage_dram_line(dk, dl, sizeof dl);
            if (nm > 1) snprintf(body + l, bn - l, "%s%s: %s", i ? "\n" : "\n\nDrive memory:\n", dk, dl);
            else snprintf(body + l, bn - l, "\n\nDrive memory: %s", dl);
            l = strlen(body);
        }
    }
    if (r->w.rotational && l + 1 < bn)
        snprintf(body + l, bn - l, "\n\nThis is a hard disk: it has no SLC cache, so expect no drop; the test only fills space for a while.");
    l = strlen(body);
    if (r->w.usb && l + 1 < bn)   /* a USB hard disk gets both warnings */
        snprintf(body + l, bn - l, "\n\nThis is a USB drive: some USB enclosures drop off under heavy load. Make sure nothing important is open on it.");
    l = strlen(body);
    if (r->trace && l + 1 < bn) snprintf(body + l, bn - l, "\n\nTest mode: made-up speeds from a test trace; nothing is written.");
    free(r);
    return 1;
}

typedef struct {
    slc_run r;
    slc_knee *k;                   /* ~115 KB: on the heap */
    double written_b, free_end, t_before, t_max, cache_gb, cache_mbs, after_mbs;
    double secs;                   /* how long it wrote: real seconds (clock), or a test trace's virtual seconds (its lines) */
    int reason, err, direct, nocow;
    char when[32];
    bench_cmp cmp;                 /* 4.3 Task 20: vs last / vs best */
} slcctx;

static char g_slc_stage[2][128];
static int g_slc_si;
static void slc_stage(double gb, double mbs)
{
    int i = g_slc_si ^= 1;   /* two buffers: the window reads the other one while this one is written */
    snprintf(g_slc_stage[i], sizeof g_slc_stage[i], "SLC cache test: %.1f GB written, %.0f MB/s now", gb, mbs);
    g_st_stage = g_slc_stage[i];
}

static void slc_reason_text(const slcctx *x, char *b, size_t n)
{
    switch (x->reason) {
    case SR_DROP: snprintf(b, n, "the speed stayed below 60 %% of the cache speed for 15 s"); break;
    /* the cap, or (another program filled the drive) all it could write while keeping the margin: what was written */
    case SR_LIMIT: snprintf(b, n, "the most SRS may write here (%.1f GB)", x->written_b / 1e9); break;
    case SR_LOW: {   /* free < margin; shown so the two never look equal after rounding. Whole GB only when the margin is a
                        whole number of GB (20 or 50 GB): a margin such as 25.6 GB is shown with its tenth, never as 26 */
        double mg = x->r.plan.margin_b / 1e9, mt = ceil(x->r.plan.margin_b / 1e8 - 1e-6), ft = floor(x->free_end / 1e8);
        if (fabs(mg - round(mg)) < 1e-6 && floor(x->free_end / 1e9) < round(mg))
            snprintf(b, n, "free space fell to %.0f GB, below the %.0f GB this test keeps free", floor(x->free_end / 1e9), round(mg));
        else {
            if (ft >= mt) mt = ceil(x->r.plan.margin_b / 1e8);   /* the 1e-6 made them meet: plain ceil (free < margin) */
            snprintf(b, n, "free space fell to %.1f GB, below the %.1f GB this test keeps free", ft / 10, mt / 10);
        }
        break;
    }
    case SR_STOP: snprintf(b, n, "you pressed Stop"); break;
    case SR_ERR: snprintf(b, n, "an I/O error (%s)", strerror(x->err ? x->err : EIO)); break;
    case SR_EOT: snprintf(b, n, "end of the test trace"); break;
    default: snprintf(b, n, "the longest run SRS records (2 hours)"); break;
    }
}

/* how long the slowdown at the end of a run was seen (slc_knee_finish): the judged seconds below - the same count as the
   5-s and 15-s rules (each second judged on the last 3), so it is always 5 to 14 */
static int slc_end_secs(const slc_knee *k) { return k->below; }

static void slc_render(srs_out *o, void *cv)
{
    static const int tabs2[] = { 210 }, tabs3[] = { 110, 230 };
    slcctx *x = cv;
    const slc_knee *k = x->k;
    char a[32], b[32], why[200];
    int found = k->found, step, i, io_err = x->reason == SR_ERR || x->err;
    so_siv_header(o, "SLC cache size (how much the drive writes at full speed before it slows down)");
    bench_busy_note(o);   /* 4.3: another program was busy - under the title */
    so_tabs(o, tabs2, 1);
    if (found) so_kvf(o, "Today's cache size", C_GREEN, "about %.1f GB written before the speed dropped (at %.0f %% full)", x->cache_gb, x->r.plan.used_pct);
    else so_kvf(o, "Today's cache size", C_ORANGE, "no drop found in %.1f GB written", x->written_b / 1e9);
    fmt_commas(a, sizeof a, x->cache_mbs);
    if (found) {
        fmt_commas(b, sizeof b, x->after_mbs);
        so_kvf(o, "Speed in the cache", C_VALUE, "%s MB/s", a);
        so_kvf(o, "Speed after it", C_VALUE, "%s MB/s (writing straight to the flash)", b);
        if (k->end) {   /* found by slc_knee_finish: the run ended before the 15 s that make a drop sure */
            const char *how = x->reason == SR_LIMIT ? "reached the most SRS may write here" : x->reason == SR_LOW ? "ran low on free space" :
                              x->reason == SR_STOP ? "was stopped" : x->reason == SR_EOT ? "reached the end of the test trace" :
                              "reached its 2-hour limit";
            so_kvf(o, "Less certain", C_ORANGE, "the slowdown was seen for only %d s because the test %s, so this size is less "
                   "certain (a drop counts as sure after %d s below 60 %% of the cache speed)", slc_end_secs(k), how, SLC_DROP_SECS);
        }
    } else {   /* no drop: the reference speed (the best 5 s), and the speed at the end, so a slowdown still shows */
        if (slc_knee_has_best(k)) so_kvf(o, "Speed in the cache", C_VALUE, "%s MB/s (the best %d seconds; no drop was found)", a, SLC_REF_WIN);
        else so_kvf(o, "Speed in the cache", C_VALUE, "%s MB/s (the average of the whole run, which had fewer than %d whole seconds; "
                    "no drop was found)", a, SLC_REF_WIN);
        if (k->n > SLC_REF_WIN) {
            double e = slc_knee_end_mbs(k);
            int slow = e < SLC_DROP_FRAC * x->cache_mbs;
            fmt_commas(b, sizeof b, e);
            /* after an I/O error the slow end was left out on purpose (it may have lasted long enough): no reason given */
            so_kvf(o, "Speed at the end", slow ? C_ORANGE : C_VALUE, "%s MB/s (the last %d s)%s", b, SLC_REF_WIN,
                   slow && !io_err ? ": slower than in the cache, but not for long enough to count as the drop" : "");
        }
        so_kv(o, "Speed after it", C_VALUE, "not reached");
    }
    so_kvf(o, "File system full at start", C_VALUE, "%.0f %% (%.0f of %.0f GB used, %.0f GB free)", x->r.plan.used_pct,
           x->r.plan.used_b / 1e9, x->r.plan.fs_b / 1e9, x->r.plan.free_b / 1e9);
    {   /* whole seconds, rounded to the nearest; a short real run that wrote something shows at least 1 s */
        int ws = (int)lround(x->secs);
        if (ws < 1 && x->written_b > 0) ws = 1;
        so_kvf(o, "Written", C_VALUE, "%.1f GB in %d s; SRS kept at least %.0f GB free", x->written_b / 1e9, ws,
               slc_margin_gb_down(x->r.plan.margin_b));
    }
    slc_reason_text(x, why, sizeof why);
    so_kv(o, "Stopped because", x->reason == SR_STOP || x->reason == SR_ERR || x->reason == SR_LOW ? C_ORANGE : C_VALUE, why);
    if (x->err) so_kvf(o, "Error", C_RED, "%s", strerror(x->err));
    if (x->r.w.nmembers > 1) {
        char m[600];
        members_text(&x->r.w, m, sizeof m);
        so_kvf(o, "Drives under this folder", C_ORANGE, "%d: %s. The file system spreads its writes over all of them, so the result may mix them",
               x->r.w.nmembers, m);
    }
    so_kv(o, "Drive", C_VALUE, x->r.w.model[0] ? x->r.w.model : x->r.w.disk[0] ? x->r.w.disk : "unknown");
    {
        int nm = x->r.w.nmembers > 0 ? x->r.w.nmembers : 1;
        for (i = 0; i < nm; i++) {
            const char *dk = x->r.w.nmembers > 0 ? x->r.w.member[i] : x->r.w.disk;
            char dl[300];
            storage_dram_line(dk, dl, sizeof dl);
            if (nm > 1) so_kvf(o, "Drive memory (DRAM)", C_VALUE, "%s: %s", dk, dl);
            else so_kv(o, "Drive memory (DRAM)", C_VALUE, dl);
        }
    }
    so_kvf(o, "Connection", C_VALUE, "%s%s", x->r.w.transport[0] ? x->r.w.transport : "unknown", x->r.w.removable ? ", removable" : "");
    so_kvf(o, "Folder", C_VALUE, "%s (%s, mounted at %s)", x->r.w.folder, x->r.w.fstype[0] ? x->r.w.fstype : "unknown",
           x->r.w.mount[0] ? x->r.w.mount : "unknown");
    so_kv(o, "Test file", C_VALUE, x->r.trace ? "test mode: made-up speeds, nothing was written" :
          "one new file with no name, direct I/O, random data that cannot be compressed, NOCOW on btrfs; gone at the end");
    if (x->t_before > 0) so_kvf(o, "Drive temperature", C_VALUE, "%.0f °C before, highest %.0f °C", x->t_before, x->t_max);
    so_kv(o, "Run", C_GRAY, x->when);
    so_kv(o, "Build", C_GRAY, bench_build_tag());
    step = (k->n + 59) / 60;
    if (step < 5) step = 5;
    if (k->n > 0) {
        so_par(o);
        so_tabs(o, tabs3, 2);
        so_row(o, 3, (const char *const[]){ "Written", "Speed", "" }, (const int[]){ C_LABEL, C_LABEL, C_LABEL });
        {   /* each row: the average speed since the row before (slc_rows: a short last row is folded into the one before) */
            int rend[SLC_MAXS / 5 + 8];
            double rmbs[SLC_MAXS / 5 + 8];
            int nr = slc_rows(k, step, rend, rmbs, (int)(sizeof rend / sizeof rend[0]));
            for (i = 0; i < nr; i++) {
                int e = rend[i], knee = found && e == k->knee;
                snprintf(a, sizeof a, "%.1f GB", k->gb[e]);
                fmt_commas(b, sizeof b, rmbs[i]);
                strcat(b, " MB/s");
                so_row(o, 3, (const char *const[]){ a, b, knee ? "the speed dropped here" : "" },
                       (const int[]){ C_VALUE, found && e >= k->knee ? C_ORANGE : C_GREEN, C_ORANGE });
            }
        }
    }
    so_par(o);
    {
        int slow_end = !found && !io_err && k->n > SLC_REF_WIN && slc_knee_end_mbs(k) < SLC_DROP_FRAC * x->cache_mbs;
        char note[1800 + sizeof x->r.w.mount];
        snprintf(note, sizeof note,
                 "Most SSDs first write into a fast part of their flash used as SLC (one bit per cell), then slow down to the "
                 "speed they can write straight to the flash. The fast part (a dynamic SLC cache) shrinks as the drive fills, so "
                 "this is today's size at %.0f %% full, not a fixed figure of the drive. Let the drive rest a few minutes before "
                 "other write tests: it moves the data out of the cache in the background. Until the next TRIM the drive also "
                 "counts the deleted test file as used, so its cache can be smaller and a new run can find less: a file system "
                 "mounted with discard trims as it goes; otherwise Linux usually trims once a week (fstrim.timer), or run "
                 "sudo fstrim -v %s yourself (SRS never runs it). A drop can also come from heat (see the highest temperature). "
                 "Each row of the table is the average speed since the row before it (every %d s, and where the speed dropped; "
                 "a last part shorter than 2 s is added to the row before, never across the drop). 1 GB = 1,000,000,000 bytes, 1 MB/s = 1,000,000 bytes per second.%s",
                 x->r.plan.used_pct, x->r.w.mount[0] ? x->r.w.mount : "MOUNT-POINT", step,
                 found ? "" : slow_end ?
                 " No drop was found: the speed fell at the end, but not for long enough to count; a longer run would likely "
                 "find the drop there." :
                 !io_err && (x->reason == SR_LIMIT || x->reason == SR_MAXS || x->reason == SR_LOW) ?
                 " No drop was found: today's cache is larger than what SRS may write here, or this drive writes at one speed at this fill level." :
                 " No drop was found before the test ended, so today's cache size is not known.");
        so_note(o, note);
    }
    bench_cmp_show(o, &x->cmp);   /* 4.3: vs last / vs best */
    so_board_footer(o);
}

/* trace mode (tests): one line per virtual second, "MBps [free_GB]" or "ERR"; nothing is opened for writing */
static void slc_trace_loop(slcctx *x, volatile int *cancel)
{
    FILE *f = fopen(x->r.trace_path, "r");
    char l[160];
    double written = 0, wb = x->r.plan.write_b;
    if (!f) { x->err = EIO; x->reason = SR_ERR; return; }
    for (;;) {
        double mbs = 0, fgb = 0, add, free_now;
        int nf, at_cap = 0, kr;
        if (cancel && *cancel) { x->reason = SR_STOP; break; }
        if (!fgets(l, sizeof l, f)) { x->reason = SR_EOT; break; }
        l[strcspn(l, "\r\n")] = 0;
        if (!l[0]) continue;
        if (!strncmp(l, "ERR", 3)) { x->err = EIO; x->reason = SR_ERR; break; }
        nf = sscanf(l, "%lf %lf", &mbs, &fgb);
        if (nf < 1 || !(mbs >= 0) || !isfinite(mbs)) continue;
        add = mbs * 1e6;
        if (written + add >= wb) { add = wb - written; at_cap = 1; }   /* the final second is clipped at the write limit */
        if (at_cap && add < mbs * 1e6) {   /* a part of a second, like a real run's last interval */
            double part = add / (mbs * 1e6);
            kr = slc_knee_add_part(x->k, mbs, (written + add) / 1e9, part);
            if (kr == 2) { x->reason = SR_MAXS; break; }
            x->secs += part;
        } else {
            kr = slc_knee_add(x->k, mbs, (written + add) / 1e9);
            if (kr == 2) { x->reason = SR_MAXS; break; }   /* sample not kept */
            x->secs += 1;   /* one trace line = one virtual second */
        }
        written += add;
        x->written_b = written;
        free_now = nf >= 2 ? fgb * 1e9 : x->r.plan.free_b - written;
        slc_stage(written / 1e9, mbs);
        if (kr == 1) { x->reason = SR_DROP; break; }
        if (at_cap) { x->reason = SR_LIMIT; break; }
        if (free_now < x->r.plan.margin_b) { x->free_end = free_now; x->reason = SR_LOW; break; }
        for (int ms = 0; ms < x->r.trace_ms && !(cancel && *cancel); ms += 10) {
            struct timespec d = { 0, 10000000L };
            nanosleep(&d, NULL);
        }
    }
    fclose(f);
}

/* the real write: see slc_real_run below */
static int slc_real_run(slcctx *x, volatile int *cancel, char *why, size_t wn);

int bench_storage_slc(const slc_cfg *c, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    slcctx *x;
    time_t now = time(NULL);
    char params[300], res[400], gbw[32], dram[300], dev[72];
    int rc;
    if (why && wn) why[0] = 0;
    if (!(x = calloc(1, sizeof *x)) || !(x->k = malloc(sizeof *x->k))) {
        if (x) free(x);
        if (why && wn) snprintf(why, wn, "out of memory");
        return -1;
    }
    slc_knee_init(x->k);
    if (!slc_resolve(c, &x->r, why, wn)) { free(x->k); free(x); return -1; }
    x->t_before = x->t_max = storage_temp_c(&x->r.w);
    busy_begin(BUSY_IO_RUN);   /* 4.3: other programs busy during the run (a storage, network or GPU run) */
    busy_cond_begin(o, cond_drive(&x->r.w));   /* 4.3 Task 36: the run conditions with the tested drive (its I/O scheduler); stderr warning (CLI) */
    if (x->r.trace) slc_trace_loop(x, cancel);
    else if (slc_real_run(x, cancel, why, wn) < 0) { busy_end(NULL); g_st_stage = ""; free(x->k); free(x); return -1; }
    g_st_stage = "";
    /* the run ended first (the write limit, Stop, the margin, ...): a slowdown of 5 s or more at its end still counts,
       marked less certain; an I/O error's last seconds say nothing about the cache (also when Stop was pressed too: the
       reason stays SR_STOP, the error is in x->err) */
    if (x->reason != SR_DROP && x->reason != SR_ERR && !x->err) slc_knee_finish(x->k);
    slc_knee_result(x->k, &x->cache_gb, &x->cache_mbs, &x->after_mbs);
    strftime(x->when, sizeof x->when, "%Y-%m-%d %H:%M:%S", localtime(&now));
    dev_word(&x->r.w, dev, sizeof dev);
    snprintf(params, sizeof params, "drive=%s%s fs=%s full=%.0f%% max=%.0fGB", x->r.w.model[0] ? x->r.w.model : x->r.w.disk[0] ? x->r.w.disk : "unknown", dev,
             x->r.w.fstype[0] ? x->r.w.fstype : "unknown", x->r.plan.used_pct, x->r.plan.write_b / 1e9);
    if (x->r.w.nmembers > 1) snprintf(params + strlen(params), sizeof params - strlen(params), " devices=%d", x->r.w.nmembers);
    if (x->r.trace) snprintf(params + strlen(params), sizeof params - strlen(params), " test-trace");
    /* 4.3: D-20's rows, only when the drop was found (no drop = the cache size is not known): "cache size" (GB), "cache
       speed" and "after cache speed" (MB/s), all higher is better; a run that ended in an I/O error or was stopped (its
       after-cache speed is a short sample) saves nothing - it is still compared. The
       options key drops full= and max= (they change from run to run on their own) */
    if (x->k->found) {
        bench_cmp_add(&x->cmp, "cache size", "Today's cache size", x->cache_gb, BENCH_HIGHER, "%.1f GB", x->cache_gb);
        bench_cmp_add(&x->cmp, "cache speed", "Speed in the cache", x->cache_mbs, BENCH_HIGHER, "%.0f MB/s", x->cache_mbs);
        bench_cmp_add(&x->cmp, "after cache speed", "Speed after it", x->after_mbs, BENCH_HIGHER, "%.0f MB/s", x->after_mbs);
    }
    bench_cmp_run(&x->cmp, "storage-slc", params, x->reason != SR_ERR && x->reason != SR_STOP && !x->err);
    bench_save_render("storage-slc", slc_render, x, o);
    snprintf(gbw, sizeof gbw, "%.1f", x->written_b / 1e9);
    if (x->k->found) snprintf(res, sizeof res, "cache %.1f GB, %.0f -> %.0f MB/s", x->cache_gb, x->cache_mbs, x->after_mbs);
    else if (slc_knee_has_best(x->k)) snprintf(res, sizeof res, "no drop in %s GB, best %.0f MB/s, end %.0f MB/s", gbw, x->cache_mbs, slc_knee_end_mbs(x->k));
    else snprintf(res, sizeof res, "no drop in %s GB, %.0f MB/s", gbw, x->cache_mbs);   /* fewer than 5 whole seconds: its average */
    if (x->k->end) snprintf(res + strlen(res), sizeof res - strlen(res), ", slowdown seen only %d s", slc_end_secs(x->k));
    snprintf(res + strlen(res), sizeof res - strlen(res), "%s", x->reason == SR_STOP ? " STOPPED" : x->reason == SR_ERR ? " ERROR" :
             x->reason == SR_LOW ? " LOW SPACE" : "");
    storage_dram_short_all(&x->r.w, dram, sizeof dram);
    snprintf(res + strlen(res), sizeof res - strlen(res), ", %s", dram);
    bench_history_add("storage-slc", params, res);
    rc = x->reason == SR_STOP ? 1 : x->reason == SR_ERR ? -2 : 0;
    if (rc == -2 && why && wn) snprintf(why, wn, "I/O error: %s", strerror(x->err ? x->err : EIO));
    free(x->k);
    free(x);
    return rc;
}

/* ---- the real write ---- */
#define SLC_BS (1u << 20)          /* 1 MiB per request */
#define SLC_SLOTS 8                /* requests in flight */
#define SLC_POOL (64u << 20)       /* random data, generated once per run */

typedef struct {
    int fd;
    aio_context_t ctx;
    unsigned char *pool, *bufs;
    uint64_t write_b;              /* the most it may write (plan, whole MiB) */
    _Atomic uint64_t done;         /* bytes on the drive */
    _Atomic uint64_t limit;        /* set every second by the main loop: min(write_b, done + free - margin) */
    _Atomic uint64_t next;         /* the next offset to write (done + in flight) */
    _Atomic int held_now;          /* nothing in flight, waiting on the limit */
    _Atomic int held_seen;         /* waited on the limit at some point since the main loop last looked */
    _Atomic int stop, finished, err;
    _Atomic uint64_t t_last_us;    /* when the last write completed (now_s() in microseconds): times the run's last interval */
} slc_writer;

/* sequential 1 MiB writes at increasing offsets up to min(write_b, limit), SLC_SLOTS in flight */
static void *slc_writer_main(void *arg)
{
    slc_writer *s = arg;
    struct iocb cb[SLC_SLOTS], *cbp[SLC_SLOTS];
    struct io_event ev[SLC_SLOTS];
    int busy[SLC_SLOTS] = { 0 }, inflight = 0, i, err = 0;
    uint64_t next = 0, pool_off = 0;
    memset(cb, 0, sizeof cb);
    for (i = 0; i < SLC_SLOTS; i++) {
        cb[i].aio_fildes = (uint32_t)s->fd;
        cb[i].aio_lio_opcode = IOCB_CMD_PWRITE;
        cb[i].aio_buf = (uint64_t)(uintptr_t)(s->bufs + (size_t)i * SLC_BS);
        cb[i].aio_nbytes = SLC_BS;
        cb[i].aio_data = (uint64_t)i;
        cbp[i] = &cb[i];
    }
    for (;;) {
        int stop = atomic_load(&s->stop);
        uint64_t lim = atomic_load(&s->limit);
        struct timespec to = { 0, 200000000L };
        long n, k;
        if (lim > s->write_b) lim = s->write_b;
        for (i = 0; !stop && !err && i < SLC_SLOTS; i++) {
            unsigned char *b = s->bufs + (size_t)i * SLC_BS;
            uint64_t sec;
            if (busy[i]) continue;
            if (next + SLC_BS > lim) break;   /* the cap, or the free-space limit */
            memcpy(b, s->pool + pool_off, SLC_BS);
            pool_off = (pool_off + SLC_BS) % SLC_POOL;
            for (sec = 0; sec < SLC_BS; sec += 4096) { uint64_t v = next + sec; memcpy(b + sec, &v, sizeof v); }   /* unique sectors */
            cb[i].aio_offset = (int64_t)next;
            if (io_submit_(s->ctx, 1, &cbp[i]) != 1) { err = errno ? errno : EIO; break; }
            busy[i] = 1;
            inflight++;
            next += SLC_BS;
            atomic_store(&s->next, next);
            atomic_store(&s->held_now, 0);
        }
        if (!inflight) {
            struct timespec d = { 0, 10000000L };
            if (stop || err || next >= s->write_b) break;
            atomic_store(&s->held_seen, 1);   /* held back by the free-space limit: the main loop decides (slc_space_step) */
            atomic_store(&s->held_now, 1);
            nanosleep(&d, NULL);
            continue;
        }
        n = io_getevents_(s->ctx, 1, SLC_SLOTS, ev, &to);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (!err) err = errno;
            break;   /* io_destroy (main) waits for what is still in flight */
        }
        for (k = 0; k < n; k++) {
            int slot = (int)ev[k].data;
            if (ev[k].res < 0) { if (!err) err = (int)-ev[k].res; }
            else {
                atomic_fetch_add(&s->done, (uint64_t)ev[k].res);
                if ((uint64_t)ev[k].res != SLC_BS && !err) err = EIO;   /* a short write */
            }
            if (slot >= 0 && slot < SLC_SLOTS && busy[slot]) { busy[slot] = 0; inflight--; }
        }
        if (n > 0) atomic_store(&s->t_last_us, (uint64_t)(now_s() * 1e6));
    }
    atomic_store(&s->err, err);
    atomic_store(&s->finished, 1);
    return NULL;
}

/* after open(O_CREAT|O_EXCL|O_DIRECT) failed with EINVAL, some kernels have already created the (empty) file: remove it
   only when it is ours - a new, empty, regular file with one link, owned by this user */
static void slc_remove_failed(const char *path)
{
    struct stat st;
    if (!lstat(path, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() && st.st_size == 0 && st.st_nlink == 1) unlink(path);
}

/* 0 = ran (x filled), -1 = not started (why); nothing is written before every check has passed */
static int slc_real_run(slcctx *x, volatile int *cancel, char *why, size_t wn)
{
    char path[PATH_MAX + 64];
    int fd = -1, tries, e, writer_err;
    slc_writer *s;
    pthread_t th;
    uint64_t seed = 0;
    double tl, t0;
    uint64_t bl = 0;
    /* 1. the file: new (O_EXCL), direct I/O required, unlinked at once */
    for (tries = 0; tries < 20; tries++) {
        snprintf(path, sizeof path, "%s/.srs-slc-test-%d-%d.tmp", x->r.w.folder, (int)getpid(), tries);
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_DIRECT | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0 || errno != EEXIST) break;
    }
    if (fd < 0) {
        e = errno;
        if (e == EINVAL) {
            slc_remove_failed(path);
            if (why && wn) snprintf(why, wn, "this file system does not allow direct I/O (O_DIRECT), which this test needs");
        } else if (why && wn) snprintf(why, wn, "cannot create the test file: %s", strerror(e));
        return -1;
    }
    if (unlink(path)) {   /* a name that stays could outlive a crash: refuse */
        e = errno;
        close(fd);
        unlink(path);
        if (why && wn) snprintf(why, wn, "cannot remove the test file's name: %s", strerror(e));
        return -1;
    }
    x->direct = 1;
    /* 2. NOCOW on btrfs: copy-on-write and compression would fake the result; a flag that does not stick refuses */
    if (!strcmp(x->r.w.fstype, "btrfs")) {
        int fl = 0;
        if (!ioctl(fd, FS_IOC_GETFLAGS, &fl)) {
            fl |= FS_NOCOW_FL;
            if (!ioctl(fd, FS_IOC_SETFLAGS, &fl)) {
                fl = 0;
                x->nocow = !ioctl(fd, FS_IOC_GETFLAGS, &fl) && (fl & FS_NOCOW_FL);
            }
        }
        if (!x->nocow) {
            close(fd);
            if (why && wn) snprintf(why, wn, "could not mark the test file NOCOW (chattr +C)");
            return -1;
        }
    }
    if (slc_testing()) fprintf(stderr, "SRS-TEST: slc direct=%d nocow=%d fs=%s\n", x->direct, x->nocow, x->r.w.fstype);
    /* 3. random data, seeded per run */
    if (!(s = calloc(1, sizeof *s)) || !(s->pool = malloc(SLC_POOL)) || posix_memalign((void **)&s->bufs, 4096, (size_t)SLC_SLOTS * SLC_BS)) {
        if (s) { free(s->pool); free(s); }
        close(fd);
        if (why && wn) snprintf(why, wn, "out of memory");
        return -1;
    }
    if (getrandom(&seed, sizeof seed, 0) != (ssize_t)sizeof seed) seed = (uint64_t)time(NULL) ^ ((uint64_t)getpid() << 32);
    if (!seed) seed = 0x9E3779B97F4A7C15ull;
    for (size_t i = 0; i < SLC_POOL / 8; i++) ((uint64_t *)s->pool)[i] = xs64(&seed);
    s->fd = fd;
    s->write_b = (uint64_t)x->r.plan.write_b;
    atomic_store(&s->limit, s->write_b);
    if (io_setup_(SLC_SLOTS, &s->ctx)) {
        e = errno;
        close(fd);
        free(s->pool); free(s->bufs); free(s);
        if (why && wn) snprintf(why, wn, "cannot start Linux AIO: %s", strerror(e));
        return -1;
    }
    if (pthread_create(&th, NULL, slc_writer_main, s)) {
        io_destroy_(s->ctx);
        close(fd);
        free(s->pool); free(s->bufs); free(s);
        if (why && wn) snprintf(why, wn, "cannot start the writer thread");
        return -1;
    }
    /* 4. one sample per second: the free space (slc_space_step), the drop, the cap, Stop */
    tl = t0 = now_s();
    for (;;) {
        struct timespec d = { 0, 50000000L };
        double t, dt, fnow = 0, lim = 0;
        uint64_t b;
        int fin, us, sec, use = 1, sp = SLC_SP_GO;
        nanosleep(&d, NULL);
        t = now_s();
        fin = atomic_load(&s->finished);   /* first: a writer that finishes between the two loads still has all its bytes in b */
        b = atomic_load(&s->done);
        us = cancel && *cancel;
        dt = t - tl;
        sec = dt >= 1.0;
        if (!sec && !fin && !us) continue;
        if (sec) {
            struct statvfs sv;
            if (statvfs(x->r.w.folder, &sv)) { x->err = errno ? errno : EIO; x->reason = SR_ERR; break; }
            fnow = (double)sv.f_bavail * sv.f_frsize;
            /* raised as well as lowered every second; an idle writer's second is no speed sample */
            sp = slc_space_step((double)b, (double)atomic_load(&s->next), atomic_load(&s->held_now), atomic_exchange(&s->held_seen, 0),
                                fnow, x->r.plan.margin_b, (double)s->write_b, &lim, &use);
            atomic_store(&s->limit, (uint64_t)lim);
        } else
            use = !atomic_exchange(&s->held_seen, 0);
        if (fin) {   /* the writer is done: time its last interval to its last completed write, not to this loop's poll */
            double tw = (double)atomic_load(&s->t_last_us) / 1e6;
            if (tw > tl && tw < t) dt = tw - tl;
        }
        if (sec) {   /* a whole second */
            double mbs = dt > 0 ? (double)(b - bl) / 1e6 / dt : 0;
            int kr = use ? slc_knee_add(x->k, mbs, (double)b / 1e9) : 0;
            if (kr == 2) { x->reason = SR_MAXS; break; }
            slc_stage((double)b / 1e9, mbs);
            tl = t;
            bl = b;
            if (kr == 1) { x->reason = SR_DROP; break; }
        } else if (b > bl) {
            /* the run ended between two whole seconds (the writer finished, or Stop): the last, partial interval, timed as
               above (the moments until this loop noticed, up to 50 ms, never count as writing time; fdatasync and close
               come after this loop and are in no sample). Shorter than SLC_PART_MIN s: merged into the sample before it */
            double pd = dt > 1 ? 1 : dt, mbs = dt > 0 ? (double)(b - bl) / 1e6 / dt : 0;
            int kr;
            kr = use && pd > 0 ? slc_knee_add_part(x->k, mbs, (double)b / 1e9, pd) : 0;
            if (kr == 2) { x->reason = SR_MAXS; break; }
            tl = t;
            bl = b;
            if (kr == 1) { x->reason = SR_DROP; break; }
        }
        if (sec) {
            double tc = storage_temp_c(&x->r.w);
            if (tc > x->t_max) x->t_max = tc;
        }
        if (fin) { x->reason = atomic_load(&s->err) ? SR_ERR : SR_LIMIT; break; }
        if (sp == SLC_SP_LOW) { x->free_end = fnow; x->reason = SR_LOW; break; }
        if (sp == SLC_SP_LIMIT) { x->reason = SR_LIMIT; break; }   /* free space still >= the margin: it wrote the most it may */
        if (us) { x->reason = SR_STOP; break; }
    }
    x->secs = now_s() - t0;   /* the clock time it wrote (seconds the writer waited included), not the number of speed samples */
    atomic_store(&s->stop, 1);
    if ((e = pthread_join(th, NULL))) {
        /* cannot happen with a joinable thread of our own; if it does, the writer may still use s and fd: keep both
           (the unlinked file's space comes back when the process ends) and report an error */
        x->written_b = (double)atomic_load(&s->done);
        x->err = e;
        x->reason = SR_ERR;
        return 0;
    }
    io_destroy_(s->ctx);
    x->written_b = (double)atomic_load(&s->done);
    writer_err = atomic_load(&s->err);
    if (writer_err && !x->err) x->err = writer_err;
    if (x->err && x->reason != SR_STOP) x->reason = SR_ERR;
    if (fdatasync(fd)) {   /* the data did not all reach the drive: an I/O error result */
        if (!x->err) x->err = errno ? errno : EIO;
        x->reason = SR_ERR;
    }
    close(fd);   /* the unlinked file's space comes back here */
    free(s->pool); free(s->bufs); free(s);
    return 0;
}


#else   /* not Linux */
const char *storage_stage(void) { return ""; }
int storage_probe(const char *dir, storage_where *w) { (void)dir; memset(w, 0, sizeof *w); snprintf(w->problem, sizeof w->problem, "Linux only"); return 0; }
double storage_temp_c(const storage_where *w) { (void)w; return 0; }
int bench_storage(const storage_cfg *cfg, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    (void)cfg; (void)o; (void)cancel;
    if (why) snprintf(why, wn, "Linux only");
    return -1;
}
int bench_storage_slc(const slc_cfg *c, srs_out *o, volatile int *cancel, char *why, size_t wn)
{
    (void)c; (void)o; (void)cancel;
    if (why && wn) snprintf(why, wn, "Linux only");
    return -1;
}
int slc_ask_text(const slc_cfg *c, char *title, size_t tn, char *body, size_t bn)
{
    (void)c;
    if (title && tn) title[0] = 0;
    if (body && bn) snprintf(body, bn, "Linux only");
    return 0;
}
#endif
