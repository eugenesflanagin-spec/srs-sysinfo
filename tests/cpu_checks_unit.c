/* tests/cpu_checks_unit.c - cpu_checks.c, the CPU checks runner and Boost by core count (SRS 4.0, chain C task 6), on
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
#include "sec.h"
#include "tjson.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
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
    for (i = 0; i < 8; i++) { t[301 + i] = 1.0f + i / 100.0f; t[309 + i] = 40.0f + i; t[317 + i] = 4.5f + i / 10.0f; }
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
    CHECK(rows == 2 && r[0].ppt == -1, "t_cpk_run_short: PPT stays not read until C-1 (cpm_get)");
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
    c.kind = CPK_STRETCH;
    CHECK(cpk_start(&c, why, sizeof why) == -1 && why[0], "t_cpk_not_built: a check that is not built yet is refused with words");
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
    CHECK(out.cpu_seen[0] == 0 && out.spin_mhz[0] == -1 && out.spin_mhz[1] == -1, "t_cpk_worker: CPK_WORK_SPIN before Task 7: -1 (not measured)");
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
    setenv("SRS_TEST_CPUSEE_OTHER_PCT", "0", 1);
    setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "100", 1);   /* steps under 1 s need fresh readings; the real 1 s: t_pm_hammer, t_pm_check_reads */
    setenv("SRS_TEST_BENCH_LOCK", benchlock, 1);
    setenv("FAKE_SYSFS_LOG", fakelog, 1);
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
    t_cpk_cppc_order();
    t_cpk_boost_rows();
    t_cpk_not_built();
    t_cpk_run_short();
    t_cpk_stop();
    t_cpk_wrong();
    t_cpk_gate();
    t_cpk_ask();
    t_cpk_race();
    t_cpk_live_session();
    t_cpk_mce();
    t_cpk_mce_lost();
    t_cpk_did_not_run();
    t_cpk_mce_edge();
    t_pm_hammer();
    t_pm_check_reads();
    t_cpk_worker();
    CHECK(no_blocked(), "no BLOCKED in the fake log (whole run)");
    { char c[600]; snprintf(c, sizeof c, "chmod -R u+rwX %s; rm -rf %s", d, d); if (system(c)) {} }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
