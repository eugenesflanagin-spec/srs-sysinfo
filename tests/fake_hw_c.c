/* tests/fake_hw_c.c - chain C's made-up hardware for srs-burnerd's tests (SRS 4.0 "see everything", task 9), built into
 * fake-sysfs.so next to tests/fake_sysfs.c (which calls fhc_open and fhc_write from one hook line at its open and write
 * dispatch points). The read side (read, pread, pread64 and their _FORTIFY_SOURCE forms), and from task 10 fstat / fstat64 and
 * pwrite / pwrite64, are this file's own interposers: they act only on the made-up smn, msr and (task 11) EC files and pass
 * everything else straight to libc.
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
 *   ROOT/dev/cpu/N/msr (task 10)        the msr driver's file of CPU N, as systemd's OpenFile= hands it to srs-burnerd (opened by
 *                                       tests/fdpass-launch.py, read-only). fstat / fstat64 on such a descriptor (found by
 *                                       /proc/self/fd/N, so an inherited one counts) report S_IFCHR | makedev(202, N); every other
 *                                       file keeps its real type. pread / pread64 / read of 8 bytes at offset MSR answer from the
 *                                       plain file ROOT/dev/cpu/N/msr.fake, one line per MSR "0xC0010015 0x0000000009000011", and
 *                                       log "dev/cpu/N/msr<TAB>pread 0xC0010015<TAB>ok"; an MSR it does not list fails with EIO
 *                                       (logged "EIO"), as the kernel's msr driver does for an MSR the CPU lacks. ANY write or
 *                                       pwrite on it is logged FORBIDDEN and then handed to the kernel unchanged (so the EBADF a
 *                                       read-only descriptor gives is the kernel's).
 *   /dev/cpu/... (the REAL one)         any open is refused and logged BLOCKED: a test never reads a real MSR.
 *   ROOT/sys/kernel/debug/ec/ec0/io (task 11)  the ec_sys module's file of the EC's 256 registers: a plain file, read as it is.
 *                                       Every read-open is logged "sys/kernel/debug/ec/ec0/io<TAB>(read)<TAB>ok" (or ENOENT,
 *                                       EACCES: the open's result); a write-open is
 *                                       logged "(write)<TAB>FORBIDDEN" and refused (EACCES); a write or pwrite on a descriptor of it
 *                                       is logged FORBIDDEN and refused (EBADF). SRS never writes the EC.
 *   /sys/kernel/debug/ec (the REAL one) any open, however it is spelled (and by realpath), is refused and logged BLOCKED: a test
 *                                       never reads the real EC.
 *
 * Faults (FAKE_SYSFS_FAULT, a comma list, as fake_sysfs.c reads it):
 *   smn-foreign-after-N  the read after the N-th select (from 1) returns another address's value once (as when another
 *                        program selected between this select and its read): the value of 0x000501F0, which fake_smn does not
 *                        list (0xFFFFFFFF)
 *   smn-foreign-always   a persistent foreign select: every read returns a value that changes from read to read (0xF00000nn).
 *                        DESIGN LIMIT (said in the report): a foreign program that keeps selecting ONE address would give two
 *                        equal wrong reads, which the two-read check cannot see; srs-root's lock (flock) is the real guard
 *   msr-slow             (task 10 fix round 1) each made-up msr pread takes 300 ms, so two asks overlap
 *   smn-erofs            a write to smn fails with EROFS (the driver loaded after the service started: its unit then leaves
 *                        the file read-only)
 *   ec-slow              (task 11) each read-open of the made-up io takes 600 ms (a slow EC: 256 transactions), so asks overlap
 *   ec-tick              (task 11) each read-open of the made-up io first adds 1 to its byte 0x42 (a register that changes
 *                        between two reads)
 *   ec-crawl             (task 11 fix round 1) each read / pread of the made-up io takes 400 ms (an EC that answers, slowly)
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
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

int fhc_open(int dirfd, const char *rpath, int flags, int *handled);
int fhc_write(int fd, const void *buf, size_t n, ssize_t *ret);

typedef int (*hc_open_fn)(const char *, int, ...);
typedef ssize_t (*hc_read_fn)(int, void *, size_t);
typedef ssize_t (*hc_pread_fn)(int, void *, size_t, off_t);
typedef ssize_t (*hc_write_fn)(int, const void *, size_t);
typedef int (*hc_close_fn)(int);
typedef int (*hc_fstat_fn)(int, struct stat *);
typedef int (*hc_fstat64_fn)(int, struct stat64 *);
typedef ssize_t (*hc_pwrite_fn)(int, const void *, size_t, off_t);
static int hc_ready;   /* every pointer below is set before this is: two threads may run the first call together */
static hc_fstat_fn h_fstat;
static hc_fstat64_fn h_fstat64;
static hc_pwrite_fn h_pwrite, h_pwrite64;
static hc_open_fn h_open;
static hc_read_fn h_read;
static hc_pread_fn h_pread, h_pread64;
static hc_write_fn h_write;
static hc_close_fn h_close;
static pthread_mutex_t hc_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned hc_value;           /* the driver's one result: what the last select read */
static int hc_selects, hc_reads, hc_foreign_due;

static int hc_sys_fstat(int fd, struct stat *st) { return (int)syscall(SYS_fstat, fd, st); }

static void hc_init(void)
{
    if (__atomic_load_n(&hc_ready, __ATOMIC_ACQUIRE)) return;
    h_open = (hc_open_fn)dlsym(RTLD_NEXT, "open");
    h_pread = (hc_pread_fn)dlsym(RTLD_NEXT, "pread");
    h_pread64 = (hc_pread_fn)dlsym(RTLD_NEXT, "pread64");
    h_write = (hc_write_fn)dlsym(RTLD_NEXT, "write");
    h_close = (hc_close_fn)dlsym(RTLD_NEXT, "close");
    h_fstat = (hc_fstat_fn)dlsym(RTLD_NEXT, "fstat");
    if (!h_fstat) h_fstat = hc_sys_fstat;   /* glibc before 2.33 exports no fstat (its programs call __fxstat, not hooked here) */
    h_fstat64 = (hc_fstat64_fn)dlsym(RTLD_NEXT, "fstat64");
    h_pwrite = (hc_pwrite_fn)dlsym(RTLD_NEXT, "pwrite");
    h_pwrite64 = (hc_pwrite_fn)dlsym(RTLD_NEXT, "pwrite64");
    if (!h_pwrite64) h_pwrite64 = h_pwrite;
    h_read = (hc_read_fn)dlsym(RTLD_NEXT, "read");
    __atomic_store_n(&hc_ready, 1, __ATOMIC_RELEASE);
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
    const char *lf = getenv("FAKE_SYSFS_LOG"), *alert = getenv("FAKE_SYSFS_ALERT_LOG");   /* C's gate: FORBIDDEN / BLOCKED lines also go here */
    char line[300];
    int fd, n;
    if (!lf && !alert) return;
    n = snprintf(line, sizeof line, "%s\t%s\n", what, result);
    if (lf && (fd = h_open(lf, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600)) >= 0) { if (h_write(fd, line, (size_t)n) < 0) { /* nothing to do */ } h_close(fd); }
    if (alert && (!strcmp(result, "FORBIDDEN") || !strcmp(result, "BLOCKED")) && (fd = h_open(alert, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600)) >= 0) {
        if (h_write(fd, line, (size_t)n) < 0) { /* nothing to do */ }
        h_close(fd);
    }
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
    hc_init();
    if (fd < 0 || !hc_smn_path(p, sizeof p) || stat(p, &a) || h_fstat(fd, &b)) return 0;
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
    {   /* task 10: the REAL /dev/cpu (msr, cpuid), however it is spelled: never from a test */
        char rp[PATH_MAX], sq[PATH_MAX];
        size_t k = 0;
        const char *q;
        for (q = path; *q && k + 1 < sizeof sq; q++) if (!(*q == '/' && k && sq[k - 1] == '/')) sq[k++] = *q;   /* "//" -> "/" */
        sq[k] = 0;
        if ((!strncmp(sq, "/dev/cpu", 8) && (!sq[8] || sq[8] == '/')) || (realpath(path, rp) && !strncmp(rp, "/dev/cpu", 8) && (!rp[8] || rp[8] == '/'))) {
            *handled = 1;
            hc_log("/dev/cpu\t(open)", "BLOCKED");
            errno = EACCES;
            return -1;
        }
    }
    {   /* task 11: the REAL /sys/kernel/debug/ec (the EC through ec_sys), however it is spelled: never from a test */
        char rp[PATH_MAX], sq[PATH_MAX];
        size_t k = 0;
        const char *q;
        for (q = path; *q && k + 1 < sizeof sq; q++) if (!(*q == '/' && k && sq[k - 1] == '/')) sq[k++] = *q;
        sq[k] = 0;
        if ((!strncmp(sq, "/sys/kernel/debug/ec", 20) && (!sq[20] || sq[20] == '/')) ||
            (realpath(path, rp) && !strncmp(rp, "/sys/kernel/debug/ec", 20) && (!rp[20] || rp[20] == '/'))) {
            *handled = 1;
            hc_log("/sys/kernel/debug/ec\t(open)", "BLOCKED");
            errno = EACCES;
            return -1;
        }
    }
    if (!strcmp(path, "/run/srs-smn.lock")) {   /* the real one: never from a test */
        *handled = 1;
        hc_log("/run/srs-smn.lock\t(open)", "BLOCKED");
        errno = EACCES;
        return -1;
    }
    if (!(r = hc_root())) return 0;
    snprintf(p, sizeof p, "%s/sys/kernel/debug/ec/ec0/io", r);   /* task 11: the made-up EC */
    if (!strcmp(path, p)) {
        if ((flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC | O_APPEND))) {
            *handled = 1;
            hc_log("sys/kernel/debug/ec/ec0/io\t(write)", "FORBIDDEN");
            errno = EACCES;
            return -1;
        }
        if (hc_fault("ec-slow", NULL)) { struct timespec ts = { 0, 600 * 1000000L }; nanosleep(&ts, NULL); }
        if (hc_fault("ec-tick", NULL)) {   /* a register that changes: byte 0x42 + 1 (the plain file, through the real calls) */
            int fd = h_open(path, O_RDWR | O_CLOEXEC);
            unsigned char b;
            if (fd >= 0) {
                if (h_pread(fd, &b, 1, 0x42) == 1) { b++; if (h_pwrite(fd, &b, 1, 0x42) != 1) { /* nothing to do */ } }
                h_close(fd);
            }
        }
        {   /* the plain file, opened as asked (read-only); logged with its result */
            int fd = h_open(path, flags), e = errno;
            hc_log("sys/kernel/debug/ec/ec0/io\t(read)", fd >= 0 ? "ok" : e == ENOENT ? "ENOENT" : e == EACCES ? "EACCES" : "error");
            *handled = 1;
            errno = e;
            return fd;
        }
    }
    snprintf(p, sizeof p, "%s/sys/kernel/ryzen_smu_drv/pm_table", r);
    if (!strcmp(path, p) && (flags & O_ACCMODE) == O_RDONLY) { hc_log("sys/kernel/ryzen_smu_drv/pm_table\t(read)", "ok"); return 0; }
    snprintf(p, sizeof p, "%s/sys/kernel/ryzen_smu_drv/smn", r);
    if (strcmp(path, p)) return 0;
    *handled = 1;   /* the made-up smn: a plain file opened as it is asked (never created or cut) */
    return h_open(path, flags & ~(O_CREAT | O_TRUNC | O_APPEND | O_TMPFILE));
}

/* fake_sysfs.c's write dispatch point: 1 = this was the made-up smn (*ret is write()'s return, errno set when -1) */
static int hc_msr_cpu(int fd);
static void hc_msr_forbid(int cpu, const char *how);

static int hc_is_ec(int fd);

int fhc_write(int fd, const void *buf, size_t n, ssize_t *ret)
{
    char what[120];
    int cpu;
    hc_init();
    if (hc_is_ec(fd)) {   /* task 11: never from SRS */
        hc_log("sys/kernel/debug/ec/ec0/io\twrite", "FORBIDDEN");
        errno = EBADF;
        *ret = -1;
        return 1;
    }
    if ((cpu = hc_msr_cpu(fd)) >= 0) {   /* task 10: never from SRS - logged, then the kernel answers (EBADF on a read-only one) */
        hc_msr_forbid(cpu, "write");
        *ret = h_write(fd, buf, n);
        return 1;
    }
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

/* ---- task 11: the made-up EC ---- */
/* is fd the made-up ROOT/sys/kernel/debug/ec/ec0/io? (by /proc/self/fd, so an inherited descriptor counts) */
static int hc_is_ec(int fd)
{
    char lk[64], p[PATH_MAX], rr[PATH_MAX], want[PATH_MAX + 40];
    const char *r = hc_root();
    ssize_t l;
    if (fd < 0 || !r || !realpath(r, rr)) return 0;
    snprintf(lk, sizeof lk, "/proc/self/fd/%d", fd);
    if ((l = readlink(lk, p, sizeof p - 1)) <= 0) return 0;
    p[l] = 0;
    snprintf(want, sizeof want, "%s/sys/kernel/debug/ec/ec0/io", rr);
    return !strcmp(p, want);
}

/* ---- task 10: the made-up msr driver ---- */
/* the CPU whose ROOT/dev/cpu/N/msr fd is (by /proc/self/fd, so an inherited descriptor counts), else -1 */
static int hc_msr_cpu(int fd)
{
    char lk[64], p[PATH_MAX], rr[PATH_MAX], *e;
    const char *r = hc_root();
    ssize_t l;
    size_t rl;
    long cpu;
    if (fd < 0 || !r || !realpath(r, rr)) return -1;
    snprintf(lk, sizeof lk, "/proc/self/fd/%d", fd);
    if ((l = readlink(lk, p, sizeof p - 1)) <= 0) return -1;
    p[l] = 0;
    rl = strlen(rr);
    if (strncmp(p, rr, rl) || strncmp(p + rl, "/dev/cpu/", 9)) return -1;
    cpu = strtol(p + rl + 9, &e, 10);
    if (e == p + rl + 9 || strcmp(e, "/msr") || cpu < 0 || cpu > 4095) return -1;
    return (int)cpu;
}

static void hc_msr_forbid(int cpu, const char *how)
{
    char what[120];
    snprintf(what, sizeof what, "dev/cpu/%d/msr\t%s", cpu, how);
    hc_log(what, "FORBIDDEN");
}

/* the value ROOT/dev/cpu/N/msr.fake lists for msr: 0 = *v, -1 = not listed */
static int hc_msr_lookup(int cpu, unsigned msr, unsigned long long *v)
{
    char p[PATH_MAX], b[16384], *line, *save = NULL;
    const char *r = hc_root();
    ssize_t got = 0, k;
    int fd;
    if (!r) return -1;
    snprintf(p, sizeof p, "%s/dev/cpu/%d/msr.fake", r, cpu);
    if ((fd = h_open(p, O_RDONLY | O_CLOEXEC)) < 0) return -1;
    while ((size_t)got < sizeof b - 1 && (k = h_read(fd, b + got, sizeof b - 1 - (size_t)got)) > 0) got += k;
    h_close(fd);
    b[got > 0 ? got : 0] = 0;
    for (line = strtok_r(b, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        unsigned a;
        unsigned long long x;
        if (sscanf(line, "%x %llx", &a, &x) == 2 && a == msr) { *v = x; return 0; }
    }
    return -1;
}

/* the msr driver's read: 8 bytes (count a multiple of 8, as msr_read checks) of MSR off, or EIO */
static ssize_t hc_msr_read(int cpu, void *buf, size_t n, off_t off)
{
    char what[120];
    unsigned long long v;
    if (n % 8) { errno = EINVAL; return -1; }
    if (hc_fault("msr-slow", NULL)) { struct timespec ts = { 0, 300 * 1000000L }; nanosleep(&ts, NULL); }   /* (overlap two asks) */
    if (off < 0 || off > 0xFFFFFFFFLL || hc_msr_lookup(cpu, (unsigned)off, &v)) {
        snprintf(what, sizeof what, "dev/cpu/%d/msr\tpread 0x%08llX", cpu, (unsigned long long)off);
        hc_log(what, "EIO");
        errno = EIO;
        return -1;
    }
    snprintf(what, sizeof what, "dev/cpu/%d/msr\tpread 0x%08llX", cpu, (unsigned long long)off);
    hc_log(what, "ok");
    if (n) memcpy(buf, &v, 8);   /* (the driver reads the one MSR again for each further 8 bytes; SRS asks 8) */
    return n ? 8 : 0;
}

int fstat(int fd, struct stat *st)
{
    int r, cpu;
    hc_init();
    r = h_fstat(fd, st);
    if (!r && (cpu = hc_msr_cpu(fd)) >= 0) { st->st_mode = S_IFCHR | (st->st_mode & 07777); st->st_rdev = makedev(202, (unsigned)cpu); }
    return r;
}

int fstat64(int fd, struct stat64 *st)
{
    int r, cpu;
    hc_init();
    if (!h_fstat64) { errno = ENOSYS; return -1; }
    r = h_fstat64(fd, st);
    if (!r && (cpu = hc_msr_cpu(fd)) >= 0) { st->st_mode = S_IFCHR | (st->st_mode & 07777); st->st_rdev = makedev(202, (unsigned)cpu); }
    return r;
}

ssize_t pwrite(int fd, const void *buf, size_t n, off_t off)
{
    int cpu;
    hc_init();
    if (hc_is_ec(fd)) { hc_log("sys/kernel/debug/ec/ec0/io\tpwrite", "FORBIDDEN"); errno = EBADF; return -1; }   /* task 11 */
    if ((cpu = hc_msr_cpu(fd)) >= 0) hc_msr_forbid(cpu, "pwrite");   /* logged, then the kernel answers */
    return h_pwrite(fd, buf, n, off);
}

ssize_t pwrite64(int fd, const void *buf, size_t n, off_t off);
ssize_t pwrite64(int fd, const void *buf, size_t n, off_t off)
{
    int cpu;
    hc_init();
    if (hc_is_ec(fd)) { hc_log("sys/kernel/debug/ec/ec0/io\tpwrite", "FORBIDDEN"); errno = EBADF; return -1; }   /* task 11 */
    if ((cpu = hc_msr_cpu(fd)) >= 0) hc_msr_forbid(cpu, "pwrite");
    return h_pwrite64(fd, buf, n, off);
}

ssize_t read(int fd, void *buf, size_t n)
{
    int cpu;
    hc_init();
    if (hc_fault("ec-crawl", NULL) && hc_is_ec(fd)) { struct timespec ts = { 0, 400 * 1000000L }; nanosleep(&ts, NULL); }   /* task 11 */
    if (hc_is_smn(fd)) return hc_smn_read(buf, n, 0);
    if ((cpu = hc_msr_cpu(fd)) >= 0) return hc_msr_read(cpu, buf, n, lseek(fd, 0, SEEK_CUR));
    return h_read(fd, buf, n);
}

ssize_t pread(int fd, void *buf, size_t n, off_t off)
{
    int cpu;
    hc_init();
    if (hc_fault("ec-crawl", NULL) && hc_is_ec(fd)) { struct timespec ts = { 0, 400 * 1000000L }; nanosleep(&ts, NULL); }   /* task 11 */
    if (hc_is_smn(fd)) return hc_smn_read(buf, n, off);
    if ((cpu = hc_msr_cpu(fd)) >= 0) return hc_msr_read(cpu, buf, n, off);
    return h_pread(fd, buf, n, off);
}

ssize_t pread64(int fd, void *buf, size_t n, off_t off)
{
    int cpu;
    hc_init();
    if (hc_fault("ec-crawl", NULL) && hc_is_ec(fd)) { struct timespec ts = { 0, 400 * 1000000L }; nanosleep(&ts, NULL); }   /* task 11 */
    if (hc_is_smn(fd)) return hc_smn_read(buf, n, off);
    if ((cpu = hc_msr_cpu(fd)) >= 0) return hc_msr_read(cpu, buf, n, off);
    return h_pread64(fd, buf, n, off);
}

/* _FORTIFY_SOURCE turns read / pread with a buffer of known size into these: the same, with the size check */
ssize_t __read_chk(int fd, void *buf, size_t n, size_t buflen);
ssize_t __read_chk(int fd, void *buf, size_t n, size_t buflen) { if (n > buflen) abort(); return read(fd, buf, n); }
ssize_t __pread_chk(int fd, void *buf, size_t n, off_t off, size_t buflen);
ssize_t __pread_chk(int fd, void *buf, size_t n, off_t off, size_t buflen) { if (n > buflen) abort(); return pread(fd, buf, n, off); }
ssize_t __pread64_chk(int fd, void *buf, size_t n, off_t off, size_t buflen);
ssize_t __pread64_chk(int fd, void *buf, size_t n, off_t off, size_t buflen) { if (n > buflen) abort(); return pread64(fd, buf, n, off); }
