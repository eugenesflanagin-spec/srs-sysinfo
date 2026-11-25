/* tests/fake_sysfs.c - a made-up amdgpu for srs-burnerd's write tests and the conformance run against Tux Burner's
 * service: an LD_PRELOAD library that turns plain files under a scratch folder into a card that behaves like the
 * kernel's amdgpu driver for the two files a GPU service writes, and records every write.
 *
 *   LD_PRELOAD=fake-sysfs.so FAKE_SYSFS_ROOT=/scratch/root FAKE_SYSFS_LOG=/scratch/writes.log  some-service
 *
 * Plain files cannot be a card: "vo -100" then "c" written to a plain file leaves it reading "c". This library
 * catches open() / write() / close() of
 *   ROOT/.../pp_od_clk_voltage   the OverDrive table: "vo N", "s N" (RDNA 4 offset), "s 0|1 N" (RDNA 3), "m 0|1 N" are
 *                                staged after the kernel's own range check (EINVAL outside OD_RANGE, as amdgpu does);
 *                                "c" rewrites the file with the staged values; "r" stages the factory table (the file
 *                                pp_od_clk_voltage.factory next to it, else offsets 0); anything else is EINVAL
 *   ROOT/.../hwmon/hwmonN/power1_cap   microwatts inside power1_cap_min .. power1_cap_max (else EINVAL), stored
 * and writes one line per write to FAKE_SYSFS_LOG: "PATH-UNDER-ROOT<TAB>TEXT<TAB>ok|EINVAL|...". Any other write-open
 * under ROOT/sys is refused (EACCES, like a read-only kernel file) and logged as DENIED. A write-open of a REAL /sys,
 * /proc/sys or /dev path (anything but /dev/null) is refused and logged as BLOCKED: a safety net, the tests fail on it.
 *
 * Injected faults, FAKE_SYSFS_FAULT (a comma list): commit-resets-cap (a commit puts power1_cap back to
 * power1_cap_default, as SMU 14 can), ignore-vo / ignore-sclk / ignore-mclk (a commit leaves that value as it was:
 * the driver "did not take it"), ignore-cap (a power1_cap write is accepted and not stored), reject-commit (a commit
 * fails with EINVAL), reject-cap (power1_cap writes fail with EIO). FAKE_SYSFS_DELAY_MS slows every write down (for
 * the one-writer-at-a-time test).
 *
 * Test code only (built by make test-burnerd into DIST/test); never installed, never shipped.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

typedef int (*open_fn)(const char *, int, ...);
typedef int (*openat_fn)(int, const char *, int, ...);
typedef ssize_t (*write_fn)(int, const void *, size_t);
typedef ssize_t (*writev_fn)(int, const struct iovec *, int);
typedef int (*close_fn)(int);

static open_fn r_open, r_open64;
static openat_fn r_openat, r_openat64;
static write_fn r_write;
static writev_fn r_writev;
static close_fn r_close;
static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static __thread int inside;          /* our own file work goes straight to libc */

#define MAXT 64
static struct { int fd, kind; char path[512]; } tracked[MAXT];   /* kind 1 = OD table, 2 = power1_cap */
/* the staged OverDrive values per table file (one card is enough for these tests; up to 4) */
static struct { char path[512]; int used, have[6]; long v[6]; } stage[4];
enum { S_VO, S_SOFF, S_SMIN, S_SMAX, S_MMIN, S_MMAX };

static void init(void)
{
    if (r_write) return;
    r_open = (open_fn)dlsym(RTLD_NEXT, "open");
    r_open64 = (open_fn)dlsym(RTLD_NEXT, "open64");
    r_openat = (openat_fn)dlsym(RTLD_NEXT, "openat");
    r_openat64 = (openat_fn)dlsym(RTLD_NEXT, "openat64");
    r_writev = (writev_fn)dlsym(RTLD_NEXT, "writev");
    r_close = (close_fn)dlsym(RTLD_NEXT, "close");
    r_write = (write_fn)dlsym(RTLD_NEXT, "write");
}

static const char *root(void) { const char *r = getenv("FAKE_SYSFS_ROOT"); return r && r[0] == '/' && strlen(r) > 1 ? r : NULL; }
static int fault(const char *f)
{
    const char *s = getenv("FAKE_SYSFS_FAULT");
    size_t l = strlen(f);
    while (s && *s) {
        if (!strncmp(s, f, l) && (s[l] == ',' || !s[l])) return 1;
        s = strchr(s, ',');
        if (s) s++;
    }
    return 0;
}

static void logline(const char *path, const char *text, size_t tl, const char *result)
{
    const char *lf = getenv("FAKE_SYSFS_LOG"), *r = root();
    char line[1200];
    size_t n = 0, i;
    int fd;
    if (!lf) return;
    if (r && !strncmp(path, r, strlen(r))) path += strlen(r) + (path[strlen(r)] == '/');
    n = (size_t)snprintf(line, sizeof line, "%s\t", path);
    for (i = 0; i < tl && n + 4 < sizeof line; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == '\n') { line[n++] = '\\'; line[n++] = 'n'; }
        else if (c < 0x20 || c >= 0x7f || c == '\t') n += (size_t)snprintf(line + n, sizeof line - n, "\\x%02x", c);
        else line[n++] = (char)c;
    }
    n += (size_t)snprintf(line + n, sizeof line - n, "\t%s\n", result);
    inside++;
    fd = r_open(lf, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd >= 0) { if (r_write(fd, line, n) < 0) { /* nothing to do */ } r_close(fd); }
    inside--;
}

static char *slurp(const char *p)
{
    int fd;
    char *b;
    ssize_t r;
    size_t n = 0;
    inside++;
    fd = r_open(p, O_RDONLY | O_CLOEXEC);
    inside--;
    if (fd < 0) return NULL;
    if (!(b = malloc(16385))) { r_close(fd); return NULL; }
    while (n < 16384 && (r = read(fd, b + n, 16384 - n)) > 0) n += (size_t)r;
    r_close(fd);
    b[n] = 0;
    return b;
}

static int spit(const char *p, const char *text)
{
    int fd, ok;
    inside++;
    fd = r_open(p, O_WRONLY | O_TRUNC | O_CLOEXEC);
    inside--;
    if (fd < 0) return -1;
    ok = r_write(fd, text, strlen(text)) == (ssize_t)strlen(text);
    r_close(fd);
    return ok ? 0 : -1;
}

static long num_in(const char *s) { while (*s == ' ' || *s == '\t') s++; return strtol(s, NULL, 10); }

/* the table's current values and ranges */
typedef struct { int have[6]; long v[6]; int rvo, rsoff, rsclk, rmclk; long r_vo[2], r_soff[2], r_sclk[2], r_mclk[2]; int rdna3; } table;

static void parse_table(const char *t, table *x)
{
    char sec[32] = "", line[200];
    memset(x, 0, sizeof *x);
    while (*t) {
        size_t n = strcspn(t, "\n");
        snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line ? n : sizeof line - 1), t);
        t += n + (t[n] == '\n');
        if (!strncmp(line, "OD_", 3) && strchr(line, ':') && !strchr(line, ' ')) { snprintf(sec, sizeof sec, "%s", line); continue; }
        if (!strcmp(sec, "OD_VDDGFX_OFFSET:")) { x->have[S_VO] = 1; x->v[S_VO] = num_in(line); }
        else if (!strcmp(sec, "OD_SCLK_OFFSET:")) { x->have[S_SOFF] = 1; x->v[S_SOFF] = num_in(line); }
        else if (!strcmp(sec, "OD_SCLK:")) { x->rdna3 = 1; if (line[0] == '0') { x->have[S_SMIN] = 1; x->v[S_SMIN] = num_in(line + 2); } if (line[0] == '1') { x->have[S_SMAX] = 1; x->v[S_SMAX] = num_in(line + 2); } }
        else if (!strcmp(sec, "OD_MCLK:")) { if (line[0] == '0') { x->have[S_MMIN] = 1; x->v[S_MMIN] = num_in(line + 2); } if (line[0] == '1') { x->have[S_MMAX] = 1; x->v[S_MMAX] = num_in(line + 2); } }
        else if (!strcmp(sec, "OD_RANGE:")) {
            char *q = strchr(line, ':'), *e;
            long a, b;
            if (!q) continue;
            a = strtol(q + 1, &e, 10);
            while (*e && *e != ' ' && *e != '\t') e++;
            b = strtol(e, NULL, 10);
            if (!strncmp(line, "VDDGFX_OFFSET:", 14)) { x->rvo = 1; x->r_vo[0] = a; x->r_vo[1] = b; }
            else if (!strncmp(line, "SCLK_OFFSET:", 12)) { x->rsoff = 1; x->r_soff[0] = a; x->r_soff[1] = b; }
            else if (!strncmp(line, "SCLK:", 5)) { x->rsclk = 1; x->r_sclk[0] = a; x->r_sclk[1] = b; }
            else if (!strncmp(line, "MCLK:", 5)) { x->rmclk = 1; x->r_mclk[0] = a; x->r_mclk[1] = b; }
        }
    }
}

/* the table text with new values in place of the old ones (everything else kept as it was) */
static char *rewrite_table(const char *t, const long *v, const int *have)
{
    char *out = malloc(strlen(t) + 400), sec[32] = "", line[200];
    size_t o = 0;
    if (!out) return NULL;
    while (*t) {
        size_t n = strcspn(t, "\n");
        int nl = t[n] == '\n';
        snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line ? n : sizeof line - 1), t);
        t += n + nl;
        if (!strncmp(line, "OD_", 3) && strchr(line, ':') && !strchr(line, ' ')) snprintf(sec, sizeof sec, "%s", line);
        else if (!strcmp(sec, "OD_VDDGFX_OFFSET:") && have[S_VO]) snprintf(line, sizeof line, "%ldmV", v[S_VO]);
        else if (!strcmp(sec, "OD_SCLK_OFFSET:") && have[S_SOFF]) snprintf(line, sizeof line, "%ldMhz", v[S_SOFF]);
        else if (!strcmp(sec, "OD_SCLK:") && line[0] == '0' && have[S_SMIN]) snprintf(line, sizeof line, "0: %ldMhz", v[S_SMIN]);
        else if (!strcmp(sec, "OD_SCLK:") && line[0] == '1' && have[S_SMAX]) snprintf(line, sizeof line, "1: %ldMhz", v[S_SMAX]);
        else if (!strcmp(sec, "OD_MCLK:") && line[0] == '0' && have[S_MMIN]) snprintf(line, sizeof line, "0: %ldMhz", v[S_MMIN]);
        else if (!strcmp(sec, "OD_MCLK:") && line[0] == '1' && have[S_MMAX]) snprintf(line, sizeof line, "1: %ldMHz", v[S_MMAX]);
        o += (size_t)sprintf(out + o, "%s%s", line, nl ? "\n" : "");
    }
    out[o] = 0;
    return out;
}

static int stage_slot(const char *path)
{
    int i, fr = -1;
    for (i = 0; i < 4; i++) {
        if (stage[i].used && !strcmp(stage[i].path, path)) return i;
        if (!stage[i].used && fr < 0) fr = i;
    }
    if (fr < 0) fr = 0;
    memset(&stage[fr], 0, sizeof stage[fr]);
    stage[fr].used = 1;
    snprintf(stage[fr].path, sizeof stage[fr].path, "%s", path);
    return fr;
}

static void sibling(const char *path, const char *name, char *out, size_t n)
{
    const char *sl = strrchr(path, '/');
    snprintf(out, n, "%.*s/%s", (int)(sl ? sl - path : 0), path, name);
}

/* one write to the OverDrive table: 0 or an errno */
static int od_write(const char *path, const char *buf, size_t len)
{
    char cmd[128], *t;
    table x;
    int k, st, i;
    long a, b;
    if (!len || len > 127) return EINVAL;
    memcpy(cmd, buf, len);
    cmd[len] = 0;
    if (cmd[len - 1] == '\n') cmd[len - 1] = 0;
    if (!(t = slurp(path))) return EIO;
    parse_table(t, &x);
    st = stage_slot(path);
    if (!strcmp(cmd, "c")) {
        long v[6];
        int have[6];
        char *nt, cap[600], dflt[600], *d;
        if (fault("reject-commit")) { free(t); return EINVAL; }
        for (i = 0; i < 6; i++) { have[i] = stage[st].have[i]; v[i] = stage[st].v[i]; }
        if (fault("ignore-vo")) have[S_VO] = 0;
        if (fault("ignore-sclk")) have[S_SOFF] = have[S_SMAX] = 0;
        if (fault("ignore-mclk")) have[S_MMAX] = 0;
        nt = rewrite_table(t, v, have);
        if (nt) { spit(path, nt); free(nt); }
        memset(stage[st].have, 0, sizeof stage[st].have);
        if (fault("commit-resets-cap")) {   /* SMU 14: the power limit back at its default */
            char hw[600];
            const char *dev_end = strrchr(path, '/');
            snprintf(hw, sizeof hw, "%.*s/hwmon", (int)(dev_end - path), path);
            {   /* the first hwmon folder */
                char probe[700];
                for (k = 0; k < 64; k++) {
                    struct stat sb;
                    snprintf(probe, sizeof probe, "%s/hwmon%d/power1_cap", hw, k);
                    if (!stat(probe, &sb)) break;
                }
                if (k < 64) {
                    snprintf(cap, sizeof cap, "%s/hwmon%d/power1_cap", hw, k);
                    snprintf(dflt, sizeof dflt, "%s/hwmon%d/power1_cap_default", hw, k);
                    if ((d = slurp(dflt))) { spit(cap, d); free(d); }
                }
            }
        }
        free(t);
        return 0;
    }
    if (!strcmp(cmd, "r")) {
        char fp[600], *f;
        table fx;
        sibling(path, "pp_od_clk_voltage.factory", fp, sizeof fp);
        if ((f = slurp(fp))) {
            parse_table(f, &fx);
            for (i = 0; i < 6; i++) if (fx.have[i]) { stage[st].have[i] = 1; stage[st].v[i] = fx.v[i]; }
            free(f);
        } else {
            if (x.have[S_VO]) { stage[st].have[S_VO] = 1; stage[st].v[S_VO] = 0; }
            if (x.have[S_SOFF]) { stage[st].have[S_SOFF] = 1; stage[st].v[S_SOFF] = 0; }
        }
        free(t);
        return 0;
    }
    if (!strncmp(cmd, "vo ", 3) || !strncmp(cmd, "vo\t", 3)) {
        a = strtol(cmd + 3, NULL, 10);
        if (!x.rvo || a < x.r_vo[0] || a > x.r_vo[1]) { free(t); return EINVAL; }
        stage[st].have[S_VO] = 1; stage[st].v[S_VO] = a;
        free(t);
        return 0;
    }
    if (cmd[0] == 's' && cmd[1] == ' ') {
        char *e;
        a = strtol(cmd + 2, &e, 10);
        while (*e == ' ') e++;
        if (*e) {   /* "s L N": RDNA 3 */
            b = strtol(e, NULL, 10);
            if (!x.rdna3 || !x.rsclk || (a != 0 && a != 1) || b < x.r_sclk[0] || b > x.r_sclk[1]) { free(t); return EINVAL; }
            stage[st].have[a ? S_SMAX : S_SMIN] = 1; stage[st].v[a ? S_SMAX : S_SMIN] = b;
        } else {
            if (!x.rsoff || a < x.r_soff[0] || a > x.r_soff[1]) { free(t); return EINVAL; }
            stage[st].have[S_SOFF] = 1; stage[st].v[S_SOFF] = a;
        }
        free(t);
        return 0;
    }
    if (cmd[0] == 'm' && cmd[1] == ' ') {
        char *e;
        a = strtol(cmd + 2, &e, 10);
        b = strtol(e, NULL, 10);
        if (!x.rmclk || (a != 0 && a != 1) || b < x.r_mclk[0] || b > x.r_mclk[1]) { free(t); return EINVAL; }
        stage[st].have[a ? S_MMAX : S_MMIN] = 1; stage[st].v[a ? S_MMAX : S_MMIN] = b;
        free(t);
        return 0;
    }
    free(t);
    return EINVAL;
}

static int cap_write(const char *path, const char *buf, size_t len)
{
    char txt[64], mn[600], mx[600], *a, *b, *e;
    long long v, lo, hi;
    int rc = 0;
    if (!len || len >= sizeof txt) return EINVAL;
    memcpy(txt, buf, len);
    txt[len] = 0;
    v = strtoll(txt, &e, 10);
    if (e == txt || (*e && *e != '\n')) return EINVAL;
    if (fault("reject-cap")) return EIO;
    sibling(path, "power1_cap_min", mn, sizeof mn);
    sibling(path, "power1_cap_max", mx, sizeof mx);
    a = slurp(mn); b = slurp(mx);
    if (!a || !b) rc = EINVAL;
    else {
        lo = strtoll(a, NULL, 10); hi = strtoll(b, NULL, 10);
        if (v < lo || v > hi) rc = EINVAL;
        else if (!fault("ignore-cap")) {
            char o[40];
            snprintf(o, sizeof o, "%lld\n", v);
            spit(path, o);
        }
    }
    free(a); free(b);
    return rc;
}

static int is_real_guarded(const char *p)
{
    return !strncmp(p, "/sys/", 5) || !strcmp(p, "/sys") || !strncmp(p, "/proc/sys", 9) || (!strncmp(p, "/dev/", 5) && strcmp(p, "/dev/null"));
}

/* 0 = not ours (go on to libc); else the fd to hand back (>= 0) or -1 with errno */
static int hook_open(const char *path, int flags, int *handled)
{
    const char *r = root();
    const char *base;
    int i, fd;
    *handled = 0;
    if (inside || !path || (flags & O_ACCMODE) == O_RDONLY) return 0;
    if (path[0] != '/') return 0;
    if (r && !strncmp(path, r, strlen(r)) && path[strlen(r)] == '/') {
        const char *rel = path + strlen(r);
        if (strncmp(rel, "/sys/", 5)) return 0;   /* the scratch folder's own files (sockets, logs): not a card */
        *handled = 1;
        base = strrchr(path, '/') + 1;
        if (strcmp(base, "pp_od_clk_voltage") && strcmp(base, "power1_cap")) {
            logline(path, "(open for writing)", 18, "DENIED");
            errno = EACCES;
            return -1;
        }
        inside++;
        fd = r_open("/dev/null", O_WRONLY | O_CLOEXEC);
        inside--;
        if (fd < 0) return -1;
        pthread_mutex_lock(&lk);
        for (i = 0; i < MAXT; i++) if (!tracked[i].kind) break;
        if (i < MAXT) { tracked[i].fd = fd; tracked[i].kind = strcmp(base, "power1_cap") ? 1 : 2; snprintf(tracked[i].path, sizeof tracked[i].path, "%s", path); }
        pthread_mutex_unlock(&lk);
        return fd;
    }
    if (is_real_guarded(path)) {
        *handled = 1;
        logline(path, "(open for writing)", 18, "BLOCKED");
        errno = EACCES;
        return -1;
    }
    return 0;
}

#define OPEN_BODY(realfn, ...) \
    int h, fd; mode_t mode = 0; \
    init(); \
    if (flags & (O_CREAT | O_TMPFILE)) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); } \
    fd = hook_open(path, flags, &h); \
    if (h) return fd; \
    return realfn(__VA_ARGS__, flags, mode)

int open(const char *path, int flags, ...) { OPEN_BODY(r_open, path); }
int open64(const char *path, int flags, ...) { OPEN_BODY(r_open64, path); }
int openat(int dirfd, const char *path, int flags, ...) { OPEN_BODY(r_openat, dirfd, path); }
int openat64(int dirfd, const char *path, int flags, ...) { OPEN_BODY(r_openat64, dirfd, path); }
int __open_2(const char *path, int flags);
int __open_2(const char *path, int flags) { return open(path, flags); }
int __open64_2(const char *path, int flags);
int __open64_2(const char *path, int flags) { return open64(path, flags); }

static int find_tracked(int fd)
{
    int i;
    for (i = 0; i < MAXT; i++) if (tracked[i].kind && tracked[i].fd == fd) return i;
    return -1;
}

ssize_t write(int fd, const void *buf, size_t n)
{
    int k, rc;
    char path[512];
    init();
    if (inside) return r_write(fd, buf, n);
    pthread_mutex_lock(&lk);
    k = find_tracked(fd);
    if (k < 0) { pthread_mutex_unlock(&lk); return r_write(fd, buf, n); }
    snprintf(path, sizeof path, "%s", tracked[k].path);
    {
        const char *d = getenv("FAKE_SYSFS_DELAY_MS");
        if (d && atoi(d) > 0) { struct timespec ts = { 0, (long)atoi(d) * 1000000L }; nanosleep(&ts, NULL); }
    }
    rc = tracked[k].kind == 1 ? od_write(path, buf, n) : cap_write(path, buf, n);
    logline(path, buf, n, rc ? strerror(rc) : "ok");
    pthread_mutex_unlock(&lk);
    if (rc) { errno = rc; return -1; }
    return (ssize_t)n;
}

ssize_t writev(int fd, const struct iovec *iov, int cnt)
{
    char b[512];
    size_t n = 0;
    int i, k;
    init();
    pthread_mutex_lock(&lk);
    k = find_tracked(fd);
    pthread_mutex_unlock(&lk);
    if (k < 0 || inside) return r_writev(fd, iov, cnt);
    for (i = 0; i < cnt && n < sizeof b; i++) {
        size_t c = iov[i].iov_len < sizeof b - n ? iov[i].iov_len : sizeof b - n;
        memcpy(b + n, iov[i].iov_base, c);
        n += c;
    }
    return write(fd, b, n);
}

int close(int fd)
{
    int k;
    init();
    if (!inside) {
        pthread_mutex_lock(&lk);
        if ((k = find_tracked(fd)) >= 0) tracked[k].kind = 0;
        pthread_mutex_unlock(&lk);
    }
    return r_close(fd);
}
