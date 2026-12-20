/* tests/runcond_unit.c - SRS 4.3 stream G (Task 34): unit tests of the run conditions reader (runcond.h) on the made-up
 * /sys and /etc trees under tests/runcond_fixtures/ (made by its make-fixtures.sh, committed): the line, the warning, the
 * history token (encode / decode), the then / now difference and the process-wide copy.
 * Nothing of this PC is read: every reader gets a made-up root, and THP comes from the tree through SRS_TEST_THP_DIR.
 * Build and run: make test-x3d
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "runcond.h"

static int npass, nfail;

#define CHECK(cond) do { if (cond) npass++; else { nfail++; printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond); } } while (0)
#define CHECK_INT(got, want) do { long long g_ = (got), w_ = (want); if (g_ == w_) npass++; else { nfail++; \
    printf("FAIL %s:%d: %s = %lld, want %lld\n", __func__, __LINE__, #got, g_, w_); } } while (0)
#define CHECK_STR(got, want) do { const char *g_ = (got), *w_ = (want); if (!strcmp(g_, w_)) npass++; else { nfail++; \
    printf("FAIL %s:%d: %s = \"%s\", want \"%s\"\n", __func__, __LINE__, #got, g_, w_); } } while (0)
#define CHECK_LACKS(text, want) do { const char *t_ = (text), *w_ = (want); if (!strstr(t_, w_)) npass++; else { nfail++; \
    printf("FAIL %s:%d: text has \"%s\"; text was: %s\n", __func__, __LINE__, w_, t_); } } while (0)

static char g_cwd[PATH_MAX];

/* point every reader at one fixture tree (an absolute root, as the test-root rule wants) */
static void use_fixture(const char *name)
{
    char root[PATH_MAX + 64], thp[PATH_MAX + 128];
    snprintf(root, sizeof root, "%s/tests/runcond_fixtures/%s", g_cwd, name);
    snprintf(thp, sizeof thp, "%s/sys/kernel/mm/transparent_hugepage", root);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    setenv("SRS_TEST_THP_DIR", thp, 1);
}

static void read_fixture(const char *name, rc_info *c, const char *blockdev)
{
    use_fixture(name);
    memset(c, 0x5a, sizeof *c);   /* rc_read must set every field */
    CHECK_INT(rc_read(c, blockdev), 0);
    CHECK_INT(c->ok, 1);
}

#define NORMAL_LINE "Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range 426-5053 MHz, " \
                    "tuned cachyos-gaming, scheduler scx_lavd, THP always"
#define NORMAL_TOKEN "gov=performance;epp=performance;boost=1;min=426;max=5053;hwmax=5053;tuned=cachyos-gaming;sched=scx_lavd;thp=always;io=-"

/* runs first: nothing captured yet in this process */
static void t_rc_last_none(void)
{
    rc_info c;
    CHECK_INT(rc_last(&c), 0);
}

static void t_rc_normal(void)
{
    rc_info c;
    char line[400];
    read_fixture("normal", &c, NULL);
    CHECK_STR(c.driver, "amd-pstate active");
    CHECK_STR(c.governor, "performance");
    CHECK_STR(c.epp, "performance");
    CHECK_INT(c.epp_cpus, 16);
    CHECK_INT(c.ncpu, 16);
    CHECK_INT(c.boost, 1);
    CHECK_INT(c.min_khz, 426189);
    CHECK_INT(c.max_khz, 5053000);
    CHECK_INT(c.hw_min_khz, 426189);
    CHECK_INT(c.hw_max_khz, 5053377);
    CHECK_STR(c.tuned, "cachyos-gaming");
    CHECK_STR(c.sched, "scx_lavd");
    CHECK_STR(c.thp, "always");
    CHECK_STR(c.iosched, "");
    CHECK(c.t_ms > 0);
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, NORMAL_LINE);
}

static void t_rc_none_normal(void)
{
    rc_info c;
    char w[300] = "x";
    read_fixture("normal", &c, NULL);
    CHECK_INT(rc_warning(&c, w, sizeof w), 0);
    CHECK_STR(w, "");
}

static void t_rc_warning_boost_off(void)
{
    rc_info c;
    char w[300], line[400];
    read_fixture("boost-off", &c, NULL);
    CHECK_INT(c.boost, 0);
    CHECK_INT(rc_warning(&c, w, sizeof w), 1);
    CHECK_STR(w, "Boost was off during this run - results are lower than this CPU can do.");
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, "Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost off, CPU clock range 426-4200 MHz, "
                    "tuned cachyos-gaming, scheduler scx_lavd, THP always");
    /* boost off comes first when the highest clock is capped as well */
    c.max_khz = 3000000;
    CHECK_INT(rc_warning(&c, w, sizeof w), 1);
    CHECK_STR(w, "Boost was off during this run - results are lower than this CPU can do.");
}

/* top ruling: the lowest clock raised to the highest is a performance setup, never a warning; it stays in the line, the
 * token and the difference. Only a cap below the CPU's top (or boost off) warns */
static void t_rc_warning_pinned(void)
{
    rc_info c, d;
    char w[300] = "x", line[400], tok[400];
    /* pinned at full speed, the author's shape: scaling_min 5053000, scaling_max 5053377, cpuinfo_max 5053377 */
    read_fixture("min-locked", &c, NULL);
    CHECK_INT(c.min_khz, 5053000);
    CHECK_INT(c.max_khz, 5053377);
    CHECK_INT(rc_warning(&c, w, sizeof w), 0);
    CHECK_STR(w, "");
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, "Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range 5053-5053 MHz, "
                    "tuned cachyos-gaming, scheduler scx_lavd, THP always");
    rc_encode(&c, tok, sizeof tok);
    CHECK_STR(tok, "gov=performance;epp=performance;boost=1;min=5053;max=5053;hwmax=5053;tuned=cachyos-gaming;sched=scx_lavd;thp=always;io=-");
    read_fixture("normal", &d, NULL);   /* still a condition that differed */
    CHECK_INT(rc_diff(&d, &c, line, sizeof line), 1);
    CHECK_STR(line, "lowest CPU clock 426 → 5053 MHz");

    /* pinned and capped low: the cap sentence */
    read_fixture("pinned-low", &c, NULL);
    CHECK_INT(c.min_khz, 3000000);
    CHECK_INT(c.max_khz, 3000000);
    CHECK_INT(rc_warning(&c, w, sizeof w), 1);
    CHECK_STR(w, "The highest CPU clock was capped at 3000 of 5053 MHz during this run - results are lower than this CPU can do.");

    /* the highest clock capped low (lowest normal): the cap sentence */
    read_fixture("max-capped", &c, NULL);
    CHECK_INT(rc_warning(&c, w, sizeof w), 1);
    CHECK_STR(w, "The highest CPU clock was capped at 3000 of 5053 MHz during this run - results are lower than this CPU can do.");

    /* boost off with the clock pinned: the boost sentence */
    read_fixture("min-locked", &c, NULL);
    c.boost = 0;
    CHECK_INT(rc_warning(&c, w, sizeof w), 1);
    CHECK_STR(w, "Boost was off during this run - results are lower than this CPU can do.");

    /* a CPU whose own range is one clock (some virtual machines): nothing */
    c.boost = 1;
    c.hw_min_khz = c.hw_max_khz = c.min_khz = c.max_khz = 3000000;
    CHECK_INT(rc_warning(&c, w, sizeof w), 0);
}

static void t_rc_warning_max_capped(void)
{
    rc_info c;
    char w[300], line[400];
    read_fixture("max-capped", &c, NULL);
    CHECK_INT(rc_warning(&c, w, sizeof w), 1);
    CHECK_STR(w, "The highest CPU clock was capped at 3000 of 5053 MHz during this run - results are lower than this CPU can do.");
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, "Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range 426-3000 MHz, "
                    "tuned cachyos-gaming, scheduler scx_lavd, THP always");
    /* a driver's rounding is never "capped": within 1 % of the CPU's top */
    c.max_khz = 5003000;   /* 0.99 % below 5053377 */
    CHECK_INT(rc_warning(&c, w, sizeof w), 0);
    c.max_khz = 5002000;   /* 1.02 % below */
    CHECK_INT(rc_warning(&c, w, sizeof w), 1);
    /* the top not known (an old row): no capped warning */
    c.hw_max_khz = 0;
    CHECK_INT(rc_warning(&c, w, sizeof w), 0);
}

static void t_rc_warning_powersave(void)
{
    rc_info c;
    char w[300], line[400];
    read_fixture("powersave", &c, NULL);
    CHECK_STR(c.driver, "amd-pstate passive");
    CHECK_STR(c.epp, "");
    CHECK_INT(rc_warning(&c, w, sizeof w), 1);
    CHECK_STR(w, "The CPU governor was powersave during this run - results are lower than this CPU can do.");
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, "Run conditions: amd-pstate passive, governor powersave, boost on, CPU clock range 426-5053 MHz, "
                    "tuned cachyos-gaming, scheduler scx_lavd, THP always");
    /* powersave with an EPP in use (amd-pstate active, intel_pstate) is the stock setting: the EPP decides, no warning */
    snprintf(c.epp, sizeof c.epp, "balance_performance");
    CHECK_INT(rc_warning(&c, w, sizeof w), 0);
}

/* Intel: boost is the opposite of intel_pstate/no_turbo, and the kernel shows no_turbo 1 both when turbo is switched off
   and on a CPU that has none (v7.4-rc7 drivers/cpufreq/intel_pstate.c: no_turbo starts as turbo_disabled, "Turbo disabled
   by BIOS or unavailable on processor"). So the warning there is a fact, never "lower than this CPU can do": on a CPU
   without turbo nothing can be turned on. AMD / acpi-cpufreq (cpufreq/boost) keeps its sentence */
#define TURBO_OFF "Turbo was off during this run (switched off, or this CPU has none) - results may be lower than with turbo."
static void t_rc_warning_intel_no_turbo(void)
{
    static const char *const tree[2] = { "intel-no-turbo", "intel-passive-no-turbo" };
    rc_info c, d;
    char w[300], line[400], tok[400];
    int i;
    for (i = 0; i < 2; i++) {
        read_fixture(tree[i], &c, NULL);
        CHECK_STR(c.driver, i ? "intel_cpufreq" : "intel_pstate");   /* passive mode: the kernel's other name for it */
        CHECK_INT(c.boost, 0);
        CHECK_INT(rc_warning(&c, w, sizeof w), 1);
        CHECK_STR(w, TURBO_OFF);
        CHECK_LACKS(w, "lower than this CPU can do");
        rc_line(&c, line, sizeof line);
        CHECK(strstr(line, ", boost off, CPU clock range 800-2000 MHz") != NULL);
        /* the saved token keeps where the value came from, so the Benchmark History view (which has only the token)
           words its warning the same way */
        rc_encode(&c, tok, sizeof tok);
        CHECK(strstr(tok, ";boost=0;") != NULL);
        CHECK_INT(rc_decode(tok, &d), 0);
        CHECK_INT(d.boost, 0);
        CHECK_INT(rc_warning(&d, w, sizeof w), 1);
        CHECK_STR(w, TURBO_OFF);
        CHECK_INT(rc_diff(&c, &d, line, sizeof line), 0);   /* and nothing "differed" between the two */
    }
    /* turbo on (the no-scx tree: no_turbo 0): no warning, and a token of an AMD run with boost off keeps AMD's sentence */
    read_fixture("no-scx", &c, NULL);
    CHECK_INT(c.boost, 1);
    CHECK_INT(rc_warning(&c, w, sizeof w), 0);
    read_fixture("boost-off", &c, NULL);
    rc_encode(&c, tok, sizeof tok);
    CHECK_LACKS(tok, "intel");
    CHECK_INT(rc_decode(tok, &d), 0);
    CHECK_INT(rc_warning(&d, w, sizeof w), 1);
    CHECK_STR(w, "Boost was off during this run - results are lower than this CPU can do.");
    /* a line saved before the token had "intel=1" (an earlier 4.3 build on the same Intel PC) decodes without it: where the
       value came from is never a "difference" between two runs */
    read_fixture("intel-no-turbo", &c, NULL);
    rc_encode(&c, tok, sizeof tok);
    CHECK(strlen(tok) > 8 && !strcmp(tok + strlen(tok) - 8, ";intel=1"));
    tok[strlen(tok) - 8] = 0;
    CHECK_INT(rc_decode(tok, &d), 0);
    CHECK_INT(d.intel_turbo, 0);
    CHECK_INT(rc_diff(&d, &c, line, sizeof line), 0);
    CHECK_INT(rc_diff(&c, &d, line, sizeof line), 0);
}

static void t_rc_no_tuned_no_scx(void)
{
    rc_info c;
    char line[400], w[300];
    read_fixture("no-tuned", &c, NULL);
    CHECK_STR(c.tuned, "");
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, "Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range 426-5053 MHz, "
                    "scheduler scx_lavd, THP always");
    CHECK_LACKS(line, "tuned");

    /* tuned stopped: active_profile keeps the last profile, but /run/tuned/tuned.pid is gone - tuned is left out */
    read_fixture("tuned-stopped", &c, NULL);
    CHECK_STR(c.tuned, "");
    rc_line(&c, line, sizeof line);
    CHECK_LACKS(line, "tuned");
    {
        char tok[400];
        rc_encode(&c, tok, sizeof tok);
        CHECK(strstr(tok, ";tuned=-;") != NULL);
    }

    /* an Intel PC: intel_pstate as the kernel names it, boost from intel_pstate/no_turbo, EPP on 6 of 8, no sched_ext, no tuned */
    read_fixture("no-scx", &c, NULL);
    CHECK_STR(c.driver, "intel_pstate");
    CHECK_STR(c.sched, "");
    CHECK_STR(c.tuned, "");
    CHECK_INT(c.boost, 1);
    CHECK_INT(c.epp_cpus, 6);
    CHECK_INT(c.ncpu, 8);
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, "Run conditions: intel_pstate, governor powersave, EPP balance_performance on 6 of 8 CPUs, boost on, "
                    "CPU clock range 800-5400 MHz, THP madvise");
    CHECK_LACKS(line, "scheduler");
    CHECK_INT(rc_warning(&c, w, sizeof w), 0);

    /* nothing known at all: no line */
    memset(&c, 0, sizeof c);
    c.boost = -1;
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, "");
}

static void t_rc_iosched(void)
{
    rc_info c;
    char line[400];
    read_fixture("storage", &c, "nvme0n1");
    CHECK_STR(c.iosched, "adios");
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, NORMAL_LINE ", I/O scheduler adios");
    /* names that are not one /sys/block entry are not read */
    static const char *const bad[] = { "", ".", "..", "../storage", "nvme0n1/..", "a/b", "nvme0n1\n",
                                       "a-very-long-block-device-name-that-is-far-too-long-to-be-real" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        read_fixture("storage", &c, bad[i]);
        CHECK_STR(c.iosched, "");
    }
    read_fixture("storage", &c, "sda");   /* no such drive */
    CHECK_STR(c.iosched, "");
}

static void t_rc_encode_roundtrip(void)
{
    rc_info c, d;
    char tok[400], tok2[400];
    read_fixture("normal", &c, NULL);
    rc_encode(&c, tok, sizeof tok);
    CHECK_STR(tok, NORMAL_TOKEN);
    CHECK_INT(rc_decode(tok, &d), 0);
    CHECK_INT(d.ok, 1);
    CHECK_STR(d.governor, "performance");
    CHECK_STR(d.epp, "performance");
    CHECK_INT(d.boost, 1);
    CHECK_INT(d.min_khz, 426000);
    CHECK_INT(d.max_khz, 5053000);
    CHECK_INT(d.hw_max_khz, 5053000);
    CHECK_STR(d.tuned, "cachyos-gaming");
    CHECK_STR(d.sched, "scx_lavd");
    CHECK_STR(d.thp, "always");
    CHECK_STR(d.iosched, "");
    rc_encode(&d, tok2, sizeof tok2);
    CHECK_STR(tok2, tok);
    CHECK_INT(rc_diff(&c, &d, tok2, sizeof tok2), 0);   /* a row read back matches the live read */

    /* unknowns, and values that would break the token: whitespace -> '+', ';' '=' and others -> '_', a value "-" -> "_" */
    memset(&c, 0, sizeof c);
    c.ok = 1; c.boost = -1;
    snprintf(c.tuned, sizeof c.tuned, "a b;c=d\x01\te");
    snprintf(c.governor, sizeof c.governor, "-");
    rc_encode(&c, tok, sizeof tok);
    CHECK_STR(tok, "gov=_;epp=-;boost=-;min=-;max=-;hwmax=-;tuned=a+b_c_d_+e;sched=-;thp=-;io=-");
    CHECK(!strchr(tok, ' ') && !strchr(tok, '\t'));
    CHECK_INT(rc_decode(tok, &d), 0);
    CHECK_STR(d.tuned, "a b_c_d_ e");
    CHECK_INT(d.boost, -1);
    CHECK_INT(d.min_khz, 0);
    rc_encode(&d, tok2, sizeof tok2);
    CHECK_STR(tok2, tok);

    /* nothing known (no capture, a failed read): "-", and "-" decodes as none */
    memset(&c, 0, sizeof c);
    c.boost = -1;
    rc_encode(&c, tok, sizeof tok);
    CHECK_STR(tok, "-");
    CHECK_INT(rc_decode(tok, &d), -1);
    rc_encode(NULL, tok, sizeof tok);
    CHECK_STR(tok, "-");

    /* a buffer too small for the whole token: "-" (never a cut token that still decodes with a wrong value) */
    read_fixture("normal", &c, NULL);
    rc_encode(&c, tok, 20);
    CHECK_STR(tok, "-");
    rc_encode(&c, tok, 54);   /* would have cut inside max: "...;max=5" */
    CHECK_STR(tok, "-");
    CHECK_INT(rc_decode(tok, &d), -1);
    rc_encode(&c, tok, sizeof NORMAL_TOKEN - 1);   /* one byte short */
    CHECK_STR(tok, "-");
    rc_encode(&c, tok, sizeof NORMAL_TOKEN);       /* exactly fits */
    CHECK_STR(tok, NORMAL_TOKEN);
    rc_encode(&c, tok, 1);                         /* no room even for "-" */
    CHECK_STR(tok, "");
}

static void t_rc_decode_garbage(void)
{
    rc_info d;
    static const char *const bad[] = { "-", "", "hello", "gov", "gov=", "=performance", "gov=performance;;boost=1",
                                       "gov=performance;boost=2;min=426;max=5053", "gov=performance;boost=1;min=abc;max=5053",
                                       "gov=performance;boost=1;min=426;max=99999999999999999999",
                                       "gov=performance;boost=1;min=-5;max=5053", "boost=1;min=426;max=5053",
                                       "gov=perf ormance;boost=1;min=426;max=5053", "Gov=x;boost=1;min=1;max=2" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int r = rc_decode(bad[i], &d);
        if (r != -1) printf("  (decoded \"%s\")\n", bad[i]);
        CHECK_INT(r, -1);
    }
    CHECK_INT(rc_decode(NULL, &d), -1);
    /* a later SRS may add keys: unknown keys are skipped */
    CHECK_INT(rc_decode(NORMAL_TOKEN ";gpu=high", &d), 0);
    CHECK_STR(d.tuned, "cachyos-gaming");
    /* an over-long value is cut to the field */
    CHECK_INT(rc_decode("gov=performance;boost=1;min=1;max=2;tuned=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", &d), 0);
    CHECK_INT((long long)strlen(d.tuned), (long long)sizeof d.tuned - 1);
}

static void t_rc_diff(void)
{
    rc_info a, b;
    char out[400];
    read_fixture("normal", &a, NULL);
    b = a;
    snprintf(a.tuned, sizeof a.tuned, "powersave");
    a.boost = 0;
    snprintf(b.tuned, sizeof b.tuned, "throughput-performance");
    b.boost = 1;
    CHECK_INT(rc_diff(&a, &b, out, sizeof out), 2);
    CHECK_STR(out, "tuned profile powersave → throughput-performance; boost off → on");

    /* nothing differs */
    CHECK_INT(rc_diff(&b, &b, out, sizeof out), 0);
    CHECK_STR(out, "");

    /* rounding is not a difference; a real clock change is */
    a = b;
    a.min_khz = 426000; a.max_khz = 5053377;
    CHECK_INT(rc_diff(&a, &b, out, sizeof out), 0);
    a.min_khz = 5053000;
    CHECK_INT(rc_diff(&a, &b, out, sizeof out), 1);
    CHECK_STR(out, "lowest CPU clock 5053 → 426 MHz");

    /* boost off lowers the CPU's top and the highest clock with it: only "boost" is named */
    a = b;
    a.boost = 0; a.max_khz = a.hw_max_khz = 4200000;
    CHECK_INT(rc_diff(&a, &b, out, sizeof out), 1);
    CHECK_STR(out, "boost off → on");
    /* a cap below the top is named */
    a = b;
    a.max_khz = 3000000;
    CHECK_INT(rc_diff(&a, &b, out, sizeof out), 1);
    CHECK_STR(out, "highest CPU clock 3000 → 5053 MHz");

    /* not known on one side (an older row, a run without a drive): not a difference; tuned / sched_ext "none" is */
    a = b;
    a.governor[0] = 0; a.epp[0] = 0; a.boost = -1; a.min_khz = 0; a.thp[0] = 0;
    snprintf(b.iosched, sizeof b.iosched, "adios");
    a.tuned[0] = 0; a.sched[0] = 0;
    CHECK_INT(rc_diff(&a, &b, out, sizeof out), 2);
    CHECK_STR(out, "tuned profile none → throughput-performance; scheduler none → scx_lavd");

    /* every kind, in the fixed order */
    a = b;
    snprintf(a.tuned, sizeof a.tuned, "balanced");
    snprintf(a.governor, sizeof a.governor, "powersave");
    snprintf(a.epp, sizeof a.epp, "balance_performance");
    a.boost = 0;
    a.min_khz = 5053000; a.max_khz = 3000000;
    snprintf(a.sched, sizeof a.sched, "scx_rusty");
    snprintf(a.thp, sizeof a.thp, "madvise");
    snprintf(a.iosched, sizeof a.iosched, "none");
    CHECK_INT(rc_diff(&a, &b, out, sizeof out), 9);
    CHECK_STR(out, "tuned profile balanced → throughput-performance; governor powersave → performance; EPP balance_performance → performance; "
                   "boost off → on; lowest CPU clock 5053 → 426 MHz; highest CPU clock 3000 → 5053 MHz; scheduler scx_rusty → scx_lavd; "
                   "THP madvise → always; I/O scheduler none → adios");
    /* a small buffer: the count stays, the text is cut and terminated */
    CHECK_INT(rc_diff(&a, &b, out, 16), 9);
    CHECK((long long)strlen(out) < 16);
}

static void t_rc_capture_last(void)
{
    rc_info c, l;
    char a[400], b[400];
    read_fixture("normal", &c, NULL);
    rc_capture(NULL);
    CHECK_INT(rc_last(&l), 1);
    rc_line(&c, a, sizeof a);
    rc_line(&l, b, sizeof b);
    CHECK_STR(b, a);
    /* a later read does not change the kept copy */
    use_fixture("boost-off");
    CHECK_INT(rc_last(&l), 1);
    CHECK_INT(l.boost, 1);
    rc_capture("nvme0n1");   /* a new capture replaces it (boost-off has no drive: no I/O scheduler) */
    CHECK_INT(rc_last(&l), 1);
    CHECK_INT(l.boost, 0);
    CHECK_STR(l.iosched, "");
}

static void t_rc_no_root(void)
{
    char root[PATH_MAX + 64];
    rc_info c;
    char line[400];
    snprintf(root, sizeof root, "%s/tests/runcond_fixtures/no-such-root", g_cwd);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    unsetenv("SRS_TEST_THP_DIR");   /* a test root without the THP hook: THP is not read (never this PC's) */
    CHECK_INT(rc_read(&c, "nvme0n1"), -1);
    CHECK_INT(c.ok, 0);
    CHECK_STR(c.thp, "");
    CHECK_INT(c.boost, -1);
    rc_line(&c, line, sizeof line);
    CHECK_STR(line, "");
}

/* 4.3 Task 23: SRS_TESTING=1 without a usable SRS_TEST_SYSFS_ROOT (unset, relative - even a real fixture's path -, "/"
   itself, "/tmp/..", 200 characters or more): rc_read reads nothing of this PC (ok 0, every field "not known"), even with
   the THP hook set; rc_capture then keeps nothing for rc_last */
static void t_rc_no_test_root(void)
{
    char longr[260], thp[PATH_MAX + 128];
    const char *bad[6];
    int nb = 0, i;
    rc_info c;
    memset(longr, 0, sizeof longr);
    snprintf(longr, sizeof longr, "/tmp/");
    while (strlen(longr) < 210) strcat(longr, "a");
    bad[nb++] = NULL; bad[nb++] = "tests/runcond_fixtures/normal"; bad[nb++] = "/"; bad[nb++] = "/tmp/.."; bad[nb++] = longr;
    snprintf(thp, sizeof thp, "%s/tests/runcond_fixtures/normal/sys/kernel/mm/transparent_hugepage", g_cwd);
    for (i = 0; i < nb; i++) {
        setenv("SRS_TESTING", "1", 1);
        setenv("SRS_TEST_THP_DIR", thp, 1);
        if (bad[i]) setenv("SRS_TEST_SYSFS_ROOT", bad[i], 1);
        else unsetenv("SRS_TEST_SYSFS_ROOT");
        memset(&c, 0x5a, sizeof c);
        CHECK_INT(rc_read(&c, "nvme0n1"), -1);
        CHECK_INT(c.ok, 0);
        CHECK_STR(c.driver, "");
        CHECK_STR(c.governor, "");
        CHECK_INT(c.ncpu, 0);
        CHECK_INT(c.boost, -1);
        CHECK_INT(c.max_khz, 0);
        CHECK_STR(c.tuned, "");
        CHECK_STR(c.sched, "");
        CHECK_STR(c.thp, "");
        CHECK_STR(c.iosched, "");
        rc_capture(NULL);
        CHECK_INT(rc_last(&c), 0);
    }
}

int main(void)
{
    if (!getcwd(g_cwd, sizeof g_cwd)) { puts("runcond-unit: no working folder"); return 1; }
    t_rc_last_none();
    t_rc_normal();
    t_rc_none_normal();
    t_rc_warning_boost_off();
    t_rc_warning_pinned();
    t_rc_warning_max_capped();
    t_rc_warning_powersave();
    t_rc_warning_intel_no_turbo();
    t_rc_no_tuned_no_scx();
    t_rc_iosched();
    t_rc_encode_roundtrip();
    t_rc_decode_garbage();
    t_rc_diff();
    t_rc_capture_last();
    t_rc_no_root();
    t_rc_no_test_root();
    printf("runcond-unit: %d passed, %d failed\n", npass, nfail);
    return nfail ? 1 : 0;
}
