/* tests/busy_unit.c - SRS 4.3: unit tests of the busy-PC sampler (busy.h) against the made-up /proc trees in
 * tests/busy_fixtures (see its README); the real /proc is never read. Build and run: make test-busy
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE          /* sched_getaffinity / CPU_ISSET (Task 31: which CPUs this runner may use) */
#include "../busy.h"
#include "../cpu_checks.h"   /* busy_win_begin / busy_win_end (Task 17) */
#include "../bench.h"        /* bench_mem_usual / bench_mem_low (Task 18); bench_cmp_* (Task 20) */
#include "../sec.h"          /* so_text_init (Task 20: the comparison table as text) */
#include "../x3d_cache.h"    /* X3D_RUN_ALL (Task 31: Run on) */

#include <limits.h>
#include <math.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* busy.c's test-only counters, clock offset and accessors (not in busy.h: nothing but this test uses them) */
extern int busy_test_stat_reads, busy_test_scans;
extern long long busy_test_age_ms;
unsigned long long busy_test_family(const char *root);
int busy_test_root(char *out, size_t n);

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 0.01)

static char g_fix[PATH_MAX];   /* the absolute path of tests/busy_fixtures */

static void fix(char *out, size_t n, const char *sub) { snprintf(out, n, "%s/%s", g_fix, sub); }

static void nap(double s)
{
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&ts, &ts)) { }
}

static void hook(const char *sub)   /* SRS_TEST_BUSY_PROC = tests/busy_fixtures/<sub> (absolute), or off */
{
    char p[PATH_MAX + 32];
    if (!sub) { unsetenv("SRS_TEST_BUSY_PROC"); return; }
    fix(p, sizeof p, sub);
    setenv("SRS_TEST_BUSY_PROC", p, 1);
}

static int has_pid(const busy_proc *p, int n, int pid)
{
    for (int i = 0; i < n; i++) if (p[i].pid == pid) return i + 1;
    return 0;
}

static void t_scan_excludes_kthreads_self_srs_children(void)
{
    char root[PATH_MAX + 32];
    busy_proc p[64];
    static const int want_a[] = { 1, 400, 700, 710, 711, 720, 730 }, want_b[] = { 1, 400, 700, 710, 711, 720, 740, 750 };
    static const int never[] = { 2, 15, 16, 88, 500, 501, 502, 503, 600, 601, 602, 603, 604 };   /* 15: a busy kworker */
    int n, i;
    fix(root, sizeof root, "proc-a");
    n = busy_scan(root, 500, p, 64);
    CHECK(n == 7, "proc-a: %d other programs, want 7", n);
    for (i = 0; i < 7; i++) CHECK(has_pid(p, n, want_a[i]), "proc-a: pid %d missing", want_a[i]);
    for (i = 0; i < (int)(sizeof never / sizeof *never); i++) CHECK(!has_pid(p, n, never[i]), "proc-a: pid %d must not count", never[i]);
    if ((i = has_pid(p, n, 710))) CHECK(!strcmp(p[i - 1].comm, "a) b (c"), "710's name \"%s\", want \"a) b (c\" (last ')')", p[i - 1].comm);
    if ((i = has_pid(p, n, 711))) CHECK(!strcmp(p[i - 1].comm, "x?y"), "711's name \"%s\", want \"x?y\" (a newline in a name)", p[i - 1].comm);
    if ((i = has_pid(p, n, 700))) {
        CHECK(!strcmp(p[i - 1].comm, "amiberry"), "700's name \"%s\"", p[i - 1].comm);
        CHECK(p[i - 1].ticks == 1000 && p[i - 1].start == 60000, "700: ticks %llu start %llu, want 1000 60000", p[i - 1].ticks, p[i - 1].start);
    }
    fix(root, sizeof root, "proc-b");
    n = busy_scan(root, 500, p, 64);
    CHECK(n == 8, "proc-b: %d other programs, want 8", n);
    for (i = 0; i < 8; i++) CHECK(has_pid(p, n, want_b[i]), "proc-b: pid %d missing", want_b[i]);
    for (i = 0; i < (int)(sizeof never / sizeof *never); i++) CHECK(!has_pid(p, n, never[i]), "proc-b: pid %d must not count", never[i]);
    /* a different self: 500 and its children are then ordinary programs (sysreport-searc stays SRS's own by name) */
    fix(root, sizeof root, "proc-a");
    n = busy_scan(root, 999999, p, 64);
    CHECK(has_pid(p, n, 501) && has_pid(p, n, 502) && !has_pid(p, n, 500), "self 999999: 501/502 count, 500 (by name) never");
    CHECK(busy_scan(root, 500, p, 3) == 3, "max 3 keeps 3");
    CHECK(busy_scan(root, 500, p, 0) == 0, "max 0");
    CHECK(busy_scan("/nonexistent-busy-root", 500, p, 64) == 0, "a missing root reads as none");
    CHECK(busy_scan(NULL, 500, p, 64) == 0, "NULL root");
}

/* this test's own strict UTF-8 check (not busy.c's): shortest forms only, no surrogates, nothing above U+10FFFF */
static int valid_utf8(const char *t)
{
    const unsigned char *s = (const unsigned char *)t;
    while (*s) {
        unsigned long cp;
        int need, i;
        if (*s < 0x80) { s++; continue; }
        if ((*s & 0xe0) == 0xc0) { need = 1; cp = *s & 0x1f; }
        else if ((*s & 0xf0) == 0xe0) { need = 2; cp = *s & 0x0f; }
        else if ((*s & 0xf8) == 0xf0) { need = 3; cp = *s & 0x07; }
        else return 0;
        for (i = 1; i <= need; i++) {
            if ((s[i] & 0xc0) != 0x80) return 0;   /* (the string's 0 ends here too) */
            cp = cp << 6 | (s[i] & 0x3f);
        }
        if (cp < (need == 1 ? 0x80ul : need == 2 ? 0x800ul : 0x10000ul) || cp > 0x10fffful || (cp >= 0xd800 && cp <= 0xdfff)) return 0;
        s += need + 1;
    }
    return 1;
}

/* a program's name is any bytes it chose, and the kernel keeps 15 of them: a name in Cyrillic, Greek or Japanese is often
   cut in the middle of a character. Such a name went into the "Warning: another program ..." line, the CPU checks' result
   text and the history as it was, and GTK shows no text that is not valid UTF-8 (the warning vanished from the window).
   Every name that comes out of a scan is valid UTF-8: a byte that is not part of a complete, well-formed sequence is '?' */
static void t_names_valid_utf8(void)
{
    static const struct { int pid; const char *raw, *want, *what; } c[] = {
        /* seven two-byte Cyrillic letters and the first byte of the eighth: 15 bytes, as the kernel cuts it */
        { 801, "\xd0\x98\xd0\xb3\xd1\x80\xd0\xb0\xd0\xbb\xd0\xb0\xd1\x83\xd0", "\xd0\x98\xd0\xb3\xd1\x80\xd0\xb0\xd0\xbb\xd0\xb0\xd1\x83?",
          "a 15-byte name cut inside a two-byte character" },
        { 802, "a\x80" "b", "a?b", "a lone continuation byte" },
        { 803, "\xc0\xaf" "x", "??x", "an over-long form (two bytes for '/')" },
        { 804, "\xe0\x80\xaf", "???", "an over-long form (three bytes)" },
        { 805, "caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80", "caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80", "valid 2-, 3- and 4-byte characters (15 bytes) stay as they are" },
        { 806, "thirteen-char\xe2\x82", "thirteen-char??", "a three-byte character cut after two bytes" },
        { 807, "\xed\xa0\x80", "???", "a surrogate" },
        { 808, "\xf4\x90\x80\x80", "????", "above U+10FFFF" },
        { 809, "\xff\xfe" "ok\xf8", "??ok?", "bytes that never start a character" },
        { 810, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e-wine\xe3", "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e-wine?", "Japanese + ASCII, cut after the first byte of a character" },
    };
    char root[PATH_MAX] = "", path[PATH_MAX + 64];
    const char *tmp = getenv("TMPDIR");
    busy_proc p[32];
    int n, i, k;
    snprintf(root, sizeof root, "%s/busy-utf8-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(root)) { CHECK(0, "mkdtemp %s", root); return; }
    for (i = 0; i < (int)(sizeof c / sizeof *c); i++) {
        FILE *f;
        snprintf(path, sizeof path, "%s/%d", root, c[i].pid);
        mkdir(path, 0700);
        snprintf(path, sizeof path, "%s/%d/stat", root, c[i].pid);
        if (!(f = fopen(path, "w"))) { CHECK(0, "cannot write %s", path); continue; }
        fprintf(f, "%d (%s) S 1 %d %d 0 -1 4194560 120 0 0 0 800 200 0 0 20 0 1 0 60000 10485760 250 18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 3 0 0 0 0 0\n",
                c[i].pid, c[i].raw, c[i].pid, c[i].pid);
        fclose(f);
    }
    n = busy_scan(root, 999999, p, 32);
    CHECK(n == (int)(sizeof c / sizeof *c), "made-up names: %d programs, want %d", n, (int)(sizeof c / sizeof *c));
    for (i = 0; i < (int)(sizeof c / sizeof *c); i++) {
        if (!(k = has_pid(p, n, c[i].pid))) { CHECK(0, "pid %d missing", c[i].pid); continue; }
        CHECK(valid_utf8(p[k - 1].comm), "%s: the name that comes out is not valid UTF-8", c[i].what);
        CHECK(!strcmp(p[k - 1].comm, c[i].want), "%s: \"%s\", want \"%s\"", c[i].what, p[k - 1].comm, c[i].want);
    }
    /* and so is the sentence a benchmark prints with it */
    {
        busy_result r;
        char w[300];
        memset(&r, 0, sizeof r);
        r.valid = 1; r.warn = 2; r.prog_core_pct = 58; r.prog_total_pct = 4;
        if ((k = has_pid(p, n, 801))) snprintf(r.prog, sizeof r.prog, "%s", p[k - 1].comm);
        CHECK(busy_warning(&r, w, sizeof w) == 1 && valid_utf8(w) && strstr(w, "\xd1\x83? used 58 %"), "the warning line with the cut name: \"%s\"", w);
    }
    for (i = 0; i < (int)(sizeof c / sizeof *c); i++) {
        snprintf(path, sizeof path, "%s/%d/stat", root, c[i].pid); unlink(path);
        snprintf(path, sizeof path, "%s/%d", root, c[i].pid); rmdir(path);
    }
    rmdir(root);
}

static void t_top_one_core(void)
{
    char ra[PATH_MAX + 32], rb[PATH_MAX + 32], prog[16];
    busy_proc a[64], b[64];
    double sum = -1, core;
    int na, nb;
    fix(ra, sizeof ra, "proc-a");
    fix(rb, sizeof rb, "proc-b");
    na = busy_scan(ra, 500, a, 64);
    nb = busy_scan(rb, 500, b, 64);
    core = busy_top(a, na, b, nb, 10.0, 100, 100000, prog, sizeof prog, &sum);
    CHECK(!strcmp(prog, "amiberry"), "busiest \"%s\", want amiberry (the kworker's 30 %% is never a program)", prog);
    CHECK(NEAR(core, 58), "amiberry %.3f %% of one core, want 58", core);
    CHECK(NEAR(core / 16, 3.625), "amiberry %.3f %% of 16 CPUs, want 3.6", core / 16);
    CHECK(NEAR(sum, 68), "all others %.3f %% of one core, want 68: amiberry 58 + late-start 10 (started at 100500, after "
          "the run's start 100000); missed-begin and gone-soon count 0", sum);
    busy_top(a, na, b, nb, 10.0, 100, 100600, prog, sizeof prog, &sum);
    CHECK(NEAR(sum, 58), "run start 100600 (after late-start): %.3f, want 58 (late-start was missed at the start: 0)", sum);
    core = busy_top(a, na, b, nb, 0, 100, 100000, prog, sizeof prog, &sum);
    CHECK(core == 0 && !prog[0] && sum == 0, "wall 0: core %.1f prog \"%s\" sum %.1f, want 0 \"\" 0", core, prog, sum);
}

static void t_top_started_midrun(void)
{
    busy_proc a[] = { { 10, 100, 500, "old" }, { 40, 100, 9000, "reused" }, { 50, 100, 700, "backwards" }, { 60, 100, 10, "gone" } };
    busy_proc b[] = { { 10, 100, 600, "old" },            /* +100 ticks: 10 % */
                      { 20, 2000, 300, "new" },           /* started in the run: all 300 ticks = 30 % */
                      { 30, 50, 5000, "missed" },         /* older than the run, not seen at the start: 0 */
                      { 40, 1500, 50, "reborn" },         /* pid 40 reused by a new process: 50 ticks = 5 % */
                      { 50, 100, 600, "backwards" } };    /* ticks went down: 0 */
    char prog[16];
    double sum = -1, core = busy_top(a, 4, b, 5, 10.0, 100, 1000, prog, sizeof prog, &sum);
    CHECK(!strcmp(prog, "new") && NEAR(core, 30), "busiest \"%s\" %.2f %%, want new 30", prog, core);
    CHECK(NEAR(sum, 45), "sum %.2f, want 45 (10 + 30 + 5)", sum);
    core = busy_top(a, 4, b, 1, 10.0, 100, 1000, prog, 4, NULL);
    CHECK(!strcmp(prog, "old") && NEAR(core, 10), "small prog buffer / NULL sum: \"%s\" %.2f", prog, core);
    core = busy_top(NULL, 0, NULL, 0, 10.0, 100, 1000, prog, sizeof prog, &sum);
    CHECK(core == 0 && !prog[0] && sum == 0, "nothing at all: 0");
}

static void t_family_ticks(void)   /* this process's family: self + its reaped children + live descendants */
{
    char r[PATH_MAX + 32];
    unsigned long long fa, fb, fc;
    fix(r, sizeof r, "proc-a"); fa = busy_test_family(r);
    fix(r, sizeof r, "proc-b"); fb = busy_test_family(r);
    fix(r, sizeof r, "proc-c"); fc = busy_test_family(r);
    CHECK(fa == 1130, "proc-a family %llu, want 1130 (self 1000, child 501 120, grandchild 502 10)", fa);
    CHECK(fb == 2320, "proc-b family %llu, want 2320 (+ self cutime/cstime 200: a child reaped during the run; + 503 150: "
          "a child started during the run, listed by thread 505)", fb);
    CHECK(fc == 2340, "proc-c family %llu, want 2340: 503 ended and was reaped (its 170 ticks moved to self's cutime/cstime); "
          "counted once, so only its last 20 ticks are new", fc);
    CHECK(busy_test_family("/nonexistent-busy-root") == 0, "no self/stat: 0");
}

static void t_median5_peak(void)
{
    const double spike[] = { 0, 0, 40, 0, 0 }, three[] = { 10, 20, 30 }, held[] = { 0, 50, 50, 50, 0, 0, 0 },
                 late[] = { 0, 0, 0, 0, 0, 0, 30, 30, 30 };
    CHECK(busy_median5(spike, 5) == 0, "0 0 40 0 0 -> %.1f, want 0 (one spike never warns)", busy_median5(spike, 5));
    CHECK(NEAR(busy_median5(three, 3), 20), "3 readings -> the mean 20, got %.2f", busy_median5(three, 3));
    CHECK(NEAR(busy_median5(held, 7), 50), "held 50 for 3 readings -> peak median 50, got %.2f", busy_median5(held, 7));
    CHECK(NEAR(busy_median5(late, 9), 30), "a busy end -> 30, got %.2f", busy_median5(late, 9));
    CHECK(busy_median5(spike, 0) == 0 && busy_median5(NULL, 5) == 0, "no readings -> 0");
}

static void t_warning_texts(void)
{
    busy_result r = { .valid = 1, .warn = 1, .total_pct = 12.3 };
    char out[300];
    CHECK(busy_warning(&r, out, sizeof out) == 1, "warn 1: no line");
    CHECK(!strcmp(out, "another program is using 12 % CPU: results will be lower"), "t_warning_text_total: \"%s\"", out);
    snprintf(r.prog, sizeof r.prog, "amiberry");
    r.prog_core_pct = 58; r.prog_total_pct = 3.625;
    CHECK(busy_warning(&r, out, sizeof out) == 1, "warn 1 named: no line");
    CHECK(!strcmp(out, "another program is using 12 % CPU (amiberry 58 % of one core): results will be lower"),
          "warn 1 named: \"%s\"", out);
    r.warn = 2; r.total_pct = 3.625;
    CHECK(busy_warning(&r, out, sizeof out) == 1, "warn 2: no line");
    CHECK(!strcmp(out, "another program was busy during this run: amiberry used 58 % of one core (4 % of the whole CPU): "
                       "results will be lower"), "t_warning_text_core: \"%s\"", out);
    r.warn = 0;
    CHECK(busy_warning(&r, out, sizeof out) == 0 && !out[0], "warn 0: no line");
    r.warn = 1; r.valid = 0;
    CHECK(busy_warning(&r, out, sizeof out) == 0 && !out[0], "not valid: no line");
    CHECK(busy_warning(NULL, out, sizeof out) == 0 && !out[0], "NULL result: no line");
}

static void t_end_before_any_begin(void)
{
    busy_result r;
    memset(&r, 0x5a, sizeof r);
    busy_end(&r);
    CHECK(!r.valid && !r.warn && !r.prog[0], "busy_end with no run: valid %d warn %d", r.valid, r.warn);
    CHECK(busy_last(&r) == 0, "busy_last with no run");
    busy_end(NULL);
}

static void t_hook_io_run(void)   /* R3: begin/ and end/ snapshots, wall_s: the same figures however long the run took */
{
    busy_result r, l;
    char out[300];
    hook("run");
    busy_test_stat_reads = busy_test_scans = 0;
    busy_begin(BUSY_IO_RUN);
    nap(0.6);
    busy_end(&r);
    CHECK(busy_test_scans == 2, "IO run: %d /proc scans, want 2 (start and end)", busy_test_scans);
    CHECK(busy_test_stat_reads == 1, "IO run: %d /proc/stat reads, want 1 (the CPU count; no sampler)", busy_test_stat_reads);
    CHECK(r.valid && r.warn == 2, "IO run: valid %d warn %d, want 1 2", r.valid, r.warn);
    CHECK(!strcmp(r.prog, "amiberry") && NEAR(r.prog_core_pct, 58) && NEAR(r.prog_total_pct, 3.625),
          "IO run: \"%s\" %.3f %% (%.3f %%)", r.prog, r.prog_core_pct, r.prog_total_pct);
    CHECK(NEAR(r.total_pct, 4.25), "IO run total %.3f, want 4.25 ((58 amiberry + 10 late-start) / 16; late-start counts only "
          "with run_start from begin/uptime)", r.total_pct);
    CHECK(busy_warning(&r, out, sizeof out) && !strcmp(out, "another program was busy during this run: amiberry used 58 % of one "
          "core (4 % of the whole CPU): results will be lower"), "IO run text \"%s\"", out);
    CHECK(busy_last(&l) == 1 && !memcmp(&l, &r, sizeof r), "busy_last right after the run");
    hook(NULL);
}

static void t_hook_cpu_run(void)
{
    busy_result r;
    for (int k = 0; k < 2; k++) {   /* k 0: the sampler's own reading; k 1: a run shorter than one sample (the closing read) */
        hook("run");
        busy_begin(BUSY_CPU_RUN);
        if (!k) nap(0.7);
        busy_end(&r);
        CHECK(r.valid && r.warn == 2 && !strcmp(r.prog, "amiberry") && NEAR(r.prog_core_pct, 58),
              "CPU run %d: valid %d warn %d \"%s\" %.2f", k, r.valid, r.warn, r.prog, r.prog_core_pct);
        /* stat: busy grew 2270 of 16000; minus the family 1190 (self 800, its reaped child 200, 501 40, 503 started in the
         * run 150) and srs-gui 100 = 980: amiberry 580 + late-start 100 + the kworker's 300 (kernel time counts in a CPU
         * run's total, as in the CPU checks) = 6.125 % (below 10: warn stays 2) */
        CHECK(NEAR(r.total_pct, 6.125), "CPU run %d: total %.3f, want 6.125", k, r.total_pct);
    }
    hook(NULL);
}

static void t_sampler_reads_per_second(void)
{
    busy_result r;
    hook("proc-a");   /* one tree for begin and end: nothing changes, only the reads are counted */
    busy_test_stat_reads = busy_test_scans = 0;
    busy_begin(BUSY_CPU_RUN);
    nap(2.0);
    busy_end(&r);
    CHECK(busy_test_stat_reads <= 5 && busy_test_stat_reads >= 3, "2 s CPU run: %d /proc/stat reads, want 3..5", busy_test_stat_reads);
    CHECK(busy_test_scans == 2, "2 s CPU run: %d /proc scans, want 2 (never a rescan during the run)", busy_test_scans);
    CHECK(r.valid && r.warn == 0 && r.total_pct == 0, "nothing changed: valid %d warn %d total %.2f", r.valid, r.warn, r.total_pct);
    hook(NULL);
}

static void t_end_idempotent(void)
{
    busy_result r1, r2;
    hook("run");
    busy_begin(BUSY_IO_RUN);
    busy_end(&r1);
    busy_end(&r2);
    CHECK(r1.valid && !memcmp(&r1, &r2, sizeof r1), "a second busy_end returns the same result");
    hook(NULL);
}

static void t_begin_twice(void)   /* an engine that returned early never called busy_end: the next begin ends that run first */
{
    busy_result r;
    hook("run");
    busy_test_scans = 0;
    busy_begin(BUSY_CPU_RUN);
    busy_begin(BUSY_IO_RUN);
    busy_end(&r);
    CHECK(busy_test_scans == 4, "begin, begin, end: %d scans, want 4", busy_test_scans);
    CHECK(r.valid && r.warn == 2, "the second run's result: valid %d warn %d", r.valid, r.warn);
    hook(NULL);
}

static void t_last_expires(void)
{
    busy_result r, l;
    hook("run");
    busy_begin(BUSY_IO_RUN);
    busy_end(&r);
    busy_test_age_ms = 59000;
    CHECK(busy_last(&l) == 1 && !memcmp(&l, &r, sizeof r), "59 s after the run: still the result");
    busy_test_age_ms = 61000;
    memset(&l, 0x5a, sizeof l);
    CHECK(busy_last(&l) == 0 && !l.valid, "61 s after the run: none");
    busy_test_age_ms = 0;
    CHECK(busy_last(&l) == 1, "back to now");
    hook(NULL);
}

static void t_hook_needs_testing(void)   /* SRS_TEST_BUSY_PROC is a test hook: off unless SRS_TESTING=1 and absolute */
{
    char root[PATH_MAX + 64];
    size_t n;
    hook("run");
    unsetenv("SRS_TESTING");
    CHECK(busy_test_root(root, sizeof root) == 0 && !strcmp(root, "/proc"), "no SRS_TESTING=1: root \"%s\"", root);
    setenv("SRS_TESTING", "1", 1);
    CHECK(busy_test_root(root, sizeof root) == 1 && (n = strlen(root)) > 10 && !strcmp(root + n - 10, "/run/begin"),
          "the hook: root \"%s\", want .../run/begin", root);
    setenv("SRS_TEST_BUSY_PROC", "tests/busy_fixtures/run", 1);
    CHECK(busy_test_root(root, sizeof root) == 2 && !root[0], "a relative hook path under SRS_TESTING=1: nothing is read, root \"%s\"", root);
    hook("proc-a");
    CHECK(busy_test_root(root, sizeof root) == 1 && (n = strlen(root)) > 7 && !strcmp(root + n - 7, "/proc-a"),
          "no begin/ and end/: the dir itself, got \"%s\"", root);
    hook(NULL);
}

/* Task 17 fix round 1 (I2): SRS_TESTING=1 without a usable hook reads nothing at all - no scan, no /proc/stat - and a run is
   "not measured" (valid 0); no busy window. Without SRS_TESTING=1 the hook is ignored (root /proc, above) */
static void t_testing_without_hook_reads_nothing(void)
{
    char root[PATH_MAX + 64];
    busy_result r;
    hook(NULL);
    CHECK(busy_test_root(root, sizeof root) == 2 && !root[0], "SRS_TESTING=1, no hook: nothing to read (got %d \"%s\")",
          busy_test_root(root, sizeof root), root);
    busy_test_stat_reads = busy_test_scans = 0;
    busy_begin(BUSY_CPU_RUN);
    nap(0.6);
    busy_end(&r);
    CHECK(busy_test_scans == 0 && busy_test_stat_reads == 0, "no hook: %d scans, %d /proc/stat reads, want 0 0", busy_test_scans,
          busy_test_stat_reads);
    CHECK(!r.valid && !r.warn && !r.prog[0], "no hook: not measured (valid %d warn %d)", r.valid, r.warn);
    CHECK(busy_last(&r) == 0, "no hook: busy_last has no result (the history writes -)");
    CHECK(busy_win_begin() == NULL, "no hook: no busy window");
    CHECK(busy_test_scans == 0, "no hook: the window scanned nothing either");
}

/* Task 17 fix round 1 (m2): a CPU check's window opened and closed during a benchmark's run never touches that run: its result
   and busy_last stay the run's own */
static void t_window_leaves_run_alone(void)
{
    busy_result r, l, w, ref;
    busy_win *bw;
    hook("run");
    busy_begin(BUSY_IO_RUN);
    busy_end(&ref);   /* the reference: a run with no window */
    busy_test_scans = 0;
    busy_begin(BUSY_IO_RUN);
    bw = busy_win_begin();
    CHECK(bw != NULL, "a window opens during a run");
    CHECK(busy_win_end(bw, &w) == 1 && w.warn == 2 && !strcmp(w.prog, "amiberry") && NEAR(w.prog_core_pct, 58)
          && NEAR(w.prog_total_pct, 3.625) && w.total_pct == 0, "the window's own result: valid %d warn %d \"%s\" %.2f (%.3f) total %.2f",
          w.valid, w.warn, w.prog, w.prog_core_pct, w.prog_total_pct, w.total_pct);
    busy_end(&r);
    CHECK(busy_test_scans == 4, "run + window: %d scans, want 4 (two each)", busy_test_scans);
    r.ended_ms = ref.ended_ms;
    CHECK(!memcmp(&r, &ref, sizeof r), "the run's result is the same as without the window (valid %d warn %d total %.3f)", r.valid, r.warn,
          r.total_pct);
    CHECK(busy_last(&l) == 1 && (l.ended_ms = ref.ended_ms, !memcmp(&l, &ref, sizeof l)), "busy_last is still the run's");
    bw = busy_win_begin();   /* after the run: a window leaves busy_last alone too */
    busy_win_end(bw, &w);
    CHECK(busy_last(&l) == 1 && (l.ended_ms = ref.ended_ms, !memcmp(&l, &ref, sizeof l)), "a window after the run: busy_last unchanged");
    hook(NULL);
}

/* ---- Task 18 (spec 5.3): "your usual" RAM bandwidth from made-up history files (tests/busy_fixtures/history) ---- */
#define DEF_SET "threads=16 seconds=1.0 code=AVX2"   /* a default run's settings field */

static int usual_set(const char *file, const char *set, int mts, int mb, double *w, double *c)
{
    char p[PATH_MAX + 32];
    snprintf(p, sizeof p, "%s/history/%s", g_fix, file);
    *w = *c = -1;
    return bench_mem_usual(p, set, mts, mb, w, c);
}

static int usual(const char *file, int mts, int mb, double *w, double *c) { return usual_set(file, DEF_SET, mts, mb, w, c); }

/* mixed.tsv: 6 good 6000 MT/s MB rows (the oldest, 99000, outside the last 5), every kind of row that must not count
   between them (busy 10 % / 50 %, STOPPED, partial, write 0, "-" / "6000x" speed, another test, no RAM part, broken,
   5 columns, MiB, 4800 MT/s) and one just under both busy rules (9 % / 49 %), which counts */
static void t_mem_usual_median(void)
{
    double w, c;
    CHECK(usual("mixed.tsv", 6000, 1000000, &w, &c) == 1, "mixed 6000 MB: no usual");
    CHECK(NEAR(w, 60.0), "mixed 6000 MB: write %.3f GB/s, want 60 (median of 61 58 60 62 59)", w);
    CHECK(NEAR(c, 82.0), "mixed 6000 MB: copy %.3f GB/s, want 82 (median of 81 84 80 83 82)", c);
}

static void t_mem_usual_other_speed_and_unit(void)
{
    double w, c;
    CHECK(usual("mixed.tsv", 4800, 1000000, &w, &c) == 1 && NEAR(w, 41.0) && NEAR(c, 51.0),
          "mixed 4800 MB: %.3f / %.3f GB/s, want 41 / 51 (only the 4800 rows)", w, c);
    /* MiB runs: 57220 and 78200 MiB/s are 59.9998 and 81.9986 GB/s */
    CHECK(usual("mixed.tsv", 6000, 1048576, &w, &c) == 1 && NEAR(w, 57220 * 1048576.0 / 1e9) && NEAR(c, 78200 * 1048576.0 / 1e9),
          "mixed 6000 MiB: %.4f / %.4f GB/s, want 59.9998 / 81.9986", w, c);
    CHECK(usual("mixed.tsv", 5600, 1000000, &w, &c) == 0 && w == -1 && c == -1, "mixed 5600: a usual with no 5600 rows");
    CHECK(usual("mixed.tsv", 0, 1000000, &w, &c) == 0, "speed unknown (0): a usual");
    CHECK(usual("mixed.tsv", 6000, 1000, &w, &c) == 0, "mb_bytes 1000: a usual");
}

static void t_mem_usual_needs_three(void)
{
    double w, c;
    CHECK(usual("two.tsv", 6000, 1000000, &w, &c) == 0 && w == -1 && c == -1, "two rows: a usual (%.1f / %.1f)", w, c);
    CHECK(usual("no-such-file.tsv", 6000, 1000000, &w, &c) == 0, "missing file: a usual");
}

static void t_mem_usual_lines(void)
{
    char out[2][BENCH_MEM_LOW_LEN];
    int n;
    memset(out, 0, sizeof out);
    n = bench_mem_low(0, 0, 6000, 60, 82, 60, 82 * 0.69, out);   /* copy 31 % lower */
    CHECK(n == 1, "copy 31 %% lower: %d lines, want 1", n);
    CHECK(!strcmp(out[0], "RAM copy speed is much lower than your usual 82 GB/s - check memory interleaving and channels in the BIOS"),
          "copy line: [%s]", out[0]);
    n = bench_mem_low(0, 0, 6000, 60, 82, 60 * 0.71, 82, out);   /* write 29 % lower */
    CHECK(n == 0, "write 29 %% lower: %d lines, want 0", n);
    n = bench_mem_low(0, 0, 6000, 60, 82, 42, 82, out);          /* exactly 30 %: not MORE than 30 % */
    CHECK(n == 0, "write exactly 30 %% lower: %d lines, want 0", n);
    n = bench_mem_low(0, 0, 6000, 60, 82, 30, 40, out);
    CHECK(n == 2, "both lower: %d lines, want 2", n);
    CHECK(n == 2 && !strcmp(out[0], "RAM write speed is much lower than your usual 60 GB/s - check memory interleaving and channels in the BIOS")
          && !strcmp(out[1], "RAM copy speed is much lower than your usual 82 GB/s - check memory interleaving and channels in the BIOS"), "both: [%s] [%s]", out[0], out[1]);
    CHECK(bench_mem_low(1, 0, 6000, 60, 82, 30, 40, out) == 0, "busy now: a line");
    CHECK(bench_mem_low(0, 0, 0, 60, 82, 30, 40, out) == 0, "memory speed unknown: a line");
    CHECK(bench_mem_low(0, 1, 6000, 60, 82, 30, 40, out) == 0, "a RAM result not valid (KSM): a line");
    CHECK(bench_mem_low(0, 0, 6000, 60, 82, 0, 0, out) == 0, "not measured (0): a line");
    CHECK(bench_mem_low(0, 0, 6000, 0, 0, 30, 40, out) == 0, "no usual (0): a line");
}

/* settings.tsv: four default-settings rows (one only longer: seconds=2.0) -> the even-count median; rows with other
   threads, vector code, block size (mem=) or RAM write method (mw=), RAM-NOT-VALID, and damaged inf / nan / 1e300 rows
   never count (each would move the median) */
static void t_mem_usual_same_settings(void)
{
    double w, c;
    CHECK(usual("settings.tsv", 6000, 1000000, &w, &c) == 1 && NEAR(w, 61.5) && NEAR(c, 81.5),
          "settings default: %.3f / %.3f GB/s, want 61.5 / 81.5 (4 rows: the mean of the middle two)", w, c);
    CHECK(usual_set("settings.tsv", "threads=16 seconds=3.0 code=AVX2", 6000, 1000000, &w, &c) == 1 && NEAR(w, 61.5),
          "a longer run (seconds=3.0): %.3f GB/s, want 61.5 (the run length does not matter)", w);
    CHECK(usual_set("settings.tsv", DEF_SET " mw=stream", 6000, 1000000, &w, &c) == 1 && NEAR(w, 31.0) && NEAR(c, 41.0),
          "mw=stream: %.3f / %.3f GB/s, want 31 / 41 (only the stream rows)", w, c);
    CHECK(usual_set("settings.tsv", "threads=8 seconds=1.0 code=AVX2", 6000, 1000000, &w, &c) == 0, "threads=8 (one row): a usual");
    CHECK(usual_set("settings.tsv", "threads=16 seconds=1.0 code=SSE2", 6000, 1000000, &w, &c) == 0, "code=SSE2 (one row): a usual");
    CHECK(usual_set("settings.tsv", DEF_SET " mem=4096MiB", 6000, 1000000, &w, &c) == 0, "mem=4096MiB (one row): a usual");
    CHECK(usual("settings.tsv", 6000, 1000000, &w, &c) == 1 && isfinite(w) && isfinite(c), "a damaged row made the usual inf / nan");
}

/* ---- Task 31 (spec F4): "Run on" one CCD ---- */

/* SRS_TEST_SYSFS_ROOT = tests/x3d_fixtures/<sub> (absolute), or off */
static void x3d_root(const char *sub)
{
    char p[PATH_MAX];
    if (!sub) { unsetenv("SRS_TEST_SYSFS_ROOT"); return; }
    if (!realpath("tests/x3d_fixtures", p)) { unsetenv("SRS_TEST_SYSFS_ROOT"); return; }
    strncat(p, "/", sizeof p - strlen(p) - 1);
    strncat(p, sub, sizeof p - strlen(p) - 1);
    setenv("SRS_TEST_SYSFS_ROOT", p, 1);
}

/* the settings word " ccd=N" goes last, only for a run on one CCD: a whole-CPU run's settings stay byte for byte what they
   were before 4.3 (so it keeps matching older rows), and a CCD run never matches them */
static void t_bench_ccd_params(void)
{
    char p[96], cm[128], small[16];
    snprintf(p, sizeof p, "mode=benchmark-ac seconds=1 cpus=8");
    bench_params_ccd(p, sizeof p, 1);
    CHECK(!strcmp(p, "mode=benchmark-ac seconds=1 cpus=8 ccd=1"), "ccd 1: '%s'", p);
    snprintf(p, sizeof p, "mode=benchmark-ac seconds=1 cpus=8");
    bench_params_ccd(p, sizeof p, 0);
    CHECK(!strcmp(p, "mode=benchmark-ac seconds=1 cpus=8 ccd=0"), "ccd 0: '%s'", p);
    snprintf(p, sizeof p, "mode=benchmark-ac seconds=1 cpus=8");
    bench_params_ccd(p, sizeof p, X3D_RUN_ALL);
    CHECK(!strcmp(p, "mode=benchmark-ac seconds=1 cpus=8"), "whole CPU: unchanged, '%s'", p);
    snprintf(cm, sizeof cm, "threads=2 seconds=0.1 code=AVX2 mw=stream mem=1MiB partial");
    CHECK(bench_params_ccd(cm, sizeof cm, 1) == 1 && !strcmp(cm, "threads=2 seconds=0.1 code=AVX2 mw=stream mem=1MiB partial ccd=1"),
          "Cache & Memory: ccd= is the last word, after mw= / mem= / partial: '%s'", cm);
    snprintf(small, sizeof small, "threads=16 xx");   /* 13 bytes + " ccd=1" does not fit 16: never a cut token */
    CHECK(bench_params_ccd(small, sizeof small, 1) == 0 && !strcmp(small, "threads=16 xx"), "no room: 0 and unchanged, '%s'", small);
}

static int may_use(int cpu)   /* this process may run on that CPU (the engine leaves out the others: taskset, a cgroup) */
{
    cpu_set_t s;
    return !sched_getaffinity(0, sizeof s, &s) && CPU_ISSET(cpu, &s);
}

/* the check before the run (on the made-up trees of tests/x3d_fixtures): whole CPU = 0 (pin nothing); a CCD of a two-CCD AMD
   chip = its CPUs that this process may use, with the label; a CCD that is not there, or any CCD on a one-CCD / Intel CPU
   (settings copied from another PC) = -1 and the plain sentence */
static void t_bench_ccd_cpus(void)
{
    int cpus[64], n, i, in;
    char lab[48], why[200];
    x3d_root("2ccd-9950x3d");
    n = bench_ccd_cpus(X3D_RUN_ALL, cpus, 64, lab, sizeof lab, why, sizeof why);
    CHECK(n == 0 && !lab[0] && !why[0], "whole CPU: 0 (pin nothing), no label, no why: %d '%s' '%s'", n, lab, why);
    for (i = 0, in = 0; i < 24; i++) if ((i <= 7 || i >= 16) && may_use(i)) in = 1;
    if (!in) printf("skip: CCD 0 of 2ccd-9950x3d (CPUs 0-7,16-23) - this runner may use none of them\n");
    else {
        n = bench_ccd_cpus(0, cpus, 64, lab, sizeof lab, why, sizeof why);
        for (i = 0, in = 1; i < n; i++) if (!(cpus[i] <= 7 || (cpus[i] >= 16 && cpus[i] <= 23))) in = 0;
        CHECK(n > 0 && in && !strcmp(lab, "CCD 0 (V-Cache)"), "2ccd-9950x3d CCD 0: %d CPUs, all of 0-7,16-23 %d, '%s' (%s)", n, in, lab, why);
    }
    if (!may_use(8) || !may_use(9)) printf("skip: CCD 1 of 2ccd-9950x3d (CPUs 8-15) - this runner may not use CPUs 8 and 9\n");
    else {
        n = bench_ccd_cpus(1, cpus, 64, lab, sizeof lab, why, sizeof why);
        for (i = 0, in = 1; i < n; i++) if (!((cpus[i] >= 8 && cpus[i] <= 15) || (cpus[i] >= 24 && cpus[i] <= 30))) in = 0;
        CHECK(n > 0 && in && cpus[0] == 8 && !strcmp(lab, "CCD 1"), "2ccd-9950x3d CCD 1: %d CPUs from %d, all of 8-15,24-30 %d, '%s'",
              n, n ? cpus[0] : -1, in, lab);
        n = bench_ccd_cpus(1, cpus, 2, lab, sizeof lab, why, sizeof why);
        CHECK(n == 2 && cpus[0] == 8 && cpus[1] == 9, "max 2: %d CPUs", n);
    }
    n = bench_ccd_cpus(2, cpus, 64, lab, sizeof lab, why, sizeof why);
    CHECK(n == -1 && strstr(why, "CCD 2 is not on this CPU") && !lab[0], "2ccd CCD 2: %d '%s'", n, why);
    n = bench_ccd_cpus(-7, cpus, 64, lab, sizeof lab, why, sizeof why);
    CHECK(n == -1 && why[0], "ccd -7: refused, %d '%s'", n, why);
    x3d_root("1ccd-7800x3d");   /* "ccd1" saved on another PC, read on the author's one-CCD 7800X3D */
    n = bench_ccd_cpus(1, cpus, 64, lab, sizeof lab, why, sizeof why);
    CHECK(n == -1 && strstr(why, "CCD 1 is not on this CPU"), "1ccd CCD 1: %d '%s'", n, why);
    n = bench_ccd_cpus(0, cpus, 64, lab, sizeof lab, why, sizeof why);
    CHECK(n == -1 && strstr(why, "CCD 0 is not on this CPU"), "1ccd CCD 0 (Run on is not offered): %d '%s'", n, why);
    CHECK(bench_ccd_cpus(X3D_RUN_ALL, cpus, 64, lab, sizeof lab, why, sizeof why) == 0 && !why[0], "1ccd whole CPU: runs, nothing pinned");
    x3d_root("intel");
    CHECK(bench_ccd_cpus(0, cpus, 64, lab, sizeof lab, why, sizeof why) == -1, "Intel CCD 0: refused");
    x3d_root(NULL);
}

/* SRS_TEST_BENCH_CCD (the CLI's Run on until Task 33's --run-on): only with SRS_TESTING=1, only when no CCD was chosen */
static void t_bench_test_ccd(void)
{
    unsetenv("SRS_TEST_BENCH_CCD");
    CHECK(bench_test_ccd(X3D_RUN_ALL) == X3D_RUN_ALL, "no hook: whole CPU");
    setenv("SRS_TEST_BENCH_CCD", "1", 1);
    CHECK(bench_test_ccd(X3D_RUN_ALL) == 1, "hook 1: CCD 1");
    CHECK(bench_test_ccd(0) == 0, "a chosen CCD is kept");
    setenv("SRS_TESTING", "0", 1);
    CHECK(bench_test_ccd(X3D_RUN_ALL) == X3D_RUN_ALL, "SRS_TESTING=0: the hook is off");
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_BENCH_CCD", "1x", 1);
    CHECK(bench_test_ccd(X3D_RUN_ALL) == X3D_RUN_ALL, "hook '1x': off");
    unsetenv("SRS_TEST_BENCH_CCD");
}

/* "your usual" RAM speed never mixes a CCD run with whole-CPU runs (or with the other CCD): settings.tsv has whole-CPU rows
   only; a made-up file adds three CCD 1 rows */
static void t_mem_usual_ccd(void)
{
    char dir[] = "/tmp/busy-unit-ccd-XXXXXX", p[PATH_MAX];
    double w, c;
    FILE *f;
    int i;
    CHECK(usual_set("settings.tsv", DEF_SET " ccd=1", 6000, 1000000, &w, &c) == 0, "a CCD 1 run: whole-CPU rows give no usual");
    if (!mkdtemp(dir)) { CHECK(0, "mkdtemp"); return; }
    snprintf(p, sizeof p, "%s/h.tsv", dir);
    if (!(f = fopen(p, "w"))) { CHECK(0, "fopen %s", p); rmdir(dir); return; }
    for (i = 0; i < 3; i++) {
        fprintf(f, "2026-12-0%d 10:00:00\tcachemem\t" DEF_SET "\tmem 90000 %d 80000 70.0ns | L1 1 1 1 1.0ns\tb\t0\t-\t-\t6000\t1000000\n", i + 1, 60000 + i * 1000);
        fprintf(f, "2026-12-0%d 11:00:00\tcachemem\t" DEF_SET " ccd=1\tmem 50000 %d 40000 80.0ns | L1 1 1 1 1.0ns\tb\t0\t-\t-\t6000\t1000000\n", i + 1, 30000 + i * 1000);
    }
    fprintf(f, "2026-12-09 11:00:00\tcachemem\t" DEF_SET " ccd=0\tmem 1 1 1 80.0ns | L1 1 1 1 1.0ns\tb\t0\t-\t-\t6000\t1000000\n");
    fclose(f);
    CHECK(bench_mem_usual(p, DEF_SET " ccd=1", 6000, 1000000, &w, &c) == 1 && NEAR(w, 31.0) && NEAR(c, 40.0),
          "CCD 1: its own three rows only: %.3f / %.3f GB/s, want 31 / 40", w, c);
    CHECK(bench_mem_usual(p, DEF_SET, 6000, 1000000, &w, &c) == 1 && NEAR(w, 61.0) && NEAR(c, 80.0),
          "whole CPU: the CCD rows never count: %.3f / %.3f GB/s, want 61 / 80", w, c);
    CHECK(bench_mem_usual(p, DEF_SET " ccd=0", 6000, 1000000, &w, &c) == 0, "CCD 0 (one row): no usual, never CCD 1's");
    unlink(p);
    rmdir(dir);
}

static void t_mem_usual_then_line(void)   /* the two together, as Cache & Memory uses them */
{
    char out[2][BENCH_MEM_LOW_LEN];
    double w, c;
    int n = -1;
    if (usual("mixed.tsv", 6000, 1000000, &w, &c)) n = bench_mem_low(0, 0, 6000, w, c, 59.5, 56.0, out);
    CHECK(n == 1 && !strcmp(out[0], "RAM copy speed is much lower than your usual 82 GB/s - check memory interleaving and channels in the BIOS"), "mixed + copy 56: %d lines", n);
}

/* 4.3 Task 20: bench_cmp_add leaves out every row that was not measured (0, below 0 such as a -1 "not run", not finite);
   the table shows the label, never the saved name; a save-0 run (Stopped, an error) writes no row; a keep_out row
   (a RAM result that is not valid) is shown but never saved; rows past BENCH_CMP_MAX are counted and said. HOME is a
   scratch folder: the rows file is $HOME/.cache/srs/bench-rows.tsv there, never the real one */
static void t_cmp_rows(void)
{
    static bench_cmp c;
    char home[] = "/tmp/busy-unit-cmp-XXXXXX", rows[PATH_MAX], *old = getenv("HOME") ? strdup(getenv("HOME")) : NULL, *txt = NULL;
    size_t tl = 0;
    FILE *f;
    srs_out o;
    int i;
    bench_cmp_row *r;
    if (!mkdtemp(home)) { CHECK(0, "mkdtemp"); free(old); return; }
    setenv("HOME", home, 1);
    snprintf(rows, sizeof rows, "%s/.cache/srs/bench-rows.tsv", home);
    memset(&c, 0, sizeof c);
    CHECK(!bench_cmp_add(&c, "zero", "Zero", 0, BENCH_HIGHER, "0 MB/s") && !bench_cmp_add(&c, "minus", "Minus", -1, BENCH_HIGHER, "-1.0 GB/s")
          && !bench_cmp_add(&c, "nan", "NaN", NAN, BENCH_LOWER, "x") && !bench_cmp_add(&c, "inf", "Inf", INFINITY, BENCH_LOWER, "x") && c.n == 0,
          "cmp: 0, -1, NaN and infinity are not measured: not added (n %d)", c.n);
    r = bench_cmp_add(&c, "mem read", "Memory read", 5000, BENCH_HIGHER, "%d MB/s", 5000);
    CHECK(r && !strcmp(r->name, "mem read") && !strcmp(r->label, "Memory read"), "cmp: the saved name and the label are kept apart");
    r = bench_cmp_add(&c, "time", NULL, 1.5, BENCH_LOWER, "1.500 s");
    CHECK(r && !strcmp(r->label, "time"), "cmp: no label: the saved name is shown");
    r = bench_cmp_add(&c, "mem write", "Memory write", 4000, BENCH_HIGHER, "4000 MB/s (not valid)");
    if (r) r->keep_out = 1;
    bench_cmp_run(&c, "unit-test", "k=1", 0);
    CHECK(access(rows, F_OK) != 0, "cmp: a save-0 run (Stopped) writes no row");
    CHECK(!c.r[0].have && !strcmp(c.r[0].last, "-") && !strcmp(c.r[0].best, "-"), "cmp: ... and with nothing earlier its cells are '-'");
    memset(&c, 0, sizeof c);
    bench_cmp_add(&c, "mem read", "Memory read", 5000, BENCH_HIGHER, "5000 MB/s");
    if ((r = bench_cmp_add(&c, "mem write", "Memory write", 4000, BENCH_HIGHER, "4000 MB/s (not valid)"))) r->keep_out = 1;
    bench_cmp_run(&c, "unit-test", "k=1", 1);
    {
        FILE *g = fopen(rows, "r");
        char l[512];
        int nread = 0, nwrite = 0;
        while (g && fgets(l, sizeof l, g)) { if (strstr(l, "\tmem read\t")) nread++; if (strstr(l, "\tmem write\t")) nwrite++; }
        if (g) fclose(g);
        CHECK(nread == 1 && nwrite == 0, "cmp: a saved run writes its measured row (%d), never the not-valid one (%d)", nread, nwrite);
    }
    for (i = 0; i < BENCH_CMP_MAX + 3; i++) {
        char nm[48];
        snprintf(nm, sizeof nm, "row %d", i);
        bench_cmp_add(&c, nm, "A long display label for a row", 1 + i, BENCH_HIGHER, "%d", i);
    }
    CHECK(c.n == BENCH_CMP_MAX && c.dropped == 5, "cmp: a full table counts the rows past %d (n %d, dropped %d, want 5)", BENCH_CMP_MAX, c.n, c.dropped);
    if ((f = open_memstream(&txt, &tl))) {
        so_text_init(&o, f);
        bench_cmp_show(&o, &c);
        fclose(f);
    }
    CHECK(txt && strstr(txt, "Memory read") && !strstr(txt, "mem read"), "cmp: the table shows the label, not the saved name");
    CHECK(txt && strstr(txt, "Memory write") && strstr(txt, "(not valid)") && strstr(txt, "never compared or kept"), "cmp: the not-valid row is shown and said");
    CHECK(txt && strstr(txt, "5 more measured rows are not in this table"), "cmp: the rows past the table are said, never dropped silently");
    CHECK(txt && !strstr(txt, "Zero") && !strstr(txt, "NaN"), "cmp: no unmeasured row in the table");
    free(txt);
    unlink(rows);
    { char d[PATH_MAX]; snprintf(d, sizeof d, "%s/.cache/srs", home); rmdir(d); snprintf(d, sizeof d, "%s/.cache", home); rmdir(d); }
    rmdir(home);
    if (old) setenv("HOME", old, 1); else unsetenv("HOME");
    free(old);
}

/* the first column fits the longest label the table can hold (95 characters: GPU Compute's "CUDA (ZLUDA): FP16 matrix
   multiply, vendor library, matrix units, large matrices" is 80): in the text every row's "This run" value starts in the
   header's column (a label past 77 characters pushed its own row's cells out of line) */
static void t_cmp_long_label(void)
{
    static bench_cmp c;
    static const char *const lab[3] = { "CUDA (ZLUDA): FP16 matrix multiply, vendor library, matrix units, large matrices", "Short",
        "A label of ninety-five characters, the longest one a row of the table can hold, 123456789012345" };
    char home[] = "/tmp/busy-unit-lbl-XXXXXX", *old = getenv("HOME") ? strdup(getenv("HOME")) : NULL, *txt = NULL, *l, *sv = NULL, *p;
    size_t tl = 0;
    long col = -1, at[3] = { -1, -1, -1 };
    FILE *f;
    srs_out o;
    int i;
    if (!mkdtemp(home)) { CHECK(0, "mkdtemp"); free(old); return; }
    setenv("HOME", home, 1);
    memset(&c, 0, sizeof c);
    for (i = 0; i < 3; i++) { char nm[16]; snprintf(nm, sizeof nm, "r%d", i); bench_cmp_add(&c, nm, lab[i], 100 + i, BENCH_HIGHER, "VAL%d GFLOPS", i); }
    bench_cmp_run(&c, "unit-test-label", "k=1", 0);
    if ((f = open_memstream(&txt, &tl))) { so_text_init(&o, f); bench_cmp_show(&o, &c); fclose(f); }
    for (l = txt ? strtok_r(txt, "\n", &sv) : NULL; l; l = strtok_r(NULL, "\n", &sv)) {
        if (!strncmp(l, "Row ", 4) && (p = strstr(l, "This run"))) col = p - l;
        for (i = 0; i < 3; i++) { char v[16]; snprintf(v, sizeof v, "VAL%d GFLOPS", i); if (!strncmp(l, lab[i], strlen(lab[i])) && (p = strstr(l, v))) at[i] = p - l; }
    }
    CHECK(strlen(lab[2]) == 95 && col > 95 && at[0] == col && at[1] == col && at[2] == col,
          "cmp: every row's value starts in the header's column, whatever the label's length (header %ld; 80, 5 and 95 characters: %ld, %ld, %ld)", col, at[0], at[1], at[2]);
    free(txt);
    { char d[PATH_MAX]; snprintf(d, sizeof d, "%s/.cache/srs", home); rmdir(d); snprintf(d, sizeof d, "%s/.cache", home); rmdir(d); }
    rmdir(home);
    if (old) setenv("HOME", old, 1); else unsetenv("HOME");
    free(old);
}

/* two SRS processes that end a run at the same moment (two windows, or the window and a terminal: bench.lock only asks)
   both add a line to bench-history.tsv. A line can be longer than stdio's buffer (GPU Compute's settings name every model),
   and a line written in pieces let the other process's line land inside it. Each line is one write on an O_APPEND file:
   every line of the file is whole, with all 11 fields (review C3) */
static void t_history_two_writers(void)
{
    enum { RUNS = 120, LEN = 9000 };
    char home[] = "/tmp/busy-unit-hist-XXXXXX", path[PATH_MAX], *old = getenv("HOME") ? strdup(getenv("HOME")) : NULL, *l = NULL;
    size_t cap = 0;
    ssize_t got;
    pid_t kid[2];
    FILE *f;
    int k, st, good[2] = { 0, 0 }, bad = 0, heads = 0;
    if (!mkdtemp(home)) { CHECK(0, "mkdtemp"); free(old); return; }
    setenv("HOME", home, 1);
    hook(NULL);
    fflush(stdout);
    for (k = 0; k < 2; k++) {
        if ((kid[k] = fork()) == 0) {
            char *set = malloc(LEN + 1);
            int i;
            if (!set) _exit(2);
            memset(set, 'a' + k, LEN); set[LEN] = 0;
            for (i = 0; i < RUNS; i++) bench_history_add("gpucompare", set, k ? "gemm32 110 gflops" : "gemm32 220 gflops");
            _exit(0);
        }
    }
    for (k = 0; k < 2; k++) CHECK(kid[k] > 0 && waitpid(kid[k], &st, 0) == kid[k] && WIFEXITED(st) && WEXITSTATUS(st) == 0, "history writer %d ended badly", k);
    snprintf(path, sizeof path, "%s/.cache/srs/bench-history.tsv", home);
    f = fopen(path, "r");
    CHECK(f != NULL, "no history file");
    while (f && (got = getline(&l, &cap, f)) >= 0) {
        char *fld[12], *t = l;
        int n = 0, who;
        if (got && l[got - 1] == '\n') l[--got] = 0; else { bad++; continue; }   /* a last line without its end */
        if (!strncmp(l, "time\ttest\t", 10)) { heads++; continue; }
        for (fld[n++] = t; n < 12 && (t = strchr(t, '\t')); ) { *t++ = 0; fld[n++] = t; }
        who = n == 11 && strlen(fld[2]) == LEN ? fld[2][0] - 'a' : -1;
        if (who < 0 || who > 1 || strspn(fld[2], who ? "b" : "a") != LEN || strcmp(fld[1], "gpucompare") || strlen(fld[0]) != 19
            || strcmp(fld[3], who ? "gemm32 110 gflops" : "gemm32 220 gflops")) { bad++; continue; }
        good[who]++;
    }
    if (f) fclose(f);
    free(l);
    CHECK(bad == 0 && good[0] == RUNS && good[1] == RUNS && heads >= 1,
          "two writers of the history: %d bad lines, %d + %d of %d + %d whole lines, %d header lines", bad, good[0], good[1], RUNS, RUNS, heads);
    unlink(path);
    { char d[PATH_MAX]; snprintf(d, sizeof d, "%s/.cache/srs", home); rmdir(d); snprintf(d, sizeof d, "%s/.cache", home); rmdir(d); }
    rmdir(home);
    if (old) setenv("HOME", old, 1); else unsetenv("HOME");
    free(old);
}

int main(void)
{
    if (!realpath("tests/busy_fixtures", g_fix)) { printf("busy-unit: run from the source tree (tests/busy_fixtures missing)\n"); return 1; }
    setenv("SRS_TESTING", "1", 1);
    t_scan_excludes_kthreads_self_srs_children();
    t_names_valid_utf8();
    t_top_one_core();
    t_top_started_midrun();
    t_family_ticks();
    t_median5_peak();
    t_warning_texts();
    t_end_before_any_begin();
    if (sysconf(_SC_CLK_TCK) != 100) printf("skip: the fixtures assume 100 ticks a second, this system has %ld\n", sysconf(_SC_CLK_TCK));
    else {
        t_hook_io_run();
        t_hook_cpu_run();
        t_end_idempotent();
        t_begin_twice();
        t_last_expires();
        t_hook_needs_testing();
        t_window_leaves_run_alone();
    }
    t_testing_without_hook_reads_nothing();
    t_sampler_reads_per_second();
    t_mem_usual_median();
    t_mem_usual_other_speed_and_unit();
    t_mem_usual_needs_three();
    t_mem_usual_lines();
    t_mem_usual_then_line();
    t_mem_usual_same_settings();
    t_mem_usual_ccd();
    t_bench_ccd_params();
    t_bench_ccd_cpus();
    t_bench_test_ccd();
    t_cmp_rows();
    t_cmp_long_label();
    t_history_two_writers();
    hook(NULL);
    printf("busy-unit: %s (%d of %d checks failed)\n", g_fail ? "FAILED" : "all ok", g_fail, g_n);
    return g_fail != 0;
}
