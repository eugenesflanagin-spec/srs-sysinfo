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
 *    ryzen_smu_drv/fake_lim, one line per limit "ppt 88"; the log line is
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
 * Everything here talks to the files with raw system calls: the preloaded library must not see this file's own I/O.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_smu.h"
#include "cpu_smu_msgs.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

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
static int n_cmds, n_lims;
static void counts(void)
{
    const char *f = getenv("FAKE_SYSFS_FAULT");
    if (strncmp(seen, f ? f : "", sizeof seen - 1) || (f && strlen(f) >= sizeof seen)) {
        snprintf(seen, sizeof seen, "%s", f ? f : "");
        n_cmds = n_lims = 0;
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
}

static int ends_with(const char *s, const char *t) { size_t a = strlen(s), b = strlen(t); return a >= b && !strcmp(s + a - b, t); }

static int is_pwm_file(const char *path)
{
    const char *b = strrchr(path, '/');
    return strstr(path, "/hwmon") && b && !strncmp(b + 1, "pwm", 3);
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
    (void)fd;
    if (path && is_pwm_file(path)) {
        logline(path, "(write)", "FORBIDDEN - SRS never writes a hwmon fan (pwm) file");
        errno = EACCES;
        return -1;
    }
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
