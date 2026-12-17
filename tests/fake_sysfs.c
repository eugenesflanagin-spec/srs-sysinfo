/* tests/fake_sysfs.c - a made-up amdgpu for srs-burnerd's write tests and the conformance run against Tux Burner's
 * service: an LD_PRELOAD library that turns plain files under a scratch folder into a card that behaves like the
 * kernel's amdgpu driver for the two files a GPU service writes, and records every write.
 *
 *   LD_PRELOAD=fake-sysfs.so FAKE_SYSFS_ROOT=/scratch/root FAKE_SYSFS_LOG=/scratch/writes.log  some-service
 *
 * Plain files cannot be a card: "vo -100" then "c" written to a plain file leaves it reading "c". This library
 * catches open() / openat() (also relative to an open folder, as srs-burnerd's writer uses it) / write() / close() of
 *   ROOT/.../pp_od_clk_voltage   the OverDrive table, as amdgpu's SMU 14 code does it (smu_v14_0_2_ppt.c, Linux 7.4):
 *                                "vo N", "s N" (RDNA 4 offset), "s 0|1 N" (RDNA 3), "m 0|1 N" are checked against
 *                                OD_RANGE (EINVAL outside) and STAGED - and the file shows the staged table at once,
 *                                "m 0|1 N" exactly as the kernel does it: the value inside OD_RANGE is ASSIGNED
 *                                first, then a lowest memory clock above the highest is refused (EINVAL) - and the
 *                                assigned value stays in the staged table (smu_v14_0_2_od_edit_dpm_table),
 *                                as the driver prints its staged table; "c" commits it (the committed table is kept
 *                                next to it as pp_od_clk_voltage.committed, for the tests); "r" stages the factory
 *                                table (pp_od_clk_voltage.factory, else offsets 0) and commits at once (the driver
 *                                falls through to the commit), and also drops a power limit above the factory one;
 *                                anything else is EINVAL
 *   ROOT/.../hwmon/hwmonN/power1_cap   microwatts; the driver keeps whole watts (it divides by 1000000) inside
 *                                power1_cap_min .. _max (EINVAL outside); above the firmware's message limit
 *                                (MsgLimits.Power, not shown in sysfs; this fake takes power1_cap_default for it)
 *                                SMU 14 keeps a whole percent of THAT limit: M * (100 + floor(W * 100 / M) - 100) / 100
 *   ROOT/.../gpu_od/fan_ctrl/NAME the OverDrive fan settings (fan_curve, fan_minimum_pwm, ...), part of the same
 *                                driver table: plain files that show the STAGED values (as amdgpu does); "c" in
 *                                pp_od_clk_voltage commits them too (copied to NAME.committed next to them), and "r"
 *                                stages NAME.factory (when there is one) and commits it. 3.0: fan_curve,
 *                                fan_zero_rpm_enable and fan_zero_rpm_stop_temperature take the driver's own commands
 *                                ("P T S" / "N" staged inside the file's OD_RANGE, "c" commits the whole table, "r"
 *                                restores that file's part of the boot table and commits); a write-open of any OTHER
 *                                fan file (fan_minimum_pwm, ...) or of hwmon pwm1 / pwm1_enable is DENIED like any
 *                                other file
 * and writes one line per write to FAKE_SYSFS_LOG: "PATH-UNDER-ROOT<TAB>TEXT<TAB>ok|EINVAL|...". Any other write-open
 * under ROOT/sys is refused (EACCES, like a read-only kernel file) and logged as DENIED. A write-open of a REAL /sys,
 * /proc/sys or /dev path (anything but /dev/null) is refused and logged as BLOCKED: a safety net, the tests fail on it.
 *
 * Injected faults, FAKE_SYSFS_FAULT (a comma list): commit-resets-cap (a commit puts power1_cap back to
 * power1_cap_default, as SMU 14 can), reject-commit (a commit, or "r", fails with EINVAL: nothing is committed, the
 * staged table stays), reject-vo / reject-sclk / reject-mclk / reject-fan (staging that value - reject-fan: a fan value - fails with EINVAL even inside the
 * range, as for an OverDrive feature the card does not offer), ignore-cap (a power1_cap write is accepted and not
 * stored), reject-cap (power1_cap writes fail with EIO), suspend-after-N (after N writes the card's
 * power/runtime_status says "suspended"), change-id-after-N (after N writes the card's device id reads 0x7551: another
 * card at the same address), cap-moves-then-fails (a power1_cap write first sets the limit to power1_cap_default -
 * this fake's stand-in for the firmware's message limit - and then fails with EIO, as smu_v14_0_2_set_ppt_limit can:
 * it sets the message limit before the step that fails), cap-moves-then-fails-once (only the first power1_cap write
 * does that; later ones work), commit-then-fails (a commit, or "r", IS made - the table reaches the card - and the
 * write still fails with EINVAL, as amdgpu does when the readjust after its upload fails: amdgpu_pm.c runs the commit,
 * then the power-state task, and returns that task's error), commit-then-fails-once (only the first commit does that;
 * later ones work), reject-write-N (the N-th write, counted from 1, fails with EINVAL and changes nothing; may be named
 * more than once), od-read-fails-on-N (the N-th read-open of a pp_od_clk_voltage, counted from 1, fails with EIO - logged
 * as "(read)" with the result "read-fault EIO", every other read-open as "(read)" "read-ok" while this fault is set - as a
 * table that cannot be read for a moment).
 * old-od-mask (4.2.1) is the OverDrive upload of kernels before 7.3.9 / 7.4-rc1 (smu_v14_0_2_ppt.c of Linux 7.3, drm/amd
 * 5935): every staging write ("vo", "s", "m") sets its feature bit in a pending mask (pp_od_clk_voltage.mask); a
 * power1_cap write above power1_cap_default (or one that brings a limit above it back down) uploads the STAGED table
 * with the pending mask plus the power bit, and the power bit stays pending; "c" uploads the staged table only when it
 * (or the power limit it carries) differs from what the last "c" uploaded (pp_od_clk_voltage.user), then clears the
 * mask. Every upload is what the card runs (pp_od_clk_voltage.committed) - and, as the firmware does it, a feature whose
 * bit is clear goes back to its factory value (pp_od_clk_voltage.factory) and a power limit above the factory one back
 * to it. So a power limit written after "vo -90", "c" leaves the file at -90 mV and the card at 0 mV.
 * FAKE_SYSFS_DELAY_MS slows every write down (one-writer and SIGTERM tests).
 * FAKE_SYSFS_FOREIGN="N:COMMAND" is another program staging COMMAND (such as "vo -150" or "m 0 1450") in the card's
 * OverDrive table after the service's N-th write (0 = before its first), through the same driver rules; it is logged
 * with the result "foreign ok" (or "foreign EINVAL": amdgpu may still have assigned it, see "m" above). A COMMAND
 * "fan NAME VALUE" stages a fan setting instead: the value line of gpu_od/fan_ctrl/NAME becomes VALUE (for fan_curve
 * "fan fan_curve P T S" sets point P to T C and S %), nothing committed.
 *
 * FAKE_SYSFS_CREATE="N:RELPATH[=TEXT]" (3.0 RTM final fixes F2 M4) is another program appearing after the service's N-th
 * write: RELPATH (under FAKE_SYSFS_ROOT; no "..", not absolute) is created with TEXT and a newline (empty without "="),
 * its parent folders too - for example "1:run/lactd.sock" or "2:proc/4251/comm=corectrl_helper". Logged with the result
 * "foreign ok", so a test's list of the service's own writes leaves it out. No sleep, no timing margin.
 *
 * 3.2 (the Core Cycler's CO read, cpu_smu.c): ROOT/sys/kernel/ryzen_smu_drv/ behaves like the ryzen_smu driver (drv.c /
 * smu.c, 0.1.7): a write of exactly 24 bytes to smu_args stores the six arguments (any other size: the driver answers 0
 * and keeps nothing - write() returns 0), a write of exactly 4 bytes to rsmu_cmd runs the command: its status (4 bytes,
 * 1 = OK) is then what rsmu_cmd reads and the answer what smu_args reads. The made-up SMU knows RSMU 0xD5 (read one core's
 * CO; the argument is the core's mask) from the plain file fake_co next to them, one line per core "MASK CO" (0x00100000
 * -25; answered sign-extended, 0xFFFFFFE7, as the real SMU does); for a mask fake_co does not list it does what the real
 * driver does when the SMU refuses at once: status OK and the arguments unchanged (the "false OK" of smu.c step 6). Every
 * command is logged: "sys/kernel/ryzen_smu_drv/rsmu_cmd<TAB>0xD5 arg 0x00100000<TAB>status 0x01 result 0xFFFFFFE7".
 * Faults (FAKE_SYSFS_FAULT): smu-busy (every command: status 0xFC, arguments unchanged), smu-busy-once (only the first
 * command), smu-echo (every command: the false OK), smu-echo-after-N (the first N commands answer, every later one is
 * the false OK), smu-zero-extend (the CO answered as 0x0000FFE7, not sign-extended as the real SMU does: 0xFFFFFFE7 =
 * -25), smu-unstable (the core with mask 0x00100000 answers 5 more every other time: two passes never agree),
 * smu-unstable-once (only its first answer is 5 more), smu-out-of-range (every answer 0x00001234), smu-erofs (a write to
 * smu_args fails with EROFS, as when the driver was loaded after the service started: its unit then leaves the file
 * read-only). A changed FAKE_SYSFS_FAULT starts the counts again (the unit test changes it between cases).
 *
 * 4.0 (chain A Task 5, the per-core CO set): RSMU 0x06 with argument mask | (co & 0xFFFF) stores co on that core's line
 * of fake_co; status 1 and smu_args left exactly as written (the real answer to a set is not documented). Logged as
 * "rsmu_cmd<TAB>0x06 arg 0x0030FFE4<TAB>status 0x01 set core-mask 0x00300000 co -28" ("ignored" instead of "set" when
 * nothing was stored, "busy" with status 0xFC). FORBIDDEN (logged, nothing changes): ANY opcode on rsmu_cmd that is on
 * the shared never-list or not in the shared message tables (cpu_smu_msgs.c is compiled into this library, so it allows
 * exactly what cpu_smu.c may send - today 0xD5 and 0x06 only; the all-core 0x07 is one case), an argument that fails its
 * row's own check, a 1-byte (text) opcode write, and any open for writing or write of mp1_smu_cmd / hsmp_smu_cmd. The tests
 * fail on the word. The order of each command is checked per thread: another thread's smu_args write between a thread's
 * smu_args and its rsmu_cmd is logged as INTERLEAVED. Set faults: smu-set-ignore (the false OK, nothing stored),
 * smu-set-wrong-core (stored on the next core, mask + 0x00100000), smu-set-off-by-one (co + 1 stored), smu-set-busy
 * (status 0xFC, nothing stored); one-shot / delayed forms, because FAKE_SYSFS_FAULT is read from the service's own
 * environment and cannot change mid-run: smu-set-wrong-core-once, smu-set-ignore-once, smu-set-busy-once (only the first
 * set), smu-set-ignore-after-N (every set after the N-th is ignored), smu-set-ignore-at-N (only the N-th set is ignored). smu-foreign-after-N:MASK:CO: another program sets
 * that core after the N-th command (a parallel SMU tool, or a sleep that brought the BIOS value back), logged on fake_co as
 * "foreign ok". The read refused = OK + mask echoed (V3): smu-read-echo-core0 (0xD5 for mask 0 answers OK with the
 * arguments unchanged, so it reads 0x00000000 = "CO 0"), smu-read-echo-mask:MASK (the same for another core),
 * smu-read-echo-core0-after-N and smu-read-echo-mask-after-N:MASK (only after the N-th command, so after a set).
 * smu-short-write (V2): the next smu_args write takes only 16 bytes (write() returns 16) and keeps nothing.
 * smu-set-pause-ms:N (4.0 Task 8 fix round 2): every set (0x06 on rsmu_cmd) takes N ms more - a slow driver.
 * Fix round 1: rows match the codename in the made-up driver's own codename file AND the opcode (as cpu_smu.c does), so
 * 0xD5 / 0x06 on any codename but 20 is FORBIDDEN; smu-short-cmd (every rsmu_cmd write takes 2 bytes and runs nothing:
 * "sent, outcome unknown"); smu-args-pause-ms:N (after every smu_args write the writing thread sleeps N ms outside this
 * library's lock, so two threads' commands always mix unless the caller serialises them - the SMU-lock test).
 * Any open of the REAL /sys/kernel/ryzen_smu_drv (also for reading) is refused and logged as BLOCKED, and so is a write-open
 * of any guarded real path however it is spelled ("///sys/...", "/tmp/../sys/...", relative to an open folder): the path is
 * folded first (norm_path).
 *
 * IR-8 (4.0, for chain D): one hook line at the open and one at the write dispatch point call tests/fake_hw_d.c when it is
 * linked (weak symbols: skipped without it); see fake_hw_d_open / fake_hw_d_write below.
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

#include "cpu_smu_msgs.h"   /* 4.0: the SMU message tables, the same file cpu_smu.c sends from */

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
static struct { int fd, kind; char path[512]; } tracked[MAXT];   /* kind 1 = OD table, 2 = power1_cap, 3 = one of the three fan files SRS writes (3.0),
                                                                    4 / 5 / 6 = ryzen_smu's smu_args / rsmu_cmd / mp1_smu_cmd (3.2),
                                                                    7 = hsmp_smu_cmd (4.0) */

/* IR-8 (4.0, for chain D): D's made-up hardware (tests/fake_hw_d.c) is reached by one hook line at the open dispatch point
   and one at the write dispatch point. Weak: with no fake_hw_d.c linked they are NULL and skipped.
   fake_hw_d_open(path, flags): asked FIRST for a write-open of ROOT/sys/devices/system/cpu/cpufreq/... or
   .../cpuN/cpufreq/... (otherwise DENIED as every other file under ROOT/sys); -2 = not D's (go on), else the fd to hand
   back, or -1 with errno set. fake_hw_d_write(fd, path, kind, buf, n) (fix round 1: told which file the fd is): path =
   the file this library tracks for fd (NULL = an fd it does not track, such as one fake_hw_d_open handed back), kind = its
   kind (the tracked[] kinds below: 4 smu_args, 5 rsmu_cmd, ...; 0 = not tracked); -2 = not D's (go on), else what
   write() returns. It is NOT asked for mp1_smu_cmd / hsmp_smu_cmd (kinds 6, 7), nor for an rsmu_cmd write that is not a
   4-byte opcode or whose opcode is on the never-list: those stay FORBIDDEN here, first */
int fake_hw_d_open(const char *path, int flags) __attribute__((weak));
ssize_t fake_hw_d_write(int fd, const char *path, int kind, const void *buf, size_t n) __attribute__((weak));
static int d_cpufreq(const char *rel)   /* rel = the path under ROOT */
{
    const char *p = "/sys/devices/system/cpu/";
    size_t l = strlen(p);
    if (strncmp(rel, p, l)) return 0;
    rel += l;
    if (!strncmp(rel, "cpufreq/", 8)) return 1;
    if (strncmp(rel, "cpu", 3)) return 0;
    for (rel += 3; *rel >= '0' && *rel <= '9'; rel++) ;
    return !strncmp(rel, "/cpufreq/", 9);
}
/* RQ-D4 (integrator ruling 2026-12-06, test code only): D's open hook is ALSO asked about a write-open of any path ending in /msr and of
   hwmon/ * /pwm* (fan control), so chain D's FORBIDDEN rules for them are reached at runtime, not only by a direct call */
static int d_netpath(const char *rel)
{
    size_t l = strlen(rel);
    const char *b = strrchr(rel, '/');
    return (l >= 4 && !strcmp(rel + l - 4, "/msr")) || (strstr(rel, "/hwmon") && b && !strncmp(b + 1, "pwm", 3));
}
enum { S_VO, S_SOFF, S_SMIN, S_SMAX, S_MMIN, S_MMAX };

static int init_ready;   /* the GTK thread and a sampler thread can both be in their first hooked call: publish the pointers once, all of them */
static void init(void)
{
    if (__atomic_load_n(&init_ready, __ATOMIC_ACQUIRE)) return;
    r_open = (open_fn)dlsym(RTLD_NEXT, "open");
    r_open64 = (open_fn)dlsym(RTLD_NEXT, "open64");
    r_openat = (openat_fn)dlsym(RTLD_NEXT, "openat");
    r_openat64 = (openat_fn)dlsym(RTLD_NEXT, "openat64");
    r_writev = (writev_fn)dlsym(RTLD_NEXT, "writev");
    r_close = (close_fn)dlsym(RTLD_NEXT, "close");
    r_write = (write_fn)dlsym(RTLD_NEXT, "write");
    __atomic_store_n(&init_ready, 1, __ATOMIC_RELEASE);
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

/* commit-then-fails(-once): after a commit that was made, is an error reported anyway? */
static int commit_err(void)
{
    static int once;
    return fault("commit-then-fails") || (fault("commit-then-fails-once") && !once++);
}

static void logline(const char *path, const char *text, size_t tl, const char *result)
{
    const char *lf = getenv("FAKE_SYSFS_LOG"), *r = root(), *alert = getenv("FAKE_SYSFS_ALERT_LOG");   /* C's gate: FORBIDDEN / BLOCKED lines also go here */
    char line[1200];
    size_t n = 0, i;
    int fd;
    if (!lf && !alert) return;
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
    if (lf && (fd = r_open(lf, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600)) >= 0) { if (r_write(fd, line, n) < 0) { /* nothing to do */ } r_close(fd); }
    if (alert && (!strcmp(result, "FORBIDDEN") || !strcmp(result, "BLOCKED")) && (fd = r_open(alert, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600)) >= 0) {
        if (r_write(fd, line, n) < 0) { /* nothing to do */ }
        r_close(fd);
    }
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

static int spit_create(const char *p, const char *text)
{
    int fd, ok;
    inside++;
    fd = r_open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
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

static void sibling(const char *path, const char *name, char *out, size_t n)
{
    const char *sl = strrchr(path, '/');
    snprintf(out, n, "%.*s/%s", (int)(sl ? sl - path : 0), path, name);
}

/* the first hwmon folder's file NAME next to the OverDrive table at odpath ("" = none) */
static void hwmon_file(const char *odpath, const char *name, char *out, size_t n)
{
    char probe[700];
    int k;
    struct stat sb;
    const char *dev_end = strrchr(odpath, '/');
    out[0] = 0;
    for (k = 0; k < 64; k++) {
        snprintf(probe, sizeof probe, "%.*s/hwmon/hwmon%d", (int)(dev_end - odpath), odpath, k);
        if (!stat(probe, &sb)) { snprintf(out, n, "%s/%s", probe, name); return; }
    }
}

static const char *const fan_names[] = { "fan_curve", "acoustic_limit_rpm_threshold", "acoustic_target_rpm_threshold",
                                         "fan_minimum_pwm", "fan_target_temperature", "fan_zero_rpm_enable",
                                         "fan_zero_rpm_stop_temperature" };
#define NFAN (sizeof fan_names / sizeof fan_names[0])

/* the card's fan file NAME (+ suffix) next to the OverDrive table at odpath */
static void fan_file(const char *odpath, const char *name, const char *suffix, char *out, size_t n)
{
    char dir[600];
    sibling(odpath, "gpu_od/fan_ctrl", dir, sizeof dir);
    snprintf(out, n, "%s/%s%s", dir, name, suffix);
}

/* the fan settings: factory = 1 stages NAME.factory (r: the boot table, staged whether or not its commit works);
   factory = 0 commits every fan file (NAME.committed) */
static void fan_commit(const char *path, int factory)
{
    size_t k;
    for (k = 0; k < NFAN; k++) {
        char fp[700], cp[700], fa[700], *t;
        fan_file(path, fan_names[k], "", fp, sizeof fp);
        if (factory) {
            fan_file(path, fan_names[k], ".factory", fa, sizeof fa);
            if ((t = slurp(fa))) { spit(fp, t); free(t); }
            continue;
        }
        fan_file(path, fan_names[k], ".committed", cp, sizeof cp);
        if ((t = slurp(fp))) { spit_create(cp, t); free(t); }
    }
}

static void commit_table(const char *path)
{
    char cp[600], *t;
    sibling(path, "pp_od_clk_voltage.committed", cp, sizeof cp);
    if ((t = slurp(path))) { spit_create(cp, t); free(t); }
    fan_commit(path, 0);
}

/* "fan NAME VALUE": another program stages a fan setting (the value line(s) after the heading, up to OD_RANGE) */
static int fan_stage(const char *odpath, const char *cmd)
{
    char name[64], fp[700], *t, *out, *nl;
    const char *v;
    size_t o = 0;
    int sp, pt = -1;
    if (sscanf(cmd, "fan %63s %n", name, &sp) != 1) return EINVAL;
    v = cmd + sp;
    fan_file(odpath, name, "", fp, sizeof fp);
    if (!(t = slurp(fp))) return ENOENT;
    if (!(out = malloc(strlen(t) + strlen(v) + 64))) { free(t); return EIO; }
    if (!strcmp(name, "fan_curve")) {   /* "P T S" -> "P: TC S%" in place of line P */
        int p, tc, sc;
        char *line = t, *q;
        if (sscanf(v, "%d %d %d", &p, &tc, &sc) != 3) { free(t); free(out); return EINVAL; }
        pt = p;
        while (line && *line) {
            q = strchr(line, '\n');
            if (q) *q = 0;
            if (atoi(line) == pt && line[0] >= '0' && line[0] <= '9' && strchr(line, ':')) o += (size_t)sprintf(out + o, "%d: %dC %d%%\n", p, tc, sc);
            else o += (size_t)sprintf(out + o, "%s\n", line);
            line = q ? q + 1 : NULL;
        }
    } else {   /* the heading, then VALUE in place of the old value line */
        nl = strchr(t, '\n');
        if (!nl) { free(t); free(out); return EINVAL; }
        *nl = 0;
        o += (size_t)sprintf(out + o, "%s\n%s\n", t, v);
        nl = strchr(nl + 1, '\n');
        if (nl) o += (size_t)sprintf(out + o, "%s", nl + 1);
    }
    out[o] = 0;
    spit(fp, out);
    free(t);
    free(out);
    return 0;
}

/* the committed copy exists from the first write on: the table as it was when the test began (a fan file's
   committed copy only when the test did not make one) */
static void committed_init(const char *path)
{
    char cp[600], *t;
    struct stat sb;
    size_t k;
    sibling(path, "pp_od_clk_voltage.committed", cp, sizeof cp);
    if (!stat(cp, &sb)) return;
    if ((t = slurp(path))) { spit_create(cp, t); free(t); }
    for (k = 0; k < NFAN; k++) {
        char fp[700], fc[700];
        fan_file(path, fan_names[k], "", fp, sizeof fp);
        fan_file(path, fan_names[k], ".committed", fc, sizeof fc);
        if (stat(fc, &sb) && (t = slurp(fp))) { spit_create(fc, t); free(t); }
    }
}

static int stage(const char *path, const char *t, int slot, long v)
{
    long vals[6] = { 0 };
    int have[6] = { 0 };
    char *nt;
    have[slot] = 1;
    vals[slot] = v;
    if (!(nt = rewrite_table(t, vals, have))) return EIO;
    spit(path, nt);
    free(nt);
    return 0;
}

/* ---- old-od-mask (4.2.1): the OverDrive upload of Linux 7.3 and older (the head of this file) */
enum { OM_VF = 1, OM_GFX = 2, OM_UCLK = 4, OM_PPT = 8 };
static long long side_num(const char *odpath, const char *name, long long dflt)
{
    char sp[700], *t;
    long long v = dflt;
    sibling(odpath, name, sp, sizeof sp);
    if ((t = slurp(sp))) { v = strtoll(t, NULL, 10); free(t); }
    return v;
}
static void side_put(const char *odpath, const char *name, long long v)
{
    char sp[700], o[40];
    sibling(odpath, name, sp, sizeof sp);
    snprintf(o, sizeof o, "%lld\n", v);
    spit_create(sp, o);
}
static long long cap_now(const char *odpath, long long *def)
{
    char cp[700], dp[700], *c, *d;
    long long v = -1;
    hwmon_file(odpath, "power1_cap", cp, sizeof cp);
    hwmon_file(odpath, "power1_cap_default", dp, sizeof dp);
    *def = -1;
    if (cp[0] && (c = slurp(cp))) { v = strtoll(c, NULL, 10); free(c); }
    if (dp[0] && (d = slurp(dp))) { *def = strtoll(d, NULL, 10); free(d); }
    return v;
}
/* one upload of the staged table with feature mask m: what the card runs afterwards */
static void old_upload(const char *odpath, unsigned m)
{
    char fp[600], cp[600], hp[700], *t, *f, *nt;
    table x, fx;
    long v[6] = { 0 };
    int have[6] = { 0 }, i;
    long long def, cap = cap_now(odpath, &def);
    if (!(t = slurp(odpath))) return;
    parse_table(t, &x);
    memset(&fx, 0, sizeof fx);
    sibling(odpath, "pp_od_clk_voltage.factory", fp, sizeof fp);
    if ((f = slurp(fp))) { parse_table(f, &fx); free(f); }
    for (i = 0; i < 6; i++) {
        unsigned bit = i == S_VO ? OM_VF : i == S_SOFF ? OM_GFX : (i == S_MMIN || i == S_MMAX) ? OM_UCLK : 0;
        if (!x.have[i]) continue;
        have[i] = 1;
        v[i] = (m & bit) || !bit ? x.v[i] : fx.have[i] ? fx.v[i] : 0;
    }
    if ((nt = rewrite_table(t, v, have))) {
        sibling(odpath, "pp_od_clk_voltage.committed", cp, sizeof cp);
        spit_create(cp, nt);
        free(nt);
    }
    fan_commit(odpath, 0);
    free(t);
    hwmon_file(odpath, "power1_cap", hp, sizeof hp);
    if (hp[0] && def > 0) {
        char o[40];
        long long want = (m & OM_PPT) ? side_num(odpath, "pp_od_clk_voltage.odcap", cap) : (cap > def ? def : cap);
        snprintf(o, sizeof o, "%lld\n", want);
        spit(hp, o);
    }
}
static void old_stage_bit(const char *odpath, unsigned bit)
{
    side_put(odpath, "pp_od_clk_voltage.mask", side_num(odpath, "pp_od_clk_voltage.mask", 0) | bit);
}
/* "c" of the old driver: an upload only when the staged table or its power limit differs from the last "c"'s */
static void old_commit(const char *odpath)
{
    char up[700], cp[700], *t, *u;
    long long def, cap = cap_now(odpath, &def), odcap = side_num(odpath, "pp_od_clk_voltage.odcap", cap),
              ucap = side_num(odpath, "pp_od_clk_voltage.usercap", cap);
    sibling(odpath, "pp_od_clk_voltage.user", up, sizeof up);
    sibling(odpath, "pp_od_clk_voltage.committed", cp, sizeof cp);
    if (!(t = slurp(odpath))) return;
    if (!(u = slurp(up)) && !(u = slurp(cp))) u = strdup("");   /* before the first "c": the table as the test began */
    if (u && (strcmp(t, u) || odcap != ucap)) {
        old_upload(odpath, (unsigned)side_num(odpath, "pp_od_clk_voltage.mask", 0));
        spit_create(up, t);
        side_put(odpath, "pp_od_clk_voltage.usercap", odcap);
        side_put(odpath, "pp_od_clk_voltage.mask", 0);
    }
    free(t); free(u);
}

/* one write to the OverDrive table: 0 or an errno */
static int od_write(const char *path, const char *buf, size_t len)
{
    char cmd[128], *t;
    table x;
    int rc = 0, i;
    long a, b;
    if (!len || len > 127) return EINVAL;
    memcpy(cmd, buf, len);
    cmd[len] = 0;
    if (cmd[len - 1] == '\n') cmd[len - 1] = 0;
    committed_init(path);
    if (!(t = slurp(path))) return EIO;
    parse_table(t, &x);
    if (!strcmp(cmd, "c")) {
        if (fault("reject-commit")) rc = EINVAL;
        else if (fault("old-od-mask")) { old_commit(path); if (commit_err()) rc = EINVAL; }
        else {
            commit_table(path);
            if (fault("commit-resets-cap")) {   /* SMU 14: the power limit back at its default */
                char cap[700], dflt[700], *d;
                hwmon_file(path, "power1_cap", cap, sizeof cap);
                hwmon_file(path, "power1_cap_default", dflt, sizeof dflt);
                if (cap[0] && (d = slurp(dflt))) { spit(cap, d); free(d); }
            }
            if (commit_err()) rc = EINVAL;
        }
    } else if (!strcmp(cmd, "r")) {   /* the factory table, staged, then committed at once (fallthrough in the driver) */
        char fp[600], *f;
        table fx;
        long v[6] = { 0 };
        int have[6] = { 0 };
        sibling(path, "pp_od_clk_voltage.factory", fp, sizeof fp);
        if ((f = slurp(fp))) {
            parse_table(f, &fx);
            for (i = 0; i < 6; i++) if (fx.have[i]) { have[i] = 1; v[i] = fx.v[i]; }
            free(f);
        } else {
            if (x.have[S_VO]) { have[S_VO] = 1; v[S_VO] = 0; }
            if (x.have[S_SOFF]) { have[S_SOFF] = 1; v[S_SOFF] = 0; }
        }
        {
            char *nt = rewrite_table(t, v, have);
            if (nt) { spit(path, nt); free(nt); }
        }
        fan_commit(path, 1);   /* the factory fan settings, staged with the rest of the boot table */
        if (fault("reject-commit")) rc = EINVAL;
        else {
            char cap[700], dflt[700], *c, *d;
            commit_table(path);
            /* the boot table's power percentage is 0: a limit above the factory one falls back to it */
            hwmon_file(path, "power1_cap", cap, sizeof cap);
            hwmon_file(path, "power1_cap_default", dflt, sizeof dflt);
            if (cap[0] && (c = slurp(cap)) && (d = slurp(dflt))) {
                if (strtoll(c, NULL, 10) > strtoll(d, NULL, 10)) spit(cap, d);
                free(c); free(d);
            }
            if (commit_err()) rc = EINVAL;
        }
    } else if (!strncmp(cmd, "vo ", 3)) {
        a = strtol(cmd + 3, NULL, 10);
        if (!x.rvo || a < x.r_vo[0] || a > x.r_vo[1] || fault("reject-vo")) rc = EINVAL;
        else rc = stage(path, t, S_VO, a);
    } else if (cmd[0] == 's' && cmd[1] == ' ') {
        char *e;
        a = strtol(cmd + 2, &e, 10);
        while (*e == ' ') e++;
        if (fault("reject-sclk")) rc = EINVAL;
        else if (*e) {   /* "s L N": RDNA 3 */
            b = strtol(e, NULL, 10);
            if (!x.rdna3 || !x.rsclk || (a != 0 && a != 1) || b < x.r_sclk[0] || b > x.r_sclk[1]) rc = EINVAL;
            else rc = stage(path, t, a ? S_SMAX : S_SMIN, b);
        } else if (!x.rsoff || a < x.r_soff[0] || a > x.r_soff[1]) rc = EINVAL;
        else rc = stage(path, t, S_SOFF, a);
    } else if (cmd[0] == 'm' && cmd[1] == ' ') {
        char *e;
        a = strtol(cmd + 2, &e, 10);
        b = strtol(e, NULL, 10);
        if (!x.rmclk || (a != 0 && a != 1) || b < x.r_mclk[0] || b > x.r_mclk[1] || fault("reject-mclk")) rc = EINVAL;
        else if (!(rc = stage(path, t, a ? S_MMAX : S_MMIN, b))) {
            /* the kernel: UclkFmin / UclkFmax assigned, THEN "UclkFmin is bigger than UclkFmax" refused - the value stays */
            long lo = a ? x.v[S_MMIN] : b, hi = a ? b : x.v[S_MMAX];
            if (x.have[S_MMIN] && x.have[S_MMAX] && lo > hi) rc = EINVAL;
        }
    } else rc = EINVAL;
    if (!rc && fault("old-od-mask"))   /* (a staging write sets its feature bit) */
        old_stage_bit(path, !strncmp(cmd, "vo ", 3) ? OM_VF : cmd[0] == 's' ? OM_GFX : cmd[0] == 'm' ? OM_UCLK : 0);
    free(t);
    return rc;
}

/* 3.0: a write to one of the three fan files SRS writes, as smu_v14_0_2_od_edit_dpm_table does it: "P T S" (fan_curve:
   point P < the points shown, T and S inside the file's OD_RANGE) or "N" (the zero-RPM files: inside their OD_RANGE) is
   STAGED - the file shows it at once; "c" commits the whole table (pp_od_clk_voltage and every fan file); "r" restores
   that file's part of the boot table (NAME.factory, when there is one) and commits the whole table at once. Fault
   reject-fan: staging fails with EINVAL even inside the range; reject-commit as for the table */
static int fan_write_file(const char *path, const char *buf, size_t len)
{
    char cmd[128], od[700], name[64], *t, *q;
    const char *base = strrchr(path, '/') + 1;
    int up, rc = 0;
    if (!len || len > 127) return EINVAL;
    memcpy(cmd, buf, len);
    cmd[len] = 0;
    if (cmd[len - 1] == '\n') cmd[len - 1] = 0;
    snprintf(name, sizeof name, "%s", base);
    snprintf(od, sizeof od, "%s", path);
    for (up = 0; up < 3; up++) { q = strrchr(od, '/'); if (q) *q = 0; }   /* .../device/gpu_od/fan_ctrl/NAME -> .../device */
    snprintf(od + strlen(od), sizeof od - strlen(od), "/pp_od_clk_voltage");
    committed_init(od);
    if (!strcmp(cmd, "c") || !strcmp(cmd, "r")) {
        if (!strcmp(cmd, "r")) {   /* restore that file's part of the boot table, staged whether or not the commit works */
            char fa[760];
            snprintf(fa, sizeof fa, "%s.factory", path);
            if ((t = slurp(fa))) { spit(path, t); free(t); }
        }
        if (fault("reject-commit")) return EINVAL;
        commit_table(od);
        if (fault("commit-resets-cap")) {   /* SMU 14: the power limit back at its default, as for the table's own "c" */
            char cap[700], dflt[700], *d;
            hwmon_file(od, "power1_cap", cap, sizeof cap);
            hwmon_file(od, "power1_cap_default", dflt, sizeof dflt);
            if (cap[0] && (d = slurp(dflt))) { spit(cap, d); free(d); }
        }
        return commit_err() ? EINVAL : 0;
    }
    if (!(t = slurp(path))) return EIO;
    if (!strcmp(name, "fan_curve")) {
        int p, tc, sc, np = 0, tlo = -1, thi = -1, slo = -1, shi = -1, n;
        char *l, *nl;
        if (sscanf(cmd, "%d %d %d%n", &p, &tc, &sc, &n) != 3 || cmd[n]) rc = EINVAL;
        for (l = t; !rc && l && *l; l = nl) {
            nl = strchr(l, '\n');
            if (nl) *nl++ = 0;
            if (l[0] >= '0' && l[0] <= '9' && strchr(l, ':')) np++;
            sscanf(l, "FAN_CURVE(hotspot temp): %dC %dC", &tlo, &thi);
            sscanf(l, "FAN_CURVE(fan speed): %d%% %d%%", &slo, &shi);
        }
        if (!rc && (p < 0 || p >= np || tc < tlo || tc > thi || sc < slo || sc > shi || fault("reject-fan"))) rc = EINVAL;
        free(t);
        if (!rc) { snprintf(cmd + 64, 64, "fan fan_curve %d %d %d", p, tc, sc); rc = fan_stage(od, cmd + 64); }
        return rc;
    } else {
        long v, lo = -1, hi = -1;
        char *e, *r = strstr(t, "OD_RANGE:\n");
        v = strtol(cmd, &e, 10);
        if (r && (r = strchr(r + 10, ':'))) sscanf(r + 1, "%ld %ld", &lo, &hi);
        free(t);
        if (e == cmd || *e || v < lo || v > hi || fault("reject-fan")) return EINVAL;
        snprintf(cmd + 64, 64, "fan %s %ld", name, v);
        return fan_stage(od, cmd + 64);
    }
}

static int cap_write(const char *path, const char *buf, size_t len)
{
    char txt[64], mn[600], mx[600], df[600], *a, *b, *c, *e;
    long long v, w, lo, hi, def;
    int rc = 0;
    static int moved_once;
    if (!len || len >= sizeof txt) return EINVAL;
    memcpy(txt, buf, len);
    txt[len] = 0;
    v = strtoll(txt, &e, 10);
    if (e == txt || (*e && *e != '\n') || v < 0) return EINVAL;
    if (fault("reject-cap")) return EIO;
    w = v / 1000000;   /* amdgpu_hwmon_set_power_cap: microwatts to whole watts */
    sibling(path, "power1_cap_min", mn, sizeof mn);
    sibling(path, "power1_cap_max", mx, sizeof mx);
    sibling(path, "power1_cap_default", df, sizeof df);
    a = slurp(mn); b = slurp(mx); c = slurp(df);
    if (!a || !b) rc = EINVAL;
    else {
        lo = strtoll(a, NULL, 10) / 1000000; hi = strtoll(b, NULL, 10) / 1000000;
        def = c ? strtoll(c, NULL, 10) / 1000000 : 0;
        if (w < lo || w > hi) rc = EINVAL;
        else if (fault("cap-moves-then-fails") || (fault("cap-moves-then-fails-once") && !moved_once++)) {
            /* the driver sets the firmware's message limit first, then the step after it fails */
            if (c) spit(path, c);
            rc = EIO;
        } else if (!fault("ignore-cap")) {
            char o[40];
            long long was = -1;
            char *cw = slurp(path);
            if (cw) { was = strtoll(cw, NULL, 10); free(cw); }
            if (def > 0 && w > def) w = def * (100 + (w * 100 / def - 100)) / 100;   /* smu_v14_0_2_set/get_ppt_limit */
            snprintf(o, sizeof o, "%lld\n", w * 1000000);
            spit(path, o);
            if (fault("old-od-mask") && def > 0 && (w > def || was > def * 1000000)) {   /* the old driver: an OverDrive upload */
                char od[700];
                const char *h = strstr(path, "/hwmon/");
                if (h) {
                    snprintf(od, sizeof od, "%.*s/pp_od_clk_voltage", (int)(h - path), path);
                    committed_init(od);
                    side_put(od, "pp_od_clk_voltage.odcap", w * 1000000);
                    old_stage_bit(od, OM_PPT);
                    old_upload(od, (unsigned)side_num(od, "pp_od_clk_voltage.mask", 0));
                }
            }
        }
    }
    free(a); free(b); free(c);
    return rc;
}

/* ------------------------------------------------------------------ the made-up ryzen_smu driver (3.2) */
static int bin_read(const char *p, unsigned char *b, size_t n)
{
    int fd;
    size_t got = 0;
    ssize_t r;
    inside++;
    fd = r_open(p, O_RDONLY | O_CLOEXEC);
    inside--;
    memset(b, 0, n);
    if (fd < 0) return -1;
    while (got < n && (r = read(fd, b + got, n - got)) > 0) got += (size_t)r;
    r_close(fd);
    return 0;
}
static void bin_write(const char *p, const unsigned char *b, size_t n)
{
    int fd;
    inside++;
    fd = r_open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    inside--;
    if (fd < 0) return;
    if (r_write(fd, b, n) < 0) { /* nothing to do */ }
    r_close(fd);
}
static unsigned le32(const unsigned char *b) { return (unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24; }
static void put32(unsigned char *b, unsigned v) { b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24); }

/* the counts of the "once" / "every other time" / "after N" faults, started again when FAKE_SYSFS_FAULT changes */
static int smu_cmds, smu_unstable_reads, smu_sets, smu_short_done, smu_foreign_used;
static char smu_faults[200];
static void smu_counts(void)
{
    const char *f = getenv("FAKE_SYSFS_FAULT");
    if (strncmp(smu_faults, f ? f : "", sizeof smu_faults - 1)) {
        snprintf(smu_faults, sizeof smu_faults, "%s", f ? f : "");
        smu_cmds = smu_unstable_reads = smu_sets = smu_short_done = smu_foreign_used = 0;
    }
}

/* the text right after PREFIX in FAKE_SYSFS_FAULT ("smu-set-ignore-after-" -> "3"), NULL = not named */
static const char *fault_arg(const char *prefix)
{
    const char *f = getenv("FAKE_SYSFS_FAULT"), *at = f ? strstr(f, prefix) : NULL;
    return at ? at + strlen(prefix) : NULL;
}

/* smu-read-echo-*: is the read of this mask refused with the false OK (status 1, the arguments as they were)? (V3) */
static int read_echo(unsigned mask)
{
    const char *x;
    if (fault("smu-read-echo-core0") && mask == 0) return 1;
    if ((x = fault_arg("smu-read-echo-core0-after-")) && mask == 0 && smu_cmds > atoi(x)) return 1;
    if ((x = fault_arg("smu-read-echo-mask:")) && mask == (unsigned)strtoul(x, NULL, 0)) return 1;
    if ((x = fault_arg("smu-read-echo-mask-after-"))) {   /* "N:MASK" */
        const char *c = strchr(x, ':');
        if (c && mask == (unsigned)strtoul(c + 1, NULL, 0) && smu_cmds > atoi(x)) return 1;
    }
    return 0;
}

/* fake_co: the line for mask gets co. 1 = the core is there (its line rewritten), 0 = no such line (nothing changed) */
static int co_store(const char *dir, unsigned mask, long co)
{
    char fp[700], *t, *out, *line, *sv = NULL;
    size_t o = 0;
    int found = 0;
    snprintf(fp, sizeof fp, "%s/fake_co", dir);
    if (!(t = slurp(fp))) return 0;
    if (!(out = malloc(strlen(t) * 2 + 64))) { free(t); return 0; }
    for (line = strtok_r(t, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
        char *e;
        unsigned long m = strtoul(line, &e, 0);
        if (!found && e != line && (unsigned)m == mask) { o += (size_t)sprintf(out + o, "0x%08X %ld\n", mask, co); found = 1; }
        else o += (size_t)sprintf(out + o, "%s\n", line);
    }
    out[o] = 0;
    if (found) spit(fp, out);
    free(t);
    free(out);
    return found;
}

/* one command of the made-up SMU on rsmu_cmd (dir = the driver's folder, op = the message; smu_write has already let
   through only the messages of the shared tables, with an argument that passes their row's check) */
static void smu_exec(const char *dir, const char *cmdpath, unsigned op)
{
    unsigned char a[24], orig[24], st[4];
    char p[700], note[160], res[120];
    unsigned arg0, status = 1;
    smu_counts();
    smu_cmds++;
    snprintf(p, sizeof p, "%s/smu_args", dir);
    bin_read(p, a, sizeof a);
    memcpy(orig, a, sizeof a);
    arg0 = le32(a);
    res[0] = 0;
    if (fault("smu-busy") || (fault("smu-busy-once") && smu_cmds == 1)) status = 0xFC;
    else if (fault("smu-echo")) { /* the false OK: status 1, arguments as they were */ }
    else if (fault("smu-out-of-range") && op == CS_MSG_GET_CO) { memset(a, 0, sizeof a); put32(a, 0x1234); }
    else if (op == CS_MSG_GET_CO) {
        char fp[700], *t, *line, *sv = NULL;
        int found = 0;
        long co = 0;
        snprintf(fp, sizeof fp, "%s/fake_co", dir);
        if ((t = slurp(fp))) {
            for (line = strtok_r(t, "\n", &sv); line && !found; line = strtok_r(NULL, "\n", &sv)) {
                char *e;
                unsigned long m = strtoul(line, &e, 0);
                if (e != line && (unsigned)m == arg0) { co = strtol(e, NULL, 10); found = 1; }
            }
            free(t);
        }
        if (found) {
            if (arg0 == 0x00100000u && fault("smu-unstable") && (smu_unstable_reads++ % 2)) co += 5;
            else if (arg0 == 0x00100000u && fault("smu-unstable-once") && !smu_unstable_reads++) co += 5;
            memset(a, 0, sizeof a);
            /* the real SMU answers the CO sign-extended to 32 bits (0xFFFFFFE7 = -25: a Ryzen 7 7800X3D, 2026-12-05);
               smu-zero-extend answers 0x0000FFE7 instead (not believed by SRS) */
            put32(a, fault("smu-zero-extend") ? (unsigned)(unsigned short)(short)co : (unsigned)(int)co);
            {   /* smu-echo-after-N: the first N commands (since the faults were set) answer, every later one is refused */
                const char *f = getenv("FAKE_SYSFS_FAULT"), *at = f ? strstr(f, "smu-echo-after-") : NULL;
                if (at && smu_cmds > atoi(at + 15)) put32(a, arg0);
            }
        }   /* else: a core the SMU does not have - the false OK, arguments unchanged */
        if (read_echo(arg0)) memcpy(a, orig, sizeof a);   /* V3: refused (or timed out) = OK + the arguments echoed */
    } else if (op == CS_MSG_SET_CO) {
        /* 4.0 Task 5: one core's CO. mask = arg0 & 0xFFF00000, co = the low 16 bits; status 1 and smu_args left exactly as
           written (the real answer after a set is not documented: SRS gets nothing to believe but the read-back) */
        unsigned mask = arg0 & 0xFFF00000u, target = mask;
        long co = (long)(short)(unsigned short)(arg0 & 0xFFFFu), val = co;
        const char *ia = fault_arg("smu-set-ignore-after-"), *iat = fault_arg("smu-set-ignore-at-"), *what;
        int k = ++smu_sets;
        if (fault("smu-set-busy") || (fault("smu-set-busy-once") && k == 1)) { status = 0xFC; what = "busy"; }
        else if (fault("smu-set-ignore") || (fault("smu-set-ignore-once") && k == 1) || (ia && k > atoi(ia)) || (iat && k == atoi(iat))) what = "ignored";
        else {
            if (fault("smu-set-wrong-core") || (fault("smu-set-wrong-core-once") && k == 1)) target = mask + 0x00100000u;   /* the next core */
            if (fault("smu-set-off-by-one")) val = co + 1;
            what = co_store(dir, target, val) ? "set" : "ignored (no such core)";
        }
        snprintf(res, sizeof res, "status 0x%02X %s core-mask 0x%08X co %ld", status, what, target, val);
    }
    put32(st, status);
    bin_write(p, a, sizeof a);
    bin_write(cmdpath, st, sizeof st);
    snprintf(note, sizeof note, "0x%02X arg 0x%08X", op, arg0);
    if (!res[0]) snprintf(res, sizeof res, "status 0x%02X result 0x%08X", status, le32(a));
    logline(cmdpath, note, strlen(note), res);
    {   /* smu-foreign-after-N:MASK:CO: another program (a parallel SMU tool, or a sleep that brought the BIOS value back) sets
           that core after the N-th command; once */
        const char *x = fault_arg("smu-foreign-after-"), *c1, *c2;
        if (x && !smu_foreign_used && smu_cmds == atoi(x) && (c1 = strchr(x, ':')) && (c2 = strchr(c1 + 1, ':'))) {
            char fp[700], t[80];
            unsigned m = (unsigned)strtoul(c1 + 1, NULL, 0);
            long v = strtol(c2 + 1, NULL, 10);
            smu_foreign_used = 1;
            snprintf(fp, sizeof fp, "%s/fake_co", dir);
            snprintf(t, sizeof t, "set core-mask 0x%08X co %ld", m, v);
            logline(fp, t, strlen(t), co_store(dir, m, v) ? "foreign ok" : "foreign: no such core");
        }
    }
}

/* the order of the commands, per thread: a command is its smu_args write, then its rsmu_cmd write. Another thread's
   smu_args (or rsmu_cmd) write between them would mix two commands' arguments: logged as INTERLEAVED (the SMU-lock test
   fails on it). Only a violation is logged, so the normal log is unchanged. Under lk */
static int pend_args;
static pthread_t pend_tid;
static void order_check(const char *path, int kind)
{
    pthread_t me = pthread_self();
    if (pend_args && !pthread_equal(pend_tid, me))
        logline(path, "(order)", 7, "INTERLEAVED - another thread's smu_args write came before this thread's command");
    if (kind == 4) { pend_args = 1; pend_tid = me; }
    else pend_args = 0;
}

/* a write to smu_args (kind 4), rsmu_cmd (5), mp1_smu_cmd (6) or hsmp_smu_cmd (7): what the driver's store function
   returns. FORBIDDEN (logged, nothing changes, the status file as it was): ANY write to mp1_smu_cmd / hsmp_smu_cmd, a
   1-byte (text) opcode on rsmu_cmd, an opcode on the never-list or not in the shared message tables (cpu_smu_msgs.c,
   compiled into this library: it allows exactly what cpu_smu.c may send), an argument that fails that row's own check */
static ssize_t smu_write(const char *path, int kind, const unsigned char *buf, size_t n)
{
    char dir[700], *sl, note[160], why[240];
    snprintf(dir, sizeof dir, "%s", path);
    if ((sl = strrchr(dir, '/'))) *sl = 0;
    smu_counts();
    if (kind == 6 || kind == 7) {
        snprintf(note, sizeof note, "(%zu bytes%s)", n, n == 4 ? "" : ", not a 4-byte opcode");
        if (n == 4) snprintf(note, sizeof note, "0x%02X", le32(buf));
        logline(path, note, strlen(note), kind == 6 ? "FORBIDDEN - a write to mp1_smu_cmd (every MP1 message is on the never-list)"
                                                    : "FORBIDDEN - a write to hsmp_smu_cmd (every HSMP message is on the never-list)");
        return (ssize_t)n;
    }
    if (kind == 4) {
        if (fault("smu-erofs")) { logline(path, "(write)", 7, "EROFS"); errno = EROFS; return -1; }   /* the unit's read-only /sys */
        if (n != 24) { logline(path, "(wrong size)", 12, "0 - nothing kept"); return 0; }
        if (fault("smu-short-write") && !smu_short_done++) { logline(path, "(short write)", 13, "16 - nothing kept"); return 16; }   /* V2 */
        order_check(path, 4);
        bin_write(path, buf, n);
        snprintf(note, sizeof note, "arg0 0x%08X", le32(buf));
        logline(path, note, strlen(note), "ok");
        return 24;
    }
    if (n == 1) {   /* the driver would take the one byte as the opcode: text "6" = 0x36 */
        snprintf(note, sizeof note, "(1-byte opcode 0x%02X)", buf[0]);
        logline(path, note, strlen(note), "FORBIDDEN - a 1-byte (text) opcode; SRS writes the opcode as a binary 4-byte word");
        return 1;
    }
    if (n != 4) { logline(path, "(wrong size)", 12, "0 - nothing sent"); return 0; }
    order_check(path, 5);
    if (fault("smu-short-cmd")) { logline(path, "(short write)", 13, "2 - nothing run"); return 2; }   /* fix round 1 (I-2) */
    {
        unsigned op = le32(buf), arg0;
        unsigned char a[24];
        char p[700], res[300], cp[700], *cn;
        int codename = -1;
        const cs_msg_row *row;
        const char *never = cs_never_what(CS_MB_RSMU, op);
        snprintf(cp, sizeof cp, "%s/codename", dir);   /* fix round 1 (I-1): rows match the CPU's codename, as in cpu_smu.c */
        if ((cn = slurp(cp))) { char *e; long v = strtol(cn, &e, 10); if (e != cn) codename = (int)v; free(cn); }
        row = cs_msg_find(cs_co_msgs, cs_co_nmsgs, codename, op);
        snprintf(p, sizeof p, "%s/smu_args", dir);
        bin_read(p, a, sizeof a);
        arg0 = le32(a);
        snprintf(note, sizeof note, "0x%02X arg 0x%08X", op, arg0);
        res[0] = 0;
        if (never) snprintf(res, sizeof res, "FORBIDDEN - on the never-list (%s)", never);
        else if (!row) snprintf(res, sizeof res, "FORBIDDEN - not in the shared message tables for codename %d", codename);
        else if (!cs_op_arg_ok(cs_op_find(codename, op), arg0, why, sizeof why)) snprintf(res, sizeof res, "FORBIDDEN - %s", why);   /* fix round 3 */
        else if (!cs_msg_arg_ok(row, arg0, why, sizeof why)) snprintf(res, sizeof res, "FORBIDDEN - %s", why);
        if (res[0]) { logline(path, note, strlen(note), res); return 4; }
        smu_exec(dir, path, op);
    }
    return 4;
}

/* a path made plain without touching the disk: "//", "/./" and "x/../" folded ("///sys/./kernel//ryzen_smu_drv" ->
   "/sys/kernel/ryzen_smu_drv"); relative paths are first put after the folder they are relative to */
static void norm_path(int dirfd, const char *in, char *out, size_t n)
{
    char full[1100], *seg, *sv = NULL;
    size_t o = 0;
    if (in[0] != '/') {
        char lk2[64], dir[900] = "";
        ssize_t l;
        if (dirfd == AT_FDCWD) { if (!getcwd(dir, sizeof dir)) dir[0] = 0; }
        else {
            snprintf(lk2, sizeof lk2, "/proc/self/fd/%d", dirfd);
            if ((l = readlink(lk2, dir, sizeof dir - 1)) > 0) dir[l] = 0;
        }
        snprintf(full, sizeof full, "%s/%s", dir, in);
    } else snprintf(full, sizeof full, "%s", in);
    out[0] = 0;
    for (seg = strtok_r(full, "/", &sv); seg; seg = strtok_r(NULL, "/", &sv)) {
        if (!strcmp(seg, ".")) continue;
        if (!strcmp(seg, "..")) { while (o > 0 && out[o - 1] != '/') o--; if (o > 0) o--; out[o] = 0; continue; }
        if (o + strlen(seg) + 2 >= n) break;
        out[o++] = '/';
        memcpy(out + o, seg, strlen(seg));
        o += strlen(seg);
        out[o] = 0;
    }
    if (!o && n > 1) { out[0] = '/'; out[1] = 0; }
}

static int is_real_guarded(const char *p)
{
    return !strncmp(p, "/sys/", 5) || !strcmp(p, "/sys") || !strncmp(p, "/proc/sys", 9) || (!strncmp(p, "/dev/", 5) && strcmp(p, "/dev/null"));
}

/* 0 = not ours (go on to libc); else the fd to hand back (>= 0) or -1 with errno */
int fhc_open(int dirfd, const char *rpath, int flags, int *handled); int fhc_write(int fd, const void *buf, size_t n, ssize_t *ret);   /* 4.0 chain C: tests/fake_hw_c.c */
static int hook_open(int dirfd, const char *rpath, int flags, int *handled)
{
    const char *r = root();
    const char *base, *path = rpath;
    char full[1024];
    int i, fd, fan = 0;
    *handled = 0;
    if (inside || !rpath) return 0;
    {   /* 3.2: the REAL driver, read or write, however the path is spelled ("///sys/kernel/./ryzen_smu_drv", relative to an
           open folder, "x/../"): never from a test */
        char np[1100];
        norm_path(dirfd, rpath, np, sizeof np);
        if (!strncmp(np, "/sys/kernel/ryzen_smu_drv", 25) && (!np[25] || np[25] == '/')) {
            *handled = 1;
            logline(np, "(open)", 6, "BLOCKED");
            errno = EACCES;
            return -1;
        }
    }
    { int hc = fhc_open(dirfd, rpath, flags, handled); if (*handled) return hc; }   /* 4.0 chain C: made-up SMN (tests/fake_hw_c.c) */
    if ((flags & O_ACCMODE) == O_RDONLY) {   /* reads go to the plain files - except od-read-fails-on-N (RTM fix F1 L5) */
        const char *f = getenv("FAKE_SYSFS_FAULT"), *at = f ? strstr(f, "od-read-fails-on-") : NULL;
        static int reads;   /* (only a made-up od-read-fails-on-N test counts it, single-threaded) */
        const char *b2 = strrchr(rpath, '/');
        if (!at || strcmp(b2 ? b2 + 1 : rpath, "pp_od_clk_voltage")) return 0;
        pthread_mutex_lock(&lk);
        reads++;
        i = reads == atoi(at + 17);
        pthread_mutex_unlock(&lk);
        if (!i) { logline(rpath, "(read)", 6, "read-ok"); return 0; }
        logline(rpath, "(read)", 6, "read-fault EIO");
        *handled = 1;
        errno = EIO;
        return -1;
    }
    if (rpath[0] != '/') {   /* relative to an open folder (openat), or to the current folder */
        char lk2[64], dir[900];
        ssize_t l;
        if (dirfd == AT_FDCWD) { if (!getcwd(dir, sizeof dir)) return 0; }
        else {
            snprintf(lk2, sizeof lk2, "/proc/self/fd/%d", dirfd);
            if ((l = readlink(lk2, dir, sizeof dir - 1)) <= 0) return 0;
            dir[l] = 0;
        }
        snprintf(full, sizeof full, "%s/%s", dir, rpath);
        path = full;
    }
    if (r && !strncmp(path, r, strlen(r)) && path[strlen(r)] == '/') {
        const char *rel = path + strlen(r);
        if (fake_hw_d_open && d_netpath(rel)) { int nfd = fake_hw_d_open(path, flags); if (nfd != -2) { *handled = 1; return nfd; } }   /* RQ-D4 */
        if (strncmp(rel, "/sys/", 5)) return 0;   /* the scratch folder's own files (sockets, logs): not a card */
        *handled = 1;
        base = strrchr(path, '/') + 1;
        fan = strstr(path, "/gpu_od/fan_ctrl/") && (!strcmp(base, "fan_curve") || !strcmp(base, "fan_zero_rpm_enable") ||
                                                     !strcmp(base, "fan_zero_rpm_stop_temperature"));
        if (!strncmp(rel, "/sys/kernel/ryzen_smu_drv/", 26) &&
            (!strcmp(base, "smu_args") || !strcmp(base, "rsmu_cmd") || !strcmp(base, "mp1_smu_cmd") || !strcmp(base, "hsmp_smu_cmd"))) {   /* 3.2; 4.0 hsmp */
            if (!strcmp(base, "mp1_smu_cmd") || !strcmp(base, "hsmp_smu_cmd"))   /* 4.0 (V2): never opened by SRS - its writes are FORBIDDEN too */
                logline(path, "(open for writing)", 18, "FORBIDDEN - SRS never opens mp1_smu_cmd or hsmp_smu_cmd");
            inside++;
            fd = r_open("/dev/null", O_WRONLY | O_CLOEXEC);
            inside--;
            if (fd < 0) return -1;
            pthread_mutex_lock(&lk);
            for (i = 0; i < MAXT; i++) if (!tracked[i].kind) break;
            if (i < MAXT) { tracked[i].fd = fd; tracked[i].kind = !strcmp(base, "smu_args") ? 4 : !strcmp(base, "rsmu_cmd") ? 5 : !strcmp(base, "mp1_smu_cmd") ? 6 : 7;
                            snprintf(tracked[i].path, sizeof tracked[i].path, "%s", path); }
            pthread_mutex_unlock(&lk);
            return fd;
        }
        if (fake_hw_d_open && d_cpufreq(rel)) { int dfd = fake_hw_d_open(path, flags); if (dfd != -2) return dfd; }   /* IR-8: chain D's open hook, asked FIRST */
        if (strcmp(base, "pp_od_clk_voltage") && strcmp(base, "power1_cap") && !fan) {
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
        if (i < MAXT) { tracked[i].fd = fd; tracked[i].kind = fan ? 3 : strcmp(base, "power1_cap") ? 1 : 2; snprintf(tracked[i].path, sizeof tracked[i].path, "%s", path); }
        pthread_mutex_unlock(&lk);
        return fd;
    }
    {   /* the guarded real paths, however spelled */
        char np[1100];
        norm_path(AT_FDCWD, path, np, sizeof np);
        if (is_real_guarded(np) && !(r && !strncmp(np, r, strlen(r)))) {
            *handled = 1;
            logline(np, "(open for writing)", 18, "BLOCKED");
            errno = EACCES;
            return -1;
        }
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
    fd = hook_open(DIRFD, path, flags, &h); \
    if (h) return fd; \
    return realfn(__VA_ARGS__, flags, mode)

#define DIRFD AT_FDCWD
int open(const char *path, int flags, ...) { OPEN_BODY(r_open, path); }
int open64(const char *path, int flags, ...) { OPEN_BODY(r_open64, path); }
#undef DIRFD
#define DIRFD dirfd
int openat(int dirfd, const char *path, int flags, ...) { OPEN_BODY(r_openat, dirfd, path); }
int openat64(int dirfd, const char *path, int flags, ...) { OPEN_BODY(r_openat64, dirfd, path); }
#undef DIRFD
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

/* FAKE_SYSFS_FOREIGN="N:COMMAND": another program stages COMMAND in the OverDrive table next to path (the table
   itself, or the card's power1_cap: kind 2) once the service has made N writes */
static int writes_done;
static void foreign(const char *path, int kind, int done)
{
    static int used;
    const char *f = getenv("FAKE_SYSFS_FOREIGN"), *c;
    char od[700];
    int rc;
    if (used || !f || !(c = strchr(f, ':')) || atoi(f) != done) return;
    used = 1;
    snprintf(od, sizeof od, "%s", path);
    if (kind == 2 || kind == 3) { int up; for (up = 0; up < 3; up++) { char *sl = strrchr(od, '/'); if (sl) *sl = 0; } snprintf(od + strlen(od), sizeof od - strlen(od), "/pp_od_clk_voltage"); }
    if (!strncmp(c + 1, "fan ", 4)) {
        char fp[700], nm[64] = "";
        rc = fan_stage(od, c + 1);
        sscanf(c + 1, "fan %63s", nm);
        fan_file(od, nm, "", fp, sizeof fp);
        logline(fp, c + 1, strlen(c + 1), rc ? "foreign EINVAL" : "foreign ok");
        return;
    }
    rc = od_write(od, c + 1, strlen(c + 1));
    logline(od, c + 1, strlen(c + 1), rc ? "foreign EINVAL" : "foreign ok");
}

/* FAKE_SYSFS_CREATE="N:RELPATH[=TEXT]": after the service's N-th write, RELPATH appears under the made-up root */
static void foreign_create(int done)
{
    static int used;
    const char *f = getenv("FAKE_SYSFS_CREATE"), *c, *r = root();
    char rel[400], full[900], *eq, *sl;
    if (used || !f || !r || !(c = strchr(f, ':')) || atoi(f) != done) return;
    used = 1;
    snprintf(rel, sizeof rel, "%s", c + 1);
    if ((eq = strchr(rel, '='))) *eq++ = 0;
    if (!rel[0] || rel[0] == '/' || strstr(rel, "..")) return;   /* only inside the made-up root */
    snprintf(full, sizeof full, "%s/%s", r, rel);
    for (sl = full + strlen(r) + 1; (sl = strchr(sl, '/')); sl++) { *sl = 0; inside++; mkdir(full, 0755); inside--; *sl = '/'; }
    if (eq) { char t[300]; snprintf(t, sizeof t, "%s\n", eq); spit_create(full, t); }
    else spit_create(full, "");
    logline(full, "create", 6, "foreign ok");
}

/* IR-8: ask chain D's write hook, telling it which file fd is; -2 = not D's (and never for what must stay FORBIDDEN) */
static ssize_t d_write(int fd, const void *buf, size_t n)
{
    char tp[512] = "";
    int k, kind = 0;
    pthread_mutex_lock(&lk);
    if ((k = find_tracked(fd)) >= 0) { kind = tracked[k].kind; snprintf(tp, sizeof tp, "%s", tracked[k].path); }
    pthread_mutex_unlock(&lk);
    if (kind == 6 || kind == 7) return -2;
    if (kind == 5 && (n != 4 || cs_never_hit(CS_MB_RSMU, le32((const unsigned char *)buf)))) return -2;
    { ssize_t dr = fake_hw_d_write(fd, kind ? tp : NULL, kind, buf, n); if (kind == 5 && dr != -2) { pthread_mutex_lock(&lk); pend_args = 0; pthread_mutex_unlock(&lk); } return dr; }   /* (D Task 11, named test-fake exception) a command D's hook ran ends the pending smu_args too: no false INTERLEAVED */
}

ssize_t write(int fd, const void *buf, size_t n)
{
    int k, rc;
    char path[512];
    init();
    if (inside) return r_write(fd, buf, n);
    { ssize_t hr; if (fhc_write(fd, buf, n, &hr)) return hr; }   /* 4.0 chain C: made-up SMN (tests/fake_hw_c.c) */
    if (fake_hw_d_write) { ssize_t dw = d_write(fd, buf, n); if (dw != -2) return dw; }   /* IR-8: chain D's write hook (d_write) */
    pthread_mutex_lock(&lk);
    k = find_tracked(fd);
    if (k < 0) { pthread_mutex_unlock(&lk); return r_write(fd, buf, n); }
    snprintf(path, sizeof path, "%s", tracked[k].path);
    if (tracked[k].kind >= 4) {   /* 3.2: the made-up ryzen_smu driver (not counted as a card write) */
        int kind = tracked[k].kind;
        ssize_t r = smu_write(path, kind, (const unsigned char *)buf, n);
        const char *pz = fault_arg("smu-args-pause-ms:");
        pthread_mutex_unlock(&lk);
        if (kind == 5 && r == 4 && n == 4 && le32((const unsigned char *)buf) == 0x06) {   /* (4.0 Task 8 fix round 2, N3) a slow SET:
                                                                                            smu-set-pause-ms:N holds each 0x06 for N ms */
            const char *ps = fault_arg("smu-set-pause-ms:");
            if (ps && atoi(ps) > 0) { struct timespec ts = { atoi(ps) / 1000, (long)(atoi(ps) % 1000) * 1000000L }; nanosleep(&ts, NULL); }
        }
        if (kind == 4 && r == 24 && pz && atoi(pz) > 0) {   /* fix round 1 (I-4): hold the command open, OUTSIDE lk, so another
                                                                thread's command lands in the window unless the caller serialises */
            struct timespec ts = { atoi(pz) / 1000, (long)(atoi(pz) % 1000) * 1000000L };
            nanosleep(&ts, NULL);
        }
        return r;
    }
    {
        const char *d = getenv("FAKE_SYSFS_DELAY_MS");
        if (d && atoi(d) > 0) { struct timespec ts = { atoi(d) / 1000, (long)(atoi(d) % 1000) * 1000000L }; nanosleep(&ts, NULL); }
    }
    if (!writes_done) foreign(path, tracked[k].kind, 0);
    {   /* reject-write-N (3.0 phase 10 triple check): the service's N-th write (from 1) fails with EINVAL, nothing changed (the
           fault may be named more than once: reject-write-2,reject-write-4) */
        const char *f = getenv("FAKE_SYSFS_FAULT"), *rw = f ? strstr(f, "reject-write-") : NULL;
        int hit = 0;
        for (; rw && !hit; rw = strstr(rw + 13, "reject-write-")) if (writes_done + 1 == atoi(rw + 13)) hit = 1;
        if (hit) rc = EINVAL;
        else rc = tracked[k].kind == 1 ? od_write(path, buf, n) : tracked[k].kind == 3 ? fan_write_file(path, buf, n) : cap_write(path, buf, n);
    }
    logline(path, buf, n, rc ? strerror(rc) : "ok");
    writes_done++;
    foreign(path, tracked[k].kind, writes_done);
    foreign_create(writes_done);
    {   /* suspend-after-N: the card goes to sleep after N writes */
        static int count;
        const char *f = getenv("FAKE_SYSFS_FAULT"), *at = f ? strstr(f, "suspend-after-") : NULL;
        const char *ch = f ? strstr(f, "change-id-after-") : NULL;
        count++;
        if ((at && count == atoi(at + 14)) || (ch && count == atoi(ch + 16))) {
            char dev[600], rs[700];
            snprintf(dev, sizeof dev, "%s", path);
            if (tracked[k].kind == 2 || tracked[k].kind == 3) { int up; for (up = 0; up < 3; up++) { char *sl = strrchr(dev, '/'); if (sl) *sl = 0; } }
            else { char *sl = strrchr(dev, '/'); if (sl) *sl = 0; }
            if (at && count == atoi(at + 14)) { snprintf(rs, sizeof rs, "%s/power/runtime_status", dev); spit(rs, "suspended\n"); }
            else { snprintf(rs, sizeof rs, "%s/device", dev); spit(rs, "0x7551\n"); }   /* another card at the same place */
        }
    }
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
