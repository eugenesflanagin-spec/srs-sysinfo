/* tests/fake_hw_c.c - chain C's made-up hardware for srs-burnerd's tests (SRS 4.0 "see everything", task 9), built into
 * fake-sysfs.so next to tests/fake_sysfs.c (which calls fhc_open and fhc_write from one hook line at its open and write
 * dispatch points). The read side (read, pread, pread64 and their _FORTIFY_SOURCE forms) is this file's own interposers: they
 * act only on the made-up smn file and pass everything else straight to libc.
 *
 *   ROOT/sys/kernel/ryzen_smu_drv/smn   the ryzen_smu driver's SMN file (drv.c 0.1.7): a write of exactly 4 bytes SELECTS an
 *                                       address (little-endian) and the next read returns the value at that address from the
 *                                       plain file ROOT/fake_smn, one line per address "0x00050204 0x2626601E" (an address it
 *                                       does not list reads 0xFFFFFFFF). Every select is logged to FAKE_SYSFS_LOG:
 *                                       "sys/kernel/ryzen_smu_drv/smn<TAB>select 0x00050204<TAB>ok". A write of ANY OTHER size
 *                                       (the driver's 8-byte form is a real SMN write) is logged "FORBIDDEN", changes nothing
 *                                       and fails with EINVAL.
 *   ROOT/sys/kernel/ryzen_smu_drv/pm_table  every read-open is logged ("...pm_table<TAB>(read)<TAB>ok"), so a test can count the
 *                                       real reads; the file itself is read as it is.
 *   /run/srs-smn.lock (the REAL one)    any open is refused and logged BLOCKED: a test uses ROOT/run/srs-smn.lock only.
 *
 * Faults (FAKE_SYSFS_FAULT, a comma list, as fake_sysfs.c reads it):
 *   smn-foreign-after-N  the read after the N-th select (from 1) returns another address's value once (as when another
 *                        program selected between this select and its read): the value of 0x000501F0, which fake_smn does not
 *                        list (0xFFFFFFFF)
 *   smn-foreign-always   a persistent foreign select: every read returns a value that changes from read to read (0xF00000nn).
 *                        DESIGN LIMIT (said in the report): a foreign program that keeps selecting ONE address would give two
 *                        equal wrong reads, which the two-read check cannot see; srs-root's lock (flock) is the real guard
 *   smn-erofs            a write to smn fails with EROFS (the driver loaded after the service started: its unit then leaves
 *                        the file read-only)
 *
 * Test code only (built by make test-burnerd / test-cpu-see into DIST/test); never installed, never shipped.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

int fhc_open(int dirfd, const char *rpath, int flags, int *handled);
int fhc_write(int fd, const void *buf, size_t n, ssize_t *ret);

typedef int (*hc_open_fn)(const char *, int, ...);
typedef ssize_t (*hc_read_fn)(int, void *, size_t);
typedef ssize_t (*hc_pread_fn)(int, void *, size_t, off_t);
typedef ssize_t (*hc_write_fn)(int, const void *, size_t);
typedef int (*hc_close_fn)(int);
static hc_open_fn h_open;
static hc_read_fn h_read;
static hc_pread_fn h_pread, h_pread64;
static hc_write_fn h_write;
static hc_close_fn h_close;
static pthread_mutex_t hc_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned hc_value;           /* the driver's one result: what the last select read */
static int hc_selects, hc_reads, hc_foreign_due;

static void hc_init(void)
{
    if (h_read) return;
    h_open = (hc_open_fn)dlsym(RTLD_NEXT, "open");
    h_pread = (hc_pread_fn)dlsym(RTLD_NEXT, "pread");
    h_pread64 = (hc_pread_fn)dlsym(RTLD_NEXT, "pread64");
    h_write = (hc_write_fn)dlsym(RTLD_NEXT, "write");
    h_close = (hc_close_fn)dlsym(RTLD_NEXT, "close");
    h_read = (hc_read_fn)dlsym(RTLD_NEXT, "read");
}

static const char *hc_root(void) { const char *r = getenv("FAKE_SYSFS_ROOT"); return r && r[0] == '/' && strlen(r) > 1 ? r : NULL; }

/* FAKE_SYSFS_FAULT names f (exactly, or "f<digits>" when num is given: *num = the digits) */
static int hc_fault(const char *f, int *num)
{
    const char *s = getenv("FAKE_SYSFS_FAULT");
    size_t l = strlen(f);
    while (s && *s) {
        if (!strncmp(s, f, l)) {
            if (num && s[l] >= '0' && s[l] <= '9') { *num = atoi(s + l); return 1; }
            if (!num && (s[l] == ',' || !s[l])) return 1;
        }
        s = strchr(s, ',');
        if (s) s++;
    }
    return 0;
}

static void hc_log(const char *what, const char *result)
{
    const char *lf = getenv("FAKE_SYSFS_LOG");
    char line[300];
    int fd, n;
    if (!lf) return;
    n = snprintf(line, sizeof line, "%s\t%s\n", what, result);
    fd = h_open(lf, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd >= 0) { if (h_write(fd, line, (size_t)n) < 0) { /* nothing to do */ } h_close(fd); }
}

static int hc_smn_path(char *out, size_t n)
{
    const char *r = hc_root();
    if (!r) return 0;
    snprintf(out, n, "%s/sys/kernel/ryzen_smu_drv/smn", r);
    return 1;
}

/* is fd the made-up smn file? (by its device and inode: a closed and reused descriptor number is never mistaken for it) */
static int hc_is_smn(int fd)
{
    char p[PATH_MAX];
    struct stat a, b;
    if (fd < 0 || !hc_smn_path(p, sizeof p) || stat(p, &a) || fstat(fd, &b)) return 0;
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && S_ISREG(b.st_mode);
}

/* the value fake_smn lists for addr (0xFFFFFFFF = not listed) */
static unsigned hc_lookup(unsigned addr)
{
    char p[PATH_MAX], b[16384], *line, *save = NULL;
    const char *r = hc_root();
    ssize_t got = 0, k;
    int fd;
    if (!r) return 0xFFFFFFFFu;
    snprintf(p, sizeof p, "%s/fake_smn", r);
    if ((fd = h_open(p, O_RDONLY | O_CLOEXEC)) < 0) return 0xFFFFFFFFu;
    while ((size_t)got < sizeof b - 1 && (k = h_read(fd, b + got, sizeof b - 1 - (size_t)got)) > 0) got += k;
    h_close(fd);
    b[got > 0 ? got : 0] = 0;
    for (line = strtok_r(b, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        unsigned a, v;
        if (sscanf(line, "%x %x", &a, &v) == 2 && a == addr) return v;
    }
    return 0xFFFFFFFFu;
}

/* fake_sysfs.c's open dispatch point: 1 in *handled = this answered (the descriptor, or -1 with errno) */
int fhc_open(int dirfd, const char *rpath, int flags, int *handled)
{
    char full[PATH_MAX], p[PATH_MAX];
    const char *path = rpath, *r;
    *handled = 0;
    hc_init();
    if (!rpath) return 0;
    if (rpath[0] != '/') {   /* relative to an open folder (openat), or to the current folder */
        char lk[64], dir[PATH_MAX];
        ssize_t l;
        if (dirfd == AT_FDCWD) { if (!getcwd(dir, sizeof dir)) return 0; }
        else {
            snprintf(lk, sizeof lk, "/proc/self/fd/%d", dirfd);
            if ((l = readlink(lk, dir, sizeof dir - 1)) <= 0) return 0;
            dir[l] = 0;
        }
        snprintf(full, sizeof full, "%s/%s", dir, rpath);
        path = full;
    }
    if (!strcmp(path, "/run/srs-smn.lock")) {   /* the real one: never from a test */
        *handled = 1;
        hc_log("/run/srs-smn.lock\t(open)", "BLOCKED");
        errno = EACCES;
        return -1;
    }
    if (!(r = hc_root())) return 0;
    snprintf(p, sizeof p, "%s/sys/kernel/ryzen_smu_drv/pm_table", r);
    if (!strcmp(path, p) && (flags & O_ACCMODE) == O_RDONLY) { hc_log("sys/kernel/ryzen_smu_drv/pm_table\t(read)", "ok"); return 0; }
    snprintf(p, sizeof p, "%s/sys/kernel/ryzen_smu_drv/smn", r);
    if (strcmp(path, p)) return 0;
    *handled = 1;   /* the made-up smn: a plain file opened as it is asked (never created or cut) */
    return h_open(path, flags & ~(O_CREAT | O_TRUNC | O_APPEND | O_TMPFILE));
}

/* fake_sysfs.c's write dispatch point: 1 = this was the made-up smn (*ret is write()'s return, errno set when -1) */
int fhc_write(int fd, const void *buf, size_t n, ssize_t *ret)
{
    char what[120];
    hc_init();
    if (!hc_is_smn(fd)) return 0;
    pthread_mutex_lock(&hc_mu);
    if (n != 4) {   /* the driver's 8-byte form would WRITE to the SMN address: never from SRS */
        snprintf(what, sizeof what, "sys/kernel/ryzen_smu_drv/smn\twrite of %zu bytes", n);
        hc_log(what, "FORBIDDEN");
        pthread_mutex_unlock(&hc_mu);
        errno = EINVAL;
        *ret = -1;
        return 1;
    }
    if (hc_fault("smn-erofs", NULL)) {
        hc_log("sys/kernel/ryzen_smu_drv/smn\tselect", "EROFS");
        pthread_mutex_unlock(&hc_mu);
        errno = EROFS;
        *ret = -1;
        return 1;
    }
    {
        const unsigned char *b = buf;
        unsigned addr = (unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24;
        int at = 0;
        hc_selects++;
        hc_value = hc_lookup(addr);
        if (hc_fault("smn-foreign-after-", &at) && hc_selects == at) hc_foreign_due = 1;
        snprintf(what, sizeof what, "sys/kernel/ryzen_smu_drv/smn\tselect 0x%08X", addr);
        hc_log(what, "ok");
    }
    pthread_mutex_unlock(&hc_mu);
    *ret = 4;
    return 1;
}

/* the driver's result as a read gives it: 4 bytes from offset 0 */
static ssize_t hc_smn_read(void *buf, size_t n, off_t off)
{
    unsigned v;
    unsigned char b[4];
    size_t k;
    pthread_mutex_lock(&hc_mu);
    hc_reads++;
    v = hc_value;
    if (hc_foreign_due) { hc_foreign_due = 0; v = hc_lookup(0x000501F0u); hc_log("sys/kernel/ryzen_smu_drv/smn\tread", "foreign once"); }
    else if (hc_fault("smn-foreign-always", NULL)) v = 0xF0000000u | (unsigned)(hc_reads & 0xFF);
    pthread_mutex_unlock(&hc_mu);
    if (off >= 4) return 0;
    b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24);
    k = 4 - (size_t)off < n ? 4 - (size_t)off : n;
    memcpy(buf, b + off, k);
    return (ssize_t)k;
}

ssize_t read(int fd, void *buf, size_t n)
{
    hc_init();
    if (hc_is_smn(fd)) return hc_smn_read(buf, n, 0);
    return h_read(fd, buf, n);
}

ssize_t pread(int fd, void *buf, size_t n, off_t off)
{
    hc_init();
    if (hc_is_smn(fd)) return hc_smn_read(buf, n, off);
    return h_pread(fd, buf, n, off);
}

ssize_t pread64(int fd, void *buf, size_t n, off_t off)
{
    hc_init();
    if (hc_is_smn(fd)) return hc_smn_read(buf, n, off);
    return h_pread64(fd, buf, n, off);
}

/* _FORTIFY_SOURCE turns read / pread with a buffer of known size into these: the same, with the size check */
ssize_t __read_chk(int fd, void *buf, size_t n, size_t buflen);
ssize_t __read_chk(int fd, void *buf, size_t n, size_t buflen) { if (n > buflen) abort(); return read(fd, buf, n); }
ssize_t __pread_chk(int fd, void *buf, size_t n, off_t off, size_t buflen);
ssize_t __pread_chk(int fd, void *buf, size_t n, off_t off, size_t buflen) { if (n > buflen) abort(); return pread(fd, buf, n, off); }
ssize_t __pread64_chk(int fd, void *buf, size_t n, off_t off, size_t buflen);
ssize_t __pread64_chk(int fd, void *buf, size_t n, off_t off, size_t buflen) { if (n > buflen) abort(); return pread64(fd, buf, n, off); }
