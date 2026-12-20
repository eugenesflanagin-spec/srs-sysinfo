/* tests/cpu_checks_unit.c - cpu_checks.c, the CPU checks runner, Boost by core count and Clock stretch & frequency (SRS 4.0, chain C tasks 6 and 7), on
 * made-up hardware only: a 2 core x 2 thread /sys under a scratch root (SRS_TEST_SYSFS_ROOT), a made-up ryzen_smu folder
 * (SRS_RSMU_DIR), a made-up kernel log (SRS_TEST_CPUSEE_KMSG) and scratch HOME / XDG_STATE_HOME / XDG_RUNTIME_DIR /
 * XDG_CACHE_HOME. Every load is short: under 1 s per step (SRS_TEST_CPUSEE_SECS=0.8), and C's own worker under 1 s.
 *
 *   LD_PRELOAD=dist/test/fake-sysfs.so dist/test/cpu-checks-unit      (make test-cpu-see runs it so)
 *
 * Real: load_gate.c, run_record.c (the lock files), core_test.c (ctest_run), cpu_mon.c, mce_monitor.c. Stand-ins (their own
 * tests cover them): burn_active (it also records whether cpu-check.lock was held when lg_blocked probed it: it is the
 * first row lg_blocked(LG_CPU_CHECK) looks at), gpu_busy, gtr_running, and bench_lock_other (the "PID test" file at
 * SRS_TEST_BENCH_LOCK, held when that PID is alive and not this process). Lock holders are child processes, killed by
 * their recorded PID.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_checks.h"
#include "cpu_loads.h"
#include "run_record.h"
#include "runcond.h"   /* 4.3 Task 36 fix round 1: Efficiency's own run conditions */
#include "sec.h"
#include "tjson.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <sched.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* task 9: cpu_mon.c's PM-table fallback asks SRS's GPU service through gpu_tune.c's gtune_bd_send, which this unit does not
   link; in its test mode (SRS_TESTING=1, no test socket) the client refuses before it would send anything. A stand-in: no socket */
int gtune_bd_send(const char *sock, const char *req, int wait_ms, char **reply);
int gtune_bd_send(const char *sock, const char *req, int wait_ms, char **reply) { (void)sock; (void)req; (void)wait_ms; *reply = NULL; return -1; }

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 1e-6)

/* the report goes through sec_core.c's text output; its section registry is not part of this test */
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1],
               sec_bus[1], sec_siv[1];

/* ---- stand-ins for load_gate.c's probes ---- */
static int g_burn_calls, g_burn_saw_lock;
int burn_active(void)
{
    g_burn_calls++;
    g_burn_saw_lock = rr_lock_busy("cpu-check.lock");   /* the first row lg_blocked(LG_CPU_CHECK) probes */
    return 0;
}
int gpu_busy(void) { return 0; }
int gtr_running(int *pid, char *run, size_t rn) { if (pid) *pid = 0; if (rn) run[0] = 0; return 0; }
int bench_lock_other(char *who, size_t wn, int *pid)
{
    const char *p = getenv("SRS_TEST_BENCH_LOCK");
    char test[64] = "";
    int other = 0;
    FILE *f;
    if (!p || !(f = fopen(p, "r"))) return 0;
    if (fscanf(f, "%d %63s", &other, test) < 1) other = 0;
    fclose(f);
    if (other <= 0 || other == getpid() || kill(other, 0)) return 0;
    if (who && wn) snprintf(who, wn, "%s", test);
    if (pid) *pid = other;
    return 1;
}

static char base[200], root[260], pmd[260], kmsg[260], fakelog[260], benchlock[260];

static double mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static void nap(double s)
{
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&ts, &ts) && errno == EINTR) { }
}

static void put(const char *rel, const char *text)   /* under root, parents created */
{
    char p[600], *s;
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", root, rel);
    for (s = p + strlen(root) + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(p, 0755); *s = '/'; }
    if ((f = fopen(p, "w"))) { fputs(text, f); fputc('\n', f); fclose(f); }
}

/* 2 cores x 2 threads: core 0 = CPUs 0,2 (rank 166), core 1 = CPUs 1,3 (rank 231: CPPC order is core 1, then core 0) */
static void mktree(void)
{
    static const char *sib[4] = { "0,2", "1,3", "0,2", "1,3" };
    char p[200];
    int i;
    for (i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/core_id", i);              put(p, i % 2 ? "1" : "0");
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/physical_package_id", i);  put(p, "0");
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/die_id", i);               put(p, "0");
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", i); put(p, sib[i]);
        snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);      put(p, i % 2 ? "5100000" : "4900000");
    }
    put("sys/devices/system/cpu/cpu0/cpufreq/amd_pstate_prefcore_ranking", "166");
    put("sys/devices/system/cpu/cpu1/cpufreq/amd_pstate_prefcore_ranking", "231");
    /* the boost targets: nominal_freq 3600 MHz (a 100 MHz-basis figure) at nominal_perf 120; highest_perf 166 / 231 */
    put("sys/devices/system/cpu/cpu0/acpi_cppc/nominal_freq", "3600");
    put("sys/devices/system/cpu/cpu0/acpi_cppc/nominal_perf", "120");
    put("sys/devices/system/cpu/cpu0/cpufreq/amd_pstate_highest_perf", "166");
    put("sys/devices/system/cpu/cpu1/cpufreq/amd_pstate_highest_perf", "231");
    put("sys/class/hwmon/hwmon3/name", "k10temp");
    put("sys/class/hwmon/hwmon3/temp1_label", "Tctl");
    put("sys/class/hwmon/hwmon3/temp1_input", "63000");
}

static void mkpm_at(const char *pmd);
static void mkpm(void) { mkpm_at(pmd); }
static void mkpm_at(const char *pmd)   /* a made-up ryzen_smu folder: a 0x540104 table with values at the map's indexes */
{
    char p[400];
    FILE *f;
    unsigned ver = 0x540104;
    float t[1024];
    int i;
    for (i = 0; i < 1024; i++) t[i] = -777.0f;
    t[2] = 142; t[3] = 53; t[8] = 108; t[9] = 49; t[10] = 90; t[11] = 71; t[61] = 161; t[62] = 72; t[63] = 73;
    t[52] = 1.052f; t[57] = 1.057f; t[268] = 1.268f; t[271] = 1.271f; t[275] = 1.275f; t[70] = 2000; t[74] = 1500; t[78] = 3000;
    for (i = 0; i < 8; i++) { t[301 + i] = 1.0f + i / 100.0f; t[309 + i] = 40.0f + i; t[317 + i] = 4.5f + i / 10.0f; t[325 + i] = 4.5f + i / 10.0f; }
    mkdir(pmd, 0755);
    snprintf(p, sizeof p, "%s/pm_table", pmd);         if ((f = fopen(p, "wb"))) { fwrite(t, 4, 1024, f); fclose(f); }
    snprintf(p, sizeof p, "%s/pm_table_version", pmd); if ((f = fopen(p, "wb"))) { fwrite(&ver, 4, 1, f); fclose(f); }
    snprintf(p, sizeof p, "%s/codename", pmd);         if ((f = fopen(p, "w"))) { fputs("20\n", f); fclose(f); }
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "r");
    char *b;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    rewind(f);
    b = malloc((size_t)n + 1);
    if (b) { b[fread(b, 1, (size_t)n, f)] = 0; }
    fclose(f);
    return b;
}

static void append(const char *path, const char *text)
{
    FILE *f = fopen(path, "a");
    if (f) { fputs(text, f); fclose(f); }
}

/* a child that holds the run lock NAME (rr_lock_take) until killed; its PID. Fork only while this process holds no
   cpu-check.lock descriptor (the child would inherit it) */
static pid_t hold_lock(const char *name)
{
    int fd[2];
    char c = 0;
    pid_t pid;
    if (pipe(fd)) return -1;
    pid = fork();
    if (pid == 0) {
        int l = rr_lock_take(name);
        close(fd[0]);
        c = l >= 0 ? 'y' : 'n';
        if (write(fd[1], &c, 1) != 1) _exit(1);
        for (;;) pause();
    }
    close(fd[1]);
    if (pid < 0 || read(fd[0], &c, 1) != 1 || c != 'y') {
        close(fd[0]);
        if (pid > 0) { kill(pid, SIGKILL); waitpid(pid, NULL, 0); }
        return -1;
    }
    close(fd[0]);
    return pid;
}

static void unhold(pid_t pid)   /* kills only the child this test started, by its recorded PID */
{
    if (pid > 0) { kill(pid, SIGKILL); waitpid(pid, NULL, 0); }
}

/* tick until the check ends (at most max_s); 1 = ended. st holds the final status */
static int run_to_end(cpk_status *st, double max_s)
{
    double t0 = mono();
    while (cpk_tick(st)) {
        if (mono() - t0 > max_s) return 0;
        nap(0.05);
    }
    return 1;
}

static int lock_free(void)   /* cpu-check.lock can be taken now (and is let go again) */
{
    int fd = rr_lock_take("cpu-check.lock");
    if (fd < 0) return 0;
    close(fd);
    return 1;
}

static int idx_of_core(const cpm_sample *s, int core)
{
    int i;
    for (i = 0; i < s->ncore; i++) if (s->core[i] == core) return i;
    return -1;
}

static void cfg_boost(cpk_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->kind = CPK_BOOST;
}

/* ---------------------------------------------------------------- pure */

static void t_cpk_cppc_order(void)
{
    cpm_sample s;
    int order[CT_MAX_CORES], n;
    static const int rank[4] = { 166, 236, 231, 166 };
    int i;
    memset(&s, 0, sizeof s);
    s.ncore = 4;
    for (i = 0; i < 4; i++) { s.core[i] = i; s.rank[i] = rank[i]; }
    n = cpk_cppc_order(&s, order);
    CHECK(n == 4 && order[0] == 1 && order[1] == 2 && order[2] == 0 && order[3] == 3,
          "t_cpk_cppc_order: ranks {166, 236, 231, 166} give 1, 2, 0, 3 (ties by core number)");
    s.rank[2] = -1;
    n = cpk_cppc_order(&s, order);
    CHECK(n == 4 && order[0] == 1 && order[1] == 0 && order[2] == 3 && order[3] == 2, "t_cpk_cppc_order: a core with no rank goes last");
}

static void pt(cpk_point *p, int step, int load, int c0, int c1, int b0, int b1, double tctl, int mce)
{
    memset(p, 0, sizeof *p);
    p->step = step;
    p->load = load;
    p->s.ncore = 2;
    p->s.core[0] = 0; p->s.core[1] = 1;
    p->s.cur_mhz[0] = c0; p->s.cur_mhz[1] = c1;
    p->busy[0] = (unsigned char)b0; p->busy[1] = (unsigned char)b1;
    p->nbusy = b0 + b1;
    p->s.tctl = tctl;
    p->s.limiter = CPM_LIM_UNKNOWN;
    p->mce = mce;
    p->work_mhz[0] = p->work_mhz[1] = -1;
}

static void t_cpk_boost_rows(void)
{
    cpk_point p[8];
    cpk_boost_row r[4];
    int n;
    pt(&p[0], 1, CL_INT, 4000, 5000, 0, 1, 70, 0);
    pt(&p[1], 1, CL_INT, 4100, 4900, 0, 1, 72, 0);
    pt(&p[2], 2, CL_INT, 4800, 4700, 1, 1, 74, 0);
    pt(&p[3], 2, CL_INT, 4600, 4900, 1, 1, 76, 0);
    pt(&p[4], 3, CL_INT, 4500, 4500, 1, 1, 80, 2);
    pt(&p[5], 3, CL_INT, 4400, 4500, 1, 1, 80, 0);
    pt(&p[6], 3, -1, 900, 900, 1, 1, 50, 0);   /* the step's end marker: not under load, its clocks never count */
    p[6].wrong = 1;
    n = cpk_boost_rows(p, 7, r, 4);
    CHECK(n == 3, "t_cpk_boost_rows: 3 steps give 3 rows");
    CHECK(r[0].nbusy == 1 && NEAR(r[0].avg_mhz, 4950) && NEAR(r[0].min_mhz, 4900),
          "t_cpk_boost_rows: step 1 = Core 1 only: average 4950, lowest 4900 (the idle core's clock not counted)");
    CHECK(r[1].nbusy == 2 && NEAR(r[1].avg_mhz, 4750) && NEAR(r[1].min_mhz, 4600), "t_cpk_boost_rows: step 2: average 4750, lowest 4600");
    CHECK(r[2].nbusy == 2 && NEAR(r[2].avg_mhz, 4475) && NEAR(r[2].min_mhz, 4400),
          "t_cpk_boost_rows: step 3: average 4475, lowest 4400 (the idle end marker's 900 MHz not counted)");
    CHECK(NEAR(r[0].thm, 71) && NEAR(r[2].thm, 80), "t_cpk_boost_rows: Tctl averaged under load");
    CHECK(r[2].mce == 2 && r[0].mce == 0 && r[1].mce == 0, "t_cpk_boost_rows: a point with mce > 0 counts in its row");
    CHECK(r[2].wrong == 1 && r[0].wrong == 0 && r[1].wrong == 0, "t_cpk_boost_rows: the wrong result marks its step's row");
    CHECK(r[0].vcore == -1 && r[0].ppt == -1 && r[0].limiter == CPM_LIM_UNKNOWN, "t_cpk_boost_rows: no PM table: VCORE, PPT not read (-1), limiter unknown");
    /* the PM table's effective clock wins over cpufreq when it is read */
    p[0].s.pm_ok = 1;
    p[0].s.pm.chave[CPMC_CLK_EFF][1] = CPM_OK;
    p[0].s.pm.c[CPMC_CLK_EFF][1] = 5.2;
    p[1].mce = p[0].mce = -1;
    n = cpk_boost_rows(p, 2, r, 4);
    CHECK(n == 1 && NEAR(r[0].avg_mhz, 5050) && NEAR(r[0].min_mhz, 4900), "t_cpk_boost_rows: the PM effective clock is used when read (5200 with 4900)");
    CHECK(r[0].mce == -1, "t_cpk_boost_rows: machine checks not watched stay -1, never 0");
    CHECK(cpk_boost_rows(p, 7, r, 2) == 2, "t_cpk_boost_rows: at most max rows");
    /* fix round 1: a part of the step not watched is never 0; errors seen with a part not watched are "at least" */
    pt(&p[0], 1, CL_INT, 4000, 5000, 0, 1, 70, 0);
    pt(&p[1], 1, CL_INT, 4000, 5000, 0, 1, 70, -1);
    n = cpk_boost_rows(p, 2, r, 4);
    CHECK(n == 1 && r[0].mce == -1 && !r[0].mce_missed, "t_cpk_boost_rows: 0 then not watched: the row is -1 (not watched), never 0");
    p[0].mce = 2;
    n = cpk_boost_rows(p, 2, r, 4);
    CHECK(n == 1 && r[0].mce == 2 && r[0].mce_missed, "t_cpk_boost_rows: 2 seen, then not watched: 2, marked \"at least\"");
    p[1].mce = 1; p[1].mce_boundary = 1;
    n = cpk_boost_rows(p, 2, r, 4);
    CHECK(n == 1 && r[0].mce == 3 && r[0].mce_boundary && !r[0].mce_missed, "t_cpk_boost_rows: a point's boundary mark reaches its row");
    pt(&p[0], 1, CL_INT, 4000, 5000, 0, 1, 70, 0);
    pt(&p[1], 1, -1, 900, 900, 0, 1, 50, 0);
    p[1].stopped_early = 1;
    pt(&p[2], 2, -1, 900, 900, 1, 1, 50, 0);
    p[2].did_not_run = 1;
    n = cpk_boost_rows(p, 3, r, 4);
    CHECK(n == 2 && r[0].stopped_early && !r[0].did_not_run && r[1].did_not_run && !r[1].stopped_early,
          "t_cpk_boost_rows: \"stopped early\" and \"did not run\" reach their rows");
}

/* ---------------------------------------------------------------- the runner */

static int no_blocked(void)
{
    char *t = slurp(fakelog), *l;
    int ok = !t || !strstr(t, "BLOCKED");
    for (l = t; !ok && l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
        if (!strncmp(strchr(l, '\t') ? strchr(l, '\t') : l, "\t", 1) && strstr(l, "BLOCKED") && strstr(l, "BLOCKED") < (strchr(l, '\n') ? strchr(l, '\n') : l + strlen(l)))
            printf("        fake log: %.*s\n", (int)(strchr(l, '\n') ? strchr(l, '\n') - l : (long)strlen(l)), l);
    free(t);
    return ok;
}

static void t_cpk_run_short(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_boost_row r[4];
    char why[200] = "";
    int i, rc, ok1 = 1, ok2 = 1, n1 = 0, n2 = 0, rows;
    cfg_boost(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_run_short: CPK_BOOST starts");
    if (rc) { printf("        why: %s\n", why); return; }
    CHECK(cpk_active() == 1, "t_cpk_run_short: cpk_active while it runs");
    CHECK(run_to_end(&st, 15), "t_cpk_run_short: ends");
    CHECK(st.nsteps == 2 && st.stopped == 0 && st.wrong == 0, "t_cpk_run_short: 2 steps, not stopped, no wrong result");
    CHECK(st.npts >= 2, "t_cpk_run_short: npts >= 2");
    for (i = 0; i < st.npts; i++) {
        const cpk_point *p = &st.pts[i];
        int a = idx_of_core(&p->s, 1), b = idx_of_core(&p->s, 0);
        if (p->load < 0) continue;
        if (p->step == 1) { n1++; if (p->nbusy != 1 || a < 0 || !p->busy[a] || (b >= 0 && p->busy[b])) ok1 = 0; }
        else if (p->step == 2) { n2++; if (p->nbusy != 2 || a < 0 || b < 0 || !p->busy[a] || !p->busy[b]) ok2 = 0; }
        else ok1 = ok2 = 0;
    }
    CHECK(n1 > 0 && ok1, "t_cpk_run_short: step 1's points: busy = Core 1 only (the higher CPPC rank)");
    CHECK(n2 > 0 && ok2, "t_cpk_run_short: step 2's points: busy = Core 1 and Core 0");
    rows = cpk_boost_rows(st.pts, st.npts, r, 4);
    CHECK(rows == 2 && r[0].nbusy == 1 && r[1].nbusy == 2, "t_cpk_run_short: 2 rows, 1 then 2 busy cores");
    CHECK(rows == 2 && r[0].avg_mhz > 0 && r[0].vcore > 0 && r[0].thm > 62 && r[0].mce == 0 && r[0].wrong == 0,
          "t_cpk_run_short: row 1 has a clock, VCORE and Tctl from the made-up PM table / k10temp, no machine check");
    CHECK(rows == 2 && NEAR(r[0].ppt, 53.0), "t_cpk_run_short: PPT is read through cpm_get (confirmed at C-1): 53 W of the made-up table");
    CHECK(no_blocked(), "t_cpk_run_short: no BLOCKED in the fake log");
    CHECK(cpk_active() == 0 && lock_free(), "t_cpk_run_short: after the end, cpu-check.lock is let go");
    CHECK(strstr(st.status, "Boost by core count") != NULL, "t_cpk_run_short: the status names the check");
    {   /* the run record: the boost key with 2 rows; another check's key kept */
        char p[600], *j = NULL;
        const char *v;
        rr_state_path(p, sizeof p, "cpu-check-run.json", 0);
        j = slurp(p);
        v = j ? tj_key(j, "boost") : NULL;
        CHECK(v && tj_at(tj_key(v, "rows"), 1) && !tj_at(tj_key(v, "rows"), 2), "t_cpk_run_short: cpu-check-run.json has boost with 2 rows");
        CHECK(j && tj_key(j, "eff_history") && tj_at(tj_key(j, "eff_history"), 1), "t_cpk_run_short: another check's key in the record is kept");
        CHECK(v && tj_key(v, "stopped") && !tj_true(tj_key(v, "stopped")), "t_cpk_run_short: the record says not stopped");
        free(j);
    }
    {   /* Save */
        char path[600] = "", *t;
        CHECK(cpk_save(&st, path, sizeof path) == 0 && strstr(path, "/srs/cpu-check-") && strstr(path, ".txt"), "t_cpk_run_short: Save writes cpu-check-*.txt");
        t = slurp(path);
        CHECK(t && strstr(t, "Boost by core count") && strstr(t, "Busy cores"), "t_cpk_run_short: the saved text has the table");
        free(t);
    }
}

static void t_cpk_stop(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_boost_row r[4];
    char why[200];
    double t0, t1;
    int rc;
    setenv("SRS_TEST_CPUSEE_SECS", "0.95", 1);
    cfg_boost(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_stop: starts");
    if (rc) return;
    t0 = mono();
    while (cpk_tick(&st) && (st.step < 2 || st.step_left_s > 0.7) && mono() - t0 < 5) nap(0.02);   /* early in step 2 */
    CHECK(st.running && st.step == 2, "t_cpk_stop: in step 2");
    CHECK(rr_lock_busy("cpu-check.lock") == 1, "t_cpk_stop: cpu-check.lock is held while the check runs (step 2)");
    t1 = mono();
    cpk_stop();
    CHECK(run_to_end(&st, 5) && mono() - t1 <= 1.5, "t_cpk_stop: Stop mid-step ends within 1.5 s");
    CHECK(st.stopped == 1 && st.wrong == 0, "t_cpk_stop: stopped 1");
    CHECK(cpk_boost_rows(st.pts, st.npts, r, 4) >= 1 && r[0].nbusy == 1, "t_cpk_stop: partial rows kept (step 1's row)");
    CHECK(cpk_boost_rows(st.pts, st.npts, r, 4) == 2 && r[1].stopped_early && !r[0].stopped_early,
          "t_cpk_stop: the stopped step's partial row is marked \"stopped early\", the whole step 1 is not");
    {
        char *tx = cpk_report_text(&st);
        CHECK(tx && strstr(tx, "stopped early"), "t_cpk_stop: the text says \"stopped early\"");
        free(tx);
    }
    {   /* I-1: no sample within 0.25 s of a step's end (the load may already be dropping) */
        int i, late = 0, n1 = 0;
        for (i = 0; i < st.npts; i++) {
            const cpk_point *q = &st.pts[i];
            if (q->load < 0) continue;
            if (q->step == 1) n1++;
            if (q->t_s - q->step_t_s > 0.95 - 0.25 + 0.03) late = 1;
        }
        CHECK(n1 >= 1 && !late, "t_cpk_stop: no busy-core sample within 0.25 s of a step's end");
    }
    CHECK(lock_free(), "t_cpk_stop: cpu-check.lock let go after Stop");
    setenv("SRS_TEST_CPUSEE_SECS", "0.8", 1);
}

static void t_cpk_wrong(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_boost_row r[4];
    char why[200];
    int rc, n;
    setenv("SRS_TEST_CYCLER_FAULT", "int", 1);
    cfg_boost(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_wrong: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_cpk_wrong: ends");
        CHECK(st.wrong == 1 && st.stopped == 0, "t_cpk_wrong: wrong 1");
        CHECK(strstr(st.status, "a load computed a wrong result on Core 1") != NULL, "t_cpk_wrong: status \"a load computed a wrong result on Core 1\"");
        CHECK(strstr(st.end_why, "wrong result on Core 1") != NULL, "t_cpk_wrong: end_why says it too");
        n = cpk_boost_rows(st.pts, st.npts, r, 4);
        CHECK(n >= 1 && r[n - 1].wrong == 1, "t_cpk_wrong: the step's row carries the wrong result (never a clean row)");
        CHECK(lock_free(), "t_cpk_wrong: cpu-check.lock let go");
    }
    unsetenv("SRS_TEST_CYCLER_FAULT");
}

static void t_cpk_gate(void)
{
    cpk_cfg c;
    char why[200] = "";
    pid_t h = hold_lock("core-cycler.lock");
    CHECK(h > 0, "t_cpk_gate: a child holds core-cycler.lock");
    cfg_boost(&c);
    CHECK(cpk_start(&c, why, sizeof why) == -1 && strstr(why, "Core Cycler"), "t_cpk_gate: refused (-1) with lg_blocked's \"Core Cycler\" words");
    CHECK(cpk_active() == 0, "t_cpk_gate: nothing runs");
    CHECK(lock_free(), "t_cpk_gate: cpu-check.lock let go after the refusal (a second rr_lock_take succeeds)");
    unhold(h);
}

static void t_cpk_ask(void)
{
    cpk_cfg c;
    cpk_status st;
    char why[200] = "";
    int rc, fd[2];
    char ch = 0;
    pid_t pid;
    if (pipe(fd)) { CHECK(0, "t_cpk_ask: pipe"); return; }
    pid = fork();
    if (pid == 0) {   /* another process holding bench.lock (3.2's "PID test" file) */
        FILE *f = fopen(benchlock, "w");
        close(fd[0]);
        if (f) { fprintf(f, "%d cpu-bench\n", (int)getpid()); fclose(f); }
        ch = 'y';
        if (write(fd[1], &ch, 1) != 1) _exit(1);
        for (;;) pause();
    }
    close(fd[1]);
    if (pid < 0 || read(fd[0], &ch, 1) != 1) { close(fd[0]); CHECK(0, "t_cpk_ask: the bench child"); unhold(pid); return; }
    close(fd[0]);
    cfg_boost(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == CPK_ASK && strstr(why, "another SRS benchmark") && strstr(why, "cpu-bench"), "t_cpk_ask: CPK_ASK with lg_ask's words, never -1");
    CHECK(cpk_active() == 0 && lock_free(), "t_cpk_ask: nothing runs and cpu-check.lock is let go while the user is asked");
    c.asked = 1;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_ask: asked = 1 starts the check");
    if (!rc) CHECK(run_to_end(&st, 15) && st.nsteps == 2 && !st.stopped, "t_cpk_ask: and it runs to its end");
    unhold(pid);
    unlink(benchlock);
}

static void t_cpk_race(void)
{
    cpk_cfg c;
    cpk_status st;
    char why[200] = "";
    int rc;
    pid_t h;
    /* another process's check holds cpu-check.lock: refused there, before lg_blocked is ever called */
    h = hold_lock("cpu-check.lock");
    CHECK(h > 0, "t_cpk_race: a child holds cpu-check.lock");
    g_burn_calls = 0;
    cfg_boost(&c);
    CHECK(cpk_start(&c, why, sizeof why) == -1 && strstr(why, "a CPU check is already running"), "t_cpk_race: refused: \"a CPU check is already running\"");
    CHECK(g_burn_calls == 0, "t_cpk_race: refused at the lock, before lg_blocked");
    unhold(h);
    /* this process: the lock is taken BEFORE lg_blocked, and a second start is refused while the first runs */
    g_burn_calls = 0; g_burn_saw_lock = 0;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_race: the first check starts");
    CHECK(g_burn_calls > 0 && g_burn_saw_lock == 1, "t_cpk_race: cpu-check.lock was held when lg_blocked probed (taken first)");
    if (!rc) {
        CHECK(cpk_start(&c, why, sizeof why) == -1 && strstr(why, "a CPU check is already running"), "t_cpk_race: a second cpk_start is refused");
        CHECK(cpk_active() == 1, "t_cpk_race: the first one still runs");
        cpk_stop();
        CHECK(run_to_end(&st, 5) && st.stopped == 1, "t_cpk_race: the first one stops");
    }
    CHECK(lock_free(), "t_cpk_race: cpu-check.lock let go");
}

static void t_cpk_live_session(void)
{
    cpk_cfg c;
    cpk_status st;
    char why[200] = "";
    int rc, warned = 0;
    pid_t h = hold_lock("cpu-write.lock");
    CHECK(h > 0, "t_cpk_live_session: a child holds cpu-write.lock (D's live session)");
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "37", 1);
    cfg_boost(&c);
    c.ncores = 1;
    c.cores[0] = 0;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_live_session: a live CPU session does not block a check");
    if (!rc) {
        while (cpk_tick(&st)) {
            if (strstr(st.warn, "another program is using 37 % CPU: results will be lower")) warned = 1;
            nap(0.05);
        }
        CHECK(warned || strstr(st.warn, "another program is using 37 % CPU"), "t_cpk_live_session: another program's CPU use is a warning");
        CHECK(!st.stopped && !st.wrong && st.nsteps == 1, "t_cpk_live_session: --cores 0: one step, and the warning did not stop it");
    }
    unsetenv("SRS_TEST_CPUSEE_OTHER_PCT");
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "0", 1);
    unhold(h);
}

/* 4.3 Task 17: one other program kept a core busy while the total stayed under CPK_OTHER_WARN_PCT. The busy figures come from
   tests/busy_fixtures/run (SRS_TEST_BUSY_PROC, see its README: amiberry 58 % of one core over a made-up 10 s, 3.625 % of 16 CPUs),
   one /proc scan at the check's start and one at its end - never more. The CPU checks' own total stays the hook's figure */
extern int busy_test_scans;
static char g_busyfix[PATH_MAX];   /* the absolute path of tests/busy_fixtures (main) */
static void busy_hook(const char *sub)
{
    char p[PATH_MAX + 32];
    snprintf(p, sizeof p, "%s/%s", g_busyfix, sub);
    setenv("SRS_TEST_BUSY_PROC", p, 1);
}
#define ONE_CORE_WORDS "another program was busy during this run: amiberry used 58 % of one core (4 % of the whole CPU): results will be lower"
static void t_cpk_one_core_busy(void)
{
    cpk_cfg c;
    cpk_status st;
    char why[200] = "", *rep;
    int rc, s0;
    busy_hook("run");
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "3", 1);   /* the total: 3 %, under the 10 % warning */
    cfg_boost(&c);
    c.ncores = 1; c.cores[0] = 0;
    s0 = busy_test_scans;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_one_core_busy: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 10) && !st.stopped && !st.wrong, "t_cpk_one_core_busy: ends cleanly (a warning never stops a check)");
        CHECK(strstr(st.warn, ONE_CORE_WORDS) != NULL, "t_cpk_one_core_busy: warn has the one-program sentence (busy_warning's warn 2 words)");
        if (!strstr(st.warn, ONE_CORE_WORDS)) printf("        warn: \"%s\"\n", st.warn);
        CHECK(!strstr(st.warn, "another program is using"), "t_cpk_one_core_busy: no total warning (3 % is under 10 %)");
        CHECK(busy_test_scans - s0 == 2, "t_cpk_one_core_busy: exactly two /proc scans, one at the start and one at the end");
        CHECK(!strcmp(st.busy_prog, "amiberry") && fabs(st.busy_core_pct - 58.0) < 0.01, "t_cpk_one_core_busy: the status names amiberry, 58 % of one core (the GUI's words)");
        rep = cpk_report_text(&st);
        CHECK(rep && strstr(rep, "Warning: " ONE_CORE_WORDS "\n"), "t_cpk_one_core_busy: the report text says it whole, on the Warning line");
        free(rep);
    }
    /* the total fires (12 %): only the total's words, never a second sentence about one program */
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "12", 1);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_one_core_busy: total 12 %: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_cpk_one_core_busy: total 12 %: ends");
        CHECK(strstr(st.warn, "another program is using 12 % CPU: results will be lower") != NULL, "t_cpk_one_core_busy: total 12 %: the pinned total words");
        CHECK(!strstr(st.warn, "was busy during this run"), "t_cpk_one_core_busy: total 12 %: no one-program sentence besides it");
        CHECK(!st.busy_prog[0], "t_cpk_one_core_busy: total 12 %: no busy program in the status");
    }
    /* with the machine-check words too: every part whole, "; " between them (warn was 160 bytes before 4.3) */
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "3", 1);
    setenv("SRS_TEST_CPUSEE_KMSG_EPERM", "1", 1);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_one_core_busy: log not readable: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_cpk_one_core_busy: log not readable: ends");
        CHECK(!strncmp(st.warn, "machine checks are not watched: ", 32) && strstr(st.warn, "; " ONE_CORE_WORDS)
              && !strcmp(st.warn + strlen(st.warn) - strlen(ONE_CORE_WORDS), ONE_CORE_WORDS),
              "t_cpk_one_core_busy: log not readable: the machine-check words, \"; \", then the one-program sentence whole at the end");
        if (!strstr(st.warn, ONE_CORE_WORDS)) printf("        warn: \"%s\"\n", st.warn);
    }
    unsetenv("SRS_TEST_CPUSEE_KMSG_EPERM");
    /* fix round 1 (m1): a window under 1 s (busy_fixtures/short: the same trees, wall_s 0.5) is no result: no line, although
       its ticks would read as 1160 % of a core */
    busy_hook("short");
    s0 = busy_test_scans;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_one_core_busy: a 0.5 s window: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_cpk_one_core_busy: a 0.5 s window: ends");
        CHECK(!strstr(st.warn, "another program") && !st.busy_prog[0], "t_cpk_one_core_busy: a 0.5 s window: no one-program line (under BUSY_WIN_MIN_S)");
        CHECK(busy_test_scans - s0 == 2, "t_cpk_one_core_busy: a 0.5 s window: still its two scans");
    }
    /* fix round 1 (I2): SRS_TESTING=1 without the hook: no window, nothing read (no scan at all), no line */
    unsetenv("SRS_TEST_BUSY_PROC");
    s0 = busy_test_scans;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_one_core_busy: no hook: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_cpk_one_core_busy: no hook: ends");
        CHECK(busy_test_scans == s0, "t_cpk_one_core_busy: no hook under SRS_TESTING=1: no /proc scan at all (the real /proc is never read)");
        CHECK(!strstr(st.warn, "another program") && !st.busy_prog[0], "t_cpk_one_core_busy: no hook: no line");
    }
    /* a quiet PC: no warning at all */
    busy_hook("quiet");
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "3", 1);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_one_core_busy: quiet: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_cpk_one_core_busy: quiet: ends");
        CHECK(!strstr(st.warn, "another program"), "t_cpk_one_core_busy: quiet: no warning about another program");
    }
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "0", 1);
}

/* fix round 1 (m4): a program named "not watched" inside the one-program sentence never makes cpk_result say machine checks
   were not watched; the machine-check words themselves still do */
static void t_cpk_result_name_not_watched(void)
{
    cpk_status st;
    char msg[2000];
    memset(&st, 0, sizeof st);
    st.kind = CPK_EFF; st.eff_rc = 0; st.eff.per_joule = 1;   /* a clean score: nothing else is "not complete" */
    snprintf(st.warn, sizeof st.warn, "another program was busy during this run: not watched used 58 %% of one core (4 %% of the whole CPU): results will be lower");
    CHECK(cpk_result(&st, msg, sizeof msg, "\n", NULL) == 0, "t_cpk_result_name_not_watched: a program named \"not watched\": not \"not complete\" (0)");
    snprintf(st.warn, sizeof st.warn, "machine checks are not watched: x; another program was busy during this run: not watched used 58 %% of one core (4 %% of the whole CPU): results will be lower");
    CHECK(cpk_result(&st, msg, sizeof msg, "\n", NULL) == 3, "t_cpk_result_name_not_watched: the machine-check words still make it not complete (3)");
    snprintf(st.warn, sizeof st.warn, "another program was busy during this run: amiberry used 58 %% of one core (4 %% of the whole CPU): results will be lower; machine checks may be not watched");
    CHECK(cpk_result(&st, msg, sizeof msg, "\n", NULL) == 3, "t_cpk_result_name_not_watched: \"not watched\" after the sentence still counts (3)");
}

static void t_cpk_mce(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_boost_row r[4];
    char why[200] = "";
    int rc, n, i, sum = 0;
    cfg_boost(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_mce: starts");
    if (rc) return;
    nap(0.2);
    append(kmsg, "mce: [Hardware Error]: Machine check events logged\n"
                 "[Hardware Error]: Corrected error, no action required.\n"
                 "[Hardware Error]: CPU:1 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150\n"
                 "[Hardware Error]: IPID: 0x000300b020049600\n"
                 "[Hardware Error]: Decode Unit Ext. Error Code: 1\n");
    CHECK(run_to_end(&st, 15), "t_cpk_mce: ends");
    n = cpk_boost_rows(st.pts, st.npts, r, 4);
    for (i = 0; i < n; i++) sum += r[i].mce > 0 ? r[i].mce : 0;
    CHECK(sum >= 1, "t_cpk_mce: a machine check logged during the check is counted in a row");
    CHECK(strstr(st.status, "machine-check") != NULL, "t_cpk_mce: the end status says machine-check errors were logged");
    /* a kernel log this user cannot read: not watched (-1), said in warn, never 0. This run also reads the real
       /proc/stat and /proc/self/stat for another program's CPU use (no hook; its value is not checked) */
    setenv("SRS_TEST_CPUSEE_KMSG_EPERM", "1", 1);
    unsetenv("SRS_TEST_CPUSEE_OTHER_PCT");
    c.ncores = 1; c.cores[0] = 1;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_mce: starts with the log not readable");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_cpk_mce: ends");
        n = cpk_boost_rows(st.pts, st.npts, r, 4);
        CHECK(n == 1 && r[0].mce == -1, "t_cpk_mce: machine checks not watched: the row says -1, never 0");
        CHECK(strstr(st.warn, "machine checks are not watched") != NULL, "t_cpk_mce: and warn says why");
    }
    unsetenv("SRS_TEST_CPUSEE_KMSG_EPERM");
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "0", 1);
}

static void t_cpk_not_built(void)
{
    cpk_cfg c;
    char why[200] = "";
    cfg_boost(&c);
    c.kind = 99;
    CHECK(cpk_start(&c, why, sizeof why) == -1 && why[0], "t_cpk_not_built: a check that is not built is refused with words");
    c.kind = CPK_BOOST; c.ncores = 1; c.cores[0] = 9;
    CHECK(cpk_start(&c, why, sizeof why) == -1 && strstr(why, "no core to run"), "t_cpk_not_built: no such core: \"no core to run\"");
    c.ncores = 0; c.secs = CPK_MAX_SECS + 1;
    CHECK(cpk_start(&c, why, sizeof why) == -1 && strstr(why, "at most"), "t_cpk_not_built: secs above CPK_MAX_SECS is refused");
    c.secs = 0;
    CHECK(lock_free(), "t_cpk_not_built: no lock left behind");
    {   /* a state folder the lock cannot be made in: said so, not "already running" */
        char ro[300], *old = strdup(getenv("XDG_STATE_HOME"));
        snprintf(ro, sizeof ro, "%s/ro-state", base);
        mkdir(ro, 0700);
        mkdir(strcat(ro, "/srs"), 0500);
        ro[strlen(ro) - 4] = 0;
        setenv("XDG_STATE_HOME", ro, 1);
        CHECK(cpk_start(&c, why, sizeof why) == -1 && strstr(why, "cannot be made") && !strstr(why, "already running"),
              "t_cpk_not_built: a run lock that cannot be made is said so (not \"already running\")");
        CHECK(cpk_active() == 0, "t_cpk_not_built: and nothing runs");
        if (old) setenv("XDG_STATE_HOME", old, 1);
        free(old);
    }
}

#define NOCPU 250   /* a CPU number no test PC has (checked in main) */

/* I-2: a kernel-log overrun in the middle of a run: warned, and every row from it on is "not watched", never 0 */
static void t_cpk_mce_lost(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_boost_row r[4];
    char why[200] = "", p[600], *j;
    int rc, n;
    setenv("SRS_TEST_CPUSEE_KMSG_OVERRUN_MS", "250", 1);
    cfg_boost(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_mce_lost: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 15), "t_cpk_mce_lost: ends");
        n = cpk_boost_rows(st.pts, st.npts, r, 4);
        CHECK(n == 2 && r[0].mce == -1 && r[1].mce == -1, "t_cpk_mce_lost: the rows from the overrun on are -1 (not watched), never 0");
        CHECK(strstr(st.warn, "may have been missed") != NULL, "t_cpk_mce_lost: warn says machine checks may have been missed");
        rr_state_path(p, sizeof p, "cpu-check-run.json", 0);
        j = slurp(p);
        CHECK(j && tj_key(tj_key(j, "boost"), "mce_watched") && !tj_true(tj_key(tj_key(j, "boost"), "mce_watched")),
              "t_cpk_mce_lost: the record says mce_watched false");
        free(j);
    }
    unsetenv("SRS_TEST_CPUSEE_KMSG_OVERRUN_MS");
}

/* M-1: a step that could not run (its CPU is not there) is a "did not run" row with the reason */
static void t_cpk_did_not_run(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_boost_row r[4];
    char why[200] = "", d[400], *tx;
    int rc, n;
    put("sys/devices/system/cpu/cpu250/topology/core_id", "7");
    put("sys/devices/system/cpu/cpu250/topology/physical_package_id", "0");
    put("sys/devices/system/cpu/cpu250/topology/die_id", "0");
    put("sys/devices/system/cpu/cpu250/topology/thread_siblings_list", "250");
    cfg_boost(&c);
    c.ncores = 1; c.cores[0] = 2;   /* core_id 7 sorts after 0 and 1: "Core 2", CPU 250 */
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_did_not_run: starts on Core 2 (CPU 250)");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_cpk_did_not_run: ends");
        CHECK(strstr(st.end_why, "CPU 250 is not available") != NULL, "t_cpk_did_not_run: end_why: CPU 250 is not available");
        n = cpk_boost_rows(st.pts, st.npts, r, 4);
        CHECK(n == 1 && r[0].did_not_run && !r[0].stopped_early, "t_cpk_did_not_run: its row is marked \"did not run\"");
        tx = cpk_report_text(&st);
        CHECK(tx && strstr(tx, "did not run: CPU 250 is not available"), "t_cpk_did_not_run: the text says \"did not run\" with the reason");
        free(tx);
        CHECK(lock_free(), "t_cpk_did_not_run: cpu-check.lock let go");
    }
    {   /* no shell (a child shell under the shim opens /dev/tty): the four files and two folders made above */
        static const char *f[4] = { "core_id", "physical_package_id", "die_id", "thread_siblings_list" };
        int i;
        for (i = 0; i < 4; i++) { snprintf(d, sizeof d, "%s/sys/devices/system/cpu/cpu250/topology/%s", root, f[i]); unlink(d); }
        snprintf(d, sizeof d, "%s/sys/devices/system/cpu/cpu250/topology", root); rmdir(d);
        snprintf(d, sizeof d, "%s/sys/devices/system/cpu/cpu250", root); rmdir(d);
    }
}

/* 4.0.1 (owner note n5): every check's result says the run's machine checks in one line - "none during the run" only when every reading
   was watched and none was logged, "not watched for all of the run" when part was not, and nothing new when some were logged (the rows
   and the headline say so). (n6) Clock stretch's text says its cores are listed best-ranked first */
static void t_cpk_mce_line(void)
{
    static cpk_status st;
    static const int kinds[4] = { CPK_BOOST, CPK_STRETCH, CPK_VF, CPK_EFF };
    cpk_point *p = calloc(3, sizeof *p);
    int k, i;
    if (!p) { CHECK(0, "t_cpk_mce_line: memory"); return; }
    memset(&st, 0, sizeof st);
    CHECK(!strcmp(cpk_mce_line(&st), ""), "t_cpk_mce_line: no readings: no line (never \"none\")");
    for (k = 0; k < 4; k++) {
        char *tx, m[200];
        memset(&st, 0, sizeof st);
        st.kind = kinds[k];
        snprintf(st.status, sizeof st.status, "made-up status");
        for (i = 0; i < 3; i++) { memset(&p[i], 0, sizeof p[i]); p[i].step = 1; p[i].load = i < 2 ? 0 : -1; p[i].mce = 0; }
        st.pts = p; st.npts = 3;
        tx = cpk_report_text(&st);
        snprintf(m, sizeof m, "t_cpk_mce_line: kind %d, every reading watched, none logged: \"Machine checks: none during the run.\" (and the placing note kept)", kinds[k]);
        CHECK(tx && strstr(tx, "\nMachine checks: none during the run.\n") && strstr(tx, "Machine checks are placed"), m);
        free(tx);
        p[1].mce = -1;   /* part of the run not watched */
        tx = cpk_report_text(&st);
        snprintf(m, sizeof m, "t_cpk_mce_line: kind %d, a reading not watched: \"not watched for all of the run\", never \"none\"", kinds[k]);
        CHECK(tx && strstr(tx, "Machine checks: not watched for all of the run, so SRS cannot say there were none.") && !strstr(tx, "none during the run"), m);
        free(tx);
        p[1].mce = 2;    /* some logged: the existing words, no new line */
        tx = cpk_report_text(&st);
        snprintf(m, sizeof m, "t_cpk_mce_line: kind %d, machine checks logged: no \"none\" and no \"not watched\" summary line", kinds[k]);
        CHECK(tx && !strstr(tx, "none during the run") && !strstr(tx, "not watched for all of the run") && !strcmp(cpk_mce_line(&st), ""), m);
        if (kinds[k] == CPK_STRETCH) {
            p[1].mce = 0;
            free(tx);
            tx = cpk_report_text(&st);
            CHECK(tx && strstr(tx, "One core at a time, best-ranked core first (the CPPC order"), "t_cpk_mce_line: (n6) Clock stretch's text says the cores come best-ranked first");
        }
        free(tx);
    }
    free(p);
}

/* M-2: a machine check in the middle of step 1 is step 1's, even when the log never goes quiet before the step ends; one
   that reaches the log right after a step starts is "around the step boundary" */
static void t_cpk_mce_edge(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_boost_row r[4];
    char why[200] = "";
    int rc, n, a = 0, b = 0;
    double t0;
    static const char *mce1 = "mce: [Hardware Error]: Machine check events logged\n"
                              "[Hardware Error]: Corrected error, no action required.\n"
                              "[Hardware Error]: CPU:1 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150\n"
                              "[Hardware Error]: IPID: 0x000300b020049600\n"
                              "[Hardware Error]: Decode Unit Ext. Error Code: 1\n";
    static const char *mce0 = "mce: [Hardware Error]: Machine check events logged\n"
                              "[Hardware Error]: Corrected error, no action required.\n"
                              "[Hardware Error]: CPU:0 (19:61:2) MC0_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9c20000000000001\n"
                              "[Hardware Error]: IPID: 0x000000b000000000\n"
                              "[Hardware Error]: Load Store Unit Ext. Error Code: 1\n";
    setenv("SRS_TEST_CPUSEE_QUIET_MS", "3000", 1);   /* the log never goes quiet within a step */
    cfg_boost(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_cpk_mce_edge: starts");
    if (!rc) {
        t0 = mono();
        while (cpk_tick(&st) && mono() - t0 < 10) {
            if (!a && st.step == 1 && st.step_left_s <= 0.45) { append(kmsg, mce1); a = 1; }   /* mid step 1 */
            if (a && !b && st.step == 2) { append(kmsg, mce0); b = 1; }                       /* right as step 2 starts */
            nap(0.01);
        }
        n = cpk_boost_rows(st.pts, st.npts, r, 4);
        CHECK(a && b && n == 2, "t_cpk_mce_edge: 2 rows, both machine checks written");
        CHECK(n == 2 && r[0].mce == 1 && !r[0].mce_boundary, "t_cpk_mce_edge: the mid-step error is step 1's (1), not around a boundary");
        CHECK(n == 2 && r[1].mce == 1 && r[1].mce_boundary, "t_cpk_mce_edge: the one at step 2's start: step 2, \"around the step boundary\"");
        {
            char *tx = cpk_report_text(&st);
            CHECK(tx && strstr(tx, "around the step boundary"), "t_cpk_mce_edge: the text says \"around the step boundary\"");
            CHECK(tx && !strstr(tx, "none during the run"), "t_cpk_mce_edge: (n5) a run with machine checks never says \"none during the run\"");
            CHECK(tx && strstr(tx, "more than about 1 s late") && strstr(tx, "later step's row") && strstr(tx, "when SRS read"),
                  "t_cpk_mce_edge: the footer says a check logged more than about 1 s late may be in a later step's row (placed by when SRS read it)");
            free(tx);
        }
    }
    setenv("SRS_TEST_CPUSEE_QUIET_MS", "100", 1);
}

/* ---------------------------------------------------------------- PLATYPUS: the PM table at most once a second */

/* real reads counted on the made-up pm_table itself: every open of it (inotify IN_OPEN), with its time */
static struct { int fd, quit, n; double at[4096]; pthread_mutex_t mu; pthread_t th; } in_ = { -1, 0, 0, { 0 }, PTHREAD_MUTEX_INITIALIZER, 0 };

static void *in_reader(void *a)
{
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    (void)a;
    while (!__atomic_load_n(&in_.quit, __ATOMIC_SEQ_CST)) {
        struct pollfd pf = { in_.fd, POLLIN, 0 };
        ssize_t len, i;
        if (poll(&pf, 1, 20) <= 0) continue;
        len = read(in_.fd, buf, sizeof buf);
        for (i = 0; i < len;) {
            const struct inotify_event *e = (const struct inotify_event *)(buf + i);
            if (e->mask & IN_OPEN) {
                pthread_mutex_lock(&in_.mu);
                if (in_.n < 4096) in_.at[in_.n] = mono();
                in_.n++;
                pthread_mutex_unlock(&in_.mu);
            }
            i += (ssize_t)sizeof *e + e->len;
        }
    }
    return NULL;
}

static int in_start(const char *dir)
{
    char f[400];
    snprintf(f, sizeof f, "%s/pm_table", dir);
    in_.n = 0; in_.quit = 0;
    if ((in_.fd = inotify_init1(IN_CLOEXEC)) < 0 || inotify_add_watch(in_.fd, f, IN_OPEN) < 0) return -1;
    return pthread_create(&in_.th, NULL, in_reader, NULL) ? -1 : 0;
}

/* stop counting: the reads and the smallest time between two of them */
static int in_stop(double *min_gap)
{
    int i, n;
    nap(0.1);   /* the last events in */
    __atomic_store_n(&in_.quit, 1, __ATOMIC_SEQ_CST);
    pthread_join(in_.th, NULL);
    close(in_.fd);
    in_.fd = -1;
    n = in_.n;
    *min_gap = 1e9;
    for (i = 1; i < n && i < 4096; i++) if (in_.at[i] - in_.at[i - 1] < *min_gap) *min_gap = in_.at[i] - in_.at[i - 1];
    return n;
}

static char hdir[300];
static int g_hbad, g_hcached;
static double g_hend;

static void *hammer(void *a)
{
    long k = 0;
    (void)a;
    while (mono() < g_hend) {
        if (k++ % 2) {
            cpm_sample s;
            cpm_sample_read(hdir, root, &s);
            if (!s.pm_ok || s.pm_age_s < 0 || s.pm_age_s > CPM_READ_MIN_S + 0.05) __atomic_add_fetch(&g_hbad, 1, __ATOMIC_SEQ_CST);
            if (s.pm_age_s > 0) __atomic_add_fetch(&g_hcached, 1, __ATOMIC_SEQ_CST);
        } else {
            cpm_vals v;
            char why[200];
            if (cpm_load(hdir, 2, &v, why, sizeof why) != 0) __atomic_add_fetch(&g_hbad, 1, __ATOMIC_SEQ_CST);
        }
    }
    return NULL;
}

/* 4 threads read the PM table as fast as they can for about 3 s, through cpm_sample_read and cpm_load */
static void t_pm_hammer(void)
{
    pthread_t th[4];
    double t0, el, gap;
    int i, n, nth = 0;
    unsetenv("SRS_TEST_CPUSEE_PM_MIN_MS");   /* the real 1 s */
    cpm_read_limit_reset();
    CHECK(in_start(hdir) == 0, "t_pm_hammer: counting the opens of the made-up pm_table (inotify)");
    g_hbad = g_hcached = 0;
    t0 = mono();
    g_hend = t0 + 3.0;
    for (i = 0; i < 4; i++) if (!pthread_create(&th[i], NULL, hammer, NULL)) nth++; else break;
    for (i = 0; i < nth; i++) pthread_join(th[i], NULL);
    el = mono() - t0;
    n = in_stop(&gap);
    printf("        %d real reads in %.2f s by %d threads, smallest gap %.3f s\n", n, el, nth, n > 1 ? gap : 0);
    CHECK(nth == 4 && n >= 2 && n <= (int)ceil(el) + 1, "t_pm_hammer: no more than ceil(elapsed) + 1 real reads");
    CHECK(n < 2 || gap >= CPM_READ_MIN_S - 0.05, "t_pm_hammer: no two real reads less than 1 s apart");
    CHECK(g_hbad == 0, "t_pm_hammer: every call got the table (fresh or cached), its age at most 1 s");
    CHECK(g_hcached > 0, "t_pm_hammer: the cached calls say their age (> 0)");
    setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "100", 1);
}

/* a check at the real 1 s: the steps' ends add no read inside the 1 s window, and every busy reading is of its own step */
static void t_pm_check_reads(void)
{
    cpk_cfg c;
    cpk_status st;
    char why[200] = "";
    double t0, el, gap;
    int rc, n, i, marker_pm = 0, stale = 0, busy = 0;
    unsetenv("SRS_TEST_CPUSEE_PM_MIN_MS");
    cpm_read_limit_reset();
    setenv("SRS_RSMU_DIR", hdir, 1);
    CHECK(in_start(hdir) == 0, "t_pm_check_reads: counting the opens of the made-up pm_table");
    t0 = mono();
    cfg_boost(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_pm_check_reads: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 15), "t_pm_check_reads: ends");
        for (i = 0; i < st.npts; i++) {
            const cpk_point *q = &st.pts[i];
            if (q->load < 0) { if (q->s.pm_ok) marker_pm = 1; continue; }
            if (q->s.pm_ok) { busy++; if (q->t_s - q->s.pm_age_s < q->step_t_s - 0.01) stale = 1; }
        }
    }
    el = mono() - t0;
    n = in_stop(&gap);
    printf("        %d real reads in %.2f s, smallest gap %.3f s\n", n, el, n > 1 ? gap : 0);
    CHECK(n <= (int)ceil(el) + 1 && (n < 2 || gap >= CPM_READ_MIN_S - 0.05), "t_pm_check_reads: at most one real read a second over the check");
    CHECK(!marker_pm, "t_pm_check_reads: a step's end (its marker) reads no PM table");
    CHECK(busy >= 1 && !stale, "t_pm_check_reads: every busy reading's PM table was read during its own step (never a cached one from before it)");
    setenv("SRS_RSMU_DIR", pmd, 1);
    setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "100", 1);
    cpm_read_limit_reset();
}

/* ---------------------------------------------------------------- C's own worker */

static int g_wstop;
static void *stopper(void *a)
{
    nap(*(double *)a);
    __atomic_store_n(&g_wstop, 1, __ATOMIC_SEQ_CST);
    return NULL;
}

static void t_cpk_worker(void)
{
    static const int cpus[2] = { 0, 1 };   /* the made-up topology's two cores' first threads */
    cpk_work_req rq = { cpus, 2, CPK_WORK_INT, 0.8, &g_wstop };
    cpk_work_out out;
    pthread_t th;
    double t0, at = 0.1;
    g_wstop = 0;
    cpk_worker_run(&rq, &out);
    CHECK(out.passes > 0 && out.wrong == 0 && !out.hung, "t_cpk_worker: CPK_WORK_INT for 0.8 s: passes > 0, wrong 0");
    CHECK(out.cpu_seen[0] == 0 && out.cpu_seen[1] == 1, "t_cpk_worker: each worker ran on its CPU (sched_getcpu, pinned)");
    CHECK(out.secs > 0.7 && out.secs < 1.5, "t_cpk_worker: ran its time");
    setenv("SRS_TEST_CYCLER_FAULT", "int", 1);
    cpk_worker_run(&rq, &out);
    CHECK(out.wrong >= 1, "t_cpk_worker: SRS_TEST_CYCLER_FAULT=int gives wrong >= 1");
    unsetenv("SRS_TEST_CYCLER_FAULT");
    rq.secs = 0.95;
    g_wstop = 0;
    t0 = mono();
    if (!pthread_create(&th, NULL, stopper, &at)) {
        cpk_worker_run(&rq, &out);
        pthread_join(th, NULL);
        CHECK(mono() - t0 < 0.1 + 0.6 && !out.hung, "t_cpk_worker: Stop ends it well before its time (within 1 s of Stop)");
    } else CHECK(0, "t_cpk_worker: stopper thread");
    g_wstop = 0;
    rq.work = CPK_WORK_SPIN;
    rq.secs = 0.3;
    cpk_worker_run(&rq, &out);
#if defined(__x86_64__)
    CHECK(out.cpu_seen[0] == 0 && out.spin_mhz[0] > 500 && out.spin_mhz[1] > 500, "t_cpk_worker: CPK_WORK_SPIN: each CPU's timed chain gave a clock");
#else
    CHECK(out.cpu_seen[0] == 0 && out.spin_mhz[0] == -1 && out.spin_mhz[1] == -1, "t_cpk_worker: CPK_WORK_SPIN off x86-64: -1 (not measured)");
#endif
    CHECK(out.failed == 0 && !out.why[0], "t_cpk_worker: failed 0 when every worker ran");
    {   /* M-3: a CPU that does not exist: failure said, never a quiet result */
        static const int bad[2] = { 0, NOCPU };
        cpk_work_req rb = { bad, 2, CPK_WORK_INT, 0.95, &g_wstop };
        rb.work = CPK_WORK_INT;
        t0 = mono();
        cpk_worker_run(&rb, &out);
        CHECK(out.failed == 1 && strstr(out.why, "CPU 250") && out.cpu_seen[1] == -1, "t_cpk_worker: a CPU that is not there: failed 1, why names CPU 250");
        CHECK(mono() - t0 < 0.6, "t_cpk_worker: and the run ends at once");
    }
}


/* ---------------------------------------------------------------- Clock stretch & frequency (task 7) */

/* a stretch point: step k, the core index b busy (core b), PM effective clock eff MHz of core b (0 = none), cpufreq cur, req */
static void sp(cpk_point *p, int step, int b, double eff, int cur, double req, double ratio, int clk100)
{
    int i;
    pt(p, step, CPK_LOAD_SPIN, 0, 0, b == 0, b == 1, 60, 0);
    for (i = 0; i < 2; i++) { p->s.cur_mhz[i] = cur; p->req_mhz[i] = -1; p->target_mhz[i] = -1; }
    p->req_mhz[b] = req;
    p->s.ratio = ratio;
    p->s.pm_clk_100 = clk100;
    if (eff > 0) {
        p->s.pm_ok = 1;
        p->s.pm.chave[CPMC_CLK_EFF][b] = CPM_OK;
        p->s.pm.c[CPMC_CLK_EFF][b] = eff / 1000.0;   /* (release fix C11) the effective clock is real MHz in the table: never divided by the ratio */
    }
}

static void t_stretch_verdicts(void)
{
    CHECK(cpk_stretch_verdict(0.5, 0.8) == CPK_NO_STRETCH, "t_stretch_verdicts: (0.5, 0.8) gives NO");
    CHECK(cpk_stretch_verdict(2.0, -1) == CPK_MAYBE_STRETCH, "t_stretch_verdicts: (2.0, -1) gives MAYBE");
    CHECK(cpk_stretch_verdict(-1, 3.5) == CPK_STRETCH_SEEN, "t_stretch_verdicts: (-1, 3.5) gives SEEN (the timed chain alone may confirm)");
    CHECK(cpk_stretch_verdict(-1, -1) == CPK_NOT_MEASURED, "t_stretch_verdicts: (-1, -1) gives NOT_MEASURED");
    CHECK(cpk_stretch_verdict(-1, 1.49) == CPK_NO_STRETCH && cpk_stretch_verdict(-1, 1.5) == CPK_MAYBE_STRETCH, "t_stretch_verdicts: 1.5 % is the edge of MAYBE");
    CHECK(cpk_stretch_verdict(-1, 2.99) == CPK_MAYBE_STRETCH && cpk_stretch_verdict(-1, 3.0) == CPK_STRETCH_SEEN, "t_stretch_verdicts: 3.0 % is the edge of SEEN");
    CHECK(cpk_stretch_verdict(1.49, -1) == CPK_NO_STRETCH && cpk_stretch_verdict(1.5, -1) == CPK_MAYBE_STRETCH, "t_stretch_verdicts: the effective clock alone: 1.5 % is the edge of MAYBE");
    /* C-2: the effective clock (325+i) counts sleep, so on its own it can suggest stretching but never confirm it */
    CHECK(cpk_stretch_verdict(3.0, -1) == CPK_MAYBE_STRETCH && cpk_stretch_verdict(9.0, -1) == CPK_MAYBE_STRETCH, "t_stretch_verdicts: the effective clock alone never gives SEEN (it counts sleep)");
    /* C-2: both measures must show the gap: the SMALLER known gap decides */
    CHECK(cpk_stretch_verdict(0.5, 3.5) == CPK_NO_STRETCH && cpk_stretch_verdict(2.0, 0.1) == CPK_NO_STRETCH, "t_stretch_verdicts: both measures known: the smaller gap decides (one measure alone is not agreement)");
    CHECK(cpk_stretch_verdict(2.3, 1.6) == CPK_MAYBE_STRETCH && cpk_stretch_verdict(4.0, 3.1) == CPK_STRETCH_SEEN, "t_stretch_verdicts: both above an edge: that verdict");
    CHECK(cpk_stretch_verdict(0, -1) == CPK_NO_STRETCH && cpk_stretch_verdict(-1, 0) == CPK_NO_STRETCH, "t_stretch_verdicts: a gap of 0 is a measure, not a missing one");
}

/* (release fix 2026-12-10, C11) the owner's raw PM floats at eCLK 102 (run B of the debug report): raw 317 = 5.0499, raw 325 = 5.1579, real
   clock 5151, chain 5124, target 5153. The effective clock goes in as the table holds it (real MHz), the request as req_mhz_of gives it
   (317 x 1000 x 1.0197); never built by dividing by the ratio */
static void st_raw(cpk_point *p, double eff, double chain)
{
    double ratio = 1.0197, req = 5.0499 * 1000.0 * ratio;
    sp(&p[0], 1, 1, eff, 5151, req, ratio, 1); sp(&p[1], 1, 1, eff, 5151, req, ratio, 1);
    p[0].target_mhz[1] = p[1].target_mhz[1] = 5153;
    sp(&p[2], 1, 1, 0, 900, req, ratio, 1);
    p[2].load = -1; p[2].work_mhz[1] = chain;
}
static void t_stretch_eclk_raw_c11(void)
{
    cpk_point p[4];
    cpk_stretch_row r[2];
    char w[1200];
    int n;
    {   /* (review M-g) the request through cpk_req_mhz (req_mhz_of) with the raw 317 float at eCLK 102: x 1.0197; the effective clock never */
        static cpm_sample cs;
        memset(&cs, 0, sizeof cs);
        cs.pm_ok = 1; cs.pm.version = 0x540104; cs.ratio = 1.0197; cs.pm_clk_100 = 1;
        cs.pm.chave[CPMC_CLK_REQ][0] = cs.pm.chave[CPMC_CLK_EFF][0] = CPM_OK;
        cs.pm.c[CPMC_CLK_REQ][0] = 5.0499; cs.pm.c[CPMC_CLK_EFF][0] = 5.1579;
        CHECK(fabs(cpk_req_mhz(&cs, 0) - 5.0499 * 1000.0 * 1.0197) < 0.5 && fabs(cpm_core_mhz(&cs, CPMC_CLK_EFF, 0) - 5157.9) < 0.5,
              "t_stretch_eclk_raw_c11: cpk_req_mhz (raw 317 = 5.0499 at eCLK 102) = 5149 MHz; the effective clock (raw 325) stays 5158");
        cs.ratio = 1.04;
        CHECK(fabs(cpk_req_mhz(&cs, 0) - 5251.9) < 0.5, "t_stretch_eclk_raw_c11: at eCLK 104 the same raw 317 gives 5252 MHz");
        cs.pm.version = 0x540105;
        CHECK(cpk_req_mhz(&cs, 0) < 0, "t_stretch_eclk_raw_c11: a PM table version without clk_req gives -1");
    }
    st_raw(p, 5.1579 * 1000.0, 5124);
    n = cpk_stretch_rows(p, 3, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(n == 1 && r[0].verdict == CPK_NO_STRETCH && !r[0].eff_unusable && r[0].gap_a >= 0 && r[0].gap_a < 0.5,
          "t_stretch_eclk_raw_c11: the owner's idle-ish run: no stretching, the effective clock is used (0.2 % above the request is no stretching)");
    CHECK(strstr(w, "reaches 5,158 of 5,153 MHz") != NULL, "t_stretch_eclk_raw_c11: \"reaches 5,158 of 5,153 MHz\" (the real clock; was 5,260 x the ratio)");
    st_raw(p, 5.0499 * 1000.0 * 1.0197 * 0.97, 4995);   /* a real 3 % stretch: both measures show it */
    n = cpk_stretch_rows(p, 3, r, 2);
    CHECK(n == 1 && r[0].verdict != CPK_NO_STRETCH && r[0].gap_a > 2.5, "t_stretch_eclk_raw_c11: a real 3 % stretch is called (gap (a) about 3 %, was 1.1 % and \"no stretching seen\")");
    /* the C11 rule: an effective clock more than 1 % above the request is not used */
    st_raw(p, 5260, 5124);
    n = cpk_stretch_rows(p, 3, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(n == 1 && r[0].gap_a == -1 && r[0].eff_unusable && r[0].eff_over_pct > 2.0 && strstr(w, "so it was not used"),
          "t_stretch_eclk_raw_c11: rule: effective 5260 against requested 5149 (+2.1 %): gap (a) not used, and the row says why");
    st_raw(p, 5260, 5149.4 * 0.945);   /* the owner's Core 7: the chain 5.5 % under, the effective clock not under */
    n = cpk_stretch_rows(p, 3, r, 2);
    CHECK(n == 1 && r[0].verdict == CPK_MAYBE_STRETCH, "t_stretch_eclk_raw_c11: rule: the chain alone 5.5 % under gives \"possible stretching\", never \"stretching\"");
    st_raw(p, 5158, 5124);
    n = cpk_stretch_rows(p, 3, r, 2);
    CHECK(n == 1 && !r[0].eff_unusable && r[0].gap_a >= 0, "t_stretch_eclk_raw_c11: rule: effective 5158 against 5149 (+0.2 %) is not triggered");
}

static void t_stretch_rows(void)
{
    cpk_point p[8];
    cpk_stretch_row r[4];
    int n;
    sp(&p[0], 1, 1, 4800, 4900, 5000, 1.0, 0);   /* core 1: 4 % under its request */
    sp(&p[1], 1, 1, 4800, 4900, 5000, 1.0, 0);
    sp(&p[2], 1, 1, 0, 900, 5000, 1.0, 0);        /* the end marker: no PM table; its work clock is the chain's */
    p[2].load = -1; p[2].work_mhz[1] = 4800;      /* a real stretch: the chain shows it too */
    sp(&p[3], 2, 0, 4990, 4900, 5000, 1.0, 0);    /* core 0: 0.2 % */
    sp(&p[4], 2, 0, 4990, 4900, 5000, 1.0, 0);
    sp(&p[5], 2, 0, 0, 900, 5000, 1.0, 0);
    p[5].load = -1; p[5].work_mhz[0] = 4995;
    n = cpk_stretch_rows(p, 6, r, 4);
    CHECK(n == 2, "t_stretch_rows: 2 steps give 2 rows");
    CHECK(r[0].core == 1 && r[0].verdict == CPK_STRETCH_SEEN && NEAR(r[0].gap_a, 4.0), "t_stretch_rows: core 1's effective clock and timed chain both 4 % under its request give SEEN");
    CHECK(NEAR(r[0].gap_b, 4.0) && NEAR(r[0].work_mhz, 4800) && NEAR(r[0].eff_mhz, 4800) && NEAR(r[0].req_mhz, 5000), "t_stretch_rows: and gap_b 4.0 from the chain (work 4800 of 5000)");
    CHECK(r[1].core == 0 && r[1].verdict == CPK_NO_STRETCH && NEAR(r[1].gap_a, 0.2) && NEAR(r[1].gap_b, 0.1), "t_stretch_rows: core 0 gives NO (0.2 % and 0.1 %)");
    CHECK(r[0].eff_src == CPK_SRC_PM, "t_stretch_rows: the PM table's clock is the source");
    /* only (b): no PM effective clock */
    sp(&p[0], 1, 1, 0, 4900, 5000, 1.0, 0); sp(&p[1], 1, 1, 0, 4900, 5000, 1.0, 0); p[2].work_mhz[1] = 4990;
    n = cpk_stretch_rows(p, 3, r, 4);
    CHECK(n == 1 && r[0].gap_a == -1 && NEAR(r[0].gap_b, 0.2) && r[0].verdict == CPK_NO_STRETCH && r[0].eff_src == CPK_SRC_CPUFREQ,
          "t_stretch_rows: no PM clock: gap_a -1, gap_b alone decides; the clock shown is cpufreq's (gap_a never uses it)");
    /* a clock (up to 1 %) above its request is no stretching: the gap stops at 0 (so -1 stays "missing"); more than 1 % above: the C11 rule */
    sp(&p[0], 1, 1, 5040, 4900, 5000, 1.0, 0); sp(&p[1], 1, 1, 5040, 4900, 5000, 1.0, 0);
    n = cpk_stretch_rows(p, 2, r, 4);
    CHECK(n == 1 && NEAR(r[0].gap_a, 0) && r[0].verdict == CPK_NO_STRETCH && !r[0].eff_unusable, "t_stretch_rows: 0.8 % above its request: gap 0, NO");
    /* wrong, did not run, stopped early reach the row; a step that did not run is never a clean row */
    sp(&p[0], 1, 1, 4990, 4900, 5000, 1.0, 0);
    sp(&p[1], 1, 1, 0, 900, 5000, 1.0, 0); p[1].load = -1; p[1].did_not_run = 1;
    n = cpk_stretch_rows(p, 2, r, 4);
    CHECK(n == 1 && r[0].did_not_run && r[0].verdict == CPK_NOT_MEASURED, "t_stretch_rows: did not run: NOT_MEASURED");
    p[1].did_not_run = 0; p[1].stopped_early = 1; p[1].wrong = 1;
    n = cpk_stretch_rows(p, 2, r, 4);
    CHECK(n == 1 && r[0].stopped_early && r[0].wrong, "t_stretch_rows: stopped early and wrong reach the row");
    CHECK(cpk_stretch_rows(p, 2, r, 0) == 0 && cpk_stretch_rows(NULL, 2, r, 4) == 0, "t_stretch_rows: nothing to do");
    /* machine checks: never 0 when not watched */
    sp(&p[0], 1, 1, 4990, 4900, 5000, 1.0, 0); p[0].mce = -1;
    sp(&p[1], 1, 1, 4990, 4900, 5000, 1.0, 0); p[1].mce = 0;
    n = cpk_stretch_rows(p, 2, r, 4);
    CHECK(n == 1 && r[0].mce == -1, "t_stretch_rows: 0 and not watched is -1");
    p[1].mce = 2;
    n = cpk_stretch_rows(p, 2, r, 4);
    CHECK(n == 1 && r[0].mce == 2 && r[0].mce_missed, "t_stretch_rows: seen and not watched: \"at least\"");
}

static void t_stretch_b_basis(void)
{
    cpk_point p[3];
    cpk_stretch_row r[2];
    int n;
    /* the PM clock is 4900 (the 317 / 325 stand-in), cpufreq 4850, the requested clock 5000: rep is the request, nothing else */
    sp(&p[0], 1, 1, 4900, 4850, 5000, 1.0, 0);
    sp(&p[1], 1, 1, 0, 900, 5000, 1.0, 0); p[1].load = -1; p[1].work_mhz[1] = 4900;
    n = cpk_stretch_rows(p, 2, r, 2);
    CHECK(n == 1 && NEAR(r[0].rep_mhz, 5000) && NEAR(r[0].gap_b, 2.0), "t_stretch_b_basis: rep_mhz is the point's req_mhz (5000), not the PM clock or scaling_cur_freq");
    CHECK(r[0].rep_mhz != 4900 && r[0].rep_mhz != 4850, "t_stretch_b_basis: never 317 / 325 / scaling_cur_freq");
    /* no requested clock: (b) is missing even with a chain result and a busy-time clock of the same size */
    sp(&p[0], 1, 1, 4900, 4900, -1, 1.0, 0);
    sp(&p[1], 1, 1, 0, 900, -1, 1.0, 0); p[1].load = -1; p[1].work_mhz[1] = 4900;
    n = cpk_stretch_rows(p, 2, r, 2);
    CHECK(n == 1 && r[0].rep_mhz == -1 && r[0].gap_b == -1 && r[0].gap_a == -1 && r[0].verdict == CPK_NOT_MEASURED,
          "t_stretch_b_basis: no req_mhz: rep -1, both gaps -1, NOT_MEASURED (a busy-time clock is not a request)");
}

static void t_stretch_eclk104(void)
{
    cpk_point p[3];
    cpk_stretch_row r[2];
    int n, clk100;
    /* eCLK 104: the PM clock is on a 100 MHz basis (4.8 GHz) or on the real one (4992): the row shows 4992 either way, and a
       request and a chain on the real basis agree with it: no stretching, on both settings of the basis */
    for (clk100 = 0; clk100 < 2; clk100++) {
        sp(&p[0], 1, 1, 4992, 5100, 4995, 1.04, clk100);
        sp(&p[1], 1, 1, 4992, 5100, 4995, 1.04, clk100);
        sp(&p[2], 1, 1, 0, 900, 4995, 1.04, clk100); p[2].load = -1; p[2].work_mhz[1] = 4990;
        n = cpk_stretch_rows(p, 3, r, 2);
        /* basis not confirmed (pm_clk_100 = 0, ratio != 1): gap (b) waits for C-1, gap (a) (PM vs PM, one basis) stands */
        CHECK(n == 1 && r[0].verdict == CPK_NO_STRETCH && NEAR(r[0].eff_mhz, 4992) && r[0].gap_a < 0.1 && (clk100 ? r[0].gap_b < 0.2 : r[0].gap_b == -1),
              clk100 ? "t_stretch_eclk104: base 104, PM clock on a 100 MHz basis: NO from both gaps" : "t_stretch_eclk104: base 104, basis unconfirmed: NO from gap (a); gap (b) waits for C-1");
    }
}

static void t_freq_target_eclk104(void)
{
    cpk_point p[3];
    cpk_stretch_row r[2];
    char w[400];
    int n;
    CHECK(NEAR(cpk_target_mhz(166, 120, 4200, 1.04), 4200.0 * 166 / 120 * 1.04), "t_freq_target_eclk104: highest 166, nominal 4200 at 120, base 104: 6042.4 MHz");
    CHECK(NEAR(cpk_target_mhz(166, 120, 4200, 1.0), 4200.0 * 166 / 120), "t_freq_target_eclk104: at 100 MHz no scaling");
    CHECK(cpk_target_mhz(0, 120, 4200, 1.04) == -1 && cpk_target_mhz(166, 0, 4200, 1.04) == -1 && cpk_target_mhz(166, 120, 0, 1.04) == -1,
          "t_freq_target_eclk104: a missing input gives -1");
    CHECK(NEAR(cpk_target_mhz(166, 120, 4200, 0), 4200.0 * 166 / 120), "t_freq_target_eclk104: no ratio known = 1");
    sp(&p[0], 1, 1, 5990, 5000, -1, 1.04, 1); p[0].target_mhz[1] = cpk_target_mhz(166, 120, 4200, 1.04);
    sp(&p[1], 1, 1, 6000, 5000, -1, 1.04, 1); p[1].target_mhz[1] = p[0].target_mhz[1];
    n = cpk_stretch_rows(p, 2, r, 2);
    CHECK(n == 1 && NEAR(r[0].best_mhz, 6000) && NEAR(r[0].target_mhz, 6042.4), "t_freq_target_eclk104: best 6000 (the best of the run) against 6042.4");
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "reaches 6,000 of 6,042 MHz (99.3 %)") != NULL, "t_freq_target_eclk104: \"reaches 6,000 of 6,042 MHz (99.3 %)\"");
    if (!strstr(w, "reaches 6,000")) printf("        words: %s\n", w);
    /* a target that is not known */
    p[0].target_mhz[1] = p[1].target_mhz[1] = -1;
    n = cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(n == 1 && r[0].target_mhz == -1 && strstr(w, "Frequency:") && !strstr(w, "reaches"), "t_freq_target_eclk104: no target: no \"reaches\" claim");
}


static void t_freq_basis_eclk104(void)
{
    cpk_point p[3];
    cpk_stretch_row r[2];
    char w[500];
    int n;
    double tg = cpk_target_mhz(166, 120, 4200, 1.04);
    /* PM source, eCLK 104, basis unconfirmed: both numbers, no percentage, says it waits for C-1 */
    sp(&p[0], 1, 1, 6000, 5000, -1, 1.04, 0); p[0].target_mhz[1] = tg;
    sp(&p[1], 1, 1, 6000, 5000, -1, 1.04, 0); p[1].target_mhz[1] = tg;
    n = cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(n == 1 && NEAR(r[0].ratio, 1.04) && r[0].pm_clk_100 == 0 && r[0].best_src == CPK_SRC_PM, "t_freq_basis_eclk104: the row carries the ratio, the basis flag and the best clock's source");
    CHECK(strstr(w, "6,000") && strstr(w, "6,042") && !strchr(w, '%') && strstr(w, "not confirmed for this PM table") && !strstr(w, "owner"), "t_freq_basis_eclk104: PM source at 104, basis unconfirmed: best and target, no percentage, says the basis is not confirmed for this table");
    if (strchr(w, '%')) printf("        words: %s\n", w);
    CHECK(r[0].verdict == CPK_NOT_MEASURED, "t_freq_basis_eclk104: and no stretch verdict");
    /* PM source with the basis settled (100 MHz based): the percentage is back */
    sp(&p[0], 1, 1, 6000, 5000, -1, 1.04, 1); p[0].target_mhz[1] = tg;
    sp(&p[1], 1, 1, 6000, 5000, -1, 1.04, 1); p[1].target_mhz[1] = tg;
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "(99.3 %)") != NULL, "t_freq_basis_eclk104: PM clock on a settled basis: the percentage");
    /* cpufreq source at 104 (already real): the percentage */
    sp(&p[0], 1, 1, 0, 6000, -1, 1.04, 0); p[0].target_mhz[1] = tg;
    sp(&p[1], 1, 1, 0, 6000, -1, 1.04, 0); p[1].target_mhz[1] = tg;
    n = cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(n == 1 && r[0].best_src == CPK_SRC_CPUFREQ && strstr(w, "(99.3 %)") && strstr(w, "cpufreq"), "t_freq_basis_eclk104: cpufreq source at 104: the percentage, labelled cpufreq");
    /* both sources in one step: labelled mixed, and treated as PM (no percentage while unconfirmed) */
    sp(&p[0], 1, 1, 6000, 5000, -1, 1.04, 0); p[0].target_mhz[1] = tg;
    sp(&p[1], 1, 1, 0, 6000, -1, 1.04, 0); p[1].target_mhz[1] = tg;
    n = cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(n == 1 && r[0].best_src == CPK_SRC_MIXED && strstr(w, "mixed") && !strchr(w, '%'), "t_freq_basis_eclk104: PM and cpufreq in one step: \"mixed\", no percentage while unconfirmed");
    /* a stopped-early step keeps no verdict and no frequency claim */
    sp(&p[0], 1, 1, 4990, 4900, 5000, 1.0, 0); p[0].target_mhz[1] = 5050;
    sp(&p[1], 1, 1, 0, 900, 5000, 1.0, 0); p[1].load = -1; p[1].work_mhz[1] = 4995; p[1].stopped_early = 1;
    n = cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(n == 1 && r[0].stopped_early && r[0].verdict == CPK_NOT_MEASURED && strstr(w, "Stopped early") && !strstr(w, "no stretching seen") && !strstr(w, "reaches"),
          "t_freq_basis_eclk104: stopped early: NOT_MEASURED, \"Stopped early (a partial step)\", no pass and no frequency claim");
}

static void t_stretch_words(void)
{
    cpk_point p[3];
    cpk_stretch_row r[2];
    char w[500];
    /* both measures */
    sp(&p[0], 1, 1, 4800, 5000, 5000, 1.0, 0); p[0].target_mhz[1] = 5050;
    sp(&p[1], 1, 1, 0, 900, 5000, 1.0, 0); p[1].load = -1; p[1].work_mhz[1] = 4800;
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "stretching") && strstr(w, "Curve Optimizer") && strstr(w, "too little voltage"), "t_stretch_words: SEEN: a sign of too little voltage, a Curve Optimizer value too far negative");
    CHECK(strstr(w, "effective clock") && strstr(w, "timed chain") && strstr(w, "smaller gap counts"), "t_stretch_words: says both measures were used and the smaller gap counts");
    if (!strstr(w, "smaller gap counts")) printf("        words: %s\n", w);
    sp(&p[0], 1, 1, 4990, 5000, 5000, 1.0, 0);
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "no stretching seen") != NULL && !strstr(w, "Curve Optimizer"), "t_stretch_words: NO: \"no stretching seen\", no warning");
    sp(&p[0], 1, 1, 0, 5000, 5000, 1.0, 0); p[0].target_mhz[1] = 5050;
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "timed") && !strstr(w, "requested vs effective") && strstr(w, "only"), "t_stretch_words: one measure only: it says which");
    p[1].work_mhz[1] = 4900;   /* 2 % */
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "possible stretching") != NULL, "t_stretch_words: MAYBE: \"possible stretching\"");
    /* neither: the 4.0 sentence, verbatim, and never "no stretching seen" */
    sp(&p[0], 1, 1, 5040, 5000, -1, 1.0, 0); p[0].target_mhz[1] = 5050;
    sp(&p[1], 1, 1, 0, 900, -1, 1.0, 0); p[1].load = -1; p[1].work_mhz[1] = 5040;
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "Clock stretching: not measured (this CPU's PM table has no confirmed requested clock). Frequency: reaches 5,040 of 5,050 MHz (99.8 %)") != NULL &&
          !strstr(w, "no stretching seen"), "t_stretch_words: neither measure: \"not measured\" (no confirmed requested clock), then the frequency line; never \"no stretching seen\"");
    if (!strstr(w, "Clock stretching: not measured")) printf("        words: %s\n", w);
    CHECK(!strstr(w, "not available in 4.0") && !strstr(w, "not confirmed yet"), "t_stretch_words: C-2 S2: no stale \"not available in 4.0 / not confirmed yet\" words");
    p[1].wrong = 1;
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(r[0].verdict == CPK_NOT_MEASURED && strstr(w, "stopped responding") && !strstr(w, "no stretching seen"), "t_stretch_words: a chain that stopped responding is never a clean row, even with a request and a small gap");
    p[1].wrong = 0; p[1].stopped_early = 1; p[0].req_mhz[1] = 5000; p[0].s.pm.c[CPMC_CLK_EFF][1] = 4.99;
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "Stopped early") != NULL, "t_stretch_words: a stopped-early row says so in the words");
    p[1].stopped_early = 0;
    p[1].did_not_run = 1;
    cpk_stretch_rows(p, 2, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(strstr(w, "did not run") && !strstr(w, "no stretching seen") && !strstr(w, "reaches"), "t_stretch_words: a step that did not run says so and claims nothing");
}

/* C-2 check 2 (2026-12-07, the owner's Ryzen 7 7800X3D, eCLK 102, CO -25..-27): per core the effective clock (325+i), the requested
   clock (317+i) and the timed chain, in real MHz, as the report printed them. The chain (the work actually done) is within -1.1 % ..
   +0.8 % of the request on every core; only the sleep-inclusive effective clock is 1.3-2.4 % under it. Before C-2 seven of the eight
   cores read "possible stretching"; every one is "no stretching seen" now. A real 4 % stretch (both measures) is still red */
static void t_stretch_c2_owner(void)
{
    static const double own[8][4] = {   /* core, effective, requested, timed chain */
        { 0, 4979, 5093, 5102 }, { 1, 4998, 5116, 5083 }, { 2, 4975, 5094, 5088 }, { 3, 5049, 5117, 5111 },
        { 4, 4980, 5094, 5112 }, { 5, 5009, 5099, 5044 }, { 6, 4972, 5092, 5130 }, { 7, 4974, 5093, 5098 } };
    cpk_point p[3];
    cpk_stretch_row r[2];
    char w[600];
    int i, n, all_no = 1, words_ok = 1;
    for (i = 0; i < 8; i++) {
        sp(&p[0], 1, 1, own[i][1], 0, own[i][2], 1.0, 0);
        sp(&p[1], 1, 1, own[i][1], 0, own[i][2], 1.0, 0);
        sp(&p[2], 1, 1, 0, 0, own[i][2], 1.0, 0); p[2].load = -1; p[2].work_mhz[1] = own[i][3];
        n = cpk_stretch_rows(p, 3, r, 2);
        cpk_stretch_words(&r[0], w, sizeof w);
        if (n != 1 || r[0].verdict != CPK_NO_STRETCH) { all_no = 0; printf("        owner core %d: %s\n", (int)own[i][0], w); }
        if (!strstr(w, "no stretching seen") || !strstr(w, "timed chain") || !strstr(w, "slept")) { words_ok = 0; printf("        words: %s\n", w); }
    }
    CHECK(all_no, "t_stretch_c2_owner: the owner's eight cores (chain within 1.1 % of the request, effective clock 1.3-2.4 % under it): all \"no stretching seen\"");
    CHECK(words_ok, "t_stretch_c2_owner: the words name the timed chain and say the effective clock counts the time the core slept");
    /* a real 4 % gap in both measures is still found */
    sp(&p[0], 1, 1, 4896, 0, 5100, 1.0, 0); sp(&p[1], 1, 1, 4896, 0, 5100, 1.0, 0);
    sp(&p[2], 1, 1, 0, 0, 5100, 1.0, 0); p[2].load = -1; p[2].work_mhz[1] = 4896;
    n = cpk_stretch_rows(p, 3, r, 2);
    cpk_stretch_words(&r[0], w, sizeof w);
    CHECK(n == 1 && r[0].verdict == CPK_STRETCH_SEEN && strstr(w, "Curve Optimizer"), "t_stretch_c2_owner: a real 4 % gap (effective clock and chain) is still \"stretching\"");
    /* the owner's pattern pushed further (a heavy background load: effective 4 % under, chain fine) is still not stretching */
    p[0].s.pm.c[CPMC_CLK_EFF][1] = p[1].s.pm.c[CPMC_CLK_EFF][1] = 4.896; p[2].work_mhz[1] = 5090;
    n = cpk_stretch_rows(p, 3, r, 2);
    CHECK(n == 1 && r[0].verdict == CPK_NO_STRETCH, "t_stretch_c2_owner: the effective clock 4 % under but the chain at the request: no stretching (the core slept, its clock did not stretch)");
}

/* C-2 noise (the owner's check, 2026-12-07: "another program is using 11-33 % CPU" in every check on a normal desktop): SRS's own
   helper processes are not another program, and the warning uses the median of the last CPK_OTHER_WINDOW (5) one-second readings */
static void mkproc(const char *root, int pid, const char *comm, unsigned long long ut, unsigned long long st, unsigned long long start)
{
    char d[700], f[760];
    FILE *o;
    snprintf(d, sizeof d, "%s/%d", root, pid);
    mkdir(d, 0700);
    snprintf(f, sizeof f, "%s/stat", d);
    if (!(o = fopen(f, "w"))) return;
    /* pid (comm) state ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime stime cutime cstime prio nice threads itreal start */
    fprintf(o, "%d (%s) S 1 %d %d 0 -1 4194560 100 0 0 0 %llu %llu 0 0 20 0 4 0 %llu 1000 200 18446744073709551615 1 1 0 0 0 0 0 0 0 0 0 0 17 3 0 0 0 0 0\n",
            pid, comm, pid, pid, ut, st, start);
    fclose(o);
}

static void t_other_srs_procs(void)
{
    char pr[600], self_dir[700];
    cpk_proc a[8], b[8];
    int na, nb, i, found_gui = 0, found_cli = 0, found_bd = 0, found_other = 0, found_self = 0;
    snprintf(pr, sizeof pr, "%s/proc-c2", base);
    mkdir(pr, 0700);
    mkproc(pr, 100, "srs-gui", 50, 10, 1000);            /* the tray */
    mkproc(pr, 101, "srs-gui", 20, 5, 1100);             /* the power recorder */
    mkproc(pr, 102, "sysreport-searc", 30, 3, 1200);     /* a CPU monitor: the kernel keeps 15 characters of the name */
    mkproc(pr, 103, "srs-burnerd", 4, 4, 900);           /* SRS's service */
    mkproc(pr, 104, "plasmashell", 900, 90, 800);        /* another program */
    mkproc(pr, 105, "my (srs-gui) tool", 70, 7, 1300);   /* a name with ")" in it: the last ")" ends the name; not SRS's */
    mkproc(pr, 200, "srs-gui", 999, 99, 1400);           /* this process (self): never counted here */
    snprintf(self_dir, sizeof self_dir, "%s/self", pr); mkdir(self_dir, 0700);   /* not a number: skipped */
    na = cpk_srs_procs(pr, 200, a, 8);
    for (i = 0; i < na; i++) {
        if (a[i].pid == 100 || a[i].pid == 101) found_gui++;
        if (a[i].pid == 102) found_cli = 1;
        if (a[i].pid == 103) found_bd = 1;
        if (a[i].pid == 104 || a[i].pid == 105) found_other = 1;
        if (a[i].pid == 200) found_self = 1;
    }
    CHECK(na == 4 && found_gui == 2 && found_cli && found_bd, "t_other_srs_procs: SRS's own processes (2 srs-gui helpers, a sysreport-search monitor, srs-burnerd) are found");
    CHECK(!found_other && !found_self, "t_other_srs_procs: another program, a look-alike name and this process itself are not");
    for (i = 0; i < na; i++) if (a[i].pid == 100) CHECK(a[i].ticks == 60 && a[i].start == 1000, "t_other_srs_procs: ticks = utime + stime (60), start = field 22");
    /* a second look: the tray gained 30 ticks, the monitor ended, the recorder's pid was reused by a new srs-gui, a new monitor came */
    mkproc(pr, 100, "srs-gui", 75, 15, 1000);
    { char f[700]; snprintf(f, sizeof f, "%s/102/stat", pr); remove(f); snprintf(f, sizeof f, "%s/102", pr); rmdir(f); }
    mkproc(pr, 101, "srs-gui", 1, 1, 5000);
    mkproc(pr, 106, "sysreport-searc", 40, 0, 5100);
    nb = cpk_srs_procs(pr, 200, b, 8);
    CHECK(nb == 4, "t_other_srs_procs: second look: 4 of SRS's processes");
    CHECK(cpk_srs_gain(a, na, b, nb) == 30, "t_other_srs_procs: the gain counts only processes seen both times (the tray's 30 ticks; a reused pid and a new one add nothing)");
    { cpk_proc q = a[0]; int j; for (j = 0; j < na; j++) if (a[j].pid == 100) q = a[j];
      CHECK(cpk_srs_proc_reread(pr, &q) == 0 && q.ticks == 90, "t_other_srs_procs: a known process read again: 90 ticks"); }
    { cpk_proc q = { 101, 1100, 25 }; CHECK(cpk_srs_proc_reread(pr, &q) == -1, "t_other_srs_procs: a pid now used by another process (another start) is gone"); }
    { cpk_proc q = { 102, 1200, 33 }; CHECK(cpk_srs_proc_reread(pr, &q) == -1, "t_other_srs_procs: an ended process is gone"); }
    CHECK(cpk_srs_procs("/nonexistent-srs-proc", 1, b, 8) == 0 && cpk_srs_procs(pr, 200, b, 0) == 0, "t_other_srs_procs: no folder / no room: 0");
    {   /* removed here, without a shell (a shell started under the shim can open /dev/tty) */
        static const int pids[] = { 100, 101, 102, 103, 104, 105, 106, 200 };
        char f[760];
        for (i = 0; i < (int)(sizeof pids / sizeof pids[0]); i++) {
            snprintf(f, sizeof f, "%s/%d/stat", pr, pids[i]); remove(f);
            snprintf(f, sizeof f, "%s/%d", pr, pids[i]); rmdir(f);
        }
        rmdir(self_dir); rmdir(pr);
    }
}

static void t_other_share(void)
{
    cpk_other_win w;
    double r;
    int i, warned = 0;
    /* 16 threads, one second: 1600 ticks. The check uses 100 (one loaded thread), SRS's tray and monitor 60, the desktop 40 */
    CHECK(fabs(cpk_other_share(200, 1600, 100, 60) - 2.5) < 1e-9, "t_other_share: (busy 200 - self 100 - SRS 60) / 1600 = 2.5 %");
    CHECK(fabs(cpk_other_share(200, 1600, 100, 0) - 6.25) < 1e-9, "t_other_share: without SRS's own processes taken out it would be 6.25 %");
    CHECK(cpk_other_share(100, 1600, 100, 60) == 0, "t_other_share: never below 0 (the two accountings differ a little)");
    CHECK(cpk_other_share(100, 0, 0, 0) == -1, "t_other_share: no time passed: -1");
    /* the window: one second of 33 % between quiet ones is no warning; a load that stays is */
    memset(&w, 0, sizeof w);
    CHECK(cpk_other_push(&w, 2) == -1 && cpk_other_push(&w, 33) == -1 && cpk_other_push(&w, 3) == -1 && cpk_other_push(&w, 5) == -1,
          "t_other_share: fewer than CPK_OTHER_WINDOW readings: -1 (no warning yet)");
    r = cpk_other_push(&w, 4);
    CHECK(fabs(r - 4) < 1e-9, "t_other_share: the median of the last 5 readings (2, 33, 3, 5, 4 = 4)");
    r = cpk_other_push(&w, 30);
    CHECK(fabs(r - 5) < 1e-9, "t_other_share: the window moves: 33, 3, 5, 4, 30 = 5 (two busy seconds of five are no warning)");
    memset(&w, 0, sizeof w);
    {   /* the owner's pattern: a quiet desktop (3-5 %) with single-second spikes of 11-33 % */
        static const double desk[] = { 4, 33, 3, 5, 11, 4, 3, 14, 5, 4, 19, 3, 4, 5, 13, 3 };
        for (i = 0; i < (int)(sizeof desk / sizeof desk[0]); i++) if (cpk_other_push(&w, desk[i]) >= CPK_OTHER_WARN_PCT) warned = 1;
        CHECK(!warned, "t_other_share: a desktop with single-second spikes of 11-33 % (the owner's warnings): no warning");
    }
    memset(&w, 0, sizeof w); warned = 0;
    for (i = 0; i < 6; i++) if (cpk_other_push(&w, 14) >= CPK_OTHER_WARN_PCT) warned = 1;
    CHECK(warned, "t_other_share: another program that keeps 14 % busy: warned");
    memset(&w, 0, sizeof w);
    CHECK(cpk_other_push(&w, -1) == -1 && w.n == 0, "t_other_share: a reading that is not known is not added");
}

static void t_cfield_by_key(void)
{
    CHECK(cpm_cfield_by_key(0x540104, "clk_req") && cpm_cfield_by_key(0x540104, "clk_req")->id == CPMC_CLK_REQ && cpm_cfield_by_key(0x540104, "clk_req")->index0 == 317 &&
          cpm_cfield_by_key(0x540104, "clk_eff")->index0 == 325, "t_cfield_by_key: clk_req = 317+i and clk_eff = 325+i on 0x540104 (C-1, C1-2)");
    CHECK(cpm_cfield_by_key(0x540104, "clk_eff") && cpm_cfield_by_key(0x540104, "clk_eff")->id == CPMC_CLK_EFF, "t_cfield_by_key: clk_eff is there");
    CHECK(cpm_cfield_by_key(0x540104, NULL) == NULL && cpm_cfield_by_key(0x123456, "clk_eff") == NULL, "t_cfield_by_key: NULL key, unknown version: NULL");
}

static void t_spin_sane(void)
{
#if defined(__x86_64__)
    cpu_set_t set, old;
    volatile int run = 1;
    char path[200], b[40] = "";
    int cpu;
    double m;
    FILE *f;
    CPU_ZERO(&set);
    cpu = sched_getcpu();
    if (cpu < 0) cpu = 0;
    CPU_SET(cpu, &set);
    CHECK(sched_getaffinity(0, sizeof old, &old) == 0, "t_spin_sane: the thread's CPU mask saved (put back after the chain, for later tests' threads)");
    sched_setaffinity(0, sizeof set, &set);
    m = cpk_spin_mhz(&run, 0.2);
    sched_setaffinity(0, sizeof old, &old);
    snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", cpu);
    f = fopen(path, "r");   /* the real one, read only: the made-up root is only for the code under test */
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    CHECK(m > 0, "t_spin_sane: the chain gave a clock over 0.2 s");
    if (atol(b) > 0) {
        double cur = atol(b) / 1000.0;
        printf("        chain %.0f MHz, scaling_cur_freq of CPU %d %.0f MHz\n", m, cpu, cur);
        CHECK(m > cur * 0.5 && m < cur * 1.5, "t_spin_sane: within 50 % .. 150 % of that CPU's scaling_cur_freq (a loose smoke bound; C-2 is the real check)");
    } else printf("        (no scaling_cur_freq for CPU %d: the bound is skipped)\n", cpu);
    run = 0;
    CHECK(cpk_spin_mhz(&run, 0.2) == -1, "t_spin_sane: *run not 1: nothing measured, -1");
    run = 1;
    CHECK(cpk_spin_mhz(&run, 0) == -1, "t_spin_sane: secs 0: -1");
#else
    volatile int run = 1;
    CHECK(cpk_spin_mhz(&run, 0.1) == -1, "t_spin_sane: off x86-64: -1");
#endif
}

static void cfg_stretch(cpk_cfg *c) { memset(c, 0, sizeof *c); c->kind = CPK_STRETCH; }

static void t_stretch_clk_req_c1(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_stretch_row r[4];
    char why[200] = "", w[500], *rep, *rec, rp[600];
    int rc, n, i, ok_words = 1, ok_freq = 1, ok_none = 1;
    cfg_stretch(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_stretch_clk_req_c1: CPK_STRETCH starts");
    if (rc) { printf("        why: %s\n", why); return; }
    CHECK(run_to_end(&st, 15), "t_stretch_clk_req_c1: ends");
    CHECK(!st.stopped && !st.wrong && strstr(st.status, "finished"), "t_stretch_clk_req_c1: finished");
    n = cpk_stretch_rows(st.pts, st.npts, r, 4);
    CHECK(n == 2, "t_stretch_clk_req_c1: 2 cores, 2 rows");
    CHECK(n == 2 && r[0].core == 1 && r[1].core == 0, "t_stretch_clk_req_c1: in CPPC order (core 1, then core 0)");
    for (i = 0; i < n; i++) {
        cpk_stretch_words(&r[i], w, sizeof w);
        if (r[i].verdict == CPK_NOT_MEASURED || r[i].gap_a < 0 || r[i].req_mhz < 4000 || r[i].rep_mhz != r[i].req_mhz) ok_none = 0;   /* the table has clk_req (317+i): the request is read, gap (a) is measured */
        if (!strstr(w, "Clock stretching: ") || strstr(w, "not measured") || strstr(w, "not available in 4.0")) ok_words = 0;
        if (!strstr(w, "Frequency: reaches ") || r[i].best_mhz <= 0 || r[i].target_mhz <= 0) ok_freq = 0;
        printf("        core %d: %s\n", r[i].core, w);
    }
    CHECK(ok_none, "t_stretch_clk_req_c1: every core measured (a verdict, gap (a) from clk_req 317+i), the requested clock is read");
    CHECK(ok_words, "t_stretch_clk_req_c1: the words give a verdict, never \"not measured\" (or the old \"not available in 4.0\")");
    CHECK(ok_freq, "t_stretch_clk_req_c1: and still a frequency result (best against target)");
    CHECK(n == 2 && NEAR(r[0].target_mhz, 3600.0 * 231 / 120) && NEAR(r[1].target_mhz, 3600.0 * 166 / 120), "t_stretch_clk_req_c1: targets from highest_perf / nominal (100 MHz basis, ratio 1)");
#if defined(__x86_64__)
    CHECK(n == 2 && r[0].work_mhz > 500 && r[1].work_mhz > 500, "t_stretch_clk_req_c1: the timed chain ran on each core (a result, kept, not used for a verdict)");
#endif
    rep = cpk_report_text(&st);
    CHECK(rep && strstr(rep, "Clock stretch & frequency") && !strstr(rep, "not in this PM table") && !strstr(rep, "not measured") && !strstr(rep, "not available in 4.0"),
          "t_stretch_clk_req_c1: the saved text has a verdict and the requested clock (no \"not in this PM table\" / \"not measured\")");
    CHECK(rep && !strstr(rep, "which is not") && !strstr(rep, "not confirmed in 4.0") && strstr(rep, "the smaller gap decides") && strstr(rep, "slept"),
          "t_stretch_clk_req_c1: C-2 S2: the report explains the rule (the smaller gap decides, the effective clock counts sleep), no stale \"not confirmed in 4.0\"");
    free(rep);
    rr_state_path(rp, sizeof rp, "cpu-check-run.json", 1);
    rec = slurp(rp);
    CHECK(rec && strstr(rec, "\"stretch\"") && strstr(rec, "\"eff_history\"") && strstr(rec, "\"verdict\""), "t_stretch_clk_req_c1: the record keeps the \"stretch\" rows and the other keys");
    free(rec);
    CHECK(lock_free(), "t_stretch_clk_req_c1: the lock is let go");
    {   /* every busy reading is of the one core of its step (the sibling and the other cores are not "busy") */
        int bad = 0;
        for (i = 0; i < st.npts; i++) if (st.pts[i].nbusy > 1) bad = 1;
        CHECK(!bad, "t_stretch_clk_req_c1: one busy core per point");
    }
}

/* ---- 4.3 Task 29: the interrupt note under a core's line ---- */
extern int cpk_test_irq_reads;   /* cpu_checks.c: /proc/interrupts snapshots taken */

/* a made-up /proc/interrupts of the 2 x 2 tree (CPUs 0-3), shaped like the kernel's (tests/irq_fixtures/make-fixtures.sh):
   the timer, an NVMe drive with queues nvme0q1 .. nvme0q4 on CPUs 0 .. 3 (counts q[]), the local timer line */
static void irq_file(const char *path, const unsigned long q[4])
{
    FILE *f = fopen(path, "w");
    int i, j;
    if (!f) return;
    fputs("    ", f);
    for (i = 0; i < 4; i++) fprintf(f, " %10s", i == 0 ? "CPU0" : i == 1 ? "CPU1" : i == 2 ? "CPU2" : "CPU3");
    fprintf(f, "\n%4d: %10d %10d %10d %10d  %-24s %-10s %s\n", 0, 50, 0, 0, 0, "IR-IO-APIC", "2-edge", "timer");
    for (i = 0; i < 4; i++) {
        char t[16], nm[16];
        fprintf(f, "%4d:", 31 + i);
        for (j = 0; j < 4; j++) fprintf(f, " %10lu", j == i ? q[i] : 0UL);
        snprintf(t, sizeof t, "%d-edge", i + 1);
        snprintf(nm, sizeof nm, "nvme0q%d", i + 1);
        fprintf(f, "  %-24s %-10s %s\n", "IR-PCI-MSIX-0000:01:00.0", t, nm);
    }
    fprintf(f, "LOC: %10d %10d %10d %10d   Local timer interrupts\n", 9000, 9000, 9000, 9000);
    fclose(f);
}

/* one Clock stretch check of Core 1 alone (its first thread, CPU 1) - or V/F (vf = 1), whose steps then all load Core 1
   alone - with a made-up /proc/interrupts (SRS_TEST_PROC_ROOT): the stand-in step renames the "after" file over the
   "before" one once step <at> is under way (cpk_status.step = at: its "before" snapshot is taken), so that step's
   snapshots are that pair (the other steps read one file twice: nothing changed). 1 = it ran and ended */
static int irq_check(int vf, int at, const unsigned long after[4], cpk_status *st, int *swapped, int *reads)
{
    static const unsigned long before[4] = { 100, 100, 100, 100 };
    cpk_cfg c;
    char d[300], p[400], q[400], why[300] = "";
    int r0, ok;
    double t0;
    snprintf(d, sizeof d, "%s/irq", base);
    mkdir(d, 0755);
    snprintf(p, sizeof p, "%s/proc", d);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/proc/interrupts", d);
    snprintf(q, sizeof q, "%s/proc/interrupts.after", d);
    irq_file(p, before);
    irq_file(q, after);
    setenv("SRS_TEST_PROC_ROOT", d, 1);
    memset(&c, 0, sizeof c);
    c.kind = vf ? CPK_VF : CPK_STRETCH;
    c.ncores = 1;
    c.cores[0] = 1;
    *swapped = 0;
    r0 = cpk_test_irq_reads;
    if (cpk_start(&c, why, sizeof why)) { printf("        not started: %s\n", why); unsetenv("SRS_TEST_PROC_ROOT"); return 0; }
    t0 = mono();
    while (cpk_tick(st) && mono() - t0 < 30) {
        if (!*swapped && st->step == at) *swapped = !rename(q, p);
        nap(0.01);
    }
    ok = !st->running;
    unsetenv("SRS_TEST_PROC_ROOT");
    *reads = cpk_test_irq_reads - r0;
    return ok;
}

/* the "Interrupts: " line in Core <core>'s block of a report (from its "Core <core>" line to the next "Core " line or
   blank line): the text after "Interrupts: " ("" = none; static buffer) */
static const char *irq_under(const char *rep, int core)
{
    static char line[600];
    char start[24];
    const char *p, *end, *n, *e;
    size_t l;
    line[0] = 0;
    snprintf(start, sizeof start, "\nCore %d", core);   /* "Core 1:" (Clock stretch) or "Core 1 (observed ..." (V/F) */
    for (p = rep; p && (p = strstr(p, start)); p++) if (p[strlen(start)] == ':' || p[strlen(start)] == ' ') break;
    if (!p) return line;
    p++;
    end = p + strlen(p);
    for (e = strchr(p, '\n'); e; e = strchr(e + 1, '\n'))   /* the block ends at the next core or a blank line */
        if (!strncmp(e + 1, "Core ", 5) || e[1] == '\n') { end = e; break; }
    if (!(n = strstr(p, "Interrupts: ")) || n > end) return line;
    n += strlen("Interrupts: ");
    l = strcspn(n, "\n");
    if (l >= sizeof line) l = sizeof line - 1;
    memcpy(line, n, l);
    line[l] = 0;
    return line;
}

static void t_cpk_irq_note(void)
{
    static const unsigned long hot[4] = { 200, 41100, 200, 200 }, spread[4] = { 10350, 10350, 10350, 10350 };
    cpk_status st;
    cpk_stretch_row r[4];
    char res_hot[2000] = "", res_quiet[2000] = "", *rep, *rep2;
    const char *u;
    int sw = 0, reads = 0, rc_hot = -9, rc_quiet = -8, n, v_hot = -1, s0;
    /* the fixture pair: CPU 1 (Core 1's first thread, the one Clock stretch loads) took 41,000 of the drive's 41,300 */
    CHECK(irq_check(0, 1, hot, &st, &sw, &reads), "t_cpk_irq_note: the Clock stretch check of Core 1 ends");
    CHECK(sw, "t_cpk_irq_note: the stand-in step swapped /proc/interrupts during Core 1's step");
    CHECK(reads == 2, "t_cpk_irq_note: one /proc/interrupts read before the step and one after (none during it)");
    n = cpk_stretch_rows(st.pts, st.npts, r, 4);
    if (n == 1) v_hot = r[0].verdict;
    CHECK(n == 1 && r[0].core == 1 && !r[0].wrong && !r[0].did_not_run && !st.wrong && !st.stopped, "t_cpk_irq_note: Core 1's row ran cleanly");
    rep = cpk_report_text(&st);
    u = irq_under(rep, 1);
    CHECK(strstr(u, "core 1 also handled most of the NVMe interrupts during this test (41,000) - results on this core can be a little lower"),
          "t_cpk_irq_note: the note is a line under Core 1's line in the report (the CLI prints it, the saved file has it)");
    if (!strstr(u, "core 1 also")) printf("%s\n", rep ? rep : "(no report)");
    {   /* a network device named after its MAC address keeps only the maker's half in the printed / saved result */
        cpk_status m = st;
        char *mr;
        if (m.nirq > 0) snprintf(m.irq[0].text, sizeof m.irq[0].text, "core 1 also handled most of the enx001122334455 interrupts during this test (41,000)");
        mr = cpk_report_text(&m);
        CHECK(m.nirq > 0 && mr && strstr(mr, "most of the enx001122XXXXXX interrupts") && !strstr(mr, "334455"),
              "t_cpk_irq_note: a MAC-named network device is masked in the report text (enx001122XXXXXX)");
        free(mr);
    }
    CHECK(!strstr(st.warn, "interrupt") && !strstr(st.status, "interrupt"), "t_cpk_irq_note: never in the warning or the status line");
    rc_hot = cpk_result(&st, res_hot, sizeof res_hot, "\n", NULL);
    CHECK(!strstr(res_hot, "interrupt"), "t_cpk_irq_note: never in the result words");
    CHECK(!strcmp(cpk_irq_note(&st, 1), u) && !cpk_irq_note(&st, 0)[0],
          "t_cpk_irq_note: cpk_irq_note gives Core 1's note (the GUI's Details), none for Core 0");
    free(rep);
    /* the quiet pair: the same drive's interrupts spread evenly over the 4 CPUs (Core 1 had a quarter): no note */
    CHECK(irq_check(0, 1, spread, &st, &sw, &reads) && sw && reads == 2, "t_cpk_irq_note: quiet pair: ended, swapped during the step, two reads");
    n = cpk_stretch_rows(st.pts, st.npts, r, 4);
    CHECK(n == 1 && r[0].core == 1 && r[0].verdict == v_hot && !st.wrong && !st.stopped, "t_cpk_irq_note: quiet pair: Core 1's verdict is the same as with the note");
    rep2 = cpk_report_text(&st);
    CHECK(rep2 && !strstr(rep2, "interrupts during this test") && !cpk_irq_note(&st, 1)[0], "t_cpk_irq_note: quiet pair: no note");
    rc_quiet = cpk_result(&st, res_quiet, sizeof res_quiet, "\n", NULL);
    CHECK(rc_hot == rc_quiet && !strcmp(res_hot, res_quiet), "t_cpk_irq_note: the result (its code and words) is the same with and without the note");
    free(rep2);
    /* V/F: every step loads Core 1 alone; the swap in step 2 (one core, Integer) gives the note under Core 1's line */
    CHECK(irq_check(1, 2, hot, &st, &sw, &reads) && sw && reads == 2 * st.nsteps, "t_cpk_irq_note: V/F: ended, swapped during step 2, two reads per step");
    rep = cpk_report_text(&st);
    CHECK(strstr(irq_under(rep, 1), "core 1 also handled most of the NVMe interrupts during this test (41,000)"), "t_cpk_irq_note: V/F: the note under Core 1's line");
    if (!strstr(irq_under(rep, 1), "core 1 also")) printf("%s\n", rep ? rep : "(no report)");
    free(rep);
    /* Boost loads several cores at once: no snapshot at all */
    {
        cpk_cfg c;
        char why[300];
        char d[300];
        snprintf(d, sizeof d, "%s/irq", base);
        setenv("SRS_TEST_PROC_ROOT", d, 1);
        cfg_boost(&c);
        s0 = cpk_test_irq_reads;
        CHECK(cpk_start(&c, why, sizeof why) == 0 && run_to_end(&st, 15) && cpk_test_irq_reads == s0 && !cpk_irq_note(&st, 1)[0],
              "t_cpk_irq_note: Boost (several cores per step): no snapshot, no note");
        unsetenv("SRS_TEST_PROC_ROOT");
    }
    /* SRS_TESTING=1 without SRS_TEST_PROC_ROOT: no snapshot at all (the real /proc/interrupts is never read) */
    {
        cpk_cfg c;
        char why[300];
        memset(&c, 0, sizeof c);
        c.kind = CPK_STRETCH; c.ncores = 1; c.cores[0] = 1;
        s0 = cpk_test_irq_reads;
        CHECK(cpk_start(&c, why, sizeof why) == 0 && run_to_end(&st, 15) && cpk_test_irq_reads == s0,
              "t_cpk_irq_note: no hook under SRS_TESTING=1: no /proc/interrupts read");
    }
}

static void t_stretch_stop(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_stretch_row r[4];
    char why[200] = "";
    int n;
    double t0 = mono();
    cfg_stretch(&c);
    if (cpk_start(&c, why, sizeof why)) { CHECK(0, "t_stretch_stop: starts"); return; }
    nap(0.3);
    cpk_stop();
    CHECK(run_to_end(&st, 5) && mono() - t0 < 1.5, "t_stretch_stop: Stop ends the check well before its time");
    n = cpk_stretch_rows(st.pts, st.npts, r, 4);
    CHECK(st.stopped && n >= 1 && r[0].stopped_early, "t_stretch_stop: stopped, and the step it cut is \"stopped early\"");
    CHECK(lock_free(), "t_stretch_stop: the lock is let go");
}

/* the steps' ends add no read of the PM table at the real 1 s, as in Boost */
static void t_stretch_pm_reads(void)
{
    cpk_cfg c;
    cpk_status st;
    char why[200] = "";
    double t0, el, gap;
    int rc, n, i, marker_pm = 0, stale = 0, busy = 0;
    unsetenv("SRS_TEST_CPUSEE_PM_MIN_MS");
    cpm_read_limit_reset();
    setenv("SRS_RSMU_DIR", hdir, 1);
    CHECK(in_start(hdir) == 0, "t_stretch_pm_reads: counting the opens of the made-up pm_table");
    t0 = mono();
    cfg_stretch(&c);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_stretch_pm_reads: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 15), "t_stretch_pm_reads: ends");
        for (i = 0; i < st.npts; i++) {
            const cpk_point *q = &st.pts[i];
            if (q->load < 0) { if (q->s.pm_ok) marker_pm = 1; continue; }
            if (q->s.pm_ok) { busy++; if (q->t_s - q->s.pm_age_s < q->step_t_s - 0.01) stale = 1; }
        }
    }
    el = mono() - t0;
    n = in_stop(&gap);
    printf("        %d real reads in %.2f s, smallest gap %.3f s\n", n, el, n > 1 ? gap : 0);
    CHECK(n <= (int)ceil(el) + 1 && (n < 2 || gap >= CPM_READ_MIN_S - 0.05), "t_stretch_pm_reads: at most one real read a second over the check");
    CHECK(!marker_pm, "t_stretch_pm_reads: a step's end reads no PM table");
    CHECK(busy >= 1 && !stale, "t_stretch_pm_reads: every busy reading is of its own step");
    setenv("SRS_RSMU_DIR", pmd, 1);
    setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "100", 1);
    cpm_read_limit_reset();
}


/* ---------------------------------------------------------------- task 8: V/F picture and Efficiency (rows 9 and 15) */

/* a V/F point: step, load, core index c (of 2) busy with PM clock mhz and voltage v (v < 0 = no per-core voltage mapped) */
static void vp(cpk_point *p, int step, int load, int c, double mhz, double v, double ratio, int clk100)
{
    int i;
    pt(p, step, load, 0, 0, c == 0, c == 1, 60, 0);
    p->s.pm_ok = 1;
    p->s.pm.version = 0x540104; p->s.pm.ncore = 2;
    p->s.ratio = ratio; p->s.pm_clk_100 = clk100;
    for (i = 0; i < 2; i++) { p->req_mhz[i] = -1; p->target_mhz[i] = -1; }
    p->s.pm.chave[CPMC_CLK_EFF][c] = CPM_OK;
    p->s.pm.c[CPMC_CLK_EFF][c] = mhz / 1000.0;   /* (release fix C11) real MHz in the table */
    if (v >= 0) { p->s.pm.chave[CPMC_VOLT][c] = CPM_OK; p->s.pm.c[CPMC_VOLT][c] = v; }
}

static void t_vf_fit(void)
{
    cpk_point p[16];
    cpk_vf_core *v = calloc(4, sizeof *v);
    int i, n;
    if (!v) { CHECK(0, "t_vf_fit: memory"); return; }
    for (i = 0; i < 6; i++) vp(&p[i], 1 + i / 3, CL_INT, 1, 3000 + 400 * i, 0.8 + 0.1 * (3.0 + 0.4 * i), 1.0, 0);   /* V = 0.8 + 0.1 x GHz */
    n = cpk_vf(p, 6, v, 4);
    CHECK(n == 1 && v[0].core == 1 && v[0].npt == 6 && v[0].nread == 6, "t_vf_fit: one core (Core 1) with its 6 points");
    CHECK(n == 1 && fabs(v[0].slope_mv_per_100mhz - 10.0) < 0.01, "t_vf_fit: V = 0.8 + 0.1 x GHz gives 10 mV per 100 MHz (+-0.01)");
    CHECK(n == 1 && NEAR(v[0].top_mhz, 5000) && fabs(v[0].top_v - 1.3) < 1e-9, "t_vf_fit: the top point is the highest-clock one (5000 MHz at 1.30 V)");
    CHECK(n == 1 && !v[0].basis_open && !v[0].incomplete && !v[0].wrong && v[0].mce == 0 && !v[0].mce_unwatched, "t_vf_fit: a clean run is not flagged");
    /* both cores; an end marker never counts */
    for (i = 0; i < 5; i++) vp(&p[6 + i], 3, CL_INT, 0, 4000 + 100 * i, 1.10 + 0.01 * i, 1.0, 0);   /* 5 points over 400 MHz (C-2: the least for a slope) */
    vp(&p[11], 3, -1, 0, 5200, 1.50, 1.0, 0);   /* a marker */
    n = cpk_vf(p, 12, v, 4);
    CHECK(n == 2 && v[1].core == 0 && v[1].npt == 5 && NEAR(v[1].top_mhz, 4400), "t_vf_fit: Core 0 has its 5 points; an end marker's reading is not one");
    CHECK(n == 2 && fabs(v[1].slope_mv_per_100mhz - 10.0) < 0.01, "t_vf_fit: Core 0's slope too");
    /* a core that is idle in a reading gets no point from it */
    vp(&p[12], 4, CL_INT, 1, 4000, 1.2, 1.0, 0); p[12].busy[1] = 0; p[12].nbusy = 0;
    n = cpk_vf(p, 13, v, 4);
    CHECK(n == 2 && v[0].npt == 6, "t_vf_fit: a core that was not busy in a reading gets no point from it");
    /* one point, or no clock spread: no slope, never 0 */
    n = cpk_vf(p, 1, v, 4);
    CHECK(n == 1 && v[0].npt == 1 && isnan(v[0].slope_mv_per_100mhz) && NEAR(v[0].top_mhz, 3000), "t_vf_fit: one point: slope NAN (not 0), top is that point");
    vp(&p[13], 5, CL_INT, 1, 4000, 1.1, 1.0, 0); vp(&p[14], 5, CL_INT, 1, 4000, 1.2, 1.0, 0);
    n = cpk_vf(&p[13], 2, v, 4);
    CHECK(n == 1 && isnan(v[0].slope_mv_per_100mhz), "t_vf_fit: no clock spread (all-core runs): slope NAN");
    CHECK(cpk_vf(p, 6, v, 0) == 0 && cpk_vf(NULL, 6, v, 4) == 0, "t_vf_fit: max 0 / no points: 0");
    free(v);
}

static void t_vf_many(void)
{
    cpk_point *p = calloc(300, sizeof *p);
    cpk_vf_core *v = calloc(2, sizeof *v);
    int i, n;
    if (!p || !v) { CHECK(0, "t_vf_many: memory"); free(p); free(v); return; }
    for (i = 0; i < 300; i++) vp(&p[i], 1, CL_INT, 0, 3000 + i * 10, 1.0 + i * 0.001, 1.0, 0);
    n = cpk_vf(p, 300, v, 2);
    CHECK(n == 1 && v[0].npt == 256 && v[0].nread == 300, "t_vf_many: 256 points kept, 300 read");
    CHECK(n == 1 && NEAR(v[0].top_mhz, 5990) && fabs(v[0].slope_mv_per_100mhz - 10.0) < 0.01, "t_vf_many: the top and the fit use every reading, not only the kept ones");
    free(p); free(v);
}

static void t_vf_no_volt(void)
{
    cpk_point p[3];
    cpk_vf_core *v = calloc(2, sizeof *v);
    char w[200] = "";
    int n;
    if (!v) { CHECK(0, "t_vf_no_volt: memory"); return; }
    vp(&p[0], 1, CL_INT, 1, 4000, -1, 1.0, 0);
    vp(&p[1], 1, CL_INT, 1, 4100, -1, 1.0, 0);
    n = cpk_vf(p, 2, v, 2);
    CHECK(n == -1, "t_vf_no_volt: per-core voltage not mapped: -1, no points");
    snprintf(w, sizeof w, "%s", CPK_VF_NO_VOLT);
    CHECK(!strcmp(w, "V/F needs the per-core voltage from the PM table"), "t_vf_no_volt: the words");
    vp(&p[2], 1, CL_INT, 1, 4100, 1.1, 1.0, 0); p[2].s.pm_ok = 0;
    CHECK(cpk_vf(&p[2], 1, v, 2) == -1, "t_vf_no_volt: no PM table in the reading: -1 too");
    free(v);
}

static void t_vf_flags(void)
{
    cpk_point p[6];
    cpk_vf_core *v = calloc(2, sizeof *v);
    char w[500];
    int n, k;
    if (!v) { CHECK(0, "t_vf_flags: memory"); return; }
    /* the PM clock is not scaled by the eCLK ratio until C-1: at eCLK 104 and basis unconfirmed the points are "unconfirmed" */
    for (k = 0; k < 5; k++) vp(&p[k], 1, CL_INT, 1, 4000 + 150 * k, 1.0 + 0.015 * k, 1.04, 0);
    n = cpk_vf(p, 5, v, 2);
    cpk_vf_words(&v[0], w, sizeof w);
    CHECK(n == 1 && v[0].basis_open, "t_vf_flags: eCLK 104, PM basis unconfirmed: basis_open");
    CHECK(strstr(w, "nconfirmed") && strstr(w, "not confirmed for this PM table") && !strstr(w, "owner's check") && !strstr(w, "mV per 100 MHz") && !strstr(w, "Highest clock"), "t_vf_flags: the words say unconfirmed (for this PM table), no firm top line, no slope as a curve");
    if (!strstr(w, "nconfirmed")) printf("        words: %s\n", w);
    for (k = 0; k < 5; k++) vp(&p[k], 1, CL_INT, 1, 4000 + 150 * k, 1.0 + 0.015 * k, 1.04, 1);
    n = cpk_vf(p, 5, v, 2);
    cpk_vf_words(&v[0], w, sizeof w);
    CHECK(n == 1 && !v[0].basis_open && strstr(w, "Highest clock 4,600 MHz at 1.060 V") && strstr(w, "observed") && strstr(w, "mV per 100 MHz"), "t_vf_flags: basis settled: the firm line and the slope, said \"observed\"");
    if (!strstr(w, "Highest clock 4,600")) printf("        words: %s\n", w);
    for (k = 0; k < 4; k++) vp(&p[k], 1, CL_INT, 1, 4000 + 200 * k, 1.0 + 0.02 * k, 1.0, 0);
    n = cpk_vf(p, 4, v, 2);
    CHECK(n == 1 && !v[0].basis_open, "t_vf_flags: eCLK 100: the basis does not matter");
    /* steps that did not complete are named, never a clean curve */
    p[3].stopped_early = 1;
    n = cpk_vf(p, 4, v, 2);
    cpk_vf_words(&v[0], w, sizeof w);
    CHECK(n == 1 && v[0].incomplete && strstr(w, "partial"), "t_vf_flags: a stopped-early step: incomplete, the words say partial");
    p[3].stopped_early = 0; p[2].did_not_run = 1;
    n = cpk_vf(p, 4, v, 2);
    CHECK(n == 1 && v[0].incomplete, "t_vf_flags: a step that did not run: incomplete");
    p[2].did_not_run = 0; p[1].wrong = 1;
    n = cpk_vf(p, 4, v, 2);
    cpk_vf_words(&v[0], w, sizeof w);
    CHECK(n == 1 && v[0].wrong && strstr(w, "wrong result"), "t_vf_flags: a wrong result is said");
    p[1].wrong = 0; p[0].mce = 2; p[0].mce_boundary = 0;
    n = cpk_vf(p, 4, v, 2);
    CHECK(n == 1 && v[0].mce == 2 && !v[0].mce_unwatched, "t_vf_flags: machine checks counted");
    p[0].mce = -1;
    n = cpk_vf(p, 4, v, 2);
    cpk_vf_words(&v[0], w, sizeof w);
    CHECK(n == 1 && v[0].mce_unwatched && v[0].mce == 0 && strstr(w, "not watched"), "t_vf_flags: machine checks not watched: said, never 0");
    free(v);
}

/* an Efficiency point: step 1, a loaded reading at t seconds with PPT w (w < 0 = no PM table) on cores 0 and 1 at the PM clock mhz */
static void ep(cpk_point *p, double t, double w, double mhz)
{
    pt(p, 1, CL_INT, 0, 0, 1, 1, 60, 0);
    p->t_s = t; p->step_t_s = 0;
    p->s.ratio = 1.0;
    if (w >= 0) {
        p->s.pm_ok = 1; p->s.pm.version = 0x540104; p->s.pm.ncore = 2;
        p->s.pm.have[CPMF_PPT] = CPM_OK; p->s.pm.v[CPMF_PPT] = w; p->s.pm.cand[CPMF_PPT][0] = w; p->s.pm.cand[CPMF_PPT][1] = NAN;
        p->s.pm.chave[CPMC_CLK_EFF][0] = p->s.pm.chave[CPMC_CLK_EFF][1] = CPM_OK;
        p->s.pm.c[CPMC_CLK_EFF][0] = p->s.pm.c[CPMC_CLK_EFF][1] = mhz / 1000.0;
    }
}

static void t_eff_integral(void)
{
    cpk_point *p = calloc(64, sizeof *p);
    cpk_eff_run r;
    char w[500];
    int i, rc;
    if (!p) { CHECK(0, "t_eff_integral: memory"); return; }
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    for (i = 0; i <= 60; i++) ep(&p[i], i, 100.0, 4800);   /* 100 W for 60 s, a reading every CPK_SAMPLE_MS (1000 ms) */
    rc = cpk_eff(p, 61, 6000, &r);
    CHECK(rc == 0 && fabs(r.joules - 6000.0) <= 30.0, "t_eff_integral: 100 W for 60 s at 1000 ms gives 6000 J (+-0.5 %)");
    CHECK(rc == 0 && fabs(r.per_joule - 1.0) <= 0.005 && NEAR(r.avg_w, 100.0) && NEAR(r.secs, 60.0), "t_eff_integral: 6000 passes give 1.0 per joule, 100 W, 60 s");
    CHECK(rc == 0 && NEAR(r.avg_mhz, 4800) && r.clk_src == CPK_SRC_PM && r.nsamp == 61, "t_eff_integral: the average clock (the PM table's), 61 readings");
    /* a ramp is a trapezoid: 50 W to 150 W over 60 s is 100 W on average */
    for (i = 0; i <= 60; i++) ep(&p[i], i, 50.0 + 100.0 * i / 60.0, 4800);
    rc = cpk_eff(p, 61, 3000, &r);
    CHECK(rc == 0 && fabs(r.joules - 6000.0) <= 30.0 && fabs(r.per_joule - 0.5) <= 0.003, "t_eff_integral: a ramp is a trapezoid (50 -> 150 W = 6000 J)");
    /* the samples cover about 1 s .. 59.75 s of the step but the passes cover all 60 s: the energy is the average power over the whole step */
    for (i = 0; i < 59; i++) ep(&p[i], 1.0 + i, 100.0, 4800);
    pt(&p[59], 1, -1, 0, 0, 0, 0, 60, 0); p[59].t_s = 60.02; p[59].step_t_s = 0;   /* the step's end marker */
    rc = cpk_eff(p, 60, 6000, &r);
    CHECK(rc == 0 && fabs(r.joules - 6000.0) <= 30.0 && NEAR(r.secs, 60.02) && fabs(r.per_joule - 1.0) <= 0.01, "t_eff_integral: samples from 1 s to 59 s: 6000 J still (average power x the step's real seconds)");
    /* one reading is a result; none is not */
    for (i = 0; i < 2; i++) ep(&p[i], 0.4, 53.0, 4500);
    pt(&p[1], 1, -1, 0, 0, 0, 0, 60, 0); p[1].t_s = 0.82; p[1].step_t_s = 0;
    rc = cpk_eff(p, 2, 50, &r);
    CHECK(rc == 0 && NEAR(r.avg_w, 53.0) && NEAR(r.secs, 0.82) && r.nsamp == 1, "t_eff_integral: one reading is a result (its power x the step's seconds)");
    cpk_eff_words(&r, w, sizeof w);
    CHECK(strstr(w, "passes per joule") && strstr(w, "PM table") && strstr(w, "PPT") && strstr(w, " W"), "t_eff_integral: the words say passes per joule and that the energy is the PM table's PPT");
    if (!strstr(w, "passes per joule")) printf("        words: %s\n", w);
    free(p);
}

static void t_eff_no_ppt(void)
{
    cpk_point p[4];
    cpk_eff_run r;
    int i;
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    for (i = 0; i < 3; i++) ep(&p[i], i, -1, 4800);   /* no PM table */
    CHECK(cpk_eff(p, 3, 100, &r) == -1 && r.per_joule == -1, "t_eff_no_ppt: no PM table in any reading: -1, no score");
    CHECK(strstr(cpk_eff_why(-1), "needs the package power from the PM table") != NULL, "t_eff_no_ppt: \"needs the package power from the PM table\"");
    CHECK(cpk_eff(p, 0, 100, &r) == -1 && cpk_eff(NULL, 3, 100, &r) == -1, "t_eff_no_ppt: no points: -1");
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
    for (i = 0; i < 3; i++) ep(&p[i], i, 100.0, 4800);
    CHECK(cpk_eff(p, 3, 100, &r) == 0 && r.per_joule > 0, "t_eff_no_ppt: PPT is confirmed (C-1): with no hook set, the readings give a score");
    p[0].s.pm.have[CPMF_PPT] = p[1].s.pm.have[CPMF_PPT] = p[2].s.pm.have[CPMF_PPT] = CPM_NOT_READ;   /* a table whose PPT is not read (a future provisional row) */
    CHECK(cpk_eff(p, 3, 100, &r) == -1, "t_eff_no_ppt: PPT in the not-read state: cpm_get says so: -1, never a number from it");
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
}

static void t_eff_incomplete(void)
{
    cpk_point p[5];
    cpk_eff_run r;
    int i;
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    for (i = 0; i < 4; i++) ep(&p[i], i, 100.0, 4800);
    CHECK(cpk_eff(p, 4, 100, &r) == 0, "t_eff_incomplete: a clean run is a score");
    p[3].wrong = 1;
    CHECK(cpk_eff(p, 4, 100, &r) == -2 && r.per_joule == -1, "t_eff_incomplete: a wrong result fails the run: -2, no score");
    p[3].wrong = 0; p[3].stopped_early = 1;
    CHECK(cpk_eff(p, 4, 100, &r) == -2, "t_eff_incomplete: stopped early: -2");
    p[3].stopped_early = 0; p[3].did_not_run = 1;
    CHECK(cpk_eff(p, 4, 100, &r) == -2, "t_eff_incomplete: did not run: -2");
    p[3].did_not_run = 0;
    CHECK(cpk_eff(p, 4, 0, &r) == -2 && strstr(cpk_eff_why(-2), "not a complete"), "t_eff_incomplete: no whole pass finished: -2, no score");
    p[0].mce = 3;
    CHECK(cpk_eff(p, 4, 100, &r) == 0 && r.mce == 3, "t_eff_incomplete: machine checks are carried in the result");
    p[0].mce = -1;
    CHECK(cpk_eff(p, 4, 100, &r) == 0 && r.mce == -1, "t_eff_incomplete: not watched is -1, never 0");
    /* the PM clock on an open basis (eCLK 104, unconfirmed) is said */
    for (i = 0; i < 4; i++) { ep(&p[i], i, 100.0, 4800); p[i].s.ratio = 1.04; p[i].s.pm_clk_100 = 0; }
    CHECK(cpk_eff(p, 4, 100, &r) == 0 && r.basis_open == 1, "t_eff_incomplete: the PM clock at eCLK 104, basis unconfirmed: basis_open");
    for (i = 0; i < 4; i++) { ep(&p[i], i, 100.0, 4800); p[i].s.pm.c[CPMC_CLK_EFF][0] = p[i].s.pm.c[CPMC_CLK_EFF][1] = 0; p[i].s.cur_mhz[0] = p[i].s.cur_mhz[1] = 5000; p[i].s.ratio = 1.04; }
    CHECK(cpk_eff(p, 4, 100, &r) == 0 && r.clk_src == CPK_SRC_CPUFREQ && !r.basis_open && NEAR(r.avg_mhz, 5000), "t_eff_incomplete: cpufreq's clock (already real): no basis question");
    {   /* the limits seen (null when not read: provisional until C-1; here the hook confirmed only ppt) */
        char w[400];
        ep(&p[0], 0, 100.0, 4800); ep(&p[1], 2, 100.0, 4800);
        CHECK(cpk_eff(p, 2, 100, &r) == 0 && r.lim_ppt == -1 && r.lim_tdc == -1, "t_eff_incomplete: limits not read stay -1");
        cpk_eff_words(&r, w, sizeof w);
        CHECK(strlen(w) > 0, "t_eff_incomplete: words");
    }
}

static void t_eff_ppt_provisional(void)
{
    cpk_cfg c;
    char why[300] = "";
    int rc;
    memset(&c, 0, sizeof c);
    c.kind = CPK_EFF;
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
    {   /* C-1 commit 2026-12-07: PPT is confirmed (index 3), so Efficiency starts with no hook; it was refused while PPT was provisional */
        cpk_status st;
        rc = cpk_start(&c, why, sizeof why);
        CHECK(rc == 0, "t_eff_ppt_confirmed: without any hook cpk_start starts Efficiency (PPT is confirmed at C-1)");
        if (rc) printf("        why: %s (rc %d)\n", why, rc);
        else { cpk_stop(); run_to_end(&st, 6); }
        CHECK(cpk_active() == 0 && lock_free(), "t_eff_ppt_confirmed: the run ends and the lock is let go");
    }
    {   /* no driver: the other sentence */
        char *old = strdup(getenv("SRS_RSMU_DIR")), nod[300];
        snprintf(nod, sizeof nod, "%s/no-such-rsmu", base);
        setenv("SRS_RSMU_DIR", nod, 1);
        rc = cpk_start(&c, why, sizeof why);
        CHECK(rc == -1 && strstr(why, "needs the package power from the PM table") && strstr(why, "ryzen_smu"), "t_eff_ppt_confirmed: no ryzen_smu folder: \"needs the package power from the PM table\", with why");
        CHECK(lock_free(), "t_eff_ppt_confirmed: no lock left after that either");
        setenv("SRS_RSMU_DIR", old, 1);
        free(old);
    }
}

static void t_eff_change(void)
{
    cpk_eff_run a, b;
    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    a.per_joule = 1.062; b.per_joule = 1.0;
    CHECK(fabs(cpk_eff_change_pct(&a, &b) - 6.2) < 1e-6, "t_eff_change: 1.062 against 1.0 is +6.2 % work per joule");
    CHECK(fabs(cpk_eff_change_pct(&b, &a) - (1.0 / 1.062 - 1) * 100) < 1e-6 && cpk_eff_change_pct(&b, &a) < 0, "t_eff_change: the other way is negative");
    b.per_joule = -1;
    CHECK(isnan(cpk_eff_change_pct(&a, &b)) && isnan(cpk_eff_change_pct(&b, &a)), "t_eff_change: a side with no score: NAN, never +0.0 %");
    b.per_joule = 0;
    CHECK(isnan(cpk_eff_change_pct(&a, &b)) && isnan(cpk_eff_change_pct(NULL, &a)), "t_eff_change: before of 0, or NULL: NAN");
}

static void t_eff_history_20(void)
{
    cpk_eff_run r, h[30];
    char rp[600], *t;
    int i, n, ok = 1;
    rr_state_path(rp, sizeof rp, "cpu-check-run.json", 1);
    rr_write_synced(rp, "{\"other\": {\"keep\": 1}}\n");
    for (i = 0; i < 25; i++) {
        memset(&r, 0, sizeof r);
        r.when = 1700000000LL + i; r.secs = 60; r.passes = 6000 + i; r.joules = 6000; r.per_joule = 1.0 + i / 100.0; r.avg_w = 100 + i; r.avg_mhz = 4800;
        r.lim_ppt = 142; r.lim_tdc = -1; r.lim_edc = -1; r.lim_thm = -1; r.mce = 0; r.nsamp = 59; r.covered_s = 58.7;
        snprintf(r.co_line, sizeof r.co_line, i % 2 ? "CO -10 all cores" : "");
        if (cpk_eff_save(&r) != 0) ok = 0;
    }
    CHECK(ok, "t_eff_history_20: 25 saves all written");
    n = cpk_eff_history(h, 30);
    CHECK(n == 20, "t_eff_history_20: 25 saves keep 20");
    CHECK(n == 20 && h[0].when == 1700000024LL && h[19].when == 1700000005LL, "t_eff_history_20: newest first (24 .. 5)");
    CHECK(n == 20 && fabs(h[0].per_joule - 1.24) < 1e-9 && NEAR(h[0].passes, 6024) && NEAR(h[0].avg_w, 124) && NEAR(h[0].secs, 60), "t_eff_history_20: the numbers come back");
    CHECK(n == 20 && !strcmp(h[0].co_line, "") && !strcmp(h[1].co_line, "CO -10 all cores"), "t_eff_history_20: the CO line (when read) comes back, \"\" when not");
    CHECK(n == 20 && NEAR(h[0].lim_ppt, 142) && h[0].lim_tdc == -1, "t_eff_history_20: the limits come back, -1 for not read");
    CHECK(cpk_eff_history(h, 5) == 5 && h[4].when == 1700000020LL, "t_eff_history_20: max 5 gives the 5 newest");
    t = slurp(rp);
    CHECK(t && strstr(t, "\"other\"") && strstr(t, "\"keep\""), "t_eff_history_20: another key of the file is kept");
    CHECK(t && !strstr(t, "null,null") && strstr(t, "\"co_line\""), "t_eff_history_20: the file has the co_line");
    free(t);
    {   /* the file is written aside and renamed: no .new left, the whole file parses */
        char nw[640];
        snprintf(nw, sizeof nw, "%s.new", rp);
        CHECK(access(nw, F_OK) != 0, "t_eff_history_20: no half-written .new file left behind");
    }
}

static void t_eff_history_bad(void)
{
    cpk_eff_run r, h[4];
    char rp[600], bad[640];
    FILE *f;
    memset(&r, 0, sizeof r);
    r.when = 1700001000LL; r.per_joule = 2.0; r.passes = 10; r.joules = 5; r.secs = 5;
    rr_state_path(rp, sizeof rp, "cpu-check-run.json", 1);
    snprintf(bad, sizeof bad, "%s.bad", rp);
    unlink(bad);
    if ((f = fopen(rp, "w"))) { fputs("{\"eff_history\": [{\"when\": 17000", f); fclose(f); }   /* cut off in the middle */
    CHECK(cpk_eff_history(h, 4) == 0, "t_eff_history_bad: a damaged file gives an empty history");
    CHECK(access(bad, F_OK) == 0 && access(rp, F_OK) != 0, "t_eff_history_bad: and is renamed .bad");
    CHECK(cpk_eff_save(&r) == 0 && cpk_eff_history(h, 4) == 1 && h[0].when == 1700001000LL, "t_eff_history_bad: a save then starts the history again");
    /* a damaged file met by a save (no history read first) */
    unlink(bad);
    if ((f = fopen(rp, "w"))) { fputs("not json at all", f); fclose(f); }
    CHECK(cpk_eff_save(&r) == 0 && access(bad, F_OK) == 0 && cpk_eff_history(h, 4) == 1, "t_eff_history_bad: a save over a damaged file renames it .bad and starts empty");
    /* old / short entries (another build's {"secs": 60}) read with the missing numbers as not read */
    rr_write_synced(rp, "{\"eff_history\": [{\"secs\": 60}, {\"secs\": 61}]}\n");
    CHECK(cpk_eff_history(h, 4) == 2 && NEAR(h[0].secs, 60) && h[0].per_joule == -1 && h[0].when == 0, "t_eff_history_bad: entries with missing fields read, missing = not read");
    /* no history key at all */
    rr_write_synced(rp, "{\"boost\": {}}\n");
    CHECK(cpk_eff_history(h, 4) == 0, "t_eff_history_bad: no history yet: 0");
    CHECK(access(rp, F_OK) == 0, "t_eff_history_bad: and the file is left alone");
}

static void cfg_vf(cpk_cfg *c) { memset(c, 0, sizeof *c); c->kind = CPK_VF; }

static void t_eff_run(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_eff_run h[4];
    char why[300] = "", *rep, *rec, rp[600], rc_a[PATH_MAX], tok_b[400];
    int rc, i, nbusy_ok = 1, nh;
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    memset(&c, 0, sizeof c);
    c.kind = CPK_EFF;
    snprintf(c.co_line, sizeof c.co_line, "CO -10 all cores");
    rr_state_path(rp, sizeof rp, "cpu-check-run.json", 1);
    rr_write_synced(rp, "{\"other\": 1}\n");
    /* 4.3 Task 36 fix round 1: a benchmark ran first in this process (the window) and took its run conditions on another tree
       (A: tests/runcond_fixtures/normal); Efficiency must save its OWN (B: this test's root), never the benchmark's copy */
    {
        rc_info cb;
        if (realpath("tests/runcond_fixtures/normal", rc_a)) {
            setenv("SRS_TEST_SYSFS_ROOT", rc_a, 1);
            busy_begin(BUSY_CPU_RUN);
            busy_end(NULL);
            setenv("SRS_TEST_SYSFS_ROOT", root, 1);
        } else rc_a[0] = 0;
        CHECK(rc_a[0] && rc_last(&cb) && cb.tuned[0], "t_eff_run: a benchmark's capture on tree A is there before Efficiency starts");
        rc_read(&cb, NULL);
        rc_encode(&cb, tok_b, sizeof tok_b);   /* what Efficiency's run reads on tree B */
    }
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_eff_run: CPK_EFF starts with the confirmation hook");
    if (rc) { printf("        why: %s\n", why); unsetenv("SRS_TEST_CPUSEE_CONFIRMED"); return; }
    CHECK(run_to_end(&st, 15), "t_eff_run: ends");
    CHECK(st.kind == CPK_EFF && st.nsteps == 1 && !st.stopped && !st.wrong && strstr(st.status, "Efficiency"), "t_eff_run: one step, not stopped, no wrong result, named");
    CHECK(st.passes > 0, "t_eff_run: whole passes were counted");
    CHECK(st.eff_rc == 0 && st.eff.per_joule > 0 && NEAR(st.eff.passes, st.passes), "t_eff_run: a score: passes per joule > 0");
    CHECK(st.eff_rc == 0 && NEAR(st.eff.avg_w, 53.0) && st.eff.joules > 0 && st.eff.secs > 0.6 && st.eff.secs < 1.6, "t_eff_run: the made-up PPT (53 W) is the average, joules = 53 x the step's seconds");
    CHECK(st.eff_rc == 0 && st.eff.avg_mhz > 4000 && !strcmp(st.eff.co_line, "CO -10 all cores"), "t_eff_run: the clock and the CO line the front end gave");
    for (i = 0; i < st.npts; i++) if (st.pts[i].load >= 0 && st.pts[i].nbusy != 2) nbusy_ok = 0;
    CHECK(nbusy_ok && st.npts >= 2, "t_eff_run: every loaded reading has both cores busy (one thread per core)");
    nh = cpk_eff_history(h, 4);
    CHECK(nh == 1 && h[0].per_joule > 0 && !strcmp(h[0].co_line, "CO -10 all cores"), "t_eff_run: the finished run is in the history");
    rec = slurp(rp);
    CHECK(rec && strstr(rec, "\"eff\"") && strstr(rec, "\"eff_history\"") && strstr(rec, "\"other\""), "t_eff_run: the record has the last result, the history and the other keys");
    free(rec);
    rep = cpk_report_text(&st);
    CHECK(rep && strstr(rep, "Efficiency") && strstr(rep, "passes per joule") && strstr(rep, "PPT"), "t_eff_run: the text says passes per joule and the PPT");
    /* 4.3 Task 20: the work-per-joule row with vs last / vs best instead of "Compared with the run before", and the row in
       the scratch HOME's bench-rows.tsv (test efficiency, options seconds= threads=2, higher is better) */
    CHECK(rep && strstr(rep, "Work per joule") && strstr(rep, "vs last") && strstr(rep, "vs best") && !strstr(rep, "Compared with the run before"),
          "t_eff_run: the text has the Work per joule row with vs last and vs best");
    free(rep);
    {
        char rows[600], *t;
        snprintf(rows, sizeof rows, "%s/.cache/srs/bench-rows.tsv", getenv("HOME"));
        t = slurp(rows);
        CHECK(t && strstr(t, "\tefficiency\tseconds=") && strstr(t, " threads=2\t") && strstr(t, "\twork per joule\t") && strstr(t, "\t1\t"),   /* dir 1, then (Task 35) the cond column */
              "t_eff_run: its work-per-joule row is saved for later comparisons (efficiency, threads=2, higher is better)");
        if (t && !strstr(t, "\tefficiency\t")) printf("        rows: %.300s\n", t);
        {   /* 4.3 Task 36 fix round 1: the row's cond (10th column) is tree B's, not the earlier capture on tree A */
            char *l = t ? strstr(t, "\tefficiency\t") : NULL, *e, *c10 = NULL, *nx;
            int col = 0;
            while (l && (nx = strstr(l + 1, "\tefficiency\t"))) l = nx;   /* the newest efficiency row */
            while (l && l > t && l[-1] != '\n') l--;
            for (e = l; e && *e && *e != '\n'; e++) if (*e == '\t' && ++col == 9) c10 = e + 1;
            if (c10) c10[strcspn(c10, "\t\n")] = 0;
            CHECK(c10 && !strcmp(c10, tok_b) && !strstr(c10, "tuned=cachyos-gaming"),
                  "t_eff_run: its row's run conditions are its own run's (tree B), not a benchmark's earlier copy (tree A)");
            if (!c10 || strcmp(c10, tok_b)) printf("        cond '%s', want '%s'\n", c10 ? c10 : "(none)", tok_b);
        }
        free(t);
    }
    CHECK(lock_free(), "t_eff_run: the lock is let go");
    CHECK(no_blocked(), "t_eff_run: no BLOCKED");
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
}

static void t_eff_run_stop(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_eff_run h[4];
    char why[300] = "", *rep;
    int before, rc;
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    setenv("SRS_TEST_CPUSEE_SECS", "5", 1);
    before = cpk_eff_history(h, 4);
    memset(&c, 0, sizeof c);
    c.kind = CPK_EFF;
    rc = cpk_start(&c, why, sizeof why);
    if (rc) { CHECK(0, "t_eff_run_stop: starts"); setenv("SRS_TEST_CPUSEE_SECS", "0.8", 1); unsetenv("SRS_TEST_CPUSEE_CONFIRMED"); return; }
    nap(0.5);
    cpk_stop();
    CHECK(run_to_end(&st, 6) && st.stopped, "t_eff_run_stop: Stop ends it");
    CHECK(st.eff_rc == -2 && st.eff.per_joule == -1, "t_eff_run_stop: a stopped run has no score");
    CHECK(cpk_eff_history(h, 4) == before, "t_eff_run_stop: and adds nothing to the history");
    rep = cpk_report_text(&st);
    CHECK(rep && !strstr(rep, "per joule: ") && (strstr(rep, "no score") || strstr(rep, "No score")), "t_eff_run_stop: the text says there is no score");
    free(rep);
    CHECK(lock_free(), "t_eff_run_stop: the lock is let go");
    setenv("SRS_TEST_CPUSEE_SECS", "0.8", 1);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
}

static int expect_vf_steps(int ncores)
{
    return 1 + ncores * (1 + (cl_available(CL_AVX2) ? 1 : 0)) + 1 + (cl_available(CL_AVX512) ? 1 : 0);
}

static void t_vf_run(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_vf_core *v = calloc(4, sizeof *v);
    char why[300] = "", *rep, *rec, rp[600];
    int rc, n, i, loads_ok = 1, seen_steps = 0, seen_single[2] = { 0, 0 };
    if (!v) { CHECK(0, "t_vf_run: memory"); return; }
    cfg_vf(&c);
    rr_state_path(rp, sizeof rp, "cpu-check-run.json", 1);
    rr_write_synced(rp, "{\"other\": 1}\n");
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_vf_run: CPK_VF starts (the per-core voltage is mapped in the made-up table)");
    if (rc) { printf("        why: %s\n", why); free(v); return; }
    CHECK(run_to_end(&st, 40), "t_vf_run: ends");
    CHECK(st.kind == CPK_VF && st.nsteps == expect_vf_steps(2) && !st.stopped && !st.wrong && strstr(st.status, "finished"), "t_vf_run: every step ran (idle-to-load, single threads, all-core)");
    printf("        %d steps\n", st.nsteps);
    for (i = 0; i < st.npts; i++) {
        const cpk_point *q = &st.pts[i];
        if (q->load < 0) continue;
        if (q->load == CL_STEPS && q->nbusy == 2) seen_steps = 1;
        if (q->load == CL_INT && q->nbusy == 1) seen_single[q->busy[0] ? 0 : 1] = 1;
        if (q->load != CL_STEPS && q->load != CL_INT && q->load != CL_AVX2 && q->load != CL_AVX512) loads_ok = 0;
        if ((q->load == CL_STEPS || q->nbusy == 2) && q->nbusy != 2) loads_ok = 0;
    }
    CHECK(loads_ok && seen_steps && seen_single[0] && seen_single[1], "t_vf_run: Idle-to-load steps on both cores, a single-thread CL_INT on each core");
    n = cpk_vf(st.pts, st.npts, v, 4);
    CHECK(n == 2 && v[0].npt >= 1 && v[1].npt >= 1, "t_vf_run: both cores have points");
    CHECK(n == 2 && fabs(v[0].top_mhz - 4500) < 0.01 && fabs(v[0].top_v - 1.0) < 0.001 && fabs(v[1].top_mhz - 4600) < 0.01 && fabs(v[1].top_v - 1.01) < 0.001, "t_vf_run: the made-up table's clock and voltage per core (4500 MHz at 1.00 V, 4600 at 1.01)");
    CHECK(n == 2 && !v[0].basis_open && !v[0].incomplete && !v[0].wrong && v[0].mce == 0, "t_vf_run: a clean run, eCLK 100");
    rep = cpk_report_text(&st);
    CHECK(rep && strstr(rep, "V/F picture") && strstr(rep, "observed") && strstr(rep, "Core 1"), "t_vf_run: the text says observed, per core");
    CHECK(rep && !strstr(rep, "the CPU's curve") && !strstr(rep, "SMU curve is"), "t_vf_run: never \"the CPU's curve\"");
    free(rep);
    rec = slurp(rp);
    CHECK(rec && strstr(rec, "\"vf\"") && strstr(rec, "\"other\"") && !strstr(rec, "\"boost\""), "t_vf_run: the record has \"vf\" (no \"boost\" key written) and keeps the other keys");
    free(rec);
    CHECK(lock_free() && no_blocked(), "t_vf_run: the lock is let go, no BLOCKED");
    free(v);
}

static void t_vf_refuse(void)
{
    cpk_cfg c;
    char why[300] = "", nov[300], f[400];
    char *old = strdup(getenv("SRS_RSMU_DIR"));
    unsigned ver = 0x123456;
    FILE *fp;
    int rc;
    cfg_vf(&c);
    snprintf(nov, sizeof nov, "%s/rsmu-nover", base);
    mkdir(nov, 0755);
    snprintf(f, sizeof f, "%s/pm_table_version", nov); if ((fp = fopen(f, "wb"))) { fwrite(&ver, 4, 1, fp); fclose(fp); }
    snprintf(f, sizeof f, "%s/pm_table", nov);         if ((fp = fopen(f, "wb"))) { fwrite(&ver, 4, 1, fp); fclose(fp); }
    setenv("SRS_RSMU_DIR", nov, 1);
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == -1 && strstr(why, "V/F needs the per-core voltage from the PM table"), "t_vf_refuse: a table without per-core voltage: refused with the words, nothing run");
    CHECK(cpk_active() == 0 && lock_free(), "t_vf_refuse: no lock left");
    setenv("SRS_RSMU_DIR", old, 1);
    free(old);
}

static void t_vf_stop(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_vf_core *v = calloc(4, sizeof *v);
    char why[300] = "";
    int n;
    setenv("SRS_TEST_CPUSEE_SECS", "3", 1);
    cfg_vf(&c);
    if (!v || cpk_start(&c, why, sizeof why)) { CHECK(0, "t_vf_stop: starts"); free(v); setenv("SRS_TEST_CPUSEE_SECS", "0.8", 1); return; }
    nap(1.5);   /* past the step's first reading (1 s) */
    cpk_stop();
    CHECK(run_to_end(&st, 6) && st.stopped, "t_vf_stop: Stop ends it");
    n = cpk_vf(st.pts, st.npts, v, 4);
    CHECK(n >= 1 && v[0].incomplete, "t_vf_stop: the step it cut makes the picture incomplete, never a clean one");
    CHECK(lock_free(), "t_vf_stop: the lock is let go");
    free(v);
    setenv("SRS_TEST_CPUSEE_SECS", "0.8", 1);
}


static void t_eff_run_wrong(void)
{
    cpk_cfg c;
    cpk_status st;
    cpk_eff_run h[4];
    char why[300] = "", *rec, rp[600];
    int before, rc;
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    setenv("SRS_TEST_CYCLER_FAULT", "int", 1);
    before = cpk_eff_history(h, 4);
    memset(&c, 0, sizeof c);
    c.kind = CPK_EFF;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_eff_run_wrong: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 10), "t_eff_run_wrong: ends");
        CHECK(st.wrong == 1 && strstr(st.status, "wrong result"), "t_eff_run_wrong: a wrong result is said (the run fails)");
        CHECK(st.eff_rc == -2 && st.eff.per_joule == -1, "t_eff_run_wrong: and there is no score");
        CHECK(cpk_eff_history(h, 4) == before, "t_eff_run_wrong: nothing is added to the history");
        rr_state_path(rp, sizeof rp, "cpu-check-run.json", 1);
        rec = slurp(rp);
        CHECK(rec && strstr(rec, "\"ok\": false") && strstr(rec, "\"wrong\": true"), "t_eff_run_wrong: the record says not ok, wrong");
        free(rec);
        CHECK(lock_free(), "t_eff_run_wrong: the lock is let go");
    }
    unsetenv("SRS_TEST_CYCLER_FAULT");
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
}

/* PLATYPUS: Efficiency reads the PM table at most once a second, no read at a step's end, none at start (V/F runs on the same
   sampler and limiter; it is not counted separately) */
static void t_eff_pm_reads(void)
{
    cpk_cfg c;
    cpk_status st;
    char why[200] = "";
    double t0, el, gap;
    int rc, n, i, marker_pm = 0, stale = 0, busy = 0;
    unsetenv("SRS_TEST_CPUSEE_PM_MIN_MS");
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    setenv("SRS_TEST_CPUSEE_SECS", "3", 1);
    cpm_read_limit_reset();
    setenv("SRS_RSMU_DIR", hdir, 1);
    CHECK(in_start(hdir) == 0, "t_eff_pm_reads: counting the opens of the made-up pm_table");
    t0 = mono();
    memset(&c, 0, sizeof c);
    c.kind = CPK_EFF;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == 0, "t_eff_pm_reads: starts");
    if (!rc) {
        CHECK(run_to_end(&st, 15), "t_eff_pm_reads: ends");
        for (i = 0; i < st.npts; i++) {
            const cpk_point *q = &st.pts[i];
            if (q->load < 0) { if (q->s.pm_ok) marker_pm = 1; continue; }
            if (q->s.pm_ok) { busy++; if (q->t_s - q->s.pm_age_s < q->step_t_s - 0.01) stale = 1; }
        }
        CHECK(st.eff_rc == 0 && st.eff.nsamp >= 2, "t_eff_pm_reads: a 3 s run has at least two readings (one a second)");
    }
    el = mono() - t0;
    n = in_stop(&gap);
    printf("        %d real reads in %.2f s, smallest gap %.3f s\n", n, el, n > 1 ? gap : 0);
    CHECK(n <= (int)ceil(el) + 1 && (n < 2 || gap >= CPM_READ_MIN_S - 0.05), "t_eff_pm_reads: at most one real read a second over the run (the start's precheck reads none)");
    CHECK(!marker_pm, "t_eff_pm_reads: the step's end reads no PM table");
    CHECK(busy >= 1 && !stale, "t_eff_pm_reads: every loaded reading is of its own step");
    setenv("SRS_RSMU_DIR", pmd, 1);
    setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "100", 1);
    setenv("SRS_TEST_CPUSEE_SECS", "0.8", 1);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
    cpm_read_limit_reset();
}


/* ---- fix round 1 ---- */

static void t_vf_slope_noise(void)
{
    cpk_point p[6];
    cpk_vf_core *v = calloc(2, sizeof *v);
    int i, n;
    if (!v) { CHECK(0, "t_vf_slope_noise: memory"); return; }
    /* a steady load: the clock jitters by 3 MHz, the voltage by 20 mV: no line, never a firm huge slope */
    for (i = 0; i < 6; i++) vp(&p[i], 1, CL_INT, 1, 4800 + 3 * (i % 2), 1.100 + 0.020 * (i % 2), 1.0, 0);
    n = cpk_vf(p, 6, v, 2);
    CHECK(n == 1 && v[0].npt == 6 && isnan(v[0].slope_mv_per_100mhz), "t_vf_slope_noise: points 3 MHz apart with 20 mV noise: no slope (NAN)");
    for (i = 0; i < 2; i++) vp(&p[i], 1, CL_INT, 1, 4800 + 40 * i, 1.100 + 0.004 * i, 1.0, 0);
    n = cpk_vf(p, 2, v, 2);
    CHECK(n == 1 && isnan(v[0].slope_mv_per_100mhz), "t_vf_slope_noise: only 40 MHz of spread (under 50): no slope");
    for (i = 0; i < 2; i++) vp(&p[i], 1, CL_INT, 1, 4800 + 60 * i, 1.100 + 0.006 * i, 1.0, 0);
    n = cpk_vf(p, 2, v, 2);
    CHECK(n == 1 && isnan(v[0].slope_mv_per_100mhz), "t_vf_slope_noise: C-2: 2 points 60 MHz apart are no longer a slope (too few, too close)");
    for (i = 0; i < 6; i++) vp(&p[i], 1, CL_INT, 1, 4800 + 50 * i, 1.100 + 0.005 * i, 1.0, 0);
    n = cpk_vf(p, 6, v, 2);
    CHECK(n == 1 && isnan(v[0].slope_mv_per_100mhz) && v[0].spread_mhz < CPK_VF_MIN_SPREAD_MHZ, "t_vf_slope_noise: C-2: 6 points over 250 MHz: under the minimum spread, no slope");
    for (i = 0; i < 6; i++) vp(&p[i], 1, CL_INT, 1, 4800 + 80 * i, 1.100 + 0.008 * i, 1.0, 0);
    n = cpk_vf(p, 6, v, 2);
    CHECK(n == 1 && fabs(v[0].slope_mv_per_100mhz - 10.0) < 0.01, "t_vf_slope_noise: 6 points over 400 MHz give the line (10 mV per 100 MHz)");
    free(v);
}

/* C-2 V1 (the owner's check, 2026-12-07): the V/F picture printed "slope 0.6-1.7 mV per 100 MHz" for every core of a Ryzen 7 7800X3D,
   which is no V/F slope. Real numbers: the owner's Boost by core count run (C-2 check 1, the same PC, 123 one-second PM table
   readings) gives, per reading, the requested clock (317+i), the sleep-inclusive effective clock (325+i) and the core voltage. Below
   are Core 5's and Core 7's readings while each was loaded (C0 over 50 %), in GHz on the table's 100 MHz basis (eCLK 102). Loaded,
   both sat at their boost ceiling (requested 4.90-5.05 GHz); a few readings where the core also slept have a much lower effective
   clock (down to 2.49 GHz) at the same voltage, and before C-2 those alone made a "slope" (5.4 and 7.2 mV per 100 MHz) */
static const double vf_own5[][3] = {   /* requested GHz, effective GHz, volt */
        { 5.009, 4.809, 1.059 }, { 4.900, 4.196, 1.028 }, { 4.960, 4.564, 1.043 }, { 5.002, 4.749, 1.055 }, { 5.014, 4.736, 1.059 }, { 4.899, 4.073, 1.028 },
        { 4.897, 4.099, 1.030 }, { 4.988, 4.781, 1.054 }, { 5.050, 5.158, 1.066 }, { 5.048, 5.156, 1.065 }, { 5.050, 5.157, 1.066 }, { 5.050, 5.158, 1.066 },
        { 5.038, 5.141, 1.065 }, { 5.009, 5.102, 1.073 }, { 5.035, 5.139, 1.062 }, { 5.043, 5.149, 1.064 }, { 5.049, 5.157, 1.066 }, { 5.049, 5.157, 1.066 },
        { 5.049, 5.157, 1.066 }, { 5.050, 5.158, 1.066 }, { 5.049, 5.157, 1.066 }, { 5.050, 5.158, 1.066 }, { 5.048, 5.130, 1.065 }, { 5.048, 5.156, 1.066 },
        { 5.047, 5.154, 1.066 }, { 5.037, 5.140, 1.062 }, { 5.035, 5.138, 1.062 }, { 5.041, 5.145, 1.063 }, { 5.032, 5.133, 1.060 }, { 5.033, 5.135, 1.061 },
        { 5.030, 5.129, 1.060 }, { 5.029, 5.129, 1.060 }, { 5.034, 5.136, 1.062 }, { 5.049, 5.157, 1.067 }, { 5.036, 5.139, 1.065 }, { 5.050, 5.158, 1.067 },
        { 5.048, 5.155, 1.066 }, { 5.046, 5.127, 1.066 }, { 5.049, 5.156, 1.067 }, { 5.049, 5.156, 1.067 }, { 5.047, 5.154, 1.066 }, { 5.026, 5.126, 1.058 },
        { 5.036, 5.140, 1.062 }, { 5.049, 5.156, 1.067 }, { 5.030, 5.132, 1.060 }, { 4.944, 5.035, 1.030 }, { 5.025, 5.127, 1.059 }, { 5.042, 5.148, 1.065 },
        { 4.993, 5.092, 1.050 }, { 5.040, 5.144, 1.064 }, { 5.048, 5.154, 1.067 }, { 5.047, 5.154, 1.067 }, { 5.033, 5.114, 1.065 }, { 5.046, 5.153, 1.066 },
        { 5.049, 5.157, 1.067 }, { 5.049, 5.157, 1.067 }, { 5.049, 5.157, 1.067 }, { 5.046, 5.153, 1.066 }, { 5.049, 5.157, 1.067 }, { 5.049, 5.156, 1.067 },
        { 5.049, 5.157, 1.067 }, { 5.046, 5.153, 1.066 }, { 5.048, 5.155, 1.067 }, { 5.047, 5.154, 1.066 }, { 5.023, 5.126, 1.064 }, { 5.022, 5.123, 1.059 },
        { 5.050, 5.158, 1.067 }, { 5.048, 5.130, 1.067 }, { 5.048, 5.156, 1.067 }, { 4.985, 5.082, 1.049 }, { 4.993, 5.093, 1.053 }, { 5.032, 5.135, 1.062 },
        { 4.990, 5.090, 1.054 }, { 5.045, 5.151, 1.067 }, { 5.006, 5.106, 1.055 }, { 5.045, 5.151, 1.067 }, { 4.961, 5.058, 1.035 }, { 4.912, 5.002, 1.018 },
        { 4.987, 5.088, 1.051 }, { 4.997, 5.098, 1.058 }, { 5.041, 5.145, 1.066 }, { 5.043, 5.149, 1.065 }, { 5.043, 5.125, 1.066 }, { 5.034, 5.137, 1.063 },
        { 5.027, 5.128, 1.060 }, { 5.037, 5.141, 1.064 }, { 5.023, 5.125, 1.060 }, { 5.045, 5.152, 1.067 }, { 4.992, 5.092, 1.049 }, { 5.002, 5.102, 1.052 },
        { 5.040, 5.145, 1.065 }, { 5.041, 5.147, 1.065 }, { 5.046, 5.153, 1.067 }, { 5.019, 5.121, 1.064 }, { 5.016, 5.119, 1.059 }, { 4.997, 5.097, 1.060 },
        { 5.028, 5.110, 1.062 }, { 5.038, 5.143, 1.065 }, { 4.999, 5.098, 1.050 }, { 5.025, 5.127, 1.067 }, { 5.029, 5.133, 1.061 }, { 4.962, 5.062, 1.047 },
        { 4.950, 5.049, 1.034 }, { 5.016, 5.116, 1.058 }, { 4.978, 5.077, 1.053 }, { 4.928, 5.027, 1.048 }, { 5.026, 5.125, 1.060 }, { 4.997, 5.095, 1.051 },
        { 4.942, 5.040, 1.034 }, { 4.982, 5.080, 1.056 }, { 5.040, 5.145, 1.065 }, { 4.982, 4.474, 1.047 }
};
static const double vf_own7[][3] = {
        { 4.678, 2.487, 0.994 }, { 4.510, 2.501, 0.945 }, { 4.637, 2.987, 0.984 }, { 4.643, 3.096, 0.991 }, { 4.672, 3.171, 0.993 }, { 4.912, 4.908, 1.071 },
        { 4.580, 2.940, 0.970 }, { 4.571, 2.635, 0.967 }, { 4.960, 4.695, 1.076 }, { 5.034, 5.137, 1.097 }, { 5.027, 5.128, 1.096 }, { 5.037, 5.141, 1.099 },
        { 5.023, 5.125, 1.096 }, { 5.045, 5.152, 1.102 }, { 4.992, 5.092, 1.093 }, { 5.002, 5.102, 1.086 }, { 5.040, 5.145, 1.100 }, { 5.041, 5.147, 1.100 },
        { 5.046, 5.153, 1.101 }, { 5.019, 5.121, 1.099 }, { 5.016, 5.119, 1.094 }, { 4.997, 5.097, 1.084 }, { 5.026, 5.105, 1.095 }, { 5.038, 5.143, 1.100 },
        { 4.999, 5.098, 1.088 }, { 5.025, 5.127, 1.095 }, { 5.029, 5.133, 1.095 }, { 4.962, 5.062, 1.076 }, { 4.950, 5.049, 1.076 }, { 5.016, 5.116, 1.092 },
        { 4.978, 5.077, 1.087 }, { 4.928, 5.027, 1.084 }, { 5.026, 5.125, 1.095 }, { 4.997, 5.095, 1.087 }, { 4.942, 5.040, 1.081 }, { 4.982, 5.080, 1.081 },
        { 5.040, 5.145, 1.101 }, { 4.964, 4.395, 1.075 }
};

static void vpo(cpk_point *p, int c, double req_ghz, double eff_ghz, double v)
{
    vp(p, 1, CL_INT, c, eff_ghz * 1000.0 * 1.0197, v, 1.0197, 1);   /* eCLK 102, the PM clock 100 MHz based (C-1) */
    p->req_mhz[c] = req_ghz * 1000.0 * 1.0197;
}

static void t_vf_c2_owner(void)
{
    int n5 = (int)(sizeof vf_own5 / sizeof vf_own5[0]), n7 = (int)(sizeof vf_own7 / sizeof vf_own7[0]), i, n, k;
    cpk_point *p = calloc(200, sizeof *p);
    cpk_vf_core *v = calloc(2, sizeof *v);
    char w[800];
    if (!p || !v) { CHECK(0, "t_vf_c2_owner: memory"); free(p); free(v); return; }
    for (k = 0; k < 2; k++) {
        const double (*o)[3] = k ? vf_own7 : vf_own5;
        int no = k ? n7 : n5;
        for (i = 0; i < no; i++) vpo(&p[i], 1, o[i][0], o[i][1], o[i][2]);
        n = cpk_vf(p, no, v, 2);
        cpk_vf_words(&v[0], w, sizeof w);
        CHECK(n == 1 && v[0].nread == no && isnan(v[0].slope_mv_per_100mhz), k ? "t_vf_c2_owner: the owner's Core 7 (38 real readings at the boost ceiling): no slope" : "t_vf_c2_owner: the owner's Core 5 (112 real readings at the boost ceiling): no slope");
        CHECK(strstr(w, "not enough spread in clock to fit a slope") && strstr(w, "boost ceiling") && !strstr(w, "mV per 100 MHz"), "t_vf_c2_owner: ... and the words say why: not enough spread in clock (the core sat at its boost ceiling)");
        CHECK(n == 1 && v[0].nfit < v[0].nread && v[0].spread_mhz >= 0 && v[0].spread_mhz < CPK_VF_MIN_SPREAD_MHZ, "t_vf_c2_owner: ... readings where the core also slept are left out of the fit; the rest span under the minimum");
        if (!strstr(w, "boost ceiling")) printf("        words: %s\n", w);
        if (n == 1) printf("        owner core %d: %d readings, %d with the core awake, spread %.0f MHz\n", k ? 7 : 5, v[0].nread, v[0].nfit, v[0].spread_mhz);
    }
    /* a reconstruction of check 3's shape (its per-reading data was not saved): 28 loaded readings at the ceiling (requested 5.05-5.16
       GHz, voltage 1.05-1.10 V) and 7 Idle-to-load readings (a 0.25 s burst, then 0.5 s idle) whose effective clock is about a third of
       the request at the same voltage. Before C-2 this gave a flat "slope" of about 1 mV per 100 MHz */
    for (i = 0; i < 28; i++) vpo(&p[i], 1, 5.05 + 0.004 * (i % 28), 4.95 + 0.0075 * (i % 28), 1.05 + 0.05 * ((i * 7) % 28) / 28.0);
    for (i = 0; i < 7; i++) vpo(&p[28 + i], 1, 5.10, 1.60 + 0.05 * i, 1.06 + 0.005 * i);
    n = cpk_vf(p, 35, v, 2);
    cpk_vf_words(&v[0], w, sizeof w);
    CHECK(n == 1 && v[0].nread == 35 && isnan(v[0].slope_mv_per_100mhz) && strstr(w, "boost ceiling"), "t_vf_c2_owner: a reconstruction of check 3 (28 readings at the ceiling, 7 Idle-to-load readings diluted by sleep): no slope, \"boost ceiling\"");
    if (!strstr(w, "boost ceiling")) printf("        words: %s\n", w);
    /* a real spread of clocks with the core awake still gives the line */
    for (i = 0; i < 8; i++) vpo(&p[i], 1, 4.0 + 0.1 * i, 4.0 + 0.1 * i, 0.80 + 0.025 * i);   /* 25 mV per 100 MHz (on the 100 MHz basis) */
    n = cpk_vf(p, 8, v, 2);
    cpk_vf_words(&v[0], w, sizeof w);
    CHECK(n == 1 && fabs(v[0].slope_mv_per_100mhz - 25.0 / 1.0197) < 0.05 && strstr(w, "mV per 100 MHz"), "t_vf_c2_owner: 8 awake readings over 700 MHz: the slope (25 mV per 100 basis MHz = 24.5 per real 100 MHz)");
    if (!strstr(w, "mV per 100 MHz")) printf("        words: %s\n", w);
    free(p); free(v);
}

static void t_eff_coverage(void)
{
    cpk_point *p = calloc(64, sizeof *p);
    cpk_eff_run r;
    int i, rc;
    if (!p) { CHECK(0, "t_eff_coverage: memory"); return; }
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    unsetenv("SRS_TEST_CPUSEE_EFF_LAX");
    /* a 60 s step (end marker at 60 s) */
    for (i = 0; i < 2; i++) ep(&p[i], 10.0 + 40 * i, 100.0, 4800);
    pt(&p[2], 1, -1, 0, 0, 0, 0, 60, 0); p[2].t_s = 60.0; p[2].step_t_s = 0;
    rc = cpk_eff(p, 3, 6000, &r);
    CHECK(rc == -1 && r.per_joule == -1 && strstr(r.why, "too few package-power readings"), "t_eff_coverage: 2 readings in a 60 s run: no score, \"too few readings\"");
    for (i = 0; i < 3; i++) ep(&p[i], 10.0 + 1 * i, 100.0, 4800);   /* 3 readings covering 2 s */
    pt(&p[3], 1, -1, 0, 0, 0, 0, 60, 0); p[3].t_s = 60.0; p[3].step_t_s = 0;
    CHECK(cpk_eff(p, 4, 6000, &r) == -1 && strstr(r.why, "too few"), "t_eff_coverage: 3 readings covering 2 of 60 s: no score");
    for (i = 0; i < 3; i++) ep(&p[i], 10.0 + 10 * i, 100.0, 4800);   /* 3 readings covering 20 s (under half) */
    p[3].t_s = 60.0;
    CHECK(cpk_eff(p, 4, 6000, &r) == -1, "t_eff_coverage: 3 readings covering 20 of 60 s (under half): no score");
    for (i = 0; i < 3; i++) ep(&p[i], 10.0 + 15 * i, 100.0, 4800);   /* exactly 30 s = half */
    CHECK(cpk_eff(p, 4, 6000, &r) == 0 && r.nsamp == 3 && NEAR(r.covered_s, 30), "t_eff_coverage: 3 readings covering exactly half the run: a score");
    for (i = 0; i < 2; i++) ep(&p[i], 0.0 + 60 * i, 100.0, 4800);   /* wide but only 2 readings */
    pt(&p[2], 1, -1, 0, 0, 0, 0, 60, 0); p[2].t_s = 60.0; p[2].step_t_s = 0;
    CHECK(cpk_eff(p, 3, 6000, &r) == -1, "t_eff_coverage: 2 readings covering the whole run: still no score (needs 3)");
    setenv("SRS_TEST_CPUSEE_EFF_LAX", "1", 1);
    CHECK(cpk_eff(p, 3, 6000, &r) == 0, "t_eff_coverage: the test hook turns the rule off for runs under a second");
    free(p);
}

static void t_eff_save_twice(void)
{
    cpk_eff_run r, h[4];
    char rp[600];
    memset(&r, 0, sizeof r);
    rr_state_path(rp, sizeof rp, "cpu-check-run.json", 1);
    rr_write_synced(rp, "{}\n");
    r.when = 1700002000LL; r.passes = 500; r.joules = 100; r.secs = 10; r.per_joule = 5.0; r.avg_w = 10;
    CHECK(cpk_eff_save(&r) == 0 && cpk_eff_save(&r) == 0, "t_eff_save_twice: saving the same run twice");
    CHECK(cpk_eff_history(h, 4) == 1, "t_eff_save_twice: one entry, not two");
    r.when++;
    CHECK(cpk_eff_save(&r) == 0 && cpk_eff_history(h, 4) == 2, "t_eff_save_twice: a different run is added");
}

static void t_start_many_cores(void)
{
    char r16[300], p[400], q[400], why[300] = "";
    char *old = strdup(getenv("SRS_TEST_SYSFS_ROOT"));
    int i, rc, calls = g_burn_calls;
    cpk_cfg c;
    snprintf(r16, sizeof r16, "%s/root16", base);
    mkdir(r16, 0755);
    {   /* 16 cores, one thread each */
        char save[260];
        snprintf(save, sizeof save, "%s", root);
        snprintf(root, sizeof root, "%s", r16);
        for (i = 0; i < 16; i++) {
            snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/core_id", i);              snprintf(q, sizeof q, "%d", i); put(p, q);
            snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/physical_package_id", i);  put(p, "0");
            snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/die_id", i);               put(p, "0");
            snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", i); put(p, q);
            snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);      put(p, "5000000");
        }
        snprintf(root, sizeof root, "%s", save);
    }
    setenv("SRS_TEST_SYSFS_ROOT", r16, 1);
    setenv("SRS_TEST_CPUSEE_CONFIRMED", "ppt", 1);
    memset(&c, 0, sizeof c);
    c.kind = CPK_VF;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == -1 && strstr(why, "V/F needs the per-core voltage") && strstr(why, "16 cores"), "t_start_many_cores: V/F on 16 cores is refused with the gate's words");
    if (rc != -1) printf("        why: %s\n", why);
    c.kind = CPK_EFF;
    rc = cpk_start(&c, why, sizeof why);
    CHECK(rc == -1 && strstr(why, "package power") && strstr(why, "16 cores"), "t_start_many_cores: Efficiency on 16 cores is refused too");
    CHECK(cpk_active() == 0 && lock_free() && g_burn_calls == calls, "t_start_many_cores: no check running, no lock, the gate (and any load) never reached");
    setenv("SRS_TEST_SYSFS_ROOT", old, 1);
    free(old);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
}

static void t_vf_no_pm_stops(void)
{
    char dd[300], f[400], why[300] = "";
    char *old = strdup(getenv("SRS_RSMU_DIR"));
    unsigned ver = 0x540104;
    FILE *fp;
    cpk_cfg c;
    cpk_status st;
    snprintf(dd, sizeof dd, "%s/rsmu-short", base);
    mkdir(dd, 0755);
    snprintf(f, sizeof f, "%s/pm_table_version", dd); if ((fp = fopen(f, "wb"))) { fwrite(&ver, 4, 1, fp); fclose(fp); }
    snprintf(f, sizeof f, "%s/pm_table", dd);         if ((fp = fopen(f, "wb"))) { fwrite(&ver, 4, 1, fp); fclose(fp); }   /* far too short */
    setenv("SRS_RSMU_DIR", dd, 1);
    cpm_read_limit_reset();
    cfg_vf(&c);
    CHECK(cpk_start(&c, why, sizeof why) == 0, "t_vf_no_pm_stops: starts (the header is fine)");
    CHECK(run_to_end(&st, 15), "t_vf_no_pm_stops: ends");
    CHECK(st.nsteps > 1 && st.step == 1 && !st.stopped && strstr(st.end_why, "first step"), "t_vf_no_pm_stops: no PM reading in step 1: the check stops there, with a why");
    CHECK(strstr(st.status, "could not be read") != NULL && lock_free(), "t_vf_no_pm_stops: the status says so; the lock is let go");
    setenv("SRS_RSMU_DIR", old, 1);
    free(old);
    cpm_read_limit_reset();
}

/* polish wave: the one result rule for a Boost check that has NO rows (no points at all): never "done, nothing found" (0) */
static void t_cpk_result_boost_no_rows(void)
{
    cpk_status st;
    char msg[400];
    int rc;
    memset(&st, 0, sizeof st);
    st.kind = CPK_BOOST;
    rc = cpk_result(&st, msg, sizeof msg, "\n", NULL);
    CHECK(rc == 3 && strstr(msg, "no step has a row"), "t_cpk_result_boost_no_rows: no points: 3 (not complete), \"no step has a row\", never 0");
    st.stopped = 1;
    rc = cpk_result(&st, msg, sizeof msg, "\n", NULL);
    CHECK(rc == 130 && !strstr(msg, "no step has a row"), "t_cpk_result_boost_no_rows: stopped with no rows: 130 (orange), not 3");
    st.stopped = 0; st.wrong = 1;
    rc = cpk_result(&st, msg, sizeof msg, "\n", NULL);
    CHECK(rc == 1 && strstr(msg, "wrong result") && !strstr(msg, "no step has a row"), "t_cpk_result_boost_no_rows: a wrong result with no rows: 1 (found), the reason is the wrong result");
    st.wrong = 0; st.end_why[0] = 0;
    rc = cpk_result(&st, NULL, 0, NULL, NULL);
    CHECK(rc == 3, "t_cpk_result_boost_no_rows: no message buffer (NULL, 0): still 3, no crash");
}

/* 4.0 chain D, Task 16: the made-up service status of a live CPU session (core 3 CO -28, PPT 120 W) is this stub (cpu-checks-unit does not link
   cpu_tune.c, so live_note.h's weak ctune_live_note is this one). Mode 0 = no session, 1 = live, 2 = live at the first question only (the session
   ended during the run), 3 = the service cannot be read ("unknown") */
static int stub_live, stub_calls;
#define STUB_NOTE "live CPU settings in effect: core 3 CO -28, PPT 120 W"
#define STUB_UNKNOWN "CPU settings: unknown (SRS could not read the service: no answer)"
const char *ctune_live_note(void)
{
    stub_calls++;
    if (stub_live == 1 || (stub_live == 2 && stub_calls == 1)) return STUB_NOTE;
    return stub_live == 3 ? STUB_UNKNOWN : "";
}

/* every report of a CPU check (Boost, Clock stretch, Voltage-frequency, Efficiency) prints its OWN note (from its status) as one last line, and nothing
   about the service at draw time: an old stock result viewed while a session is live carries no note */
static void t_cpk_live_note(void)
{
    static cpk_status st;
    static const int kinds[4] = { CPK_BOOST, CPK_STRETCH, CPK_VF, CPK_EFF };
    int k;
    for (k = 0; k < 4; k++) {
        char *plain, *own, *stock, want[8192];
        memset(&st, 0, sizeof st);
        st.kind = kinds[k];
        snprintf(st.status, sizeof st.status, "made-up status");
        stub_live = 0;
        plain = cpk_report_text(&st);
        stub_live = 1; stub_calls = 0;
        stock = cpk_report_text(&st);   /* a result with no note, drawn while a session is live */
        CHECK(stub_calls == 0, "t_cpk_live_note: drawing a report never asks the service");
        snprintf(st.live_note, sizeof st.live_note, "%s", STUB_NOTE);
        stub_live = 0;                  /* ... and one that had a live session, drawn after it ended */
        own = cpk_report_text(&st);
        snprintf(want, sizeof want, "%s\n%s\n", plain ? plain : "", STUB_NOTE);
        CHECK(plain && !strstr(plain, "live CPU settings"), "t_cpk_live_note: no session: no note (every kind)");
        CHECK(plain && stock && !strcmp(stock, plain), "t_cpk_live_note: an old stock result drawn while a session is live: no note, byte for byte as before (every kind)");
        CHECK(plain && own && !strcmp(own, want), "t_cpk_live_note: a result that had a live session, drawn after it ended: the same report plus its note line (every kind)");
        free(plain); free(own); free(stock);
    }
}

static void t_cpk_live_note_run(void)
{
    cpk_cfg c;
    cpk_status st;
    char why[200] = "";
    int m;
    for (m = 0; m < 4; m++) {   /* none / live / live at the start only / unknown */
        static const int mode[4] = { 0, 1, 2, 3 };
        stub_live = mode[m]; stub_calls = 0;
        cfg_boost(&c);
        if (cpk_start(&c, why, sizeof why)) { CHECK(0, "t_cpk_live_note_run: starts"); return; }
        CHECK(run_to_end(&st, 15), "t_cpk_live_note_run: ends");
        stub_live = 0;
        if (m == 0) CHECK(!st.live_note[0], "t_cpk_live_note_run: no session: an empty note");
        if (m == 1) CHECK(!strcmp(st.live_note, STUB_NOTE), "t_cpk_live_note_run: a live session at the start and the end: its note");
        if (m == 2) CHECK(strstr(st.live_note, "live CPU settings changed during the run") && strstr(st.live_note, "at the end none"), "t_cpk_live_note_run: a session that ended during the run: says the settings changed, and how");
        if (m == 3) CHECK(!strcmp(st.live_note, STUB_UNKNOWN), "t_cpk_live_note_run: unknown: the unknown note");
        {
            char *rep = cpk_report_text(&st);
            CHECK(rep && (st.live_note[0] ? strstr(rep, st.live_note) != NULL : !strstr(rep, "live CPU settings")), "t_cpk_live_note_run: the report carries exactly the run's note");
            free(rep);
        }
    }
}

int main(void)
{
    char tmpl[] = "/tmp/cpu-checks-unit-XXXXXX", p[400];
    char *d = mkdtemp(tmpl);
    const char *pre = getenv("LD_PRELOAD");
    if (!d) return 2;
    snprintf(base, sizeof base, "%s", d);
    snprintf(root, sizeof root, "%s/root", d);
    snprintf(pmd, sizeof pmd, "%s/rsmu", d);
    snprintf(kmsg, sizeof kmsg, "%s/kmsg", d);
    snprintf(fakelog, sizeof fakelog, "%s/fake.log", d);
    snprintf(benchlock, sizeof benchlock, "%s/bench.lock", d);
    mkdir(root, 0755);
    snprintf(p, sizeof p, "%s/home", d);  mkdir(p, 0700); setenv("HOME", p, 1);
    snprintf(p, sizeof p, "%s/state", d); mkdir(p, 0700); setenv("XDG_STATE_HOME", p, 1);
    snprintf(p, sizeof p, "%s/run", d);   mkdir(p, 0700); setenv("XDG_RUNTIME_DIR", p, 1);
    snprintf(p, sizeof p, "%s/cache", d); mkdir(p, 0700); setenv("XDG_CACHE_HOME", p, 1);
    append(kmsg, "");
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    setenv("SRS_RSMU_DIR", pmd, 1);
    setenv("SRS_BASE_CLOCK_MHZ", "100", 1);
    setenv("SRS_TEST_CPUSEE_KMSG", kmsg, 1);
    setenv("SRS_TEST_CPUSEE_QUIET_MS", "100", 1);
    setenv("SRS_TEST_CPUSEE_SECS", "0.8", 1);
    setenv("SRS_TEST_CPUSEE_EFF_LAX", "1", 1);   /* runs under a second have one PM reading: the thin-run rule is off except in t_eff_coverage */
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "0", 1);
    setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "100", 1);   /* steps under 1 s need fresh readings; the real 1 s: t_pm_hammer, t_pm_check_reads */
    setenv("SRS_TEST_BENCH_LOCK", benchlock, 1);
    setenv("FAKE_SYSFS_LOG", fakelog, 1);
    /* 4.3: the busy-PC figures of every check come from a made-up quiet PC (tests/busy_fixtures/quiet), never the real /proc;
       t_cpk_one_core_busy switches to the busy one */
    if (!realpath("tests/busy_fixtures", g_busyfix)) { printf("cpu-checks-unit: run from the source tree (tests/busy_fixtures missing)\n"); return 1; }
    busy_hook("quiet");
    mktree();
    mkpm();
    snprintf(hdir, sizeof hdir, "%s/rsmu-watched", d);
    mkpm_at(hdir);
    {   /* a record another check (task 8) already wrote: its key must survive a Boost run */
        char rp[600];
        rr_state_path(rp, sizeof rp, "cpu-check-run.json", 1);
        rr_write_synced(rp, "{\"eff_history\": [{\"secs\": 60}, {\"secs\": 60}]}\n");
    }
    CHECK(pre && strstr(pre, "fake-sysfs"), "the fake-sysfs shim is preloaded (its BLOCKED net is on)");
    CHECK(sysconf(_SC_NPROCESSORS_CONF) < NOCPU, "this PC has no CPU 250 (the not-available tests need one that is not there)");
    {   /* review M-9: the memory of one check's points is bounded, and what a dropped sample found is not lost */
        int stride = 0, cap;
        cpk_point k, d;
        cap = cpk_plan_points(11, 8.0, &stride);
        CHECK(stride == 1 && cap == 11 * ((int)(8.0 * 1000.0 / CPK_SAMPLE_MS) + 1 + 6) + 4, "t_cpk_points (M-9): a default-length check keeps every sample (stride 1)");
        cap = cpk_plan_points(2 * 16 + 3 + 32, 600.0, &stride);   /* --secs 600 on 32 threads (67 steps) */
        CHECK(stride > 1 && (double)cap * (double)sizeof(cpk_point) < 64.0 * 1024 * 1024, "t_cpk_points (M-9): --secs 600, 67 steps: decimated, the array under 64 MB");
        cap = cpk_plan_points(2 * 128 + 3, 600.0, &stride);
        CHECK((double)cap * (double)sizeof(cpk_point) < 64.0 * 1024 * 1024 * 1.5, "t_cpk_points (M-9): even 259 steps stay near the bound");
        memset(&k, 0, sizeof k); memset(&d, 0, sizeof d);
        k.mce = -1; d.mce = 3; d.wrong = 1; d.mce_boundary = 1; d.stopped_early = 1;
        cpk_fold_point(&k, &d);
        CHECK(k.mce == 3 && k.wrong && k.mce_boundary && k.stopped_early, "t_cpk_points (M-9): a dropped sample's machine checks, wrong result, boundary and stop are folded into the kept one");
        d.mce = 2; d.wrong = 0;
        cpk_fold_point(&k, &d);
        CHECK(k.mce == 5, "t_cpk_points (M-9): machine-check counts add up");
    }
    t_cpk_cppc_order();
    t_cpk_result_boost_no_rows();
    t_cpk_live_note();
    t_cpk_live_note_run();
    t_cpk_boost_rows();
    t_cpk_not_built();
    t_cpk_run_short();
    t_cpk_stop();
    t_cpk_wrong();
    t_cpk_gate();
    t_cpk_ask();
    t_cpk_race();
    t_cpk_live_session();
    t_cpk_one_core_busy();
    t_cpk_result_name_not_watched();
    t_cpk_mce();
    t_cpk_mce_lost();
    t_cpk_did_not_run();
    t_cpk_mce_edge();
    t_cpk_mce_line();
    t_pm_hammer();
    t_pm_check_reads();
    t_cpk_worker();
    t_stretch_verdicts();
    t_stretch_rows();
    t_stretch_eclk_raw_c11();
    t_stretch_b_basis();
    t_stretch_eclk104();
    t_freq_target_eclk104();
    t_freq_basis_eclk104();
    t_stretch_words();
    t_stretch_c2_owner();
    t_other_srs_procs();
    t_other_share();
    t_cfield_by_key();
    t_spin_sane();
    t_stretch_clk_req_c1();
    t_cpk_irq_note();
    t_stretch_stop();
    t_stretch_pm_reads();
    t_vf_fit();
    t_vf_many();
    t_vf_no_volt();
    t_vf_flags();
    t_eff_integral();
    t_eff_no_ppt();
    t_eff_incomplete();
    t_eff_ppt_provisional();
    t_eff_change();
    t_eff_history_20();
    t_eff_history_bad();
    t_eff_run();
    t_eff_run_stop();
    t_eff_run_wrong();
    t_eff_pm_reads();
    t_vf_refuse();
    t_vf_run();
    t_vf_stop();
    t_vf_slope_noise();
    t_vf_c2_owner();
    t_eff_coverage();
    t_eff_save_twice();
    t_start_many_cores();
    t_vf_no_pm_stops();
    CHECK(no_blocked(), "no BLOCKED in the fake log (whole run)");
    { char c[600]; snprintf(c, sizeof c, "chmod -R u+rwX %s; rm -rf %s", d, d); if (system(c)) {} }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
