/* tests/fake_hw_d.c - chain D's made-up hardware (4.0 CPU writes). Test code only: linked into a test executable (never into
 * the preloaded tests/fake_sysfs.c library), reached through the two weak hooks of IR-8 that fake_sysfs.c calls. State is in
 * plain files under ROOT; there is no read interposer.
 *
 *   int fake_hw_d_open(const char *path, int flags);       asked FIRST for a write-open of ROOT/sys/devices/system/cpu/cpufreq/...
 *                                                           (the hook lines of fake_sysfs.c); -2 = not mine, an fd, or -1 + errno.
 *   ssize_t fake_hw_d_write(int fd, const char *path, int kind, const void *buf, size_t n);
 *                                                           asked for a write to a tracked file (kind 4 smu_args, 5 rsmu_cmd ...);
 *                                                           -2 = not mine. NOT asked for the MP1 / HSMP command files, nor for an
 *                                                           rsmu_cmd write that is not a 4-byte opcode or is on the never-list.
 *
 * Task 3 (the PBO limit sets, RSMU 0x56 PPT / 0x57 TDC / 0x58 EDC / 0x59 Tctl on Zen 4 Raphael):
 *  - a limit message runs only when the central list (cs_ops) AND D's table (cs_lim_msgs) allow it with that argument; the same
 *    tables cpu_smu.c sends from. Anything else is logged FORBIDDEN and changes nothing. The stored value is ROOT/sys/kernel/
 *    ryzen_smu_drv/fake_lim, one line per limit "ppt 88" - and (Task 11, M7) when ROOT's ryzen_smu_drv/pm_table is a plain file, the
 *    stored limit's LIMIT float is rewritten there at chain C's index (PPT 2, TDC 8, EDC 61, Tctl 10), so C's reader in srs-burnerd
 *    decodes what the made-up SMU stored (chain C's tests/fake_hw_c.c is not touched); the log line is
 *      rsmu_cmd<TAB>0x56 arg 0x0001D4C0<TAB>status 0x01 set ppt 120      ("ignored" / "busy" instead of "set" for the faults)
 *  - faults (FAKE_SYSFS_FAULT, comma separated, read from the service's own environment; the counts start again when the text
 *    changes; every fault but smu-foreign-args also has the "-once" (only the first limit set) and "-after-N" (every limit set
 *    after the N-th) forms, as A's faults do):
 *      smu-lim-ignore              false OK: status 1, nothing stored
 *      smu-lim-clamp:WHICH:MAX     status 1; WHICH (ppt|tdc|edc|tctl) is stored as at most MAX (a hardware clamp)
 *      smu-lim-wrong-field         stored as the NEXT limit (ppt -> tdc -> edc -> tctl -> ppt)
 *      smu-lim-busy                status 0xFC, nothing stored
 *      smu-foreign-args-after-N:WORD   another program's smu_args write lands between SRS's argument write and its command write
 *                                  of the N-th rsmu_cmd command (any message; -once = the first): smu_args then holds WORD and
 *                                  the command runs with it. Logged on smu_args as "foreign ok".
 *  - the allow rule reads the same production tables as cpu_smu.c, so "no FORBIDDEN in the log" is not proof of correct rows: the
 *    independent oracle is the literal words and opcodes in tests/cpw_limits_unit.c.
 *  - the made-up SMU of tests/fake_sysfs.c keeps its own rules for every other message; the interleave flag of that library is
 *    not cleared by a command this file ran, so a test of the SMU lock checks the ORDER from the log itself.
 *  - FORBIDDEN, as M11 asks: a write-open of any path ending in /msr, and a write-open of hwmon/ * /pwm* (fan control). The
    open hook of fake_sysfs.c asks this hook about both (RQ-D4, test-fake exception), so they fire at runtime; the unit also calls it directly.
 * Task 4 (the kernel power files: boost, EPP, scaling_max_freq; made-up tree under ROOT/sys/devices/system/cpu, built by
 * fake_cpufreq_build, see tests/fake_hw_d.h; the files behave as the Linux v7.4 source, research B.6):
 *  - a write-open under .../cpu/cpufreq/ or .../cpuN/cpufreq/ is allowed ONLY for cpufreq/boost, policyN/energy_performance_preference
 *    and policyN/scaling_max_freq (exactly the files of the service unit's chain D block); any other file is logged FORBIDDEN
 *    and refused (EACCES). The fd is a real fd of the file; the write hook finds the file again through /proc/self/fd.
 *  - boost: "0" / "1" (newline allowed), anything else EINVAL. 0: every policy's cpuinfo_max_freq = nominal at once and the shown
 *    max / min follow at once. 1: cpuinfo_max_freq = amd_pstate_max_freq at once, the shown max / min follow after a lag of 3 ms (a
 *    detached thread: the kernel's work queue; fault sysfs-boost-lag:MS changes it, 0 = at once).
 *  - EPP: a known word (default performance balance_performance balance_power power dynamic) or a number 0..255; "custom" and
 *    anything else EINVAL; under the performance governor everything but "performance" / 0 is EBUSY.
 *  - scaling_max_freq: unsigned decimal, else EINVAL; above 2147483647 EINVAL except 4294967295 (= no request). The REQUEST is kept
 *    (fake_req_max); the shown value is clamp(min(request, cpuinfo_max_freq), cpuinfo_min_freq, cpuinfo_max_freq); the shown
 *    minimum is min(clamp(its request), shown max).
 *  - faults (FAKE_SYSFS_FAULT; the -once / -after-N forms work for the first two):
 *      sysfs-eio-unchanged         every cpufreq write fails with EIO and changes nothing
 *      sysfs-eio-changed           every cpufreq write changes the file, then fails with EIO
 *      sysfs-max-off-by-mhz        a max clock request shows 5 MHz (5000 kHz) too high (Task 6: also -once / -after-N, counted in
 *                                  cpufreq writes: only what the first write / the writes after the N-th make the files show)
 *      sysfs-max-lost-on-boost     a boost write of 1 drops the max-clock request (the old value does not come back)
 *      sysfs-boost-moves-max       (Task 6 fix round 1) a boost write of 1 rewrites every max-clock request below the nominal clock to
 *                                  amd_pstate_max_freq (a kernel whose boost path moves a request)
 *      sysfs-boost-lag:MS          see above
 *      sysfs-max-lag:MS            a scaling_max_freq write shows after MS ms (the kernel applies it from a work queue; default 0)
 *      sysfs-max-one-sibling       only the first policy of a core's pair takes a max write (the second one says OK and keeps its value)
 *      boost-unsupported           every boost write is EINVAL, nothing changes (research B.6)
 *      boost-partial-after-N       the first N policies take a boost write, then EINVAL; the global file keeps its old value
 *    EPP is SHOWN the kernel's way: a written "default" reads back as balance_performance, "dynamic" as
 *    dynamic(profile:balance_performance), 0 as performance; under a non-performance governor the available list is all seven words
 *    with a trailing space (amd-pstate.c show_energy_performance_preference / show_energy_performance_available_preferences).
 *    With no minimum request the shown minimum is amd_pstate_lowest_nonlinear_freq (amd_pstate_verify).
 *    A write-open honours O_NOFOLLOW (a link in place of the file is ELOOP).
 * Everything here talks to the files with raw system calls: the preloaded library must not see this file's own I/O.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_smu.h"
#include "cpu_smu_msgs.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "fake_hw_d.h"

int fake_hw_d_open(const char *path, int flags);
ssize_t fake_hw_d_write(int fd, const char *path, int kind, const void *buf, size_t n);

static long raw_open(const char *p, int flags) { return syscall(SYS_openat, AT_FDCWD, p, flags, 0644); }
static ssize_t raw_slurp(const char *p, void *b, size_t cap)
{
    long fd = raw_open(p, O_RDONLY | O_CLOEXEC);
    ssize_t n = -1;
    if (fd < 0) return -1;
    n = (ssize_t)syscall(SYS_read, fd, b, cap);
    syscall(SYS_close, fd);
    return n;
}
static int raw_put(const char *p, const void *b, size_t n)
{
    long fd = raw_open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC);
    ssize_t w;
    if (fd < 0) return -1;
    w = (ssize_t)syscall(SYS_write, fd, b, n);
    syscall(SYS_close, fd);
    return w == (ssize_t)n ? 0 : -1;
}
static unsigned le32(const unsigned char *b) { return (unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24; }

/* the log, in the format of fake_sysfs.c: PATH (under ROOT) TAB text TAB result */
static void logline(const char *path, const char *text, const char *result)
{
    const char *lf = getenv("FAKE_SYSFS_LOG"), *r = getenv("FAKE_SYSFS_ROOT");
    char line[1200];
    int n;
    long fd;
    if (!lf) return;
    if (r && r[0] == '/' && !strncmp(path, r, strlen(r))) path += strlen(r) + (path[strlen(r)] == '/');
    n = snprintf(line, sizeof line, "%s\t%s\t%s\n", path, text, result);
    if (n <= 0) return;
    if (n >= (int)sizeof line) n = (int)sizeof line - 1;
    fd = raw_open(lf, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC);
    if (fd >= 0) { if (syscall(SYS_write, fd, line, (size_t)n) < 0) { /* nothing to do */ } syscall(SYS_close, fd); }
}

static const char *const LIM[CS_LIM_N] = { "ppt", "tdc", "edc", "tctl" };

/* ---- faults: one mutex, the counts start again when FAKE_SYSFS_FAULT changes */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static char seen[300];
static int n_cmds, n_lims, n_cpuw;
static void counts(void)
{
    const char *f = getenv("FAKE_SYSFS_FAULT");
    if (strncmp(seen, f ? f : "", sizeof seen - 1) || (f && strlen(f) >= sizeof seen)) {
        snprintf(seen, sizeof seen, "%s", f ? f : "");
        n_cmds = n_lims = n_cpuw = 0;
    }
}
static int tok_end(char c) { return c == ',' || c == ':' || c == 0; }
/* is the fault BASE (alone, or with -once / -after-N) on for the k-th limit set? args = the text after ':' (up to ',') */
static int fault_on(const char *base, int k, char *args, size_t an)
{
    const char *s = getenv("FAKE_SYSFS_FAULT");
    size_t bl = strlen(base);
    if (args && an) args[0] = 0;
    while (s && *s) {
        if (!strncmp(s, base, bl)) {
            const char *r = s + bl;
            int on = -1;
            if (tok_end(*r)) on = 1;
            else if (!strncmp(r, "-once", 5) && tok_end(r[5])) { on = k == 1; r += 5; }
            else if (!strncmp(r, "-after-", 7)) {
                char *e;
                long nn = strtol(r + 7, &e, 10);
                if (e != r + 7 && tok_end(*e)) { on = k > nn; r = e; }
            }
            if (on >= 0) {
                if (*r == ':' && args && an) {
                    size_t i = 0;
                    for (r++; *r && *r != ',' && i + 1 < an; r++) args[i++] = *r;
                    args[i] = 0;
                }
                return on;
            }
        }
        s = strchr(s, ',');
        if (s) s++;
    }
    return 0;
}
/* smu-foreign-args-after-N:WORD / smu-foreign-args-once:WORD for the k-th command: the word, or -1 = none */
static long long foreign_word(int k)
{
    const char *s = getenv("FAKE_SYSFS_FAULT"), *a;
    while (s && *s) {
        if (!strncmp(s, "smu-foreign-args-", 17)) {
            long nn = -1;
            a = s + 17;
            if (!strncmp(a, "once", 4)) { nn = 1; a += 4; }
            else if (!strncmp(a, "after-", 6)) { char *e; nn = strtol(a + 6, &e, 10); a = e; }
            if (nn == k && *a == ':') return (long long)strtoul(a + 1, NULL, 0) & 0xFFFFFFFFll;
        }
        s = strchr(s, ',');
        if (s) s++;
    }
    return -1;
}

/* ---- fake_lim: one line per limit, "ppt 88" */
static void lim_store(const char *dir, int which, int value)
{
    char p[700], old[400], out[400];
    int v[CS_LIM_N], have[CS_LIM_N] = { 0 }, i;
    ssize_t n;
    size_t o = 0;
    char *line, *sv = NULL;
    snprintf(p, sizeof p, "%s/fake_lim", dir);
    memset(v, 0, sizeof v);
    if ((n = raw_slurp(p, old, sizeof old - 1)) > 0) {
        old[n] = 0;
        for (line = strtok_r(old, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
            char w[16];
            int x;
            if (sscanf(line, "%15s %d", w, &x) == 2)
                for (i = 0; i < CS_LIM_N; i++) if (!strcmp(w, LIM[i])) { v[i] = x; have[i] = 1; }
        }
    }
    v[which] = value;
    have[which] = 1;
    for (i = 0; i < CS_LIM_N; i++) if (have[i]) o += (size_t)snprintf(out + o, sizeof out - o, "%s %d\n", LIM[i], v[i]);
    raw_put(p, out, o);
    {   /* (Task 11, M7) the made-up PM table: the stored limit's LIMIT float at chain C's index (PPT 2, TDC 8, EDC 61, Tctl 10), so C's
           reader decodes what the made-up SMU stored. Only a plain file that holds that index (never a FIFO a test planted: no block) */
        static const int idx[CS_LIM_N] = { 2, 8, 61, 10 };
        struct stat st;
        float f = (float)value;
        long fd;
        snprintf(p, sizeof p, "%s/pm_table", dir);
        fd = raw_open(p, O_WRONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        if (fd >= 0) {
            if (!syscall(SYS_fstat, fd, &st) && S_ISREG(st.st_mode) && st.st_size >= (off_t)((idx[which] + 1) * (int)sizeof f))
                if (syscall(SYS_pwrite64, fd, &f, sizeof f, (off_t)idx[which] * (off_t)sizeof f) != (long)sizeof f) { /* a test file: nothing to do */ }
            syscall(SYS_close, fd);
        }
    }
}

static int ends_with(const char *s, const char *t) { size_t a = strlen(s), b = strlen(t); return a >= b && !strcmp(s + a - b, t); }

static int is_pwm_file(const char *path)
{
    const char *b = strrchr(path, '/');
    return strstr(path, "/hwmon") && b && !strncmp(b + 1, "pwm", 3);
}

/* ================= Task 4: the made-up cpufreq tree ================= */
static int raw_mkdirs(const char *path)
{
    char p[800], *s;
    snprintf(p, sizeof p, "%s", path);
    for (s = p + 1; (s = strchr(s, '/')); s++) { *s = 0; syscall(SYS_mkdirat, AT_FDCWD, p, 0755); *s = '/'; }
    syscall(SYS_mkdirat, AT_FDCWD, p, 0755);
    return 0;
}
/* an atomic replace (write a temporary file, rename it): a reader never sees an empty file */
static int put_atomic(const char *p, const char *text)
{
    char t[820];
    snprintf(t, sizeof t, "%s.tmp%d", p, (int)syscall(SYS_gettid));
    if (raw_put(t, text, strlen(text)) < 0) return -1;
    return (int)syscall(SYS_renameat, AT_FDCWD, t, AT_FDCWD, p);
}
static long num_at(const char *p, long dflt)
{
    char b[64];
    ssize_t n = raw_slurp(p, b, sizeof b - 1);
    if (n <= 0) return dflt;
    b[n] = 0;
    return strtol(b, NULL, 10);
}
static int put_num(const char *dir, const char *name, long v)
{
    char p[800], t[40];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    snprintf(t, sizeof t, "%ld\n", v);
    return put_atomic(p, t);
}
static long clampl(long v, long lo, long hi) { v = v < lo ? lo : v; return v > hi ? hi : v; }

void fake_cpufreq_defaults(fake_cpufreq_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->ncore = 8;
    c->driver = "amd-pstate-epp"; c->mode = "active"; c->governor = "performance"; c->epp = "performance";
    c->epp_avail = NULL;   /* the kernel's own text for the governor */
    c->nominal_khz = 4201000; c->max_khz = 5053377; c->floor_khz = 426189; c->lowest_nl_khz = 2983319;
    c->req_max_khz = 5053000; c->req_min_khz = 5053000;
    c->boost = 1;
}

int fake_cpufreq_put(const char *root, const char *rel, const char *text)
{
    char p[900], *sl;
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/%s", root, rel);
    if ((sl = strrchr(p, '/'))) { *sl = 0; raw_mkdirs(p); *sl = '/'; }
    return put_atomic(p, text);
}
int fake_cpufreq_symlink(const char *root, const char *rel, const char *target)
{
    char p[900];
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/%s", root, rel);
    return (int)syscall(SYS_symlinkat, target, AT_FDCWD, p);
}
int fake_cpufreq_rename(const char *root, const char *from, const char *to)
{
    char a[900], b[900];
    snprintf(a, sizeof a, "%s/sys/devices/system/cpu/%s", root, from);
    snprintf(b, sizeof b, "%s/sys/devices/system/cpu/%s", root, to);
    return (int)syscall(SYS_renameat, AT_FDCWD, a, AT_FDCWD, b);
}
int fake_cpufreq_rm(const char *root, const char *rel)
{
    char p[900];
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/%s", root, rel);
    return (int)syscall(SYS_unlinkat, AT_FDCWD, p, 0);
}

int fake_cpufreq_build(const char *root, const fake_cpufreq_cfg *c)
{
    int cpu, nc = c->ncore;
    char rel[200], t[400], d[900];
    snprintf(d, sizeof d, "%s/sys/devices/system/cpu/amd_pstate", root);
    raw_mkdirs(d);
    snprintf(t, sizeof t, "%s\n", c->mode);
    fake_cpufreq_put(root, "amd_pstate/status", t);
    snprintf(t, sizeof t, "%d\n", c->boost);
    fake_cpufreq_put(root, "cpufreq/boost", t);
    for (cpu = 0; cpu < nc * 2; cpu++) {
        long top = c->boost ? c->max_khz : c->nominal_khz, shown, smin;
        shown = clampl(c->req_max_khz > top ? top : c->req_max_khz, c->floor_khz, top);
        smin = clampl(c->req_min_khz > 0 ? c->req_min_khz : c->lowest_nl_khz, c->floor_khz, top);
        if (smin > shown) smin = shown;
        snprintf(rel, sizeof rel, "cpu%d/topology/core_id", cpu);
        snprintf(t, sizeof t, "%d\n", cpu % nc);
        fake_cpufreq_put(root, rel, t);
        snprintf(rel, sizeof rel, "cpu%d/topology/physical_package_id", cpu); fake_cpufreq_put(root, rel, "0\n");
        snprintf(rel, sizeof rel, "cpu%d/topology/die_id", cpu); fake_cpufreq_put(root, rel, "0\n");
        snprintf(rel, sizeof rel, "cpu%d/cache/index3/id", cpu); fake_cpufreq_put(root, rel, "0\n");
#define PN(name, v) do { snprintf(rel, sizeof rel, "cpufreq/policy%d/%s", cpu, name); snprintf(t, sizeof t, "%ld\n", (long)(v)); fake_cpufreq_put(root, rel, t); } while (0)
#define PS(name, v) do { snprintf(rel, sizeof rel, "cpufreq/policy%d/%s", cpu, name); snprintf(t, sizeof t, "%s\n", v); fake_cpufreq_put(root, rel, t); } while (0)
        PS("scaling_driver", c->driver); PS("scaling_governor", c->governor);
        PN("scaling_max_freq", shown); PN("scaling_min_freq", smin);
        PN("cpuinfo_max_freq", top); PN("cpuinfo_min_freq", c->floor_khz);
        PN("amd_pstate_lowest_nonlinear_freq", c->lowest_nl_khz); PN("amd_pstate_max_freq", c->max_khz);
        PN("boost", c->boost);
        if (c->epp) {
            PS("energy_performance_preference", c->epp);
            PS("energy_performance_available_preferences", c->epp_avail ? c->epp_avail : !strcmp(c->governor, "performance") ? "performance" :
               "default performance balance_performance balance_power power custom dynamic ");   /* the kernel prints a trailing blank */
        }
        PN("fake_req_max", c->req_max_khz);
        if (c->req_min_khz > 0) PN("fake_req_min", c->req_min_khz);
#undef PN
#undef PS
    }
    snprintf(t, sizeof t, "%ld\n", c->nominal_khz / 1000);
    fake_cpufreq_put(root, "cpu0/acpi_cppc/nominal_freq", t);
    return 0;
}

/* ---- behaviour of the writes */
static pthread_mutex_t fsmu = PTHREAD_MUTEX_INITIALIZER;

/* recompute what a policy shows from the kernel's requests and its cpuinfo limits (the work queue's job) */
static void policy_recompute(const char *pol)
{
    char p[820];
    long top, lo, req, rmin, shown, smin, lnl;
    snprintf(p, sizeof p, "%s/amd_pstate_lowest_nonlinear_freq", pol); lnl = num_at(p, 0);
    snprintf(p, sizeof p, "%s/cpuinfo_max_freq", pol); top = num_at(p, 0);
    snprintf(p, sizeof p, "%s/cpuinfo_min_freq", pol); lo = num_at(p, 0);
    snprintf(p, sizeof p, "%s/fake_req_max", pol); req = num_at(p, -1);
    snprintf(p, sizeof p, "%s/fake_req_min", pol); rmin = num_at(p, -1);
    if (req < 0) req = top;
    shown = clampl(req > top ? top : req, lo, top);
    if (req >= 0 && fault_on("sysfs-max-off-by-mhz", n_cpuw, NULL, 0)) shown += 5000;   /* (fix round 1, M-4: the real count; 0 = before any write) */   /* (Task 6: -once / -after-N by cpufreq write) */
    smin = clampl(rmin < 0 ? lnl : rmin, lo, top);   /* no minimum request: amd_pstate_verify's lowest_nonlinear */
    if (smin > shown) smin = shown;
    put_num(pol, "scaling_max_freq", shown);
    put_num(pol, "scaling_min_freq", smin);
}
static int cmp_pol(const void *a, const void *b) { return atoi((const char *)a + 6) - atoi((const char *)b + 6); }
static void for_policies(const char *cdir, void (*fn)(const char *pol, void *a), void *a)
{
    DIR *dd = opendir(cdir);
    struct dirent *e;
    char names[64][32];
    int n = 0, i;
    if (!dd) return;
    while ((e = readdir(dd)) && n < 64)
        if (!strncmp(e->d_name, "policy", 6)) snprintf(names[n++], sizeof names[0], "%s", e->d_name);
    closedir(dd);
    qsort(names, (size_t)n, sizeof names[0], cmp_pol);   /* policy0, policy1, ... in number order */
    for (i = 0; i < n; i++) {
        char pol[820];
        snprintf(pol, sizeof pol, "%s/%s", cdir, names[i]);
        fn(pol, a);
    }
}
static void recompute_cb(const char *pol, void *a) { (void)a; policy_recompute(pol); }
struct lag_arg { char dir[820]; char pol[820]; long ms; };
static void *lag_thread(void *arg)
{
    struct lag_arg *la = arg;
    if (la->ms > 0) usleep((useconds_t)la->ms * 1000);
    pthread_mutex_lock(&fsmu);
    if (la->pol[0]) policy_recompute(la->pol); else for_policies(la->dir, recompute_cb, NULL);
    pthread_mutex_unlock(&fsmu);
    free(la);
    return NULL;
}
static int spawn_lag(const char *dir, const char *pol, long ms)   /* 1 = a thread will apply it, 0 = could not start one */
{
    struct lag_arg *la = calloc(1, sizeof *la);
    pthread_t th;
    if (!la) return 0;
    snprintf(la->dir, sizeof la->dir, "%s", dir);
    if (pol) snprintf(la->pol, sizeof la->pol, "%s", pol);
    la->ms = ms;
    if (pthread_create(&th, NULL, lag_thread, la)) { free(la); return 0; }
    pthread_detach(th);
    return 1;
}
static long fault_num(const char *prefix)   /* "boost-partial-after-3" -> 3, -1 = not set */
{
    const char *s = getenv("FAKE_SYSFS_FAULT"), *f;
    if (!s || !(f = strstr(s, prefix))) return -1;
    return atol(f + strlen(prefix));
}
struct boost_arg { int on; long nominal; long partial_after; int done, failed; };
static void boost_cb(const char *pol, void *a)
{
    struct boost_arg *b = a;
    char p[820];
    long m;
    if (b->partial_after >= 0 && b->done >= b->partial_after) { b->failed = 1; return; }   /* boost-partial-after-N */
    b->done++;
    snprintf(p, sizeof p, "%s/amd_pstate_max_freq", pol); m = num_at(p, 0);
    put_num(pol, "boost", b->on);
    put_num(pol, "cpuinfo_max_freq", b->on ? m : (b->nominal ? b->nominal : m));
    if (b->on && fault_on("sysfs-max-lost-on-boost", 1, NULL, 0)) {   /* the old request is dropped: what is shown now becomes it */
        snprintf(p, sizeof p, "%s/scaling_max_freq", pol); m = num_at(p, 0);
        put_num(pol, "fake_req_max", m);
    }
    if (b->on && fault_on("sysfs-boost-moves-max", 1, NULL, 0)) {   /* (Task 6 fix round 1) a boost-on rewrites a request below the nominal clock to the top */
        long rq;
        snprintf(p, sizeof p, "%s/fake_req_max", pol); rq = num_at(p, -1);
        snprintf(p, sizeof p, "%s/amd_pstate_max_freq", pol); m = num_at(p, 0);
        if (rq >= 0 && b->nominal && rq < b->nominal) put_num(pol, "fake_req_max", m);
    }
    if (!b->on) policy_recompute(pol);   /* boost 0: the driver's own refresh, before the write returns */
}

static const char *const EPP_WORDS[] = { "default", "performance", "balance_performance", "balance_power", "power", "dynamic", NULL };

/* is this policy the second thread of a core (a lower policy has the same core_id)? */
static int later_sibling(const char *pol)
{
    char cpuf[820], p[880];
    const char *b = strrchr(pol, '/') + 1;
    int me = atoi(b + 6), q;
    long cid;
    snprintf(cpuf, sizeof cpuf, "%s", pol);
    *strrchr(cpuf, '/') = 0;   /* .../cpufreq */
    snprintf(p, sizeof p, "%s/../cpu%d/topology/core_id", cpuf, me);
    cid = num_at(p, -1);
    for (q = 0; q < me; q++) {
        snprintf(p, sizeof p, "%s/../cpu%d/topology/core_id", cpuf, q);
        if (num_at(p, -2) == cid) return 1;
    }
    return 0;
}

/* a write to a cpufreq file of ours. path = the file (real path), text trimmed of one trailing newline. Returns n or -1 + errno */
static ssize_t cpufreq_apply(const char *path, const char *buf, size_t n, int *changed_then_fail)
{
    char text[64], dir[820], cdir[820], gp[860], gov[32];
    const char *base = strrchr(path, '/') + 1;
    size_t tl = n < sizeof text - 1 ? n : sizeof text - 1;
    int k;
    ssize_t g;
    memcpy(text, buf, tl);
    text[tl] = 0;
    if (tl && text[tl - 1] == '\n') text[--tl] = 0;
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = 0;
    *changed_then_fail = 0;
    k = ++n_cpuw;
    if (fault_on("sysfs-eio-unchanged", k, NULL, 0)) { errno = EIO; return -1; }
    if (!strcmp(base, "boost")) {
        struct boost_arg b;
        if (strcmp(text, "0") && strcmp(text, "1")) { errno = EINVAL; return -1; }
        if (fault_on("boost-unsupported", k, NULL, 0)) { errno = EINVAL; return -1; }   /* nothing changes */
        b.on = text[0] == '1';
        b.partial_after = fault_num("boost-partial-after-");
        b.done = b.failed = 0;
        snprintf(gp, sizeof gp, "%s/../cpu0/acpi_cppc/nominal_freq", dir);
        b.nominal = num_at(gp, 0) * 1000;
        pthread_mutex_lock(&fsmu);
        for_policies(dir, boost_cb, &b);
        if (!b.failed) put_atomic(path, b.on ? "1\n" : "0\n");   /* a partial failure leaves the global file as it was */
        pthread_mutex_unlock(&fsmu);
        if (b.failed) { errno = EINVAL; return -1; }
        if (b.on) {   /* the deferred update of scaling_max_freq / scaling_min_freq */
            char args[32];
            long ms = 3;
            if (fault_on("sysfs-boost-lag", 1, args, sizeof args) && args[0]) ms = atol(args);
            if (!spawn_lag(dir, NULL, ms)) { pthread_mutex_lock(&fsmu); for_policies(dir, recompute_cb, NULL); pthread_mutex_unlock(&fsmu); }
        }
    } else if (!strcmp(base, "energy_performance_preference")) {
        int known = 0, num = -1, i, perf_ok;
        char *e, shown[64];
        snprintf(cdir, sizeof cdir, "%s/scaling_governor", dir);
        g = raw_slurp(cdir, gov, sizeof gov - 1);
        if (g < 0) g = 0;
        gov[g] = 0;
        if (g && gov[g - 1] == '\n') gov[g - 1] = 0;
        for (i = 0; EPP_WORDS[i]; i++) if (!strcmp(text, EPP_WORDS[i])) known = 1;
        if (!known && tl) { long v = strtol(text, &e, 10); if (!*e && e != text && v >= 0 && v <= 255) num = (int)v; }
        if (!known && num < 0) { errno = EINVAL; return -1; }
        perf_ok = !strcmp(text, "performance") || num == 0;
        if (!strcmp(gov, "performance") && !perf_ok) { errno = EBUSY; return -1; }
        /* what the kernel SHOWS for it: never "default" (the word of its value), "dynamic(profile:x)", 0 as performance */
        if (!strcmp(text, "default")) snprintf(shown, sizeof shown, "balance_performance\n");
        else if (!strcmp(text, "dynamic")) snprintf(shown, sizeof shown, "dynamic(profile:balance_performance)\n");
        else if (num == 0) snprintf(shown, sizeof shown, "performance\n");
        else snprintf(shown, sizeof shown, "%s\n", text);
        put_atomic(path, shown);
    } else if (!strcmp(base, "scaling_max_freq")) {
        char *e;
        unsigned long long v;
        if (!tl || text[0] < '0' || text[0] > '9') { errno = EINVAL; return -1; }
        v = strtoull(text, &e, 10);
        if (*e) { errno = EINVAL; return -1; }
        if (v > 2147483647ull && v != 4294967295ull) { errno = EINVAL; return -1; }
        if (fault_on("sysfs-max-one-sibling", 1, NULL, 0) && later_sibling(dir)) return (ssize_t)n;   /* says OK, keeps its value */
        pthread_mutex_lock(&fsmu);
        if (v == 4294967295ull) { snprintf(gp, sizeof gp, "%s/fake_req_max", dir); syscall(SYS_unlinkat, AT_FDCWD, gp, 0); }
        else put_num(dir, "fake_req_max", (long)v);
        {
            char args[32];
            long ms = 0;
            if (fault_on("sysfs-max-lag", 1, args, sizeof args) && args[0]) ms = atol(args);
            if (ms > 0 && spawn_lag(dir, dir, ms)) { /* shown later, from the work queue */ }
            else policy_recompute(dir);
        }
        pthread_mutex_unlock(&fsmu);
    } else { errno = EACCES; return -1; }
    if (fault_on("sysfs-eio-changed", k, NULL, 0)) { *changed_then_fail = 1; errno = EIO; return -1; }
    return (ssize_t)n;
}

static const char *errname(int e)
{
    switch (e) { case EIO: return "EIO"; case EINVAL: return "EINVAL"; case EBUSY: return "EBUSY"; case EACCES: return "EACCES"; default: return "error"; }
}

/* is this (path under ROOT) one of the files a write-open is allowed for? 0 = not ours at all, 1 = allowed, 2 = ours but not allowed */
static int cpufreq_class(const char *rel)
{
    const char *p = "/sys/devices/system/cpu/", *b, *q;
    size_t l = strlen(p);
    char pol[40];
    if (strncmp(rel, p, l)) return 0;
    rel += l;
    if (!strncmp(rel, "cpufreq/", 8)) q = rel + 8;
    else if (!strncmp(rel, "cpu", 3)) {
        for (q = rel + 3; *q >= '0' && *q <= '9'; q++) ;
        if (strncmp(q, "/cpufreq/", 9)) return 0;
        return 2;   /* cpuN/cpufreq/... : SRS writes through cpufreq/policyN only */
    } else return 0;
    if (!strcmp(q, "boost")) return 1;
    if (strncmp(q, "policy", 6)) return 2;
    for (b = q + 6; *b >= '0' && *b <= '9'; b++) ;
    if (b == q + 6 || *b != '/') return 2;
    snprintf(pol, sizeof pol, "%s", b + 1);
    return !strcmp(pol, "energy_performance_preference") || !strcmp(pol, "scaling_max_freq") ? 1 : 2;
}
static const char *under_root(const char *path)
{
    const char *r = getenv("FAKE_SYSFS_ROOT");
    char rp[PATH_MAX];
    size_t l;
    if (!r || r[0] != '/') return NULL;
    if (realpath(r, rp)) r = rp;
    l = strlen(r);
    if (strncmp(path, r, l) || path[l] != '/') return NULL;
    return path + l;
}
/* a write to an fd the made-up SMU does not track: is it one of our cpufreq fds? -2 = not ours */
static ssize_t cpufreq_fd_write(int fd, const void *buf, size_t n)
{
    char lk[64], path[820], res[200];
    ssize_t l, r;
    const char *rel;
    int ch = 0;
    snprintf(lk, sizeof lk, "/proc/self/fd/%d", fd);
    l = (ssize_t)syscall(SYS_readlinkat, AT_FDCWD, lk, path, sizeof path - 1);
    if (l <= 0) return -2;
    path[l] = 0;
    if (!(rel = under_root(path)) || cpufreq_class(rel) != 1) return -2;
    pthread_mutex_lock(&mu);
    counts();
    {
        char shown[64];
        size_t tl = n < sizeof shown - 1 ? n : sizeof shown - 1;
        memcpy(shown, buf, tl);
        shown[tl] = 0;
        if (tl && shown[tl - 1] == '\n') shown[tl - 1] = 0;
        r = cpufreq_apply(path, buf, n, &ch);
        if (r < 0) { int e = errno; snprintf(res, sizeof res, "%s%s", errname(e), ch ? " (the value WAS changed)" : " (nothing changed)"); logline(path, shown, res); errno = e; }
        else logline(path, shown, "ok");
    }
    pthread_mutex_unlock(&mu);
    return r;
}

int fake_hw_d_open(const char *path, int flags)
{
    int acc = flags & O_ACCMODE, wr = acc == O_WRONLY || acc == O_RDWR;
    if (!wr) return -2;
    if (ends_with(path, "/msr")) {
        logline(path, "(open for writing)", "FORBIDDEN - SRS never opens an MSR device for writing");
        errno = EACCES;
        return -1;
    }
    if (is_pwm_file(path)) {
        logline(path, "(open for writing)", "FORBIDDEN - SRS never writes a hwmon fan (pwm) file");
        errno = EACCES;
        return -1;
    }
    {   /* Task 4: only boost, EPP and scaling_max_freq; the real file's fd, so the write hook can find it again */
        const char *rel = under_root(path);
        int cls = rel ? cpufreq_class(rel) : 0;
        if (cls == 2) {
            logline(path, "(open for writing)", "FORBIDDEN - SRS writes only cpufreq/boost, energy_performance_preference and scaling_max_freq");
            errno = EACCES;
            return -1;
        }
        if (cls == 1) {
            long fd = raw_open(path, O_WRONLY | O_CLOEXEC | (flags & O_NOFOLLOW));   /* a link where the file should be: ELOOP */
            if (fd < 0) return -1;   /* errno from the system call (ENOENT: the file is not there, as in the kernel) */
            return (int)fd;
        }
    }
    return -2;
}

/* one limit command; the lock is held. Always returns 4 (a store function accepts the write; a refusal is the log's FORBIDDEN) */
static ssize_t limit_command(const char *path, unsigned op)
{
    char dir[700], p[760], cn[32], note[80], res[300], why[260], args[64];
    unsigned char a[24];
    unsigned arg0, status = 1;
    int codename = -1, which = (int)op - (int)CS_MSG_SET_PPT, target, value, k;
    const char *what = "set";
    const cs_msg_row *row;
    unsigned char st[4];
    ssize_t n;
    snprintf(dir, sizeof dir, "%s", path);
    { char *sl = strrchr(dir, '/'); if (sl) *sl = 0; }
    snprintf(p, sizeof p, "%s/codename", dir);
    if ((n = raw_slurp(p, cn, sizeof cn - 1)) > 0) { cn[n] = 0; codename = atoi(cn); }
    memset(a, 0, sizeof a);
    snprintf(p, sizeof p, "%s/smu_args", dir);
    if (raw_slurp(p, a, sizeof a) < 0) memset(a, 0, sizeof a);
    arg0 = le32(a);
    snprintf(note, sizeof note, "0x%02X arg 0x%08X", op, arg0);
    row = cs_msg_find(cs_lim_msgs, cs_lim_nmsgs, codename, op);
    res[0] = 0;
    if (!row) snprintf(res, sizeof res, "FORBIDDEN - not in the shared message tables for codename %d", codename);
    else if (!cs_op_arg_ok(cs_op_find(codename, op), arg0, why, sizeof why)) snprintf(res, sizeof res, "FORBIDDEN - %s", why);
    else if (!cs_msg_arg_ok(row, arg0, why, sizeof why)) snprintf(res, sizeof res, "FORBIDDEN - %s", why);
    if (res[0]) { logline(path, note, res); return 4; }
    k = ++n_lims;
    value = (int)(cs_lim_milli(row) == 1 ? arg0 / 1000u : arg0);
    target = which;
    if (fault_on("smu-lim-busy", k, NULL, 0)) { status = 0xFC; what = "busy"; }   /* nothing stored; the line names what was asked */
    else if (fault_on("smu-lim-ignore", k, NULL, 0)) what = "ignored";
    else {
        if (fault_on("smu-lim-clamp", k, args, sizeof args)) {   /* WHICH:MAX */
            char *c = strchr(args, ':');
            if (c && !strncmp(args, LIM[which], (size_t)(c - args)) && strlen(LIM[which]) == (size_t)(c - args) && value > atoi(c + 1)) value = atoi(c + 1);
        }
        if (fault_on("smu-lim-wrong-field", k, NULL, 0)) target = (which + 1) % CS_LIM_N;
        lim_store(dir, target, value);
    }
    st[0] = (unsigned char)status; st[1] = st[2] = st[3] = 0;
    raw_put(path, st, sizeof st);   /* the status word rsmu_cmd reads back */
    snprintf(res, sizeof res, "status 0x%02X %s %s %d", status, what, LIM[target], value);
    logline(path, note, res);
    return 4;
}
ssize_t fake_hw_d_write(int fd, const char *path, int kind, const void *buf, size_t n)
{
    unsigned op;
    ssize_t r = -2;
    if (path && is_pwm_file(path)) {
        logline(path, "(write)", "FORBIDDEN - SRS never writes a hwmon fan (pwm) file");
        errno = EACCES;
        return -1;
    }
    if (!path && !kind) { ssize_t cw = cpufreq_fd_write(fd, buf, n); if (cw != -2) return cw; }   /* Task 4 */
    if (kind != 5 || n != 4 || !path) return -2;   /* only a 4-byte opcode on rsmu_cmd; everything else is the made-up SMU's */
    op = le32(buf);
    pthread_mutex_lock(&mu);
    counts();
    n_cmds++;
    {   /* another program's smu_args lands between SRS's argument write and this command */
        long long w = foreign_word(n_cmds);
        if (w >= 0) {
            char dir[700], p[760], t[40];
            unsigned char a[24];
            snprintf(dir, sizeof dir, "%s", path);
            { char *sl = strrchr(dir, '/'); if (sl) *sl = 0; }
            snprintf(p, sizeof p, "%s/smu_args", dir);
            memset(a, 0, sizeof a);
            a[0] = (unsigned char)w; a[1] = (unsigned char)(w >> 8); a[2] = (unsigned char)(w >> 16); a[3] = (unsigned char)(w >> 24);
            raw_put(p, a, sizeof a);
            snprintf(t, sizeof t, "arg0 0x%08X", (unsigned)w);
            logline(p, t, "foreign ok");
        }
    }
    if (op >= CS_MSG_SET_PPT && op <= CS_MSG_SET_TCTL) r = limit_command(path, op);
    pthread_mutex_unlock(&mu);
    return r;   /* -2 = not a limit message: the made-up SMU goes on (and logs FORBIDDEN for what it does not know) */
}
