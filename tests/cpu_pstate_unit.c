/* tests/cpu_pstate_unit.c - chain D Task 4: cpu_pstate.c (the reads, the expect rule, the match rule) and cpu_pstate_w.c (the
 * three writers: boost, EPP, a core's highest clock) against the made-up cpufreq tree of tests/fake_hw_d.c under a scratch ROOT,
 * with the preloaded tests/fake_sysfs.c (it DENIES every other write-open under ROOT/sys and logs it).
 *
 *   LD_PRELOAD=dist/test/fake-sysfs.so dist/test/cpu-pstate-unit [--only NAME] [--copy-log PATH]
 *
 * --copy-log PATH writes the log of every test but the one that opens forbidden files on purpose (t_ps_fake_forbidden), so the
 * never-list test can check it for FORBIDDEN / BLOCKED.
 * SAFETY: every tree is a scratch folder (mkdtemp); SRS_TESTING=1; the real /sys/devices/system/cpu is never opened for writing.
 * This is the only unit that links cpu_pstate_w.c besides srs-burnerd's own build.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_pstate.h"
#include "fake_hw_d.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)

static char base[160], root[220], logf_[260], alllog[260];
static int n_tests;
static int keep_log = 1;   /* the log of the current test goes into the combined log */

static char *slurp(const char *p)
{
    FILE *f = fopen(p, "r");
    char *b;
    size_t n;
    if (!f) return calloc(1, 1);
    b = calloc(1, 1 << 20);
    n = fread(b, 1, (1 << 20) - 1, f);
    b[n] = 0;
    fclose(f);
    return b;
}
static int count(const char *hay, const char *needle)
{
    int n = 0;
    const char *p = hay;
    while ((p = strstr(p, needle))) { n++; p += strlen(needle); }
    return n;
}
static int log_count(const char *needle) { char *l = slurp(logf_); int n = count(l, needle); free(l); return n; }
static void log_flush(void)   /* the current test's log goes to the combined one, then starts again */
{
    char *l = slurp(logf_);
    if (keep_log) { FILE *f = fopen(alllog, "a"); if (f) { fputs(l, f); fclose(f); } }
    free(l);
    { FILE *f = fopen(logf_, "w"); if (f) fclose(f); }
}

static void new_machine(const fake_cpufreq_cfg *c)
{
    char cmd[300];
    log_flush();
    n_tests++;
    snprintf(root, sizeof root, "%s/m%d", base, n_tests);
    mkdir(root, 0755);
    setenv("FAKE_SYSFS_ROOT", root, 1);
    unsetenv("FAKE_SYSFS_FAULT");
    (void)cmd;
    fake_cpufreq_build(root, c);
}
static void fault(const char *f) { if (f) setenv("FAKE_SYSFS_FAULT", f, 1); else unsetenv("FAKE_SYSFS_FAULT"); }
static void settle(void) { usleep(30000); }   /* the fake's deferred update after a boost 1 (3 ms) */
static long policy_val(int cpu, const char *name)
{
    char p[400], b[64];
    FILE *f;
    long v = -1;
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/policy%d/%s", root, cpu, name);
    if ((f = fopen(p, "r"))) { if (fgets(b, sizeof b, f)) v = strtol(b, NULL, 10); fclose(f); }
    return v;
}
static void policy_word(int cpu, const char *name, char *out, size_t n)
{
    char p[400];
    FILE *f;
    out[0] = 0;
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/policy%d/%s", root, cpu, name);
    if ((f = fopen(p, "r"))) { if (fgets(out, (int)n, f)) out[strcspn(out, "\n")] = 0; fclose(f); }
}
static void all_cores_are(const cpw_ps_state *s, long max, long top, int *ok)
{
    int i;
    *ok = s->n > 0;
    for (i = 0; i < s->n; i++) if (s->max_khz[i] != max || s->top_khz[i] != top) *ok = 0;
}

static void t_ps_epp_word_ok(void)
{
    char w31[40], w32[40];
    printf("== t_ps_epp_word_ok\n");
    memset(w31, 'a', 31); w31[31] = 0;
    memset(w32, 'a', 32); w32[32] = 0;
    CHECK(cpw_ps_epp_word_ok("power") && cpw_ps_epp_word_ok("balance_power") && cpw_ps_epp_word_ok("performance"), "the kernel's words are fine");
    CHECK(!cpw_ps_epp_word_ok("") && !cpw_ps_epp_word_ok(NULL) && !cpw_ps_epp_word_ok("Power") && !cpw_ps_epp_word_ok("a-b") &&
          !cpw_ps_epp_word_ok("0") && !cpw_ps_epp_word_ok("a b") && !cpw_ps_epp_word_ok("power\n"), "empty, NULL, capitals, a dash, a digit, a space or a newline: no");
    CHECK(cpw_ps_epp_word_ok(w31) && !cpw_ps_epp_word_ok(w32), "1..31 characters: 31 yes, 32 no");
}

static void t_ps_read(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    int ok;
    printf("== t_ps_read\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    CHECK(cpw_ps_read(root, &s) == 0 && s.ok, "the made-up PC reads: amd-pstate-epp, active, files readable, siblings agree");
    CHECK(!strcmp(s.driver, "amd-pstate-epp") && !strcmp(s.mode, "active") && !strcmp(s.governor, "performance"), "driver, mode and governor");
    CHECK(s.boost == 1 && !strcmp(s.epp, "performance") && !strcmp(s.epp_avail, "performance"), "boost 1; EPP and its list");
    CHECK(s.epp_locked == 1 && !strcmp(s.epp_why, "the 'performance' governor holds EPP at performance"), "the performance governor locks EPP, with its why (the refusal's words)");
    CHECK(s.n == 8 && s.core[3] == 3, "8 cores");
    all_cores_are(&s, 5053000, 5053377, &ok);
    CHECK(ok && s.min_khz[0] == 2983319 && s.floor_khz[0] == 426189 && s.pmax_khz[0] == 5053377 && s.nominal_khz == 4201000, "max / top / min / floor / amd_pstate_max / nominal");
    fake_cpufreq_put(root, "cpufreq/policy3/scaling_max_freq", "4400000\n");
    fake_cpufreq_put(root, "cpufreq/policy11/scaling_max_freq", "4400000\n");
    CHECK(cpw_ps_read(root, &s) == 0 && s.ok && s.max_khz[3] == 4400000 && s.max_khz[2] == 5053000, "core 3's max comes from cpu3 and cpu11 (both policies)");
    CHECK(cpw_ps_read("/nonexistent-root-xyz", &s) == -1 || !s.ok, "no tree: not ok");
}

static void t_ps_boost(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "x";
    int ok;
    printf("== t_ps_boost\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_OK && !why[0], "boost off: written and read back");
    CHECK(cpw_ps_read(root, &s) == 0 && s.boost == 0 && !s.boost_mixed, "  every policy shows boost 0");
    all_cores_are(&s, 4201000, 4201000, &ok);
    CHECK(ok, "  the top and every max clock follow the nominal clock (the kernel's coupling)");
    CHECK(cpw_ps_set_boost(root, 1, why, sizeof why) == CPW_PS_OK && !why[0], "boost on: written and read back (waits for the kernel's deferred update)");
    CHECK(cpw_ps_read(root, &s) == 0 && s.boost == 1, "  boost 1");
    all_cores_are(&s, 5053000, 5053377, &ok);
    CHECK(ok, "  the earlier highest clocks come back (the kernel keeps the request)");
    CHECK(log_count("cpufreq/boost\t") == 2, "2 writes to the global boost file in the log, none to a policy's own boost file");
}

static void t_ps_expect_boost(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s, off, on, g;
    char why[300], diff[200];
    int i, ok = 1;
    printf("== t_ps_expect_boost\n");
    fake_cpufreq_defaults(&c);
    c.nominal_khz = 4200000;
    new_machine(&c);
    cpw_ps_read(root, &s);
    cpw_ps_expect(&s, CPW_W_BOOST, 0, NULL, 0, 0, &off);
    for (i = 0; i < s.n; i++) if (off.max_khz[i] != 4200000 || off.top_khz[i] != 4200000 || off.smin_khz[i] != 4200000) ok = 0;
    CHECK(off.boost == 0 && ok, "from max 5053000 and nominal 4200000: boost off gives top, max and min 4200000 on every core");
    CHECK(s.boost == 1 && s.max_khz[0] == 5053000, "  the input state is not touched");
    cpw_ps_expect(&off, CPW_W_BOOST, 1, NULL, 0, 0, &on);
    ok = 1;
    for (i = 0; i < s.n; i++) if (on.max_khz[i] != 5053000 || on.top_khz[i] != 5053377 || on.smin_khz[i] != 5053000) ok = 0;
    CHECK(on.boost == 1 && ok, "the way back: the requested 5053000 comes back, the top is amd_pstate_max (the kernel keeps the request)");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_OK, "a real boost write in the fake ...");
    cpw_ps_read(root, &g);
    CHECK(cpw_ps_same(&g, &off, diff, sizeof diff), "  ... satisfies the boost-off expectation");
    CHECK(cpw_ps_set_boost(root, 1, why, sizeof why) == CPW_PS_OK, "  and the way back ...");
    settle();
    cpw_ps_read(root, &g);
    CHECK(cpw_ps_same(&g, &on, diff, sizeof diff), "  ... satisfies the boost-on expectation");
    cpw_ps_expect(&s, CPW_W_BOOST, 1, NULL, 0, 0, &on);
    CHECK(cpw_ps_equal(&on, &s) || cpw_ps_same(&on, &s, diff, sizeof diff), "boost on when it is already on: nothing moves");
}

static void t_ps_expect_boost_lost(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s0, s1, x, g;
    char why[300], diff[300] = "";
    int i, ok = 1;
    printf("== t_ps_expect_boost_lost\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fault("sysfs-max-lost-on-boost");
    cpw_ps_read(root, &s0);
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_OK, "boost off");
    cpw_ps_read(root, &s1);
    for (i = 0; i < s1.n; i++) s1.req_max_khz[i] = s0.max_khz[i];   /* what the return's record knows */
    cpw_ps_expect(&s1, CPW_W_BOOST, 1, NULL, 0, 0, &x);
    for (i = 0; i < x.n; i++) if (x.max_khz[i] != 5053000) ok = 0;
    CHECK(ok, "the kernel's rule: after boost 1 the earlier max clocks are expected back");
    CHECK(cpw_ps_set_boost(root, 1, why, sizeof why) == CPW_PS_OK, "boost on (the fault drops the request; a standalone write cannot know it)");
    settle();
    cpw_ps_read(root, &g);
    CHECK(g.max_khz[0] == 4201000 && g.boost == 1, "the fault: the max clocks did NOT come back");
    CHECK(!cpw_ps_same(&g, &x, diff, sizeof diff) && strstr(diff, "highest clock"), "so the match rule says no, naming the highest clock: the return knows to write them once more");
}

static void t_ps_epp_locked(void)
{
    fake_cpufreq_cfg c;
    char why[300] = "";
    printf("== t_ps_epp_locked\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    CHECK(cpw_ps_set_epp(root, "power", why, sizeof why) == CPW_PS_REFUSED && strstr(why, "governor") &&
          !strcmp(why, "the 'performance' governor holds EPP at performance"), "performance governor + \"power\": refused, with the exact words");
    CHECK(log_count("energy_performance_preference") == 0, "  and NO write in the log");
    CHECK(cpw_ps_set_epp(root, "performance", why, sizeof why) == CPW_PS_OK, "\"performance\" under the performance governor is fine");
    CHECK(log_count("energy_performance_preference\tperformance\tok") == 16, "  written to all 16 policies");
}

static void t_ps_epp_ok(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "x", w[40];
    printf("== t_ps_epp_ok\n");
    fake_cpufreq_defaults(&c);
    c.governor = "powersave"; c.epp = "balance_performance";
    new_machine(&c);
    cpw_ps_read(root, &s);
    CHECK(!s.epp_locked && s.ok, "powersave: EPP is not locked");
    CHECK(cpw_ps_set_epp(root, "balance_power", why, sizeof why) == CPW_PS_OK && !why[0], "balance_power: written and read back");
    CHECK(log_count("energy_performance_preference\tbalance_power\tok") == 16, "  to every policy (16 writes)");
    policy_word(0, "energy_performance_preference", w, sizeof w);
    CHECK(!strcmp(w, "balance_power"), "  cpu0 reads it");
    policy_word(15, "energy_performance_preference", w, sizeof w);
    CHECK(!strcmp(w, "balance_power"), "  cpu15 reads it");
    cpw_ps_read(root, &s);
    CHECK(!strcmp(s.epp, "balance_power") && !s.epp_mixed, "  and the state shows one word");
    fake_cpufreq_put(root, "cpufreq/policy5/energy_performance_preference", "power\n");
    cpw_ps_read(root, &s);
    CHECK(s.epp_mixed, "two policies with different words: epp_mixed");
}

static void t_ps_epp_unknown(void)
{
    fake_cpufreq_cfg c;
    char why[300] = "";
    printf("== t_ps_epp_unknown\n");
    fake_cpufreq_defaults(&c);
    c.governor = "powersave"; c.epp = "power";
    new_machine(&c);
    CHECK(cpw_ps_set_epp(root, "turbo", why, sizeof why) == CPW_PS_REFUSED && strstr(why, "turbo"), "\"turbo\": refused");
    CHECK(log_count("energy_performance_preference") == 0, "  no write");
    CHECK(cpw_ps_set_epp(root, "Power!", why, sizeof why) == CPW_PS_REFUSED && cpw_ps_set_epp(root, "", why, sizeof why) == CPW_PS_REFUSED &&
          cpw_ps_set_epp(root, NULL, why, sizeof why) == CPW_PS_REFUSED, "a word with capitals or a mark, an empty one and NULL: refused");
    CHECK(log_count("energy_performance_preference") == 0, "  still no write");
}

static void t_ps_max_ok(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "x";
    printf("== t_ps_max_ok\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_OK && !why[0], "core 2, 4800000 kHz: written and read back");
    CHECK(policy_val(2, "scaling_max_freq") == 4800000 && policy_val(10, "scaling_max_freq") == 4800000, "  cpu2 and cpu10 (both siblings) read it");
    CHECK(log_count("policy2/scaling_max_freq\t4800000\tok") == 1 && log_count("policy10/scaling_max_freq\t4800000\tok") == 1 && log_count("scaling_max_freq") == 2,
          "  exactly 2 writes in the log: cpu2 and cpu10");
    cpw_ps_read(root, &s);
    CHECK(s.max_khz[2] == 4800000 && s.max_khz[1] == 5053000 && s.max_khz[3] == 5053000, "  no other core changed");
    CHECK(s.smin_khz[2] == 4800000 && s.smin_khz[1] == 5053000, "  the shown minimum of core 2 was pulled down with it (kernel coupling, Part B)");
    CHECK(cpw_ps_set_max(root, 9, 4800000, why, sizeof why) == CPW_PS_REFUSED && cpw_ps_set_max(root, -1, 4800000, why, sizeof why) == CPW_PS_REFUSED &&
          cpw_ps_set_max(root, 2, 0, why, sizeof why) == CPW_PS_REFUSED && cpw_ps_set_max(root, 2, -5, why, sizeof why) == CPW_PS_REFUSED,
          "a core that does not exist, or a clock of 0 or below: refused");
    CHECK(log_count("scaling_max_freq") == 2, "  and nothing more was written");
}

static void t_ps_expect_max(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s, x, g;
    char why[300], diff[200];
    printf("== t_ps_expect_max\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    cpw_ps_read(root, &s);
    cpw_ps_expect(&s, CPW_W_MAX, 0, NULL, 2, 4000000, &x);
    CHECK(x.max_khz[2] == 4000000 && x.smin_khz[2] == 4000000 && x.max_khz[1] == 5053000 && x.smin_khz[1] == 5053000 && x.top_khz[2] == 5053377,
          "the asked core's max (and the shown minimum above it) change; everything else stays");
    cpw_ps_expect(&s, CPW_W_MAX, 0, NULL, 2, 9000000, &x);
    CHECK(x.max_khz[2] == 5053377, "above the top: the shown value is the top (clamped, not refused)");
    cpw_ps_expect(&s, CPW_W_MAX, 0, NULL, 2, 1000, &x);
    CHECK(x.max_khz[2] == 426189, "below cpuinfo_min_freq: the shown value is cpuinfo_min_freq");
    cpw_ps_expect(&s, CPW_W_MAX, 0, NULL, 2, 4000000, &x);
    CHECK(cpw_ps_set_max(root, 2, 4000000, why, sizeof why) == CPW_PS_OK, "a real max write ...");
    cpw_ps_read(root, &g);
    CHECK(cpw_ps_same(&g, &x, diff, sizeof diff), "  ... satisfies the expectation");
    CHECK(cpw_ps_set_max(root, 2, 5053000, why, sizeof why) == CPW_PS_OK, "raising it again ...");
    cpw_ps_expect(&g, CPW_W_MAX, 0, NULL, 2, 5053000, &x);
    cpw_ps_read(root, &g);
    CHECK(cpw_ps_same(&g, &x, diff, sizeof diff), "  ... also matches (the minimum comes back with the kernel's own request)");
}

static void t_ps_max_off(void)
{
    fake_cpufreq_cfg c;
    char why[300] = "";
    printf("== t_ps_max_off\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fault("sysfs-max-off-by-mhz");
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_MISMATCH && strstr(why, "highest clock"), "a highest clock that reads 5 MHz off: MISMATCH, naming the highest clock");
    CHECK(strstr(why, "Core 2") != NULL, "  and the core");
}

static void t_ps_refused_unchanged(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state a, b;
    char why[300] = "";
    printf("== t_ps_refused_unchanged\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    cpw_ps_read(root, &a);
    fault("sysfs-eio-unchanged");
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "EIO"), "a write that fails with EIO, value unchanged: REFUSED with the kernel's reason (EIO)");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "EIO"), "  boost likewise");
    fault(NULL);
    cpw_ps_read(root, &b);
    CHECK(cpw_ps_equal(&a, &b), "  and nothing changed");
}

static void t_ps_changed_then_failed(void)
{
    fake_cpufreq_cfg c;
    char why[300] = "";
    printf("== t_ps_changed_then_failed\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fault("sysfs-eio-changed");
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_MISMATCH && strstr(why, "EIO"), "a failed write that changed something: MISMATCH (it also says EIO)");
    CHECK(log_count("scaling_max_freq") == 1, "  the writer stopped at the first failure (1 write, not 2)");
    fault(NULL);
    new_machine(&c);
    fault("sysfs-eio-changed");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_MISMATCH, "  boost likewise: it changed, then failed");
}

static void t_ps_siblings_disagree(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "";
    printf("== t_ps_siblings_disagree\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fake_cpufreq_put(root, "cpufreq/policy11/scaling_max_freq", "4000000\n");
    CHECK(cpw_ps_read(root, &s) == 0 && s.ok == 0 && !strcmp(s.why, "the two threads of core 3 have different highest clocks"), "ok == 0, with the sentence");
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "core 3") && log_count("scaling_max_freq") == 0, "no write is attempted on such a PC; the sentence is the refusal");
}

static void t_ps_passive(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "";
    printf("== t_ps_passive\n");
    fake_cpufreq_defaults(&c);
    c.driver = "amd-pstate"; c.mode = "passive"; c.epp = NULL; c.governor = "schedutil";
    new_machine(&c);
    CHECK(cpw_ps_read(root, &s) == 0 && !s.ok && s.epp_locked && !strcmp(s.epp_why, "EPP is used only in amd_pstate's active mode"), "no EPP file: epp_why \"EPP is used only in amd_pstate's active mode\"");
    CHECK(strstr(s.why, "passive") != NULL, "  and ok == 0 says the mode");
    CHECK(cpw_ps_set_epp(root, "power", why, sizeof why) == CPW_PS_REFUSED && log_count("energy_performance_preference") == 0, "an EPP write is refused, nothing written");
}

static void t_ps_max_top_now(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "", w2[300] = "";
    printf("== t_ps_max_top_now (L14)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    cpw_ps_read(root, &s);
    CHECK(cpw_ps_max_allowed(&s, 3, 5000000, 0, why, sizeof why) == 1 && cpw_ps_max_allowed(&s, 3, 2983319, 0, why, sizeof why) == 1, "boost on: 5000000 and the core's minimum are inside");
    CHECK(cpw_ps_max_allowed(&s, 3, 5100000, 0, why, sizeof why) == 0 && strstr(why, "highest"), "  above the top (5053377): outside, with a reason");
    CHECK(cpw_ps_max_allowed(&s, 3, 100000, 0, w2, sizeof w2) == 0 && strstr(w2, "lowest"), "  below the core's minimum: outside");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_OK, "boost off lowers the top ...");
    cpw_ps_read(root, &s);
    CHECK(s.top_khz[3] == 4201000, "  to the nominal clock");
    CHECK(cpw_ps_max_allowed(&s, 3, 5000000, 0, why, sizeof why) == 0, "now 5000000 is above the top in effect now: outside");
    CHECK(cpw_ps_max_allowed(&s, 3, 5053000, 5053000, why, sizeof why) == 1, "but the core's start value (5053000) is always allowed");
    CHECK(cpw_ps_max_allowed(&s, 3, 4000000, 5053000, why, sizeof why) == 1 && cpw_ps_max_allowed(&s, 99, 4000000, 0, why, sizeof why) == 0, "a value inside is allowed; a core that does not exist is not");
}

static void t_ps_max_above_ceiling(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s, st;
    char why[300] = "";
    int ok;
    printf("== t_ps_max_above_ceiling (kernel source, research B.3; L14)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    cpw_ps_read(root, &s);
    s.req_max_khz[1] = 5000000;   /* the session's record: core 1 started at 5000000 */
    st = s;
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_OK, "boost off");
    CHECK(cpw_ps_set_max(root, 1, 5000000, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "above the highest clock in effect now") && log_count("scaling_max_freq") == 0,
          "a NEW max clock above the boost-off ceiling is refused before any write (L14, in the writer)");
    CHECK(cpw_ps_return_max(root, &st, 1, why, sizeof why) == CPW_PS_OK && log_count("scaling_max_freq\t5000000\tok") == 2, "a RETURN writes the RECORD's start value (5000000) above the boost-off ceiling: accepted and verified (it reads as the ceiling)");
    cpw_ps_read(root, &s);
    CHECK(s.max_khz[1] == 4201000, "  it reads as the ceiling (clamped), not as asked");
    CHECK(cpw_ps_set_boost(root, 1, why, sizeof why) == CPW_PS_OK, "boost on again");
    settle();
    cpw_ps_read(root, &s);
    CHECK(s.max_khz[1] == 5000000 && s.max_khz[0] == 5053000, "  the kernel kept the request: core 1 shows 5000000 now, the others their earlier 5053000");
    all_cores_are(&s, s.max_khz[0], 5053377, &ok);
}

static void t_ps_same_rules(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state a, b;
    char diff[300];
    printf("== t_ps_same_rules (R-6)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    cpw_ps_read(root, &a);
    b = a;
    CHECK(cpw_ps_same(&a, &b, diff, sizeof diff) && cpw_ps_equal(&a, &b), "equal states match");
    b.max_khz[4] += 1000;
    CHECK(cpw_ps_same(&a, &b, diff, sizeof diff) && !cpw_ps_equal(&a, &b), "a highest clock 1000 kHz off still matches (R-6)");
    b.max_khz[4] += 1;
    CHECK(!cpw_ps_same(&a, &b, diff, sizeof diff) && strstr(diff, "Core 4"), "1001 kHz off does not, and the diff names the core");
    b = a; b.boost = 0;
    CHECK(!cpw_ps_same(&a, &b, diff, sizeof diff) && strstr(diff, "boost"), "boost differs: no (exact)");
    b = a; snprintf(b.epp, sizeof b.epp, "power");
    CHECK(!cpw_ps_same(&a, &b, diff, sizeof diff) && strstr(diff, "EPP"), "EPP differs: no (exact)");
    b = a; b.epp_mixed = 1;
    CHECK(!cpw_ps_same(&b, &a, diff, sizeof diff), "a mix of EPP words in what was read: no");
    b = a; b.boost_mixed = 1;
    CHECK(!cpw_ps_same(&b, &a, diff, sizeof diff), "a policy's own boost file that differs from the global switch: no");
    b = a; b.top_khz[1] += 1;
    CHECK(!cpw_ps_same(&a, &b, diff, sizeof diff) && strstr(diff, "top"), "a changed top clock: no (exact)");
    b = a; b.n = 7;
    CHECK(!cpw_ps_same(&a, &b, diff, sizeof diff), "a different number of cores: no");
    b = a; b.ok = 0; snprintf(b.why, sizeof b.why, "the two threads of core 3 have different highest clocks");
    CHECK(!cpw_ps_same(&b, &a, diff, sizeof diff) && strstr(diff, "core 3"), "a state that read back NOT ok never matches (C-1), and the diff says why");
    b = a; snprintf(b.governor, sizeof b.governor, "powersave");
    CHECK(!cpw_ps_same(&b, &a, diff, sizeof diff) && strstr(diff, "governor"), "another program changed the governor: no (I-5c)");
    b = a; snprintf(b.mode, sizeof b.mode, "passive");
    CHECK(!cpw_ps_same(&b, &a, diff, sizeof diff), "the driver mode changed: no (I-5c)");
    b = a; b.floor_khz[2] += 1;
    CHECK(!cpw_ps_same(&b, &a, diff, sizeof diff), "cpuinfo_min_freq changed: no (I-5c)");
    b = a; b.pmax_khz[2] += 1;
    CHECK(!cpw_ps_same(&b, &a, diff, sizeof diff), "amd_pstate_max_freq changed: no (I-5c)");
    {   /* I-5b: another program raised a shown minimum on an untouched core during an EPP write */
        cpw_ps_state x;
        fake_cpufreq_cfg c2;
        fake_cpufreq_defaults(&c2); c2.req_min_khz = 3000000;
        new_machine(&c2);
        cpw_ps_read(root, &a);
        cpw_ps_expect(&a, CPW_W_EPP, 0, "performance", 0, 0, &x);
        b = a; b.smin_khz[5] = 5000000;
        CHECK(!cpw_ps_same(&b, &x, diff, sizeof diff) && strstr(diff, "Core 5"), "a raised shown minimum on an untouched core: no (I-5b)");
        cpw_ps_expect(&a, CPW_W_MAX, 0, NULL, 2, 4000000, &x);
        b = a; b.max_khz[2] = 4000000; b.smin_khz[2] = 3000000; b.smin_khz[4] = 3100000;
        CHECK(!cpw_ps_same(&b, &x, diff, sizeof diff), "and a change of ANOTHER core's minimum in the same write: no");
    }
}

static void t_ps_no_boost_file(void)
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "";
    printf("== t_ps_no_boost_file\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fake_cpufreq_rm(root, "cpufreq/boost");
    CHECK(cpw_ps_read(root, &s) == 0 && s.boost == -1, "no cpufreq/boost: boost == -1");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "boost") && log_count("cpufreq/boost") == 0, "the boost writer refuses, nothing written");
}

static void t_ps_fake_kernel(void)   /* the made-up kernel itself: what it refuses, checked by direct writes through the shim */
{
    fake_cpufreq_cfg c;
    char p[400], b[64];
    int fd, e;
    printf("== t_ps_fake_kernel (the made-up kernel's own errno rules)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
#define WR(rel, text, wantn, wanterr, msg) do { \
        snprintf(p, sizeof p, "%s/sys/devices/system/cpu/%s", root, rel); \
        fd = open(p, O_WRONLY); e = 0; \
        if (fd < 0) e = errno; else { if (write(fd, text, strlen(text)) < 0) e = errno; close(fd); } \
        CHECK(e == (wanterr), msg); (void)wantn; } while (0)
    WR("cpufreq/boost", "2\n", 0, EINVAL, "boost: anything but 0 / 1 is EINVAL");
    WR("cpufreq/policy0/energy_performance_preference", "power\n", 0, EBUSY, "EPP \"power\" under the performance governor: EBUSY");
    WR("cpufreq/policy0/energy_performance_preference", "custom\n", 0, EINVAL, "EPP \"custom\": EINVAL");
    WR("cpufreq/policy0/energy_performance_preference", "turbo\n", 0, EINVAL, "EPP \"turbo\": EINVAL");
    WR("cpufreq/policy0/energy_performance_preference", "performance\n", 0, 0, "EPP \"performance\" under the performance governor: accepted");
    WR("cpufreq/policy0/scaling_max_freq", "abc\n", 0, EINVAL, "scaling_max_freq: junk is EINVAL");
    WR("cpufreq/policy0/scaling_max_freq", "4294967296\n", 0, EINVAL, "  above 2147483647 (and not 4294967295): EINVAL");
    WR("cpufreq/policy0/scaling_max_freq", "1\n", 0, 0, "  1 kHz: accepted (the request is kept, the shown value is clamped)");
    CHECK(policy_val(0, "scaling_max_freq") == 426189, "  and shows cpuinfo_min_freq");
    WR("cpufreq/policy0/scaling_max_freq", "4294967295\n", 0, 0, "  4294967295 = no request");
    CHECK(policy_val(0, "scaling_max_freq") == 5053377, "  and shows the top");
    (void)b;
}

static void t_ps_fake_forbidden(void)   /* NOT in the combined log (it opens forbidden files on purpose) */
{
    fake_cpufreq_cfg c;
    char p[400];
    int fd;
    printf("== t_ps_fake_forbidden (every other write-open under ROOT/sys stays DENIED / FORBIDDEN)\n");
    keep_log = 0;
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/policy0/scaling_governor", root);
    fd = open(p, O_WRONLY);
    CHECK(fd < 0 && errno == EACCES && log_count("scaling_governor\t(open for writing)\tFORBIDDEN") == 1, "scaling_governor: refused and logged FORBIDDEN");
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq", root);
    fd = open(p, O_WRONLY);
    CHECK(fd < 0 && errno == EACCES, "scaling_min_freq: refused");
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/policy0/boost", root);
    fd = open(p, O_WRONLY);
    CHECK(fd < 0 && errno == EACCES, "a policy's own boost file: refused (SRS writes only the global switch)");
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq", root);
    fd = open(p, O_WRONLY);
    CHECK(fd < 0 && errno == EACCES, "cpuN/cpufreq/...: refused (SRS writes through cpufreq/policyN)");
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpu3/online", root);
    fd = open(p, O_WRONLY);
    CHECK(fd < 0 && errno == EACCES && log_count("cpu3/online\t(open for writing)\tDENIED") == 1, "cpuN/online: DENIED by the made-up sysfs's own rule");
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/boost", root);
    fd = open(p, O_WRONLY);
    CHECK(fd >= 0, "cpufreq/boost: opens (nothing is written here)");
    if (fd >= 0) close(fd);
    log_flush();
    keep_log = 1;
}


static void t_ps_one_sibling(void)   /* C-1 */
{
    fake_cpufreq_cfg c;
    cpw_ps_state g;
    char why[300] = "", diff[200];
    printf("== t_ps_one_sibling (C-1: a thread that did not take the write)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fault("sysfs-max-one-sibling");
    CHECK(cpw_ps_set_max(root, 3, 4400000, why, sizeof why) == CPW_PS_MISMATCH && strstr(why, "core 3"), "only cpu3 took the write: MISMATCH, naming core 3 (not OK)");
    fault(NULL);
    cpw_ps_read(root, &g);
    CHECK(!g.ok && g.usable && !cpw_ps_same(&g, &g, diff, sizeof diff), "the state reads not ok, still usable, and never matches (not even itself)");
    new_machine(&c);
    fault("boost-partial-after-3");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_MISMATCH && strstr(why, "EINVAL"), "a boost write that fails half way (3 policies changed): MISMATCH");
    fault(NULL);
    cpw_ps_read(root, &g);
    CHECK(g.boost == 1 && g.boost_mixed, "  the global file still says 1, three policies say 0");
    new_machine(&c);
    fault("boost-unsupported");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "EINVAL"), "boost unsupported: EINVAL, nothing changed: REFUSED");
}

static void t_ps_bounds(void)   /* I-1 */
{
    fake_cpufreq_cfg c;
    cpw_ps_state st;
    char why[300] = "";
    printf("== t_ps_bounds (I-1: never beyond policy15)\n");
    fake_cpufreq_defaults(&c);
    c.ncore = 12;   /* 24 threads: policy16 .. policy23 are not granted */
    new_machine(&c);
    cpw_ps_read(root, &st);
    CHECK(cpw_ps_set_epp(root, "performance", why, sizeof why) == CPW_PS_REFUSED && strstr(why, "policy15") && log_count("energy_performance_preference") == 0, "EPP on a 24-thread PC: refused before any write");
    CHECK(cpw_ps_set_max(root, 5, 4400000, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "cpu17") && log_count("scaling_max_freq") == 0, "core 5 (cpu5 + cpu17): refused before any write");
    CHECK(cpw_ps_return_max(root, &st, 5, why, sizeof why) == CPW_PS_REFUSED && log_count("scaling_max_freq") == 0, "a return is held to the same grant (no write beyond policy15)");
    CHECK(cpw_ps_set_max(root, 40, 4400000, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "does not exist"), "a core that does not exist: refused");
}

static void t_ps_max_lag(void)   /* I-2, I-3 */
{
    fake_cpufreq_cfg c;
    char why[300] = "";
    printf("== t_ps_max_lag (the kernel applies a max clock later)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fault("sysfs-max-lag:30");
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_OK, "a max clock that shows 30 ms late: the writer waits and verifies it");
    CHECK(policy_val(2, "scaling_max_freq") == 4800000 && policy_val(10, "scaling_max_freq") == 4800000, "  both siblings show it");
    new_machine(&c);
    fault("sysfs-max-lag:400");
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_MISMATCH && strstr(why, "highest clock"), "a max clock that does not show within the window: MISMATCH (never silently OK)");
    usleep(450000);   /* let the made-up work queue finish before the tree goes */
    new_machine(&c);
    fault("sysfs-eio-unchanged-after-1,sysfs-max-lag:30");
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_MISMATCH && strstr(why, "after 1 were accepted"), "the second sibling fails after the first was accepted: MISMATCH, never \"nothing changed\" (I-2)");
    usleep(60000);
}

static void t_ps_boost_lag(void)   /* I-3: sysfs-boost-lag in a test */
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "";
    printf("== t_ps_boost_lag\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fault("sysfs-boost-lag:25");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_OK, "boost off, then ...");
    CHECK(cpw_ps_set_boost(root, 1, why, sizeof why) == CPW_PS_OK, "boost on with the kernel's update 25 ms late: OK");
    usleep(40000);
    cpw_ps_read(root, &s);
    CHECK(s.ok && s.max_khz[0] == 5053000 && s.max_khz[7] == 5053000, "  and a moment later the earlier highest clocks are back");
    new_machine(&c);
    fault("sysfs-boost-lag:300");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_OK && cpw_ps_set_boost(root, 1, why, sizeof why) == CPW_PS_OK,
          "a lag longer than the window: the writer cannot tell (a core shown at the ceiling is accepted); the RETURN re-verifies with its record");
    usleep(350000);
    cpw_ps_read(root, &s);
    CHECK(s.ok && s.max_khz[3] == 5053000, "  the clocks do come back");
}

static void t_ps_epp_noncon(void)   /* I-4 */
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "", w[80];
    printf("== t_ps_epp_noncon (EPP only from and to words SRS can put back)\n");
    fake_cpufreq_defaults(&c);
    c.governor = "powersave"; c.epp = "dynamic(profile:balance_performance)";
    new_machine(&c);
    cpw_ps_read(root, &s);
    CHECK(s.epp_locked && strstr(s.epp_why, "not one SRS can put back"), "a start EPP of dynamic(profile:x): EPP changes are locked, with the reason");
    CHECK(cpw_ps_set_epp(root, "power", why, sizeof why) == CPW_PS_REFUSED && strstr(why, "put back") && log_count("energy_performance_preference") == 0, "  refused, nothing written");
    fake_cpufreq_defaults(&c);
    c.governor = "powersave"; c.epp = "balance_performance";
    new_machine(&c);
    CHECK(cpw_ps_set_epp(root, "default", why, sizeof why) == CPW_PS_REFUSED && cpw_ps_set_epp(root, "dynamic", why, sizeof why) == CPW_PS_REFUSED &&
          cpw_ps_set_epp(root, "custom", why, sizeof why) == CPW_PS_REFUSED && log_count("energy_performance_preference") == 0, "default, dynamic and custom are refused before any write, though the kernel lists them");
    CHECK(strstr(why, "custom") != NULL, "  with the word in the sentence");
    CHECK(cpw_ps_set_epp(root, "power", why, sizeof why) == CPW_PS_OK, "a concrete word is fine");
    {   /* the made-up kernel shows EPP the kernel's way (checked by direct writes) */
        char p[400];
        int fd;
        snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpufreq/policy0/energy_performance_preference", root);
        fd = open(p, O_WRONLY); if (fd >= 0) { if (write(fd, "default\n", 8) < 0) { } close(fd); }
        policy_word(0, "energy_performance_preference", w, sizeof w);
        CHECK(!strcmp(w, "balance_performance"), "the fake: a written \"default\" reads back as the word of its value (never \"default\")");
        fd = open(p, O_WRONLY); if (fd >= 0) { if (write(fd, "dynamic\n", 8) < 0) { } close(fd); }
        policy_word(0, "energy_performance_preference", w, sizeof w);
        CHECK(!strcmp(w, "dynamic(profile:balance_performance)"), "the fake: \"dynamic\" reads back as dynamic(profile:...)");
        policy_word(0, "energy_performance_available_preferences", w, sizeof w);
        CHECK(!strncmp(w, "default performance balance_performance balance_power power custom dynamic", 70), "the fake: the available list is the kernel's seven words");
    }
}

static void t_ps_return(void)   /* I-6, N-1, N-2 */
{
    fake_cpufreq_cfg c;
    cpw_ps_state g, st;
    char why[300] = "";
    printf("== t_ps_return (a return is never refused for a half-changed state; it writes only the record)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    cpw_ps_read(root, &st);   /* the session's start record */
    fault("sysfs-max-one-sibling");
    CHECK(cpw_ps_set_max(root, 3, 4400000, why, sizeof why) == CPW_PS_MISMATCH, "a partial max write leaves core 3's threads different");
    fault(NULL);
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "core 3") && log_count("cpufreq/boost") == 0, "a NEW change on such a state is refused (the sentence names core 3)");
    CHECK(cpw_ps_set_max(root, 2, 4400000, why, sizeof why) == CPW_PS_REFUSED, "  a new max clock on another core too");
    CHECK(cpw_ps_return_max(root, &st, 3, why, sizeof why) == CPW_PS_OK, "the RETURN writes the RECORD's start value to both siblings: repaired, OK");
    CHECK(policy_val(3, "scaling_max_freq") == 5053000 && policy_val(11, "scaling_max_freq") == 5053000, "  cpu3 and cpu11 show it");
    cpw_ps_read(root, &g);
    CHECK(g.ok, "  the state reads ok again");
    CHECK(cpw_ps_set_boost(root, 0, why, sizeof why) == CPW_PS_OK, "and new changes work again");
    /* N-1: two half-changed cores returned one by one: the first return WROTE but reports not clean, the loop goes on, the last is OK */
    new_machine(&c);
    cpw_ps_read(root, &st);
    fake_cpufreq_put(root, "cpufreq/policy3/scaling_max_freq", "4400000\n");
    fake_cpufreq_put(root, "cpufreq/policy5/scaling_max_freq", "4300000\n");
    CHECK(cpw_ps_return_max(root, &st, 3, why, sizeof why) == CPW_PS_MISMATCH && strstr(why, "core 5") && policy_val(3, "scaling_max_freq") == 5053000 && policy_val(11, "scaling_max_freq") == 5053000,
          "two cores half-changed: the first return WROTE both siblings of core 3 and says MISMATCH naming core 5 (written, state not clean)");
    CHECK(cpw_ps_return_max(root, &st, 5, why, sizeof why) == CPW_PS_OK && policy_val(5, "scaling_max_freq") == 5053000 && policy_val(13, "scaling_max_freq") == 5053000,
          "  the loop goes on: the second return is OK, the whole state is clean");
    /* a boost return is written even while a core is half-changed */
    new_machine(&c);
    cpw_ps_read(root, &st);
    st.boost = 0;   /* a record that started with boost off */
    fault("sysfs-max-one-sibling");
    cpw_ps_set_max(root, 3, 4400000, why, sizeof why);
    fault(NULL);
    cpw_ps_return_boost(root, &st, why, sizeof why);
    CHECK(log_count("cpufreq/boost\t0\tok") == 1, "a boost return is WRITTEN even while a core is half-changed (the verdict is not OK there)");
    /* N-2: no free value; the record is the only source */
    new_machine(&c);
    cpw_ps_read(root, &st);
    st.req_max_khz[2] = 4400000;
    CHECK(cpw_ps_return_max(root, &st, 2, why, sizeof why) == CPW_PS_OK && policy_val(2, "scaling_max_freq") == 4400000 && policy_val(10, "scaling_max_freq") == 4400000 && log_count("scaling_max_freq") == 2,
          "the return writes exactly the record's value (there is no value parameter)");
    CHECK(cpw_ps_return_max(root, NULL, 2, why, sizeof why) == CPW_PS_IOERR && cpw_ps_return_epp(root, NULL, why, sizeof why) == CPW_PS_IOERR && cpw_ps_return_boost(root, NULL, why, sizeof why) == CPW_PS_IOERR && log_count("scaling_max_freq") == 2 && log_count("cpufreq/boost") == 0,
          "no record: nothing is written");
    st.n = 7;
    CHECK(cpw_ps_return_max(root, &st, 2, why, sizeof why) == CPW_PS_IOERR && strstr(why, "does not fit"), "a record from another PC (7 cores): nothing is written");
    /* N-2 + concern 1: a boost-on return is checked EXACTLY against the record's requests */
    new_machine(&c);
    cpw_ps_read(root, &st);
    st.req_max_khz[1] = 4000000;
    cpw_ps_set_boost(root, 0, why, sizeof why);
    fault("sysfs-max-lost-on-boost");
    CHECK(cpw_ps_return_boost(root, &st, why, sizeof why) == CPW_PS_MISMATCH && strstr(why, "highest clock"), "boost back on under 'the request is lost': the record catches it (MISMATCH) - the new-change boost-on could not");
    usleep(40000);
}

static void t_ps_epp_lock_all(void)   /* N-3 */
{
    fake_cpufreq_cfg c;
    cpw_ps_state s, st;
    char why[300] = "", w[80];
    printf("== t_ps_epp_lock_all (the EPP lock is judged on EVERY policy)\n");
    fake_cpufreq_defaults(&c);
    c.governor = "powersave"; c.epp = "balance_performance";
    new_machine(&c);
    fake_cpufreq_put(root, "cpufreq/policy5/energy_performance_preference", "dynamic(profile:balance_performance)\n");
    cpw_ps_read(root, &s);
    CHECK(s.epp_locked && !s.epp_lock_gov && strstr(s.epp_why, "policy5") && strstr(s.epp_why, "dynamic(profile"), "policy5 reads dynamic(profile:x): EPP is locked for the whole PC, the sentence names policy5");
    CHECK(cpw_ps_set_epp(root, "performance", why, sizeof why) == CPW_PS_REFUSED && cpw_ps_set_epp(root, "power", why, sizeof why) == CPW_PS_REFUSED && log_count("energy_performance_preference") == 0,
          "performance and power are both refused, nothing written (the lock is not passed with \"performance\")");
    /* mixed concrete words: allowed, and the return puts each policy's own word back */
    new_machine(&c);
    fake_cpufreq_put(root, "cpufreq/policy5/energy_performance_preference", "power\n");
    cpw_ps_read(root, &st);
    CHECK(st.epp_mixed && !st.epp_locked && st.epp_code[5][0] == 3 && st.epp_code[0][0] == 1, "policy5 = power, the others balance_performance: mixed, not locked, each policy's word recorded");
    CHECK(cpw_ps_set_epp(root, "balance_power", why, sizeof why) == CPW_PS_OK, "a change is allowed (the return can put each word back)");
    policy_word(5, "energy_performance_preference", w, sizeof w);
    CHECK(!strcmp(w, "balance_power"), "  every policy now reads balance_power");
    CHECK(cpw_ps_return_epp(root, &st, why, sizeof why) == CPW_PS_OK, "the return writes each policy's OWN start word ...");
    policy_word(5, "energy_performance_preference", w, sizeof w);
    CHECK(!strcmp(w, "power"), "  policy5 reads power again");
    policy_word(0, "energy_performance_preference", w, sizeof w);
    CHECK(!strcmp(w, "balance_performance"), "  and the others balance_performance again");
    cpw_ps_read(root, &s);
    CHECK(s.epp_mixed && cpw_ps_equal(&s, &st), "  the whole state is as at the start");
}

static void t_ps_folder_link(void)   /* M-b */
{
    fake_cpufreq_cfg c;
    cpw_ps_state before, after;
    char why[300] = "";
    printf("== t_ps_folder_link (a link in place of a policy FOLDER is not followed)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fake_cpufreq_rename(root, "cpufreq/policy0", "cpufreq/policy0.real");
    fake_cpufreq_symlink(root, "cpufreq/policy0", "policy1");
    cpw_ps_read(root, &before);
    CHECK(cpw_ps_set_max(root, 0, 4800000, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "ENOTDIR") && log_count("scaling_max_freq") == 0, "policy0 is a link to policy1: not opened (ENOTDIR), nothing written, the sentence says so");
    cpw_ps_read(root, &after);
    CHECK(cpw_ps_equal(&before, &after), "  and policy1 did not change");
}

static void t_ps_bound_unknown(void)   /* I-7 */
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    char why[300] = "";
    int i;
    printf("== t_ps_bound_unknown (L14 in the writer; fail closed)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    CHECK(cpw_ps_set_max(root, 2, 1000000, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "below") && log_count("scaling_max_freq") == 0, "a new max below the core's lowest clock: refused before any write");
    CHECK(cpw_ps_set_max(root, 2, 5100000, why, sizeof why) == CPW_PS_REFUSED && strstr(why, "above") && log_count("scaling_max_freq") == 0, "  above the top: refused");
    for (i = 0; i < 16; i++) { char r[80]; snprintf(r, sizeof r, "cpufreq/policy%d/amd_pstate_lowest_nonlinear_freq", i); fake_cpufreq_rm(root, r); }
    cpw_ps_read(root, &s);
    CHECK(s.ok && s.min_khz[0] == 0 && !cpw_ps_max_allowed(&s, 0, 1, 0, why, sizeof why) && !cpw_ps_max_allowed(&s, 0, 4800000, 0, why, sizeof why),
          "no amd_pstate_lowest_nonlinear_freq: nothing is allowed (fails closed), not even a sane value");
    CHECK(cpw_ps_max_allowed(&s, 0, 4800000, 4800000, why, sizeof why) == 1, "  except the start value");
    CHECK(cpw_ps_set_max(root, 2, 4800000, why, sizeof why) == CPW_PS_REFUSED && log_count("scaling_max_freq") == 0, "  the writer refuses a new change there");
    s.req_max_khz[2] = 4800000;
    CHECK(cpw_ps_return_max(root, &s, 2, why, sizeof why) == CPW_PS_OK, "  the return still writes the record's value");
}

static void t_ps_default_min(void)   /* I-3 */
{
    fake_cpufreq_cfg c;
    cpw_ps_state s;
    printf("== t_ps_default_min (no minimum request: lowest_nonlinear, as amd_pstate_verify)\n");
    fake_cpufreq_defaults(&c);
    c.req_min_khz = 0;
    new_machine(&c);
    cpw_ps_read(root, &s);
    CHECK(s.smin_khz[0] == 2983319 && s.smin_khz[7] == 2983319, "the shown minimum is amd_pstate_lowest_nonlinear_freq");
}

static void t_ps_symlink(void)   /* M-1 */
{
    fake_cpufreq_cfg c;
    char why[300] = "";
    printf("== t_ps_symlink (no link is followed)\n");
    fake_cpufreq_defaults(&c);
    new_machine(&c);
    fake_cpufreq_rm(root, "cpufreq/policy0/scaling_max_freq");
    fake_cpufreq_symlink(root, "cpufreq/policy0/scaling_max_freq", "../policy1/scaling_max_freq");
    CHECK(cpw_ps_set_max(root, 0, 4800000, why, sizeof why) != CPW_PS_OK && log_count("scaling_max_freq\t") == 0, "a link in place of policy0/scaling_max_freq: not opened (ELOOP), nothing written");
    CHECK(strstr(why, "ELOOP") != NULL || strstr(why, "scaling_max_freq") != NULL, "  and the sentence says so");
}

typedef void (*test_fn)(void);
static const struct { const char *name; test_fn fn; } TESTS[] = {
    { "t_ps_epp_word_ok", t_ps_epp_word_ok }, { "t_ps_read", t_ps_read }, { "t_ps_boost", t_ps_boost }, { "t_ps_expect_boost", t_ps_expect_boost },
    { "t_ps_expect_boost_lost", t_ps_expect_boost_lost }, { "t_ps_epp_locked", t_ps_epp_locked }, { "t_ps_epp_ok", t_ps_epp_ok },
    { "t_ps_epp_unknown", t_ps_epp_unknown }, { "t_ps_max_ok", t_ps_max_ok }, { "t_ps_expect_max", t_ps_expect_max }, { "t_ps_max_off", t_ps_max_off },
    { "t_ps_refused_unchanged", t_ps_refused_unchanged }, { "t_ps_changed_then_failed", t_ps_changed_then_failed },
    { "t_ps_siblings_disagree", t_ps_siblings_disagree }, { "t_ps_passive", t_ps_passive }, { "t_ps_max_top_now", t_ps_max_top_now },
    { "t_ps_max_above_ceiling", t_ps_max_above_ceiling }, { "t_ps_same_rules", t_ps_same_rules }, { "t_ps_no_boost_file", t_ps_no_boost_file },
    { "t_ps_one_sibling", t_ps_one_sibling }, { "t_ps_bounds", t_ps_bounds }, { "t_ps_max_lag", t_ps_max_lag }, { "t_ps_boost_lag", t_ps_boost_lag },
    { "t_ps_epp_noncon", t_ps_epp_noncon }, { "t_ps_epp_lock_all", t_ps_epp_lock_all }, { "t_ps_folder_link", t_ps_folder_link }, { "t_ps_return", t_ps_return }, { "t_ps_bound_unknown", t_ps_bound_unknown }, { "t_ps_default_min", t_ps_default_min },
    { "t_ps_symlink", t_ps_symlink }, { "t_ps_fake_kernel", t_ps_fake_kernel }, { "t_ps_fake_forbidden", t_ps_fake_forbidden },
};

int main(int argc, char **argv)
{
    const char *only = NULL, *copy = NULL, *tmp = getenv("TMPDIR");
    size_t i;
    char cmd[500];
    for (i = 1; i < (size_t)argc; i++) {
        if (!strcmp(argv[i], "--only") && i + 1 < (size_t)argc) only = argv[++i];
        else if (!strcmp(argv[i], "--copy-log") && i + 1 < (size_t)argc) copy = argv[++i];
    }
    unsetenv("VK_LOADER_DRIVERS_DISABLE");
    setenv("SRS_TESTING", "1", 1);
    snprintf(base, sizeof base, "%s/srs-ps.XXXXXX", tmp && tmp[0] == '/' ? tmp : "/tmp");
    if (!mkdtemp(base)) { perror("mkdtemp"); return 2; }
    snprintf(logf_, sizeof logf_, "%s/writes.log", base);
    snprintf(alllog, sizeof alllog, "%s/all.log", base);
    setenv("FAKE_SYSFS_LOG", logf_, 1);
    for (i = 0; i < sizeof TESTS / sizeof *TESTS; i++)
        if (!only || !strcmp(only, TESTS[i].name)) TESTS[i].fn();
    log_flush();
    {
        char *l = slurp(alllog);
        if (strstr(l, "BLOCKED")) { fails++; printf("  FAIL  the log has a BLOCKED line\n"); }
        free(l);
    }
    if (copy) { snprintf(cmd, sizeof cmd, "cp '%s' '%s'", alllog, copy); if (system(cmd)) fails++; }
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    if (system(cmd)) { /* leave it */ }
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
