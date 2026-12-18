/* burnerd_hwread.c - srs-burnerd's CPU hardware reads (SRS 4.0 "see everything", chain C, tasks 9 - 11). See burnerd_hwread.h.
 *
 * READ ONLY. Every PM-table or SMN access here runs under cs_smu_lock (cpu_smu.c's smu_mu, the one SMU lock of the service).
 * smu_mu is a leaf lock: this file's own cache locks are taken before it, srs-root's SMN lock file is waited for before it,
 * and nothing waits on a socket or sleeps while it is held.
 *
 * msr_read (task 10) takes no lock of the SMU and opens no file: it preads the descriptors systemd opened read-only (OpenFile=).
 *
 * ec_read (task 11) takes no lock of the SMU either: it opens ec_sys's debugfs file O_RDONLY, reads the 256 bytes and closes it at
 * once (a descriptor kept open would hold the module and stop srs-root from unloading it). Nothing here ever opens it for writing,
 * writes register 0xFF (the bank register: that belongs to the board's own EC driver) or any other one.
 *
 * nvme_ps_read (4.2.2, burnerd_nvme.c) opens each /dev/nvmeN O_RDONLY and sends only Identify Controller and Get Features (power
 * management): see burnerd_nvme.h. It takes no lock of the SMU. It has a cache of its own (a_nvme): one fresh read per user per 5 s,
 * and while one read runs, every other ask gets the last answer (with its age) or "busy" at once - never a wait.
 *
 * Root: ctx->root is put in front of /sys, /proc and /run ("" = the real system). With SRS_TESTING=1 an empty root, or a
 * made-up root that resolves to "/", reads nothing at all (as cpu_smu.c's cs_precheck): a test never reaches the real driver.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_hwread.h"
#include "burnerd_nvme.h"
#include "cpu_hwread.h"
#include "cpu_pm.h"
#include "cpu_smu.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define BHR_UC_USERS 16             /* users whose last answer is kept, per cache (cpu_pm_read, nvme_ps_read; the oldest goes first) */
#define BHR_PM_FLOATS (CPM_CACHE_BYTES / 4)

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* the root to read under, or NULL (why says why): fail closed in a test */
static const char *safe_root(const bd_ctx *ctx, char *why, size_t n)
{
    const char *root = ctx->root ? ctx->root : "";
    if (testing() && (root[0] != '/' || !root[1])) { snprintf(why, n, "test mode: the real hardware is never read"); return NULL; }
    if (root[0]) {
        char rp[PATH_MAX];
        if (!realpath(root, rp) || !strcmp(rp, "/")) {
            snprintf(why, n, "test mode: the made-up root is the real one (or cannot be resolved); the real hardware is never read");
            return NULL;
        }
    }
    return root;
}

/* ------------------------------------------------------------------ cpu_pm_read */
/* the last answer per user: its result object without its end ("{...,\"floats\":\"...\""), or an error line; when it was
   read, and how old the table already was then (cpu_pm.c's own limiter may hand out a table read up to 1 s before) */
typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;              /* a user's fresh read ended (inflight went back to 0) */
    struct { int used, err, inflight; unsigned uid; long long at; int age0; char *text; } e[BHR_UC_USERS];
} bhr_ucache;
static bhr_ucache pmc = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };
/* one fresh read into o: 0 = the answer's text (cpu_pm_read: the result object without its end; nvme_ps_read: the tail after
   "age_ms"), or -1 = an error answer; *age_ms = how old the data already is */
typedef int (*bhr_fresh_fn)(const char *root, bd_buf *o, int *age_ms);
/* the lock rule (fix round 1, review I1): the cache's mu only guards the slots; it is NEVER held across the read itself (which waits
   for smu_mu, held by a whole CO read), so a cached answer - any user's - never waits behind a reading. One fresh read per
   user at a time: the slot is marked inflight, and a second ask of the same user waits for it and gets its answer */

static void hex_bytes(bd_buf *o, const unsigned char *b, size_t n)
{
    static const char hx[] = "0123456789ABCDEF";
    char chunk[513];
    size_t i, k = 0;
    for (i = 0; i < n; i++) {
        chunk[k++] = hx[b[i] >> 4];
        chunk[k++] = hx[b[i] & 15];
        if (k == sizeof chunk - 1) { chunk[k] = 0; bd_puts(o, chunk); k = 0; }
    }
    chunk[k] = 0;
    bd_puts(o, chunk);
}

/* one fresh read into o: the result object without its end (0), or an error answer (-1) */
static int pm_fresh(const char *root, bd_buf *o, int *age_ms)
{
    char dir[PATH_MAX], why[300] = "";
    unsigned ver = 0;
    int cn = -1, n = 0, eacces = 0, r;
    double age = 0;
    float *t = malloc(BHR_PM_FLOATS * sizeof *t);
    *age_ms = 0;
    if (!t) { bd_error(o, "out-of-memory", "out of memory"); return -1; }
    snprintf(dir, sizeof dir, "%s/sys/kernel/ryzen_smu_drv", root);
    cs_smu_lock();
    r = cpm_read_header(dir, &ver, &cn, why, sizeof why);               /* stat + the small header files: no SMU transfer */
    if (!r && (r = cpm_gate_fabric(ver, cn, why, sizeof why)) == 0)     /* a layout SRS cannot decode costs no SMU transfer */
        r = cpm_read_table_aged(dir, t, BHR_PM_FLOATS, &n, &eacces, why, sizeof why, &age) ? -2 : 0;
    cs_smu_unlock();
    if (r) {
        free(t);
        if (r == -2) bd_error(o, "read-failed", why);
        else if (!strncmp(why, "needs the ryzen_smu driver", 26)) bd_error(o, "no-driver", "the ryzen_smu driver is not loaded (no /sys/kernel/ryzen_smu_drv)");
        else bd_error(o, "not-here", why);
        return -1;
    }
    bd_putf(o, "{\"ok\":true,\"result\":{\"version\":\"0x%08X\",\"codename\":%d,\"n\":%d,\"floats\":\"", ver, cn, n);
    hex_bytes(o, (const unsigned char *)t, (size_t)n * sizeof *t);
    bd_puts(o, "\"");
    free(t);
    *age_ms = (int)(age * 1000 + 0.5);
    return 0;
}

/* under pmc.mu: slot k's answer into o (the age at "now"; a cached answer - fresh = 0 - says at least 1 ms) */
static void pm_emit(bhr_ucache *c, int k, long long now, int fresh, int age_first, bd_buf *o)
{
    if (!c->e[k].text) bd_error(o, "out-of-memory", "out of memory");
    else if (c->e[k].err) bd_puts(o, c->e[k].text);   /* an error answer is cached as it is (it ends in its newline) */
    else {
        long long age = (now - c->e[k].at) + c->e[k].age0;
        if (!fresh && age < 1) age = 1;
        if (age_first) {   /* nvme_ps_read: {"ok":true,"age_ms":N,"nvme":[...]} */
            bd_putf(o, "{\"ok\":true,\"age_ms\":%lld,", age);
            bd_puts(o, c->e[k].text);
        } else {
            bd_puts(o, c->e[k].text);
            bd_putf(o, ",\"age_ms\":%lld}}\n", age);
        }
    }
}

/* the per-user cache and its one fresh read per window (cpu_pm_read: 1 s) */
static void a_cached(bd_ctx *ctx, bd_buf *o, bhr_ucache *C, long long window, bhr_fresh_fn fresh_fn, int age_first, const char *busy_msg)
{
    char why[300];
    const char *root = safe_root(ctx, why, sizeof why);
    bd_buf f = { 0 };
    long long now;
    int i, k, err, age0 = 0;
    if (!root) { bd_error(o, "not-asked", why); return; }
    pthread_mutex_lock(&C->mu);
    for (;;) {   /* this user's slot; while its fresh read runs, wait for that read's answer */
        for (k = -1, i = 0; i < BHR_UC_USERS; i++) if (C->e[i].used && C->e[i].uid == ctx->uid) { k = i; break; }
        if (k < 0 || !C->e[k].inflight) break;
        pthread_cond_wait(&C->cv, &C->mu);
    }
    now = mono_ms();
    if (k >= 0 && now - C->e[k].at < window) {   /* PLATYPUS: a fresh read at most once per window (cpu_pm_read 1 s) for this user */
        pm_emit(C, k, now, 0, age_first, o);
        pthread_mutex_unlock(&C->mu);
        return;
    }
    if (k < 0) {   /* a new user: a free slot, else the oldest one no reading holds, and only if it is older than the window */
        for (i = 0; i < BHR_UC_USERS; i++) {
            if (C->e[i].inflight) continue;
            if (k < 0 || !C->e[i].used || (C->e[k].used && C->e[i].at < C->e[k].at)) k = i;
            if (!C->e[k].used) break;
        }
        /* review I-2 / M-10: evicting a user's slot younger than the window would reset that user's once-per-window throttle (owner
           rule PLATYPUS), so with every slot young the answer is "busy", never an eviction */
        if (k < 0 || (C->e[k].used && now - C->e[k].at < window)) {
            pthread_mutex_unlock(&C->mu);
            bd_error(o, "busy", busy_msg);
            return;
        }
    }
    free(C->e[k].text);
    C->e[k].text = NULL;
    C->e[k].used = C->e[k].inflight = 1;
    C->e[k].uid = ctx->uid;
    pthread_mutex_unlock(&C->mu);
    err = fresh_fn(root, &f, &age0);   /* (cpu_pm_read: waits for smu_mu) no cache lock held */
    pthread_mutex_lock(&C->mu);
    C->e[k].text = f.full || !f.b ? NULL : f.b;
    if (!C->e[k].text) free(f.b);
    C->e[k].at = now = mono_ms();
    C->e[k].age0 = age0;
    C->e[k].err = err;
    C->e[k].inflight = 0;
    pthread_cond_broadcast(&C->cv);
    pm_emit(C, k, now, 1, age_first, o);
    pthread_mutex_unlock(&C->mu);
}

static void a_pm(bd_ctx *ctx, bd_buf *o)
{
    a_cached(ctx, o, &pmc, BHR_CACHE_MS, pm_fresh, 0, "SRS's GPU service is reading the PM table for many users at once; try again in a second");
}

/* ------------------------------------------------------------------ umc_read */
/* THE one SMN access: select addr with a 4-byte write (the driver then reads that address into its one result), read the
   result back. 0 = *v read; else an errno. There is no length parameter and no other writer: an 8-byte write would be a real
   SMN write, and nothing here makes one */
static int bhr_smn_read32(const char *dir, unsigned addr, unsigned *v)
{
    char p[PATH_MAX];
    unsigned char b[4], r[4];
    ssize_t w;
    int fd, e = 0;
    snprintf(p, sizeof p, "%s/smn", dir);
    if ((fd = open(p, O_RDWR | O_CLOEXEC | O_NOFOLLOW)) < 0) return errno ? errno : EIO;
    b[0] = (unsigned char)addr; b[1] = (unsigned char)(addr >> 8); b[2] = (unsigned char)(addr >> 16); b[3] = (unsigned char)(addr >> 24);
    do w = write(fd, b, 4); while (w < 0 && errno == EINTR);
    if (w != 4) e = w < 0 ? errno : EIO;
    else {
        do w = pread(fd, r, sizeof r, 0); while (w < 0 && errno == EINTR);
        if (w != (ssize_t)sizeof r) e = w < 0 ? errno : EIO;
        else *v = (unsigned)r[0] | (unsigned)r[1] << 8 | (unsigned)r[2] << 16 | (unsigned)r[3] << 24;
    }
    close(fd);
    return e;
}

#define BHR_WAITERS 16              /* users that may wait for srs-root's lock at the same time */
/* the lock rule (fix rounds 1 and 2, review I1): umc.mu guards the cache, the waiting users and lock_warned; it is NEVER held
   while waiting for srs-root's lock (up to 2 s) nor across smu_mu (which may wait behind a whole CO read): the SMN words are
   read into the request's own buffers and only published under umc.mu, so a cached answer or another channel never queues
   behind either wait. Each user may
   have ONE request waiting for srs-root's lock (a second one is answered "busy" at once), so one user cannot fill the
   service's connection slots with waits */
static struct {
    pthread_mutex_t mu;
    struct { int have; long long at; unsigned v[CHR_UMC_MAX]; unsigned char ok[CHR_UMC_MAX]; } ch[CHR_UMC_MAXCH];
    int lock_warned;
    struct { int used; unsigned uid; } wait[BHR_WAITERS];
} umc = { .mu = PTHREAD_MUTEX_INITIALIZER };

/* vendor, family and model of the first CPU in ROOT/proc/cpuinfo: 0 = read */
static int cpu_ident(const char *root, char *vendor, size_t vn, int *family, int *model)
{
    char p[PATH_MAX], b[8192], *line, *save = NULL;
    ssize_t got = 0, r;
    int fd, seen = 0;
    vendor[0] = 0;
    *family = *model = -1;
    snprintf(p, sizeof p, "%s/proc/cpuinfo", root);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC)) < 0) return -1;
    while ((size_t)got < sizeof b - 1 && ((r = read(fd, b + got, sizeof b - 1 - (size_t)got)) > 0 || (r < 0 && errno == EINTR)))
        if (r > 0) got += r;
    close(fd);
    b[got] = 0;
    for (line = strtok_r(b, "\n", &save); line && seen < 3; line = strtok_r(NULL, "\n", &save)) {
        char *c = strchr(line, ':'), *k = line, *v, *e;
        size_t kl;
        if (!c) { if (seen) break; continue; }   /* (an empty line ends the first CPU's block) */
        kl = (size_t)(c - k);
        while (kl && (k[kl - 1] == ' ' || k[kl - 1] == '\t')) kl--;
        v = c + 1 + strspn(c + 1, " \t");
        if (kl == 9 && !strncmp(k, "vendor_id", 9) && !vendor[0]) { snprintf(vendor, vn, "%s", v); seen++; }
        else if (kl == 10 && !strncmp(k, "cpu family", 10) && *family < 0) { long x = strtol(v, &e, 10); if (e != v && x >= 0 && x < 4096) *family = (int)x; seen++; }
        else if (kl == 5 && !strncmp(k, "model", 5) && *model < 0) { long x = strtol(v, &e, 10); if (e != v && x >= 0 && x < 4096) *model = (int)x; seen++; }
    }
    return vendor[0] && *family >= 0 && *model >= 0 ? 0 : -1;
}

/* srs-root's SMN lock (its UMC read holds it): the open descriptor, flock'ed; -1 when the file cannot be opened (*err = the
   errno; then read without it: two agreeing reads guard each word); -2 = held by another for BHR_LOCK_WAIT_MS. Called with
   NO lock of this file held */
static int smn_lock_take(const char *root, int *err)
{
    char p[PATH_MAX];
    long long end;
    int fd;
    *err = 0;
    snprintf(p, sizeof p, "%s/run/srs-smn.lock", root);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) { *err = errno ? errno : EIO; return -1; }
    end = mono_ms() + BHR_LOCK_WAIT_MS;
    for (;;) {
        struct timespec ts = { 0, 20 * 1000000L };
        if (!flock(fd, LOCK_EX | LOCK_NB)) return fd;
        if (errno != EWOULDBLOCK && errno != EINTR) { *err = errno; close(fd); return -1; }   /* cannot be taken at all: as missing */
        if (mono_ms() >= end) { close(fd); return -2; }
        nanosleep(&ts, NULL);   /* (neither smu_mu nor umc.mu is held: a CO read and cached answers go on meanwhile) */
    }
}

/* under umc.mu: the missing lock file, said once in the service's log */
static void smn_lock_warn(bd_ctx *ctx, const char *root, int e)
{
    if (umc.lock_warned) return;
    umc.lock_warned = 1;
    if (e == ENOENT)
        snprintf(ctx->log, sizeof ctx->log, "umc_read: %s/run/srs-smn.lock is missing (the srs-smn.conf tmpfiles entry makes it: "
                 "systemd-tmpfiles --create srs-smn.conf); reading the memory controller without srs-root's lock (two agreeing reads "
                 "guard each word)", root);
    else
        snprintf(ctx->log, sizeof ctx->log, "umc_read: %s/run/srs-smn.lock cannot be used (%s); reading the memory controller without "
                 "srs-root's lock (two agreeing reads guard each word)", root, strerror(e));
}

static const char *smn_err_words(int e)
{
    if (e == EROFS) return "read-only here: the ryzen_smu driver was loaded after SRS's GPU service started - restart it once "
                           "(sudo systemctl restart srs-burnerd.service)";
    if (e == EACCES || e == EPERM) return "permission denied - SRS's GPU service could not open the driver's smn file";
    if (e == ENOENT) return "the ryzen_smu driver is not loaded (no /sys/kernel/ryzen_smu_drv/smn)";
    if (e == EIO) return "the driver gave a short answer";
    return strerror(e);
}

static void umc_json(bd_buf *o, int ch, int nch, const unsigned *v, const unsigned char *ok, long long age)
{
    int n, i;
    const chr_umc_reg *R = chr_umc_named(&n);
    bd_putf(o, "{\"ok\":true,\"result\":{\"channel\":%d,\"channels\":%d,\"regs\":[", ch, nch);
    for (i = 0; i < n; i++) {
        if (ok[i]) bd_putf(o, "%s{\"off\":\"0x%05X\",\"v\":\"0x%08X\"}", i ? "," : "", R[i].off, v[i]);
        else bd_putf(o, "%s{\"off\":\"0x%05X\",\"unstable\":true}", i ? "," : "", R[i].off);
    }
    bd_putf(o, "],\"age_ms\":%lld}}\n", age);
}

static void a_umc(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    char why[300], vendor[64], dir[PATH_MAX], m[200];
    const char *root = safe_root(ctx, why, sizeof why);
    const chr_umc_reg *R;
    int fam, mod, nch = 0, ch = rq->channel, n, i, e = 0, lk, lerr = 0, w;
    unsigned val[CHR_UMC_MAX];
    unsigned char okv[CHR_UMC_MAX];
    long long now;
    struct stat st;
    if (!root) { bd_error(o, "not-asked", why); return; }
    if (cpu_ident(root, vendor, sizeof vendor, &fam, &mod) || strcmp(vendor, "AuthenticAMD") || !chr_umc_family_ok(fam, mod, &nch)) {
        bd_error(o, "not-here", "UMC registers are read only on Ryzen 7000 / 9000 desktop so far");
        return;
    }
    if (!rq->has_channel || ch < 0 || ch >= nch || ch >= CHR_UMC_MAXCH) {
        snprintf(m, sizeof m, "the field channel must be a memory channel of this CPU: 0 .. %d", nch - 1);
        bd_error(o, "bad-request", m);
        return;
    }
    R = chr_umc_named(&n);
    snprintf(dir, sizeof dir, "%s/sys/kernel/ryzen_smu_drv", root);
    pthread_mutex_lock(&umc.mu);
    now = mono_ms();
    if (umc.ch[ch].have && now - umc.ch[ch].at < BHR_CACHE_MS) {   /* one fresh read a second per channel, for the whole PC */
        long long age = now - umc.ch[ch].at;
        umc_json(o, ch, nch, umc.ch[ch].v, umc.ch[ch].ok, age < 1 ? 1 : age);
        pthread_mutex_unlock(&umc.mu);
        return;
    }
    if (stat(dir, &st) || !S_ISDIR(st.st_mode)) {
        pthread_mutex_unlock(&umc.mu);
        bd_error(o, "no-driver", "the ryzen_smu driver is not loaded (no /sys/kernel/ryzen_smu_drv)");
        return;
    }
    for (w = -1, i = 0; i < BHR_WAITERS; i++) {   /* one waiting request per user */
        if (umc.wait[i].used && umc.wait[i].uid == ctx->uid) { w = -2; break; }
        if (!umc.wait[i].used && w == -1) w = i;
    }
    if (w < 0) {   /* -2: this user's own other request already waits; -1: the table is full (everybody waits for srs-root) */
        pthread_mutex_unlock(&umc.mu);
        bd_error(o, "busy", w == -2 ? "another memory-controller read of this user is already waiting for srs-root's lock; try again in a "
                                      "few seconds" : "srs-root is reading the memory controller; try again in a few seconds");
        return;
    }
    umc.wait[w].used = 1;
    umc.wait[w].uid = ctx->uid;
    pthread_mutex_unlock(&umc.mu);
    lk = smn_lock_take(root, &lerr);   /* srs-root first, with no lock of ours held; smu_mu only after it */
    pthread_mutex_lock(&umc.mu);
    umc.wait[w].used = 0;
    if (lk == -1) smn_lock_warn(ctx, root, lerr);
    if (lk == -2) {
        pthread_mutex_unlock(&umc.mu);
        bd_error(o, "busy", "srs-root is reading the memory controller; try again in a few seconds");
        return;
    }
    now = mono_ms();
    if (umc.ch[ch].have && now - umc.ch[ch].at < BHR_CACHE_MS) {   /* read by another request while this one waited */
        if (lk >= 0) { flock(lk, LOCK_UN); close(lk); }
        umc_json(o, ch, nch, umc.ch[ch].v, umc.ch[ch].ok, now > umc.ch[ch].at ? now - umc.ch[ch].at : 1);
        pthread_mutex_unlock(&umc.mu);
        return;
    }
    /* fix round 2: the read goes into this request's own buffers with ONLY smu_mu held (smu_mu may wait behind a whole CO
       read); umc.mu is taken again only to publish the result, so a cached answer never queues behind smu_mu */
    pthread_mutex_unlock(&umc.mu);
    cs_smu_lock();
    for (i = 0; i < n && !e; i++) {
        unsigned a = chr_umc_addr(ch, R[i].off), v1 = 0, v2 = 0;
        int t;
        okv[i] = 0;
        for (t = 0; t < BHR_TRIES; t++) {
            if ((e = bhr_smn_read32(dir, a, &v1)) || (e = bhr_smn_read32(dir, a, &v2))) break;
            if (v1 == v2) { val[i] = v1; okv[i] = 1; break; }
        }
    }
    cs_smu_unlock();
    if (lk >= 0) { flock(lk, LOCK_UN); close(lk); }
    if (e) {   /* nothing published: the cache keeps whatever it had */
        bd_error(o, e == EROFS ? "read-only" : "read-failed", smn_err_words(e));
        return;
    }
    pthread_mutex_lock(&umc.mu);
    now = mono_ms();
    if (umc.ch[ch].have && now - umc.ch[ch].at < BHR_CACHE_MS) {   /* another request published a reading meanwhile: answer it */
        umc_json(o, ch, nch, umc.ch[ch].v, umc.ch[ch].ok, now > umc.ch[ch].at ? now - umc.ch[ch].at : 1);
        pthread_mutex_unlock(&umc.mu);
        return;
    }
    memcpy(umc.ch[ch].v, val, sizeof val);
    memcpy(umc.ch[ch].ok, okv, sizeof okv);
    umc.ch[ch].have = 1;
    umc.ch[ch].at = now;
    umc_json(o, ch, nch, umc.ch[ch].v, umc.ch[ch].ok, 0);
    pthread_mutex_unlock(&umc.mu);
}

/* ------------------------------------------------------------------ msr_read (task 10) */
/* the descriptors systemd opened read-only and handed over, per CPU: fd + 1 (0 = none). Filled once by bhr_take_open_files
   before any thread exists, read-only afterwards (no lock needed) */
static int msr_fd1[CHR_MSR_CPUS];
static int msr_ncpu;

/* "msrN", N = 0 .. 255 in plain decimal (no sign, no leading zero, nothing after it): N, else -1 */
static int msr_name_cpu(const char *n, size_t l)
{
    size_t i;
    int v = 0;
    if (l < 4 || l > 6 || strncmp(n, "msr", 3) || (n[3] == '0' && l > 4)) return -1;
    for (i = 3; i < l; i++) { if (n[i] < '0' || n[i] > '9') return -1; v = v * 10 + (n[i] - '0'); }
    return v < CHR_MSR_CPUS ? v : -1;
}

const char *bhr_take_open_files(const char *listen_fds, const char *fdnames)
{
    const char *nm = fdnames;
    size_t ln;
    int n, i, nsock = 0, sockfd = -1;
    if (!listen_fds) return listen_fds;
    ln = strlen(listen_fds);   /* a plain number 1 .. BHR_MAX_FDS (no sign, no leading zero), else nothing is touched */
    if (!ln || ln > 4 || strspn(listen_fds, "0123456789") != ln || listen_fds[0] == '0') return listen_fds;
    n = atoi(listen_fds);
    if (n < 1 || n > BHR_MAX_FDS) return listen_fds;
    /* one pass over the original range: each descriptor is judged once, under the name it came with */
    for (i = 0; i < n; i++) {
        int fd = 3 + i, cpu = -1, fl;
        size_t l = 0;
        const char *why = NULL, *name = "";
        char nb[64];
        struct stat st;
        if (nm) {   /* this descriptor's name: the next field of fdnames (":"-separated, in order) */
            const char *e = strchr(nm, ':');
            l = e ? (size_t)(e - nm) : strlen(nm);
            name = nm;
            nm = e ? e + 1 : NULL;
        }
        snprintf(nb, sizeof nb, "%.*s", (int)(l < 40 ? l : 40), name);
        if (fstat(fd, &st)) continue;   /* (not open: nothing to close) */
        if (S_ISSOCK(st.st_mode)) { nsock++; sockfd = fd; continue; }
        fl = fcntl(fd, F_GETFL);
        if ((cpu = msr_name_cpu(name, l)) < 0) why = "not a name msr0 .. msr255";
        else if (!S_ISCHR(st.st_mode) || major(st.st_rdev) != BHR_MSR_MAJOR) why = "not a CPU's msr device (char 202:N)";
        else if ((int)minor(st.st_rdev) != cpu) why = "the msr device of another CPU than its name says";
        else if (fl < 0 || (fl & O_ACCMODE) != O_RDONLY) why = "not opened read-only";
        else if (msr_fd1[cpu]) why = "a second descriptor of the same name";
        if (why) {
            close(fd);
            fprintf(stderr, "<4>srs-burnerd: closed the descriptor systemd passed as \"%s\" (fd %d): %s\n", nb, fd, why);
            continue;
        }
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        msr_fd1[cpu] = fd + 1;
        msr_ncpu++;
    }
    if (nsock != 1) return listen_fds;   /* the existing "exactly one" check refuses, as before */
    if (sockfd != 3) {   /* F29: the socket goes on 3 - first move a kept msr descriptor off 3, then dup2 */
        int c;
        for (c = 0; c < CHR_MSR_CPUS; c++) {
            if (msr_fd1[c] != 3 + 1) continue;
            {
                int nfd = fcntl(3, F_DUPFD_CLOEXEC, 4);
                close(3);
                if (nfd < 0) {   /* cannot happen with a free descriptor table; then CPU c is simply not read */
                    msr_fd1[c] = 0;
                    msr_ncpu--;
                    fprintf(stderr, "<4>srs-burnerd: the descriptor of msr%d could not be moved off 3 (%s); CPU %d's MSRs are not read\n", c, strerror(errno), c);
                } else msr_fd1[c] = nfd + 1;
            }
        }
        if (dup2(sockfd, 3) != 3) return listen_fds;
        close(sockfd);
    }
    return "1";
}

void bhr_status(bd_buf *o) { bd_putf(o, ",\"hw_read\":{\"msr_cpus\":%d}", msr_ncpu); }

#define BHR_MSR_USERS 16            /* users whose last MSR reads are kept (the least recently used goes first) */
/* fix round 1 (review I1): each read wakes its CPU, and the answers carry live per-core clock counters, so - as cpu_pm_read under
   AM-5 - each user (peer uid) gets at most ONE FRESH READ OF EACH MSR A SECOND: per user, per named row, the time it was last read
   and its values (on the heap, sized by the CPUs kept); a row read less than BHR_CACHE_MS ago is answered from there. Keyed by
   (user, MSR), so asking two MSRs in turn cannot get past it, and the client's one-MSR-at-a-time fallback (> 182 CPUs) still
   works. A machine-check bank register (not cached: 416 of them) may be asked once a second per user; a second one within the
   second is "busy". A user's second request while the first one reads waits for it (not "busy"). The lock rule: msrs.mu guards
   the slots only; it is never held across a pread - the stale rows are read into the request's own buffers, then published */
typedef struct {
    int used, inflight;
    unsigned uid;
    long long last_use, bank_at;    /* bank_at: the last bank ask (-1 = none) */
    long long at[CHR_MSR_NAMED];    /* when each named row was read (-1 = never) */
    unsigned long long *v;          /* [row * msr_ncpu + k]: CPU k of the kept ones, in CPU order */
    unsigned char *ok;
} msr_slot;
static struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;              /* a user's read ended (inflight went back to 0) */
    msr_slot s[BHR_MSR_USERS];
} msrs = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };

/* 1 = a read of this user (a named row or a bank register) is younger than the second: its throttle is still running */
static int msr_slot_young(const msr_slot *S, long long now)
{
    int r;
    if (S->bank_at >= 0 && now - S->bank_at < BHR_CACHE_MS) return 1;
    for (r = 0; r < CHR_MSR_NAMED; r++) if (S->at[r] >= 0 && now - S->at[r] < BHR_CACHE_MS) return 1;
    return 0;
}

/* the named row of msr (0 .. CHR_MSR_NAMED - 1), -1 = a bank register */
static int msr_row_of(unsigned msr)
{
    int i, n = 0;
    const chr_msr_range *L = chr_msr_list(&n);
    for (i = 0; i < n && i < CHR_MSR_NAMED; i++) if (L[i].lo == L[i].hi && L[i].lo == msr) return i;
    return -1;
}

/* one MSR on every kept CPU into v[0 .. msr_ncpu - 1] / ok[] (no lock held: each pread wakes its CPU; an MSR the CPU lacks: EIO) */
static void msr_read_cpus(unsigned msr, unsigned long long *v, unsigned char *ok)
{
    int c, k = 0;
    for (c = 0; c < CHR_MSR_CPUS && k < msr_ncpu; c++) {
        ssize_t r;
        if (!msr_fd1[c]) continue;
        v[k] = 0;
        do r = pread(msr_fd1[c] - 1, &v[k], sizeof v[k], (off_t)msr); while (r < 0 && errno == EINTR);
        ok[k] = r == (ssize_t)sizeof v[k];
        if (!ok[k]) v[k] = 0;
        k++;
    }
}

/* the fields of one MSR's answer: "msr":"0x..","name":"..","cpus":[{"cpu":N,"value":"0x.."} or {"cpu":N,"error":"not readable"}] */
static void msr_fields_json(bd_buf *o, unsigned msr, const unsigned long long *v, const unsigned char *ok)
{
    const char *nm = chr_msr_name(msr);
    int c, k = 0;
    bd_putf(o, "\"msr\":\"0x%08X\",\"name\":\"%s\",\"cpus\":[", msr, nm ? nm : "");
    for (c = 0; c < CHR_MSR_CPUS && k < msr_ncpu; c++) {
        if (!msr_fd1[c]) continue;
        if (ok[k]) bd_putf(o, "%s{\"cpu\":%d,\"value\":\"0x%016llX\"}", k ? "," : "", c, v[k]);
        else bd_putf(o, "%s{\"cpu\":%d,\"error\":\"not readable\"}", k ? "," : "", c);
        k++;
    }
    bd_puts(o, "]");
}

/* the longest answer the named list can give on this many CPUs (every value read, the largest CPU number): decided from the
   counts, BEFORE any read, so no CPU is woken for an answer that would not be sent */
static size_t msr_list_bytes(int ncpu)
{
    char cell[80], head[200];
    size_t t = strlen("{\"ok\":true,\"result\":{\"msrs\":[]}}\n");
    int i, n = 0;
    const chr_msr_range *L = chr_msr_list(&n);
    snprintf(cell, sizeof cell, ",{\"cpu\":%d,\"value\":\"0x%016llX\"}", CHR_MSR_CPUS - 1, ~0ULL);
    for (i = 0; i < n; i++) {
        if (L[i].lo != L[i].hi) continue;
        snprintf(head, sizeof head, ",{\"msr\":\"0x%08X\",\"name\":\"%s\",\"cpus\":[]}", L[i].lo, L[i].name);
        t += strlen(head) + (size_t)ncpu * strlen(cell);
    }
    return t;
}

static void a_msr(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    int i, k = -1, n = 0, row = -1, nst = 0, r;
    long long now, oldest = 0;
    unsigned char fresh[CHR_MSR_NAMED], want[CHR_MSR_NAMED];
    unsigned long long *tv = NULL;
    unsigned char *tok = NULL;
    msr_slot *S;
    const chr_msr_range *L = chr_msr_list(&n);
    if (rq->has_msr && !chr_msr_allowed(rq->msr)) {   /* (the parser refused it already; checked again before any descriptor) */
        bd_error(o, "bad-request", "the field msr is not an MSR SRS reads");
        return;
    }
    if (!msr_ncpu) {
        bd_error(o, "not-here", "MSR reads are not set up in SRS's GPU service (it needs systemd 253 or newer): load the msr driver (Run as "
                                "root does it, or sudo modprobe msr), then restart SRS's GPU service");
        return;
    }
    if (!rq->has_msr && msr_list_bytes(msr_ncpu) + 64 > BD_MAX_ANSWER) {
        bd_error(o, "too-long", "the named MSR list on this many CPUs does not fit one answer; ask one MSR at a time");
        return;
    }
    if (rq->has_msr) row = msr_row_of(rq->msr);
    pthread_mutex_lock(&msrs.mu);
    for (;;) {   /* this user's slot; while its read runs, wait for it */
        for (k = -1, i = 0; i < BHR_MSR_USERS; i++) if (msrs.s[i].used && msrs.s[i].uid == ctx->uid) { k = i; break; }
        if (k < 0 || !msrs.s[k].inflight) break;
        pthread_cond_wait(&msrs.cv, &msrs.mu);
    }
    now = mono_ms();
    if (k < 0) {   /* a new user: a free slot, else the least recently used one no read holds */
        for (i = 0; i < BHR_MSR_USERS; i++) {
            if (msrs.s[i].inflight) continue;
            if (!msrs.s[i].used) { k = i; break; }
            if (msr_slot_young(&msrs.s[i], now)) continue;   /* review I-2 / M-10: never evict a slot whose throttle still runs */
            if (k < 0 || msrs.s[i].last_use < msrs.s[k].last_use) k = i;
        }
        if (k < 0) {
            pthread_mutex_unlock(&msrs.mu);
            bd_error(o, "busy", "SRS's GPU service is reading MSRs for many users at once; try again in a moment");
            return;
        }
        S = &msrs.s[k];
        if (!S->v) {   /* sized by the CPUs kept, which never change after the start */
            S->v = calloc((size_t)CHR_MSR_NAMED * (size_t)msr_ncpu, sizeof *S->v);
            S->ok = calloc((size_t)CHR_MSR_NAMED * (size_t)msr_ncpu, 1);
            if (!S->v || !S->ok) {
                free(S->v); free(S->ok); S->v = NULL; S->ok = NULL;
                pthread_mutex_unlock(&msrs.mu);
                bd_error(o, "out-of-memory", "out of memory");
                return;
            }
        }
        S->used = 1;
        S->uid = ctx->uid;
        S->bank_at = -1;
        for (i = 0; i < CHR_MSR_NAMED; i++) S->at[i] = -1;
    }
    S = &msrs.s[k];
    S->last_use = now;
    if (rq->has_msr && row < 0) {   /* a machine-check bank register: at most one ask a second for this user, never cached */
        if (S->bank_at >= 0 && now - S->bank_at < BHR_CACHE_MS) {
            pthread_mutex_unlock(&msrs.mu);
            bd_error(o, "busy", "machine-check bank registers are read at most once a second per user; try again in a second");
            return;
        }
        S->bank_at = now;
        S->inflight = 1;
        pthread_mutex_unlock(&msrs.mu);
        tv = calloc((size_t)msr_ncpu, sizeof *tv);
        tok = calloc((size_t)msr_ncpu, 1);
        if (tv && tok) {
            msr_read_cpus(rq->msr, tv, tok);
            bd_puts(o, "{\"ok\":true,\"result\":{");
            msr_fields_json(o, rq->msr, tv, tok);
            bd_puts(o, ",\"age_ms\":0}}\n");
        } else bd_error(o, "out-of-memory", "out of memory");
        free(tv);
        free(tok);
        pthread_mutex_lock(&msrs.mu);
        S->inflight = 0;
        pthread_cond_broadcast(&msrs.cv);
        pthread_mutex_unlock(&msrs.mu);
        return;
    }
    for (r = 0; r < CHR_MSR_NAMED; r++) {   /* the rows asked for, and which of them are stale */
        want[r] = rq->has_msr ? r == row : 1;
        fresh[r] = want[r] && (S->at[r] < 0 || now - S->at[r] >= BHR_CACHE_MS);
        nst += fresh[r];
    }
    if (nst) {
        S->inflight = 1;
        pthread_mutex_unlock(&msrs.mu);
        tv = calloc((size_t)nst * (size_t)msr_ncpu, sizeof *tv);
        tok = calloc((size_t)nst * (size_t)msr_ncpu, 1);
        if (tv && tok)
            for (i = 0, r = 0; r < CHR_MSR_NAMED; r++)
                if (fresh[r]) { msr_read_cpus(L[r].lo, tv + (size_t)i * (size_t)msr_ncpu, tok + (size_t)i * (size_t)msr_ncpu); i++; }
        pthread_mutex_lock(&msrs.mu);
        S->inflight = 0;
        pthread_cond_broadcast(&msrs.cv);
        if (!tv || !tok) {   /* nothing published */
            pthread_mutex_unlock(&msrs.mu);
            free(tv); free(tok);
            bd_error(o, "out-of-memory", "out of memory");
            return;
        }
        now = mono_ms();
        for (i = 0, r = 0; r < CHR_MSR_NAMED; r++) {
            if (!fresh[r]) continue;
            memcpy(S->v + (size_t)r * (size_t)msr_ncpu, tv + (size_t)i * (size_t)msr_ncpu, (size_t)msr_ncpu * sizeof *tv);
            memcpy(S->ok + (size_t)r * (size_t)msr_ncpu, tok + (size_t)i * (size_t)msr_ncpu, (size_t)msr_ncpu);
            S->at[r] = now;
            i++;
        }
        free(tv);
        free(tok);
    }
    now = mono_ms();   /* the answer, from the slot: age_ms 0 for a row read for this request, else at least 1 */
    for (r = 0; r < CHR_MSR_NAMED; r++)
        if (want[r]) {
            long long age = fresh[r] ? 0 : now - S->at[r] < 1 ? 1 : now - S->at[r];
            if (age > oldest) oldest = age;
        }
    if (rq->has_msr) {
        bd_puts(o, "{\"ok\":true,\"result\":{");
        msr_fields_json(o, rq->msr, S->v + (size_t)row * (size_t)msr_ncpu, S->ok + (size_t)row * (size_t)msr_ncpu);
        bd_putf(o, ",\"age_ms\":%lld}}\n", oldest);
    } else {
        bd_puts(o, "{\"ok\":true,\"result\":{\"msrs\":[");
        for (r = 0; r < CHR_MSR_NAMED; r++) {
            bd_puts(o, r ? ",{" : "{");
            msr_fields_json(o, L[r].lo, S->v + (size_t)r * (size_t)msr_ncpu, S->ok + (size_t)r * (size_t)msr_ncpu);
            bd_puts(o, "}");
        }
        bd_putf(o, "],\"age_ms\":%lld}}\n", oldest);
    }
    pthread_mutex_unlock(&msrs.mu);
}

/* ------------------------------------------------------------------ ec_read (task 11) */
/* the lock rule (Tasks 9 and 10): ec.mu guards the one reading of the whole PC, the in-flight flag and the waiting users; it is
   NEVER held across the read (256 EC transactions, slow on some boards). One fresh read a second for the whole PC (which is also
   at most one a second per user - the request has no field, so nothing can key around it), counted from each OPEN of io,
   whether it read or failed, so a failing read cannot be asked again and again; a check that touches no EC (ec_sys not loaded,
   io not there) is not cached, so loading the reader works at once. While a read runs, each user may have ONE request waiting
   for it, at most BHR_LOCK_WAIT_MS (a second one, or a full table, is "busy" at once) */
#define BHR_EC_BYTES 256
#define BHR_EC_CHUNK 4               /* fix round 1 (review M3): io is read 4 registers at a time (4 EC transactions per pread) ... */
#define BHR_EC_DEADLINE_MS 5000      /* ... and no new chunk is asked once a read has taken 5 s: a slow EC (each transaction may take
                                        up to ~2.5 s in the kernel) gives a PARTIAL reading after about 5 s plus at most one chunk,
                                        never 256 slow transactions on a service thread */
static struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;              /* a read ended (inflight went back to 0) */
    int have, inflight, err, ws;    /* ws: write_support 1 / 0, -1 = not readable */
    int pn;                         /* err with code "partial": the registers read before the deadline (b[0 .. pn - 1]) */
    long long at;                   /* when io was last opened (a read or a failure) */
    unsigned char b[BHR_EC_BYTES];
    char code[32], why[300];        /* err: the refusal */
    struct { int used; unsigned uid; } wait[BHR_WAITERS];
} ec = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };

static const char *const EC_WARN = "ec_sys was loaded with writing allowed by another program or setting; SRS still only reads";

/* the cache's length: BHR_CACHE_MS; only the TEST build on a made-up root takes SRS_TEST_CPUSEE_EC_CACHE_MS (0 .. 1000) */
static long long ec_cache_ms(const bd_ctx *ctx, const char *root)
{
    const char *h = ctx->test_build && testing() && root[0] == '/' ? getenv("SRS_TEST_CPUSEE_EC_CACHE_MS") : NULL;
    if (h && *h) {
        char *e;
        long v = strtol(h, &e, 10);
        if (!*e && v >= 0 && v <= BHR_CACHE_MS) return v;
    }
    return BHR_CACHE_MS;
}

/* ec_sys's write_support: 1 (Y), 0 (N), -1 = not readable (never taken as N) */
static int ec_write_support(const char *root)
{
    char p[PATH_MAX], b[8];
    ssize_t r;
    int fd;
    snprintf(p, sizeof p, "%s/sys/module/ec_sys/parameters/write_support", root);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) return -1;
    do r = read(fd, b, sizeof b); while (r < 0 && errno == EINTR);
    close(fd);
    if (r < 1) return -1;
    return b[0] == 'Y' ? 1 : b[0] == 'N' ? 0 : -1;
}

/* one read: 0 = the 256 bytes in b; else the refusal in code / why: -1 after io was opened or refused, -2 = io is not there
   (nothing was asked of the EC), -3 = the deadline passed: code "partial", *np registers in b (never a full reading). io is opened
   read-only and closed before this returns */
static int ec_fresh(const char *root, unsigned char *b, int *np, char *code, size_t cn, char *why, size_t wn)
{
    char p[PATH_MAX];
    size_t got = 0;
    long long end;
    int fd, e = 0;
    *np = 0;
    snprintf(p, sizeof p, "%s/sys/kernel/debug/ec/ec0/io", root);
    if ((fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0) {
        e = errno;
        if (e == ENOENT) {
            snprintf(code, cn, "not-here");
            snprintf(why, wn, "the EC cannot be read from SRS's GPU service on this system: ec_sys is loaded, but its file "
                     "/sys/kernel/debug/ec/ec0/io is not there for the service (debugfs not mounted, or ec_sys unloaded just now)");
            return -2;
        } else if (e == EACCES || e == EPERM) {
            snprintf(code, cn, "not-here");
            snprintf(why, wn, "the EC cannot be read: opening /sys/kernel/debug/ec/ec0/io was refused (%s; kernel lockdown or "
                     "debugfs permissions)", strerror(e));
        } else {
            snprintf(code, cn, "read-failed");
            snprintf(why, wn, "the EC could not be read: /sys/kernel/debug/ec/ec0/io: %s", strerror(e));
        }
        return -1;
    }
    end = mono_ms() + BHR_EC_DEADLINE_MS;
    while (got < BHR_EC_BYTES) {
        size_t want = BHR_EC_BYTES - got < BHR_EC_CHUNK ? BHR_EC_BYTES - got : BHR_EC_CHUNK;
        ssize_t r;
        if (got && mono_ms() >= end) {   /* the deadline: what was read so far, marked partial */
            close(fd);
            *np = (int)got;
            snprintf(code, cn, "partial");
            snprintf(why, wn, "the EC answered too slowly: only %zu of its 256 registers in %d s (a partial reading, not shown as one); "
                     "try again later", got, BHR_EC_DEADLINE_MS / 1000);
            return -3;
        }
        r = pread(fd, b + got, want, (off_t)got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { e = r < 0 ? errno : 0; break; }
        got += (size_t)r;
    }
    close(fd);
    if (got != BHR_EC_BYTES) {   /* never padded: a short reading is not a reading */
        snprintf(code, cn, "read-failed");
        if (e) snprintf(why, wn, "the EC did not answer (%s after %zu of its 256 registers)", strerror(e), got);
        else snprintf(why, wn, "the EC gave only %zu of its 256 registers", got);
        return -1;
    }
    return 0;
}

/* under ec.mu: the cached reading (or its refusal) into o, its age at now (a cached one says at least 1 ms) */
static void ec_emit(long long now, int fresh, bd_buf *o)
{
    long long age = now - ec.at;
    if (ec.err) {
        bd_error(o, ec.code, ec.why);
        if (ec.pn > 0 && !o->full && o->n >= 2) {   /* a partial reading: what was read, beside the refusal (never as "result") */
            o->n -= 2;   /* (bd_error ends with "}\n") */
            o->b[o->n] = 0;
            bd_putf(o, ",\"partial\":{\"n\":%d,\"bytes\":\"", ec.pn);
            hex_bytes(o, ec.b, (size_t)ec.pn);
            bd_puts(o, "\"}}\n");
        }
        return;
    }
    if (!fresh && age < 1) age = 1;
    if (fresh) age = 0;
    bd_puts(o, "{\"ok\":true,\"result\":{\"bytes\":\"");
    hex_bytes(o, ec.b, BHR_EC_BYTES);
    bd_putf(o, "\",\"write_support\":%s", ec.ws == 1 ? "true" : ec.ws == 0 ? "false" : "null");
    if (ec.ws == 1) bd_putf(o, ",\"warning\":\"%s\"", EC_WARN);
    bd_putf(o, ",\"age_ms\":%lld}}\n", age);
}

static void a_ec(bd_ctx *ctx, bd_buf *o)
{
    char why[300], p[PATH_MAX], code[32];
    const char *root = safe_root(ctx, why, sizeof why);
    unsigned char b[BHR_EC_BYTES];
    struct stat st;
    long long now, keep;
    int i, w, err, ws, pn = 0;
    if (!root) { bd_error(o, "not-asked", why); return; }
    snprintf(p, sizeof p, "%s/sys/module/ec_sys", root);   /* (no EC transaction: not cached, so loading the reader works at once) */
    if (stat(p, &st) || !S_ISDIR(st.st_mode)) { bd_error(o, "not-here", "the EC reader (ec_sys) is not loaded"); return; }
    keep = ec_cache_ms(ctx, root);
    pthread_mutex_lock(&ec.mu);
    for (;;) {
        now = mono_ms();
        if (ec.have && now - ec.at < keep) {   /* one fresh read a second for the whole PC */
            ec_emit(now, 0, o);
            pthread_mutex_unlock(&ec.mu);
            return;
        }
        if (!ec.inflight) break;
        for (w = -1, i = 0; i < BHR_WAITERS; i++) {   /* a read runs: wait for it, one waiting request per user */
            if (ec.wait[i].used && ec.wait[i].uid == ctx->uid) { w = -2; break; }
            if (!ec.wait[i].used && w == -1) w = i;
        }
        if (w < 0) {
            pthread_mutex_unlock(&ec.mu);
            bd_error(o, "busy", w == -2 ? "another EC read of this user is already waiting; try again in a second"
                                        : "SRS's GPU service is reading the EC for many users at once; try again in a second");
            return;
        }
        ec.wait[w].used = 1;
        ec.wait[w].uid = ctx->uid;
        {
            struct timespec ts;
            int r = 0;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += BHR_LOCK_WAIT_MS / 1000;
            ts.tv_nsec += (long)(BHR_LOCK_WAIT_MS % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            while (ec.inflight && r != ETIMEDOUT) r = pthread_cond_timedwait(&ec.cv, &ec.mu, &ts);
            ec.wait[w].used = 0;
            if (ec.inflight) {
                pthread_mutex_unlock(&ec.mu);
                bd_error(o, "busy", "SRS's GPU service is still reading the EC (it is slow to answer); try again in a few seconds");
                return;
            }
        }
    }
    ec.inflight = 1;
    pthread_mutex_unlock(&ec.mu);
    err = ec_fresh(root, b, &pn, code, sizeof code, why, sizeof why);   /* no lock held: up to 256 EC transactions, about 5 s at most */
    ws = err ? -1 : ec_write_support(root);
    pthread_mutex_lock(&ec.mu);
    ec.inflight = 0;
    pthread_cond_broadcast(&ec.cv);
    if (err == -2) {   /* (io not there: nothing was asked of the EC; not cached either) */
        pthread_mutex_unlock(&ec.mu);
        bd_error(o, code, why);
        return;
    }
    ec.have = 1;
    ec.at = now = mono_ms();
    ec.err = err;
    ec.ws = ws;
    ec.pn = err == -3 ? pn : 0;
    if (err) { snprintf(ec.code, sizeof ec.code, "%s", code); snprintf(ec.why, sizeof ec.why, "%s", why); }
    if (!err || ec.pn) memcpy(ec.b, b, sizeof b);
    ec_emit(now, 1, o);
    pthread_mutex_unlock(&ec.mu);
}

/* ------------------------------------------------------------------ nvme_ps_read (4.2.2) */
/* one fresh read into o: the answer's tail (after "age_ms"): "nvme":[ one object per controller ]}. A controller that could not be
   asked is {"ctrl":"nvmeN","ok":false,"why":"..."}; no controller at all is an empty array (ok:true). max_w is null when the drive
   states no power for the state (MP 0, or a state beyond NPSS) - never an invented number */
static int nvme_fresh(const char *root, bd_buf *o, int *age_ms)
{
    bn_ps *ps = calloc(BN_MAX_CTRL, sizeof *ps);
    int n, i;
    *age_ms = 0;
    if (!ps) { bd_error(o, "out-of-memory", "out of memory"); return -1; }
    n = bn_nvme_read(root, ps, BN_MAX_CTRL);
    bd_puts(o, "\"nvme\":[");
    for (i = 0; i < n; i++) {
        bd_puts(o, i ? ",{\"ctrl\":" : "{\"ctrl\":");
        bd_jstr(o, ps[i].ctrl);   /* (final review M5: both strings escaped; a reason may hold a word read from sysfs) */
        bd_puts(o, ",");
        if (!ps[i].ok) { bd_puts(o, "\"ok\":false,\"why\":"); bd_jstr(o, ps[i].why); bd_puts(o, "}"); continue; }
        bd_putf(o, "\"ok\":true,\"ps\":%d,\"npss\":%d,", ps[i].ps, ps[i].npss);
        if (ps[i].max_w < 0) bd_puts(o, "\"max_w\":null");
        else bd_putf(o, "\"max_w\":%.6g", ps[i].max_w);
        bd_putf(o, ",\"nonop\":%s}", ps[i].nonop < 0 ? "null" : ps[i].nonop ? "true" : "false");
    }
    bd_puts(o, "]}\n");
    free(ps);
    return 0;
}

/* the window: BHR_NVME_CACHE_MS; only the TEST build on a made-up root takes SRS_TEST_NVME_CACHE_MS (0 .. 5000) */
static long long nvme_cache_ms(const bd_ctx *ctx)
{
    const char *h = ctx->test_build && testing() && ctx->root && ctx->root[0] == '/' ? getenv("SRS_TEST_NVME_CACHE_MS") : NULL;
    if (h && *h) {
        char *e;
        long v = strtol(h, &e, 10);
        if (!*e && v >= 0 && v <= BHR_NVME_CACHE_MS) return v;
    }
    return BHR_NVME_CACHE_MS;
}

/* nvme_ps_read's cache (final review I2d): ONE last answer for everyone (the drives' states are the same for every user) and, per
   user, when that user last started a fresh read. A fresh read waits at most BN_WAIT_MS (burnerd_nvme.c); while it runs, any other
   ask - of any user - gets the last answer with its age, or "busy" when there is none yet, at once: no ask ever waits behind
   another, so no connection is held long enough to count as stuck (BD_STUCK_MS) and systemd's watchdog keeps being fed */
static struct {
    pthread_mutex_t mu;
    int inflight;                   /* a fresh read runs */
    char *text;                     /* the last answer's tail (after "age_ms"), or an error line (err) */
    int err;
    long long at;                   /* when it was read (monotonic ms) */
    struct { int used; unsigned uid; long long at; } u[BHR_UC_USERS];   /* when each user last started a fresh read */
} nvs = { .mu = PTHREAD_MUTEX_INITIALIZER };

/* under nvs.mu: the last answer into o, its age at now (a cached answer says at least 1 ms) */
static void nvme_emit(long long now, int fresh, bd_buf *o)
{
    long long age = now - nvs.at;
    if (!nvs.text) { bd_error(o, "out-of-memory", "out of memory"); return; }
    if (nvs.err) { bd_puts(o, nvs.text); return; }
    if (!fresh && age < 1) age = 1;
    if (fresh) age = 0;
    bd_putf(o, "{\"ok\":true,\"age_ms\":%lld,", age);
    bd_puts(o, nvs.text);
}

static void a_nvme(bd_ctx *ctx, bd_buf *o)
{
    char why[300];
    const char *root = safe_root(ctx, why, sizeof why);
    long long now, window = nvme_cache_ms(ctx);
    bd_buf f = { 0 };
    int i, k = -1, err, age0 = 0;
    if (!root) { bd_error(o, "not-asked", why); return; }
    pthread_mutex_lock(&nvs.mu);
    now = mono_ms();
    for (i = 0; i < BHR_UC_USERS; i++) if (nvs.u[i].used && nvs.u[i].uid == ctx->uid) { k = i; break; }
    /* PLATYPUS: one fresh read per user per window; and while a read runs (anyone's), the last answer at once */
    if (nvs.inflight || (k >= 0 && now - nvs.u[k].at < window)) {
        if (nvs.text) nvme_emit(now, 0, o);
        else bd_error(o, "busy", "SRS's GPU service is reading the NVMe drives right now; try again in a few seconds");
        pthread_mutex_unlock(&nvs.mu);
        return;
    }
    if (k < 0) {   /* a new user: a free place, else the oldest one, and only if it is older than the window */
        for (i = 0; i < BHR_UC_USERS; i++) {
            if (k < 0 || !nvs.u[i].used || (nvs.u[k].used && nvs.u[i].at < nvs.u[k].at)) k = i;
            if (!nvs.u[k].used) break;
        }
        if (nvs.u[k].used && now - nvs.u[k].at < window) {   /* evicting a young place would reset that user's throttle */
            if (nvs.text) nvme_emit(now, 0, o);
            else bd_error(o, "busy", "SRS's GPU service is reading the NVMe power states for many users at once; try again in a few seconds");
            pthread_mutex_unlock(&nvs.mu);
            return;
        }
    }
    nvs.u[k].used = 1;
    nvs.u[k].uid = ctx->uid;
    nvs.u[k].at = now;
    nvs.inflight = 1;
    pthread_mutex_unlock(&nvs.mu);
    err = nvme_fresh(root, &f, &age0);   /* at most BN_WAIT_MS; no lock held */
    pthread_mutex_lock(&nvs.mu);
    free(nvs.text);
    nvs.text = f.full || !f.b ? NULL : f.b;
    if (!nvs.text) free(f.b);
    nvs.err = err;
    nvs.at = now = mono_ms();
    nvs.inflight = 0;
    nvme_emit(now, 1, o);
    pthread_mutex_unlock(&nvs.mu);
}

void bhr_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    if (rq->method == BDM_CPU_PM_READ) a_pm(ctx, o);
    else if (rq->method == BDM_UMC_READ) a_umc(ctx, rq, o);
    else if (rq->method == BDM_MSR_READ) a_msr(ctx, rq, o);
    else if (rq->method == BDM_EC_READ) a_ec(ctx, o);
    else if (rq->method == BDM_NVME_PS_READ) a_nvme(ctx, o);
    else {
        char m[160];
        snprintf(m, sizeof m, "%s is not built yet in this srs-burnerd (it comes with a later SRS 4.0 build)", bd_method_name(rq->method));
        bd_error(o, "not-here", m);
    }
}
