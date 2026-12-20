/* busy.c - another program was busy during a benchmark or check (SRS 4.3). See busy.h. Read only (/proc, as the user).
 *
 * How a run is measured:
 *  - busy_begin: ONE scan of every /proc/<pid>/stat (the other programs' ticks; SRS's own programs found once, here), one
 *    /proc/stat read (the baseline and the CPU count: its cpuN lines), /proc/uptime (the run's start, in ticks since boot)
 *    and this process's family (below).
 *  - CPU runs: a sampler thread reads /proc/stat at most once per BUSY_SAMPLE_MS. With it, and never a new scan of /proc,
 *    it reads only per-process files it already knows: this process's family - /proc/self/stat (utime + stime, and
 *    cutime + cstime: the children it has reaped) and every live descendant found through the task/<tid>/children
 *    listings (each a per-process file; up to BUSY_FAM_MAX processes) - and the SRS programs found at the start. A child
 *    started during the run is in a children listing while it lives and in its parent's cutime once reaped, so the
 *    family's sum only grows and a reaped child is never counted twice. Each reading is the others' share of all CPUs:
 *    busy time minus the family's ticks minus SRS's other programs' ticks - the CPU checks' method (cpk_other_share,
 *    spec 8 "same method and threshold"), so kernel time (kernel threads, interrupts) IS part of a CPU run's total, as
 *    in the CPU checks. total_pct = the highest rolling median of 5 readings (busy_median5), so one short spike never
 *    warns. busy_end adds one closing reading when the run had no sample yet or the last is older than half an interval.
 *  - IO runs (storage, net, GPU): no thread; total_pct = the other programs' one-core % added up / the CPU count (the
 *    one /proc/stat read at the start only gives the CPU count).
 *  - busy_end: ONE scan again; busy_top names the busiest other program (top-style, per process) and its one-core %.
 *  Naming (busy_scan, prog, prog_core_pct): kernel threads (PF_KTHREAD, ppid 2, pid 2), this process and its descendants,
 *  and SRS's own programs (srs-gui, sysreport-search, srs-burnerd, srs-root, srs-memtest*) are never "another program".
 *
 * Test hook (SRS_TESTING=1 and an absolute SRS_TEST_BUSY_PROC=<dir>): <dir> replaces /proc and the real /proc is never read.
 *  - SRS_TESTING=1 WITHOUT a usable hook (unset, empty or not absolute): nothing is read at all, real or made up (4.3 Task 17
 *    fix round 1: a test never depends on, or reads, the real /proc). busy_begin starts a run that samples nothing and
 *    busy_end gives a "not measured" result (valid 0: no warning line, the history writes "-"); busy_win_begin gives no
 *    window (NULL). Without SRS_TESTING=1 the hook is ignored and /proc is read.
 *  - If <dir>/begin and <dir>/end both exist, everything busy_begin reads (the start scan, the first /proc/stat, uptime,
 *    the family) comes from <dir>/begin, and everything later (the sampler's and the closing /proc/stat reads, the
 *    family, the SRS pids, the end scan) from <dir>/end. Otherwise <dir> is used for both.
 *  - <dir>/wall_s (a decimal, seconds), when present and > 0, is the run's length used for the one-core % instead of the
 *    real clock, so a made-up 10 s run gives the same figures however long the real run took.
 *  - This process is <root>/self/stat's pid (no self/stat = getpid(), no family ticks); its children are listed in
 *    <root>/self/task/<tid>/children, theirs in <root>/<pid>/task/<tid>/children. The CPU count is the cpuN lines of
 *    <root>/stat. Ticks are sysconf(_SC_CLK_TCK) a second (100 on Linux).
 *  - A sampler reading whose stat total did not move (the end tree read again) is dropped, so with begin/ and end/ a CPU
 *    run has exactly one reading: end/stat against begin/stat.
 *
 * A window of one's own (busy_win_begin / busy_win_end, the CPU checks: 4.3 Task 17; declared in cpu_checks.h, which this file
 * includes for the check, not in busy.h):
 * ONE scan at its start and ONE at its end, nothing in between (no sampler, no /proc/stat reading after the start, which
 * reads <root>/stat once for the CPU count). It names the busiest other program and its one-core % (busy_top) over the
 * window, with the same roots, test hook (begin/ + end/, wall_s), run start (uptime), self pid (<root>/self/stat) and CPU
 * count as busy_begin's run, but touches none of that run's state: a CPU check and a benchmark never end each other's
 * measurement. Its result's total_pct is 0 (the caller has its own total); warn is 2 when one program kept at least
 * BUSY_CORE_WARN_PCT of a core, else 0. A window under BUSY_WIN_MIN_S (a check stopped at once) is not valid: over a few
 * hundredths of a second one tick (1/100 s) would read as a busy core.
 *
 * busy_test_stat_reads / busy_test_scans count the /proc/stat reads and the /proc scans, busy_test_age_ms is added to
 * the clock busy_last compares with, busy_test_family / busy_test_root expose the family's ticks and the chosen root
 * (tests/busy_unit.c only; not in busy.h).
 *
 * 4.3 Task 36: the run conditions (runcond.h). busy_begin also keeps a copy of them (rc_capture(NULL)), at the run's start and
 * before bench_cmp_run's bcmp_save, which writes that copy into the rows file; busy_cond_begin (declared in bench.h, called by
 * every engine right after busy_begin) captures them again with the tested drive for a storage run, and prints the
 * "results are lower" warning on stderr for a command-line run (srs_out with gui 0; the window passes NULL). busy_cond_now
 * reads them once more at the end (bench_save_render: "changed during the run"). Under SRS_TESTING=1 they are read only
 * from a made-up tree (SRS_TEST_SYSFS_ROOT, runcond.c's own rule): without one nothing is captured or read, so a test
 * never sees this PC's settings (the conditions are then "not known": no line, "-" in the history).
 *
 * Link-clean: calls no bench.c, so_* or plat_* function (it is linked into tests through T43LIB); runcond.c is in T43LIB.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "busy.h"
#include "bench.h"        /* 4.3 Task 36: declares busy_cond_begin / busy_cond_now (headers only: nothing of bench.c is called) */
#include "runcond.h"
#include "cpu_checks.h"   /* declares busy_win_begin / busy_win_end (the CPU checks' window; not busy.h), so the compiler checks
                            them against this file. Headers only: busy.c still calls nothing of cpu_checks.c (link-clean) */

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* test-only (tests/busy_unit.c): /proc/stat reads, /proc scans, and an age added to busy_last's clock */
extern int busy_test_stat_reads, busy_test_scans;
extern long long busy_test_age_ms;
unsigned long long busy_test_family(const char *root);
int busy_test_root(char *out, size_t n);
int busy_test_stat_reads, busy_test_scans;
long long busy_test_age_ms;

#define PF_KTHREAD_FLAG 0x00200000u
#define BUSY_OWN_MAX 64        /* SRS's other programs followed during a run */
#define BUSY_FAM_MAX 64        /* this process's live descendants followed in each reading */
#define BUSY_KEEP_MS 60000     /* busy_last: a result older than this is never used */
#define BUSY_WIN_MIN_S 1.0     /* busy_win: a shorter window is no result (one tick = 1 % of a core over a second) */

typedef struct {
    busy_proc p;
    unsigned long long cticks;   /* cutime + cstime: the children it has reaped */
    int ppid, mark, desc;        /* mark: 0 not known yet, 1 own, 2 other, 3 kthread; desc: this process or a descendant */
    unsigned flags;
} ent;
typedef struct { int pid; unsigned long long start, ticks; } own_proc;

static struct {
    pthread_mutex_t api, mu;   /* api: one busy_* call at a time; mu: the sampler's stop flag and wake-up */
    pthread_cond_t cv;
    int active, kind, stop, have_thread, hooked, ncpu, self_pid, mono;   /* mono: the timed wait is on CLOCK_MONOTONIC */
    int off;                   /* SRS_TESTING=1 without a usable hook: this run reads nothing (see the top of this file) */
    pthread_t th;
    char root_b[512], root_e[512];
    double hook_wall;          /* the hook's wall_s, 0 = the real clock */
    long hz;
    unsigned long long run_start;
    long long t0_ms, last_read_ms;
    busy_proc *a; int na;      /* the other programs at the start */
    own_proc own[BUSY_OWN_MAX]; int nown;
    unsigned long long busy0, tot0, fam0; int have0;    /* the last reading: /proc/stat, the family's ticks */
    double last5[5], peak; int nread, nsamp;             /* the readings: the last 5, their running peak median; reads */
    busy_result last;
    char cond_dev[32];         /* 4.3 Task 36: the drive busy_cond_begin captured the run conditions with ("" = none) */
} g = { .api = PTHREAD_MUTEX_INITIALIZER, .mu = PTHREAD_MUTEX_INITIALIZER };

static pthread_once_t g_once = PTHREAD_ONCE_INIT;

/* the sampler's timed waits run on CLOCK_MONOTONIC (a clock change never wakes it early). If that clock can't be set,
 * no sampler runs: a CPU run then has the one closing reading over the whole run */
static void init_cv(void)
{
    pthread_condattr_t at;
    g.mono = !pthread_condattr_init(&at) && !pthread_condattr_setclock(&at, CLOCK_MONOTONIC) && !pthread_cond_init(&g.cv, &at);
    pthread_condattr_destroy(&at);
    if (!g.mono) pthread_cond_init(&g.cv, NULL);
}

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ---------------------------------------------------------------- reading /proc */

static int read_file(const char *path, char *buf, size_t n)   /* the first n - 1 bytes; 0 = read */
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t r;
    if (fd < 0) return -1;
    r = read(fd, buf, n - 1);
    close(fd);
    if (r <= 0) return -1;
    buf[r] = 0;
    return 0;
}

static int read_line(const char *path, char *buf, size_t n)   /* the first line; 0 = read */
{
    char *nl;
    if (read_file(path, buf, n)) return -1;
    if ((nl = strchr(buf, '\n'))) *nl = 0;
    return 0;
}

/* the length (1 to 4) of the complete, well-formed UTF-8 sequence at s, n bytes left; 0 = none there: a continuation byte
   on its own, a sequence the name ends inside, a form that is not the shortest (C0, C1, E0 80-9F, F0 80-8F), a surrogate
   (ED A0-BF) or a value above U+10FFFF (F4 90 and up, F5 and up) */
static size_t utf8_seq(const unsigned char *s, size_t n)
{
    size_t need, i;
    if (s[0] < 0x80) return 1;
    if (s[0] >= 0xc2 && s[0] <= 0xdf) need = 2;
    else if (s[0] >= 0xe0 && s[0] <= 0xef) need = 3;
    else if (s[0] >= 0xf0 && s[0] <= 0xf4) need = 4;
    else return 0;
    if (n < need) return 0;
    for (i = 1; i < need; i++) if ((s[i] & 0xc0) != 0x80) return 0;
    if ((s[0] == 0xe0 && s[1] < 0xa0) || (s[0] == 0xed && s[1] > 0x9f) || (s[0] == 0xf0 && s[1] < 0x90) || (s[0] == 0xf4 && s[1] > 0x8f)) return 0;
    return need;
}

/* one <root>/<name>/stat ("1234" or "self"): pid, name (comm, up to the LAST ")": a name may hold spaces and ")"), ppid,
 * flags (field 9), utime + stime (14, 15: every thread of the process) and the start time (22, ticks since boot); 0 = read */
static int read_pid_stat(const char *root, const char *name, ent *e)
{
    char path[600], line[2048], *a, *z;
    unsigned long long ut, st, sv;
    long long cut, cst;
    unsigned flags;
    int pid, ppid;
    size_t n, i;
    snprintf(path, sizeof path, "%s/%s/stat", root, name);
    if (read_file(path, line, sizeof line)) return -1;   /* the whole line: a name may even hold a newline */
    if (sscanf(line, "%d", &pid) != 1 || !(a = strchr(line, '(')) || !(z = strrchr(line, ')')) || z < a) return -1;
    if (sscanf(z + 1, " %*c %d %*s %*s %*s %*s %u %*s %*s %*s %*s %llu %llu %lld %lld %*s %*s %*s %*s %llu",
               &ppid, &flags, &ut, &st, &cut, &cst, &sv) != 7) return -1;
    memset(e, 0, sizeof *e);
    n = (size_t)(z - a - 1);
    if (n >= sizeof e->p.comm) n = sizeof e->p.comm - 1;
    memcpy(e->p.comm, a + 1, n);
    for (i = 0; i < n; i++)   /* a name is any bytes a program chose: no control characters in SRS's lines */
        if ((unsigned char)e->p.comm[i] < 0x20 || e->p.comm[i] == 0x7f) e->p.comm[i] = '?';
    /* ... and valid UTF-8 always: the kernel keeps 15 bytes of a name, so one in Cyrillic, Greek or Japanese is often cut
       inside a character, and GTK shows no text that is not valid UTF-8 (the warning line and the CPU checks' result text
       would vanish from the window). Every byte that is not part of a complete, well-formed sequence becomes '?' */
    for (i = 0; i < n; ) {
        size_t l = utf8_seq((const unsigned char *)e->p.comm + i, n - i);
        if (l) i += l;
        else e->p.comm[i++] = '?';
    }
    e->p.pid = pid; e->p.start = sv; e->p.ticks = ut + st; e->ppid = ppid; e->flags = flags;
    e->cticks = (unsigned long long)(cut > 0 ? cut : 0) + (unsigned long long)(cst > 0 ? cst : 0);
    return 0;
}

static int srs_prog(const char *c)   /* SRS's own programs; the kernel keeps 15 characters of a name ("sysreport-searc") */
{
    return !strcmp(c, "srs-gui") || !strcmp(c, "srs-burnerd") || !strcmp(c, "srs-root") || !strcmp(c, "srs-root.sh") ||
           !strncmp(c, "sysreport-searc", 15) || !strncmp(c, "srs-memtest", 11);
}

static int cmp_pid(const void *x, const void *y)
{
    int a = ((const ent *)x)->p.pid, b = ((const ent *)y)->p.pid;
    return (a > b) - (a < b);
}

static ent *find_pid(ent *e, int n, int pid)
{
    ent k;
    k.p.pid = pid;
    return bsearch(&k, e, (size_t)n, sizeof *e, cmp_pid);
}

/* ONE scan of <root>: every process, sorted by pid (so busy_scan's list is too), each marked kthread (3), own (1: self, its
 * descendants (desc 1), an SRS program) or other (2). Returns the list (free it) and its length in *n; NULL = none */
static ent *scan_all(const char *root, int self_pid, int *n)
{
    DIR *dir;
    struct dirent *d;
    ent *e = NULL, *t;
    int ne = 0, cap = 0, i, k;
    *n = 0;
    if (!root) return NULL;
    __atomic_add_fetch(&busy_test_scans, 1, __ATOMIC_RELAXED);   /* a busy_win may scan while a benchmark's run does */
    if (!(dir = opendir(root))) return NULL;
    while ((d = readdir(dir))) {
        char *end;
        long pid = strtol(d->d_name, &end, 10);
        if (*end || pid <= 0 || d->d_name[0] < '0' || d->d_name[0] > '9') continue;
        if (ne == cap) {
            cap = cap ? cap * 2 : 512;
            if (!(t = realloc(e, (size_t)cap * sizeof *e))) break;
            e = t;
        }
        if (!read_pid_stat(root, d->d_name, &e[ne]) && e[ne].p.pid == (int)pid) ne++;   /* a process can end mid-scan */
    }
    closedir(dir);
    if (!ne) { free(e); return NULL; }
    qsort(e, (size_t)ne, sizeof *e, cmp_pid);
    for (i = 0; i < ne; i++) {
        ent *q = &e[i];
        if ((q->flags & PF_KTHREAD_FLAG) || q->ppid == 2 || q->p.pid == 2) { e[i].mark = 3; continue; }
        for (k = 0; k < 64 && q && q->p.pid != self_pid; k++)   /* is this process an ancestor (at most 64 levels up)? */
            q = q->ppid > 0 && q->ppid != q->p.pid ? find_pid(e, ne, q->ppid) : NULL;
        e[i].desc = q && q->p.pid == self_pid;
        e[i].mark = e[i].desc || srs_prog(e[i].p.comm) ? 1 : 2;
    }
    *n = ne;
    return e;
}

int busy_scan(const char *proc_root, int self_pid, busy_proc *out, int max)
{
    int ne, n = 0, i;
    ent *e;
    if (!proc_root || !out || max <= 0) return 0;
    e = scan_all(proc_root, self_pid, &ne);
    for (i = 0; i < ne && n < max; i++)
        if (e[i].mark == 2) out[n++] = e[i].p;
    free(e);
    return n;
}

/* <root>/stat: busy and total ticks of all CPUs (the "cpu " line), the cpuN count when ncpu is given; 0 = read */
static int read_stat(const char *root, unsigned long long *busy, unsigned long long *tot, int *ncpu)
{
    char path[600], line[512], *p;
    unsigned long long v[8] = { 0 };
    FILE *f;
    int i, n = 0;
    __atomic_add_fetch(&busy_test_stat_reads, 1, __ATOMIC_RELAXED);
    snprintf(path, sizeof path, "%s/stat", root);
    if (!(f = fopen(path, "re"))) return -1;
    if (!fgets(line, sizeof line, f) || strncmp(line, "cpu ", 4)) { fclose(f); return -1; }
    for (p = line + 4, i = 0; i < 8; i++) v[i] = strtoull(p, &p, 10);
    /* user nice system idle iowait irq softirq steal (guest time is already in user) */
    *busy = v[0] + v[1] + v[2] + v[5] + v[6] + v[7];
    *tot = *busy + v[3] + v[4];
    if (ncpu) {   /* the cpuN lines come next; stop at the first other line (intr is long) */
        while (fgets(line, sizeof line, f) && !strncmp(line, "cpu", 3) && line[3] >= '0' && line[3] <= '9') n++;
        *ncpu = n;
    }
    fclose(f);
    return 0;
}

/* add the children <root>/<who>/task/<tid>/children list (one small file per thread) to q, no pid twice; the new length */
static int add_children(const char *root, const char *who, int *q, int nq)
{
    char path[600], buf[2048], *p, *end;
    struct dirent *t;
    DIR *d;
    int j;
    snprintf(path, sizeof path, "%s/%s/task", root, who);
    if (!(d = opendir(path))) return nq;
    while (nq < BUSY_FAM_MAX && (t = readdir(d))) {
        if (t->d_name[0] < '0' || t->d_name[0] > '9') continue;
        snprintf(path, sizeof path, "%s/%s/task/%s/children", root, who, t->d_name);
        if (read_file(path, buf, sizeof buf)) continue;
        for (p = buf; nq < BUSY_FAM_MAX; p = end) {
            long v = strtol(p, &end, 10);
            if (end == p) break;
            for (j = 0; j < nq && q[j] != (int)v; j++) { }
            if (v > 0 && j == nq) q[nq++] = (int)v;
        }
    }
    closedir(d);
    return nq;
}

/* this process's family: its utime + stime + cutime + cstime and the same of every live descendant (at most BUSY_FAM_MAX),
 * found through the children listings - no /proc scan. A process that ends moves its ticks (and its reaped children's)
 * into its parent's cutime / cstime, so the sum only grows: a reaped child is never counted twice. *pid = self's pid */
static unsigned long long family_ticks(const char *root, int *pid)
{
    int q[BUSY_FAM_MAX], nq, i;
    unsigned long long sum;
    char name[16];
    ent e;
    if (read_pid_stat(root, "self", &e)) return 0;
    if (pid) *pid = e.p.pid;
    sum = e.p.ticks + e.cticks;
    nq = add_children(root, "self", q, 0);
    for (i = 0; i < nq; i++) {   /* the list grows while it is walked: children, then theirs */
        snprintf(name, sizeof name, "%d", q[i]);
        if (read_pid_stat(root, name, &e)) continue;   /* ended since the listing: its ticks are in its parent's cutime */
        sum += e.p.ticks + e.cticks;
        nq = add_children(root, name, q, nq);
    }
    return sum;
}

unsigned long long busy_test_family(const char *root)   /* test-only */
{
    return root ? family_ticks(root, NULL) : 0;
}

/* ticks SRS's other programs (found at the start; not this process's family) gained since the last call: each re-read
 * by pid, same start time only */
static unsigned long long own_gain(const char *root)
{
    unsigned long long sum = 0;
    char name[16];
    ent e;
    int i;
    for (i = 0; i < g.nown; i++) {
        snprintf(name, sizeof name, "%d", g.own[i].pid);
        if (read_pid_stat(root, name, &e) || e.p.start != g.own[i].start) continue;
        if (e.p.ticks > g.own[i].ticks) sum += e.p.ticks - g.own[i].ticks;
        g.own[i].ticks = e.p.ticks;
    }
    return sum;
}

/* ---------------------------------------------------------------- the pure parts */

double busy_median5(const double *v, int n)
{
    double s[5], peak = 0, sum = 0;
    int i, k, j;
    if (!v || n <= 0) return 0;
    if (n < 5) {
        for (i = 0; i < n; i++) sum += v[i];
        return sum / n;
    }
    for (i = 0; i + 5 <= n; i++) {   /* each window's median: sort its 5 readings (insertion sort) */
        for (k = 0; k < 5; k++) {
            double x = v[i + k];
            for (j = k; j > 0 && s[j - 1] > x; j--) s[j] = s[j - 1];
            s[j] = x;
        }
        if (!i || s[2] > peak) peak = s[2];
    }
    return peak;
}

double busy_top(const busy_proc *a, int na, const busy_proc *b, int nb, double wall_s, long hz, unsigned long long run_start,
                char *prog, size_t pn, double *sum_core_pct)
{
    double best = 0, sum = 0;
    int i, j;
    if (prog && pn) prog[0] = 0;
    if (sum_core_pct) *sum_core_pct = 0;
    if (!b || nb <= 0 || !(wall_s > 0) || hz <= 0) return 0;
    for (j = 0; j < nb; j++) {
        unsigned long long d = 0;
        double core;
        for (i = 0; a && i < na; i++)
            if (a[i].pid == b[j].pid && a[i].start == b[j].start) break;
        if (a && i < na) d = b[j].ticks > a[i].ticks ? b[j].ticks - a[i].ticks : 0;
        else if (b[j].start >= run_start) d = b[j].ticks;   /* started during the run: every tick it has is this run's */
        else continue;   /* older than the run but not seen at the start: its ticks are not known to be this run's */
        core = (double)d / (double)hz / wall_s * 100.0;
        sum += core;
        if (core > best) {
            best = core;
            if (prog && pn) snprintf(prog, pn, "%.15s", b[j].comm);
        }
    }
    if (sum_core_pct) *sum_core_pct = sum;
    return best;
}

/* ---------------------------------------------------------------- the sampler */

static void push(double pct)
{
    if (g.nread < 5) g.last5[g.nread] = pct;
    else { memmove(g.last5, g.last5 + 1, 4 * sizeof g.last5[0]); g.last5[4] = pct; }
    g.nread++;
    if (g.nread >= 5) {
        double m = busy_median5(g.last5, 5);
        if (g.nread == 5 || m > g.peak) g.peak = m;
    }
}

/* one reading: /proc/stat, this process's family and the SRS pids known from the start (the thread, or busy_end after the
 * join) */
static void sample(const char *root)
{
    unsigned long long b, t, f, o;
    g.last_read_ms = now_ms();
    g.nsamp++;
    if (read_stat(root, &b, &t, NULL)) return;
    if (g.have0 && t <= g.tot0) return;   /* the total did not move (a test tree read again): no reading, same baselines */
    f = family_ticks(root, NULL);
    o = own_gain(root);
    if (g.have0) {   /* a family member that left (re-parented away) makes the family shrink: that counts as 0, not less */
        double df = f >= g.fam0 ? (double)(f - g.fam0) : 0, db = b >= g.busy0 ? (double)(b - g.busy0) : 0;
        double pct = (db - df - (double)o) / (double)(t - g.tot0) * 100.0;
        push(pct > 0 ? pct : 0);
    }
    g.busy0 = b; g.tot0 = t; g.fam0 = f; g.have0 = 1;
}

static void *sampler(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&g.mu);
    while (!g.stop) {
        long long due = g.last_read_ms + BUSY_SAMPLE_MS;   /* at most one reading per BUSY_SAMPLE_MS, even after a late one */
        struct timespec dl = { (time_t)(due / 1000), (long)(due % 1000) * 1000000L };
        int rc;
        do rc = pthread_cond_timedwait(&g.cv, &g.mu, &dl); while (!g.stop && !rc);   /* woken early: wait on (any error: read) */
        if (g.stop) break;
        pthread_mutex_unlock(&g.mu);
        sample(g.root_e);
        pthread_mutex_lock(&g.mu);
    }
    pthread_mutex_unlock(&g.mu);
    return NULL;
}

/* the roots a run reads: /proc for both, or the test hook's trees (see the top of this file); *wall = the hook's wall_s (0 = the
 * real clock). 0 = /proc, 1 = the hook is on, HOOK_OFF = SRS_TESTING=1 without a usable hook: read nothing (both roots "").
 * Writes only its arguments (busy_begin's run and a busy_win each keep their own) */
#define HOOK_OFF 2
static int hook_roots(char *rb, char *re, size_t n, double *wall)
{
    const char *h = getenv("SRS_TEST_BUSY_PROC"), *t = getenv("SRS_TESTING");
    char b[600], e[600], w[64];
    struct stat sb, se;
    *wall = 0;
    snprintf(rb, n, "/proc");
    snprintf(re, n, "/proc");
    if (!t || strcmp(t, "1")) return 0;
    if (!h || h[0] != '/' || !h[1] || strlen(h) >= 400) { rb[0] = re[0] = 0; return HOOK_OFF; }
    snprintf(b, sizeof b, "%s/begin", h);
    snprintf(e, sizeof e, "%s/end", h);
    if (!stat(b, &sb) && S_ISDIR(sb.st_mode) && !stat(e, &se) && S_ISDIR(se.st_mode)) {
        snprintf(rb, n, "%s", b);
        snprintf(re, n, "%s", e);
    } else {
        snprintf(rb, n, "%s", h);
        snprintf(re, n, "%s", h);
    }
    snprintf(b, sizeof b, "%s/wall_s", h);
    if (!read_line(b, w, sizeof w)) {
        char *z;
        double v = strtod(w, &z);
        if (z != w && v > 0 && v < 1e7) *wall = v;
    }
    return 1;
}

static void roots(void)   /* busy_begin's run: /proc, or the test hook's trees */
{
    int rc = hook_roots(g.root_b, g.root_e, sizeof g.root_b, &g.hook_wall);
    g.hooked = rc == 1;
    g.off = rc == HOOK_OFF;
}

/* a run's start in ticks since boot: <root>/uptime, else (no hook) CLOCK_BOOTTIME; not known = ~0 (a process seen only at
 * the end then counts 0). Read it before the start scan: a process the scan misses is newer, so it still counts */
static unsigned long long run_start_ticks(const char *root, int hooked, long hz)
{
    struct timespec up;
    char line[600];
    snprintf(line, sizeof line, "%s/uptime", root);
    if (!read_line(line, line, sizeof line)) return (unsigned long long)(strtod(line, NULL) * (double)hz);
    if (!hooked && !clock_gettime(CLOCK_BOOTTIME, &up))
        return (unsigned long long)up.tv_sec * (unsigned long long)hz + (unsigned long long)up.tv_nsec / (1000000000ULL / (unsigned long long)hz);
    return ~0ULL;
}

/* the end of the active run (under g.api): stop the sampler, the closing reading, the end scan, the result into g.last */
static void end_locked(void)
{
    busy_result r;
    busy_proc *bp = NULL;
    ent *e;
    long long t1;
    double wall, sum = 0;
    int ne, nb = 0, i;
    if (!g.active) return;
    if (g.off) {   /* a test without the hook: nothing was read, nothing is measured */
        memset(&g.last, 0, sizeof g.last);
        g.last.ended_ms = now_ms();
        g.active = 0;
        return;
    }
    if (g.have_thread) {
        pthread_mutex_lock(&g.mu);
        g.stop = 1;
        pthread_cond_signal(&g.cv);
        pthread_mutex_unlock(&g.mu);
        pthread_join(g.th, NULL);
        g.have_thread = 0;
    }
    t1 = now_ms();
    /* the closing reading: when the run had no sample yet (shorter than one interval), or the last is older than half one -
     * so it can come less than BUSY_SAMPLE_MS after the sampler's last read (never less than half of it) */
    if (g.kind == BUSY_CPU_RUN && (!g.nsamp || t1 - g.last_read_ms >= BUSY_SAMPLE_MS / 2)) sample(g.root_e);
    e = scan_all(g.root_e, g.self_pid, &ne);
    if (ne && (bp = malloc((size_t)ne * sizeof *bp)))
        for (i = 0; i < ne; i++) if (e[i].mark == 2) bp[nb++] = e[i].p;
    free(e);
    memset(&r, 0, sizeof r);
    wall = g.hooked && g.hook_wall > 0 ? g.hook_wall : (double)(t1 - g.t0_ms) / 1000.0;
    r.prog_core_pct = busy_top(g.a, g.na, bp, nb, wall, g.hz, g.run_start, r.prog, sizeof r.prog, &sum);
    if (g.ncpu > 0 && wall > 0) {
        r.valid = 1;
        if (g.kind == BUSY_CPU_RUN) r.total_pct = g.nread >= 5 ? g.peak : busy_median5(g.last5, g.nread);
        else r.total_pct = sum / g.ncpu;
        r.prog_total_pct = r.prog_core_pct / g.ncpu;
        r.warn = r.total_pct >= BUSY_TOTAL_WARN_PCT ? 1 : r.prog_core_pct >= BUSY_CORE_WARN_PCT ? 2 : 0;
    }
    r.ended_ms = t1;
    g.last = r;
    free(bp);
    free(g.a);
    g.a = NULL; g.na = 0;
    g.active = 0;
}

/* 4.3 Task 36: may the run conditions be read? Always outside tests; under SRS_TESTING=1 only from a made-up tree - runcond.c's
   own rule for SRS_TEST_SYSFS_ROOT (absolute, under 200 characters, not "/" itself), since without one rc_read reads this PC */
static int cond_ok(void)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    if (!t || strcmp(t, "1")) return 1;
    if (!r || r[0] != '/' || !r[1] || strlen(r) >= 200) return 0;
    return !(realpath(r, rp) && !strcmp(rp, "/"));
}

void busy_begin(int kind)
{
    ent *e;
    sigset_t all, old;
    int ne, i, pid;
    pthread_once(&g_once, init_cv);
    /* 4.3 Task 36: the run conditions at the start (bcmp_save writes this copy; busy_cond_begin adds the drive) - before the
       lock and the start scan, so their reading is not part of the run's window */
    if (cond_ok()) rc_capture(NULL);
    pthread_mutex_lock(&g.api);
    end_locked();   /* a run that was never ended (an engine returned early) ends here */
    g.cond_dev[0] = 0;
    roots();
    g.kind = kind == BUSY_IO_RUN ? BUSY_IO_RUN : BUSY_CPU_RUN;
    g.hz = sysconf(_SC_CLK_TCK);
    if (g.hz <= 0) g.hz = 100;
    g.nread = g.nsamp = 0; g.peak = 0; g.have0 = 0; g.nown = 0; g.ncpu = 0; g.stop = 0;
    if (g.off) {   /* a test without the hook: a run that reads nothing (busy_end: not measured) */
        g.t0_ms = g.last_read_ms = now_ms();
        g.active = 1;
        pthread_mutex_unlock(&g.api);
        return;
    }
    g.run_start = run_start_ticks(g.root_b, g.hooked, g.hz);   /* before the scan */
    pid = (int)getpid();
    g.fam0 = family_ticks(g.root_b, &pid);
    g.self_pid = pid;
    e = scan_all(g.root_b, g.self_pid, &ne);
    g.a = ne ? malloc((size_t)ne * sizeof *g.a) : NULL;
    for (i = g.na = 0; i < ne; i++) {
        if (e[i].mark == 2 && g.a) g.a[g.na++] = e[i].p;
        else if (e[i].mark == 1 && !e[i].desc && g.nown < BUSY_OWN_MAX) {   /* the family is read on its own */
            g.own[g.nown].pid = e[i].p.pid; g.own[g.nown].start = e[i].p.start; g.own[g.nown].ticks = e[i].p.ticks;
            g.nown++;
        }
    }
    free(e);
    if (!read_stat(g.root_b, &g.busy0, &g.tot0, &g.ncpu)) g.have0 = 1;
    if (!g.ncpu && !g.hooked) { long c = sysconf(_SC_NPROCESSORS_ONLN); g.ncpu = c > 0 ? (int)c : 0; }
    g.t0_ms = g.last_read_ms = now_ms();
    g.active = 1;
    if (g.kind == BUSY_CPU_RUN && g.mono) {   /* the sampler blocks every signal: a benchmark's signals stay with it */
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &old);
        g.have_thread = !pthread_create(&g.th, NULL, sampler, NULL);
        pthread_sigmask(SIG_SETMASK, &old, NULL);
    }
    pthread_mutex_unlock(&g.api);
}

/* ---------------------------------------------------------------- a window of one's own (see the top of this file) */

struct busy_win {
    char root_b[512], root_e[512];
    double hook_wall;
    int hooked, self_pid, ncpu;
    long hz;
    unsigned long long run_start;
    long long t0_ms;
    busy_proc *a; int na;      /* the other programs at the start */
};

busy_win *busy_win_begin(void)
{
    busy_win *w = calloc(1, sizeof *w);
    unsigned long long b, t;
    ent *e, s;
    int ne, i, rc;
    if (!w) return NULL;
    if ((rc = hook_roots(w->root_b, w->root_e, sizeof w->root_b, &w->hook_wall)) == HOOK_OFF) { free(w); return NULL; }   /* a test without the hook */
    w->hooked = rc;
    w->hz = sysconf(_SC_CLK_TCK);
    if (w->hz <= 0) w->hz = 100;
    w->run_start = run_start_ticks(w->root_b, w->hooked, w->hz);   /* before the scan */
    w->self_pid = read_pid_stat(w->root_b, "self", &s) ? (int)getpid() : s.p.pid;
    w->t0_ms = now_ms();   /* before the start scan, as t1 is before the end scan: the same offset at both ends */
    e = scan_all(w->root_b, w->self_pid, &ne);
    w->a = ne ? malloc((size_t)ne * sizeof *w->a) : NULL;
    for (i = 0; i < ne && w->a; i++)
        if (e[i].mark == 2) w->a[w->na++] = e[i].p;
    free(e);
    if (read_stat(w->root_b, &b, &t, &w->ncpu)) w->ncpu = 0;
    if (!w->ncpu && !w->hooked) { long c = sysconf(_SC_NPROCESSORS_ONLN); w->ncpu = c > 0 ? (int)c : 0; }
    return w;
}

int busy_win_end(busy_win *w, busy_result *r)
{
    busy_result z;
    busy_proc *bp = NULL;
    long long t1 = now_ms();
    double wall;
    ent *e;
    int ne, nb = 0, i;
    if (!r) r = &z;
    memset(r, 0, sizeof *r);
    r->ended_ms = t1;
    if (!w) return 0;
    e = scan_all(w->root_e, w->self_pid, &ne);
    if (ne && (bp = malloc((size_t)ne * sizeof *bp)))
        for (i = 0; i < ne; i++) if (e[i].mark == 2) bp[nb++] = e[i].p;
    free(e);
    wall = w->hooked && w->hook_wall > 0 ? w->hook_wall : (double)(t1 - w->t0_ms) / 1000.0;
    r->prog_core_pct = busy_top(w->a, w->na, bp, nb, wall, w->hz, w->run_start, r->prog, sizeof r->prog, NULL);
    if (w->ncpu > 0 && wall >= BUSY_WIN_MIN_S) {   /* shorter (a check stopped at once): a tick or two would read as a busy core */
        r->valid = 1;
        r->prog_total_pct = r->prog_core_pct / w->ncpu;
        r->warn = r->prog_core_pct >= BUSY_CORE_WARN_PCT ? 2 : 0;
    }
    free(bp);
    free(w->a);
    free(w);
    return r->valid;
}

/* 4.3 Task 36 fix round 1 (declared in cpu_checks.h): a CPU check that saves rows (Efficiency) takes its own run conditions at
   its start - it has no busy_begin, and without this bcmp_save would take a benchmark's copy (rc_last keeps one for 6 h) */
void busy_cond_capture(void)
{
    if (cond_ok()) rc_capture(NULL);
}

/* 4.3 Task 36 (declared in bench.h): right after busy_begin. blockdev = the tested drive's /sys/block name for a storage run
   (its I/O scheduler is then part of the conditions), NULL otherwise. o = the run's output: a command-line one (gui 0) gets
   the "results are lower" warning on stderr now, as the run starts; the window (NULL, or gui 1) shows it in the result */
void busy_cond_begin(srs_out *o, const char *blockdev)
{
    rc_info c;
    char w[300];
    if (blockdev && *blockdev && cond_ok()) {
        rc_capture(blockdev);
        pthread_mutex_lock(&g.api);
        snprintf(g.cond_dev, sizeof g.cond_dev, "%s", blockdev);
        pthread_mutex_unlock(&g.api);
    }
    if (o && !o->gui && rc_last(&c) && rc_warning(&c, w, sizeof w)) {
        fprintf(stderr, "Warning: %s\n", w);
        fflush(stderr);
    }
}

/* 4.3 Task 36 (declared in bench.h): the run conditions now, with the drive busy_cond_begin was given; 0 = not read (under
   SRS_TESTING=1 without a made-up tree, or nothing known) */
int busy_cond_now(rc_info *now)
{
    char dev[sizeof g.cond_dev];
    if (!now || !cond_ok()) return 0;
    pthread_mutex_lock(&g.api);
    snprintf(dev, sizeof dev, "%s", g.cond_dev);
    pthread_mutex_unlock(&g.api);
    return rc_read(now, dev[0] ? dev : NULL) == 0;
}

int busy_test_root(char *out, size_t n)   /* test-only: the root busy_begin would read first; 0 /proc, 1 the hook, 2 nothing
                                             (SRS_TESTING=1 without a usable hook: out ""), -1 = a run is going on */
{
    int rc = -1;
    pthread_mutex_lock(&g.api);
    if (!g.active) {
        roots();
        if (out && n) snprintf(out, n, "%s", g.root_b);
        rc = g.off ? HOOK_OFF : g.hooked;
    }
    pthread_mutex_unlock(&g.api);
    return rc;
}

void busy_end(busy_result *r)
{
    pthread_mutex_lock(&g.api);
    end_locked();
    if (r) *r = g.last;
    pthread_mutex_unlock(&g.api);
}

int busy_last(busy_result *r)
{
    int ok;
    pthread_mutex_lock(&g.api);
    ok = g.last.valid && now_ms() + busy_test_age_ms - g.last.ended_ms <= BUSY_KEEP_MS;
    if (r) { if (ok) *r = g.last; else memset(r, 0, sizeof *r); }
    pthread_mutex_unlock(&g.api);
    return ok;
}

/* the line a result gives (no "Warning: " - the caller adds it). warn 1 keeps "another program is using N % CPU" first: the
 * CPU-checks page reads that number back */
int busy_warning(const busy_result *r, char *out, size_t n)
{
    if (!out || !n) return 0;
    out[0] = 0;
    if (!r || !r->valid) return 0;
    if (r->warn == 1 && r->prog[0] && r->prog_core_pct >= 0.5)
        snprintf(out, n, "another program is using %.0f %% CPU (%s %.0f %% of one core): results will be lower", r->total_pct,
                 r->prog, r->prog_core_pct);
    else if (r->warn == 1)
        snprintf(out, n, "another program is using %.0f %% CPU: results will be lower", r->total_pct);
    else if (r->warn == 2)
        snprintf(out, n, "another program was busy during this run: %s used %.0f %% of one core (%.0f %% of the whole CPU): "
                 "results will be lower", r->prog[0] ? r->prog : "a program", r->prog_core_pct, r->prog_total_pct);
    else return 0;
    return 1;
}
