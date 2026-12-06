/* burnerd_hwread.c - srs-burnerd's CPU hardware reads (SRS 4.0 "see everything", chain C, tasks 9 and 10). See burnerd_hwread.h.
 *
 * READ ONLY. Every PM-table or SMN access here runs under cs_smu_lock (cpu_smu.c's smu_mu, the one SMU lock of the service).
 * smu_mu is a leaf lock: this file's own cache locks are taken before it, srs-root's SMN lock file is waited for before it,
 * and nothing waits on a socket or sleeps while it is held.
 *
 * msr_read (task 10) takes no lock of the SMU and opens no file: it preads the descriptors systemd opened read-only (OpenFile=).
 *
 * Root: ctx->root is put in front of /sys, /proc and /run ("" = the real system). With SRS_TESTING=1 an empty root, or a
 * made-up root that resolves to "/", reads nothing at all (as cpu_smu.c's cs_precheck): a test never reaches the real driver.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_hwread.h"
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

#define BHR_PM_USERS 16             /* users whose last PM answer is kept (the oldest goes first) */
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
    if (testing() && (root[0] != '/' || !root[1])) { snprintf(why, n, "test mode: the real CPU is never read"); return NULL; }
    if (root[0]) {
        char rp[PATH_MAX];
        if (!realpath(root, rp) || !strcmp(rp, "/")) {
            snprintf(why, n, "test mode: the made-up root is the real one (or cannot be resolved); the real CPU is never read");
            return NULL;
        }
    }
    return root;
}

/* ------------------------------------------------------------------ cpu_pm_read */
/* the last answer per user: its result object without its end ("{...,\"floats\":\"...\""), or an error line; when it was
   read, and how old the table already was then (cpu_pm.c's own limiter may hand out a table read up to 1 s before) */
static struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;              /* a user's fresh read ended (inflight went back to 0) */
    struct { int used, err, inflight; unsigned uid; long long at; int age0; char *text; } e[BHR_PM_USERS];
} pmc = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };
/* the lock rule (fix round 1, review I1): pmc.mu only guards the slots; it is NEVER held across the read itself (which waits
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
static void pm_emit(int k, long long now, int fresh, bd_buf *o)
{
    if (!pmc.e[k].text) bd_error(o, "out-of-memory", "out of memory");
    else if (pmc.e[k].err) bd_puts(o, pmc.e[k].text);   /* an error answer is cached as it is (it ends in its newline) */
    else {
        long long age = (now - pmc.e[k].at) + pmc.e[k].age0;
        if (!fresh && age < 1) age = 1;
        bd_puts(o, pmc.e[k].text);
        bd_putf(o, ",\"age_ms\":%lld}}\n", age);
    }
}

static void a_pm(bd_ctx *ctx, bd_buf *o)
{
    char why[300];
    const char *root = safe_root(ctx, why, sizeof why);
    bd_buf f = { 0 };
    long long now;
    int i, k, err, age0 = 0;
    if (!root) { bd_error(o, "not-asked", why); return; }
    pthread_mutex_lock(&pmc.mu);
    for (;;) {   /* this user's slot; while its fresh read runs, wait for that read's answer */
        for (k = -1, i = 0; i < BHR_PM_USERS; i++) if (pmc.e[i].used && pmc.e[i].uid == ctx->uid) { k = i; break; }
        if (k < 0 || !pmc.e[k].inflight) break;
        pthread_cond_wait(&pmc.cv, &pmc.mu);
    }
    now = mono_ms();
    if (k >= 0 && now - pmc.e[k].at < BHR_CACHE_MS) {   /* PLATYPUS: a fresh read at most once a second for this user */
        pm_emit(k, now, 0, o);
        pthread_mutex_unlock(&pmc.mu);
        return;
    }
    if (k < 0) {   /* a new user: a free slot, else the oldest one no reading holds */
        for (i = 0; i < BHR_PM_USERS; i++) {
            if (pmc.e[i].inflight) continue;
            if (k < 0 || !pmc.e[i].used || (pmc.e[k].used && pmc.e[i].at < pmc.e[k].at)) k = i;
            if (!pmc.e[k].used) break;
        }
        if (k < 0) {
            pthread_mutex_unlock(&pmc.mu);
            bd_error(o, "busy", "SRS's GPU service is reading the PM table for many users at once; try again in a second");
            return;
        }
    }
    free(pmc.e[k].text);
    pmc.e[k].text = NULL;
    pmc.e[k].used = pmc.e[k].inflight = 1;
    pmc.e[k].uid = ctx->uid;
    pthread_mutex_unlock(&pmc.mu);
    err = pm_fresh(root, &f, &age0);   /* waits for smu_mu: no cache lock held */
    pthread_mutex_lock(&pmc.mu);
    pmc.e[k].text = f.full || !f.b ? NULL : f.b;
    if (!pmc.e[k].text) free(f.b);
    pmc.e[k].at = now = mono_ms();
    pmc.e[k].age0 = age0;
    pmc.e[k].err = err;
    pmc.e[k].inflight = 0;
    pthread_cond_broadcast(&pmc.cv);
    pm_emit(k, now, 1, o);
    pthread_mutex_unlock(&pmc.mu);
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

#define BHR_MSR_USERS 16            /* users that may have one msr_read running at the same time */
/* the lock rule: msr.mu guards only the running users; it is never held across a pread (each wakes its CPU) */
static struct {
    pthread_mutex_t mu;
    struct { int used; unsigned uid; } run[BHR_MSR_USERS];
} msrs = { .mu = PTHREAD_MUTEX_INITIALIZER };

/* one MSR on every CPU handed over: {"msr":"0x..","name":"..","cpus":[{"cpu":N,"value":"0x.."} or {"cpu":N,"error":"not readable"}]} */
static void msr_row(bd_buf *o, unsigned msr)
{
    const char *nm = chr_msr_name(msr);
    int c, first = 1;
    bd_putf(o, "{\"msr\":\"0x%08X\",\"name\":\"%s\",\"cpus\":[", msr, nm ? nm : "");
    for (c = 0; c < CHR_MSR_CPUS; c++) {
        unsigned long long v = 0;
        ssize_t r;
        if (!msr_fd1[c]) continue;
        do r = pread(msr_fd1[c] - 1, &v, sizeof v, (off_t)msr); while (r < 0 && errno == EINTR);   /* (an MSR the CPU lacks: EIO) */
        if (r == (ssize_t)sizeof v) bd_putf(o, "%s{\"cpu\":%d,\"value\":\"0x%016llX\"}", first ? "" : ",", c, v);
        else bd_putf(o, "%s{\"cpu\":%d,\"error\":\"not readable\"}", first ? "" : ",", c);
        first = 0;
    }
    bd_puts(o, "]}");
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
    int i, k = -1, mine = 0, n = 0;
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
    pthread_mutex_lock(&msrs.mu);   /* one msr_read per user at a time; at most BHR_MSR_USERS users */
    for (i = 0; i < BHR_MSR_USERS; i++) {
        if (msrs.run[i].used && msrs.run[i].uid == ctx->uid) { mine = 1; break; }
        if (!msrs.run[i].used && k < 0) k = i;
    }
    if (mine || k < 0) {
        pthread_mutex_unlock(&msrs.mu);
        bd_error(o, "busy", mine ? "another MSR read of this user is still running; try again in a moment"
                                 : "SRS's GPU service is reading MSRs for many users at once; try again in a moment");
        return;
    }
    msrs.run[k].used = 1;
    msrs.run[k].uid = ctx->uid;
    pthread_mutex_unlock(&msrs.mu);
    if (rq->has_msr) {
        bd_puts(o, "{\"ok\":true,\"result\":");
        msr_row(o, rq->msr);
        bd_puts(o, "}\n");
    } else {
        const chr_msr_range *L = chr_msr_list(&n);
        int first = 1;
        bd_puts(o, "{\"ok\":true,\"result\":{\"msrs\":[");
        for (i = 0; i < n; i++) {
            if (L[i].lo != L[i].hi) continue;   /* the named rows only; a bank register is asked alone */
            if (!first) bd_puts(o, ",");
            msr_row(o, L[i].lo);
            first = 0;
        }
        bd_puts(o, "]}}\n");
    }
    pthread_mutex_lock(&msrs.mu);
    msrs.run[k].used = 0;
    pthread_mutex_unlock(&msrs.mu);
}

void bhr_answer(bd_ctx *ctx, const bd_request *rq, bd_buf *o)
{
    if (rq->method == BDM_CPU_PM_READ) a_pm(ctx, o);
    else if (rq->method == BDM_UMC_READ) a_umc(ctx, rq, o);
    else if (rq->method == BDM_MSR_READ) a_msr(ctx, rq, o);
    else {
        char m[160];
        snprintf(m, sizeof m, "%s is not built yet in this srs-burnerd (it comes with a later SRS 4.0 build)", bd_method_name(rq->method));
        bd_error(o, "not-here", m);
    }
}
