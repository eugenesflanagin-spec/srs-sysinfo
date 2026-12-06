/* cpu_checks.c - the CPU checks runner (SRS 4.0 "see everything", chain C, task 6). See cpu_checks.h.
 *
 * Threads: cpk_start runs on the caller's thread (the gate: lock, lg_blocked, lg_ask) and starts the runner. The runner
 * runs the steps one after another through A's ctest_run and starts a sampler thread, which reads one CPU monitor sample
 * every CPK_SAMPLE_MS while a step loads and polls the machine-check monitor. Points are appended under g.mu into an
 * array allocated once at the start (it never moves), and are never changed after they are published, so cpk_tick hands
 * the array itself to the caller. The runner lets go of cpu-check.lock itself when the check ends; cpk_tick joins it.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_checks.h"
#include "core_test.h"
#include "cpu_loads.h"
#include "load_gate.h"
#include "mce_monitor.h"
#include "run_record.h"
#include "tjson.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define REC_NAME "cpu-check-run.json"
#define BUSY_WORDS "a CPU check is already running (in another SRS window?)"

static double now_s(void)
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

static int testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* a test hook's decimal (SRS_TESTING=1 only); -1 = not set or not a number */
static double hook_num(const char *name)
{
    const char *v = testing() ? getenv(name) : NULL;
    char *e;
    double d;
    if (!v || !*v) return -1;
    d = strtod(v, &e);
    return *e || !isfinite(d) || d < 0 ? -1 : d;
}

/* the made-up /sys of a test (as cpu_topo.c's rule: SRS_TESTING=1 and an absolute SRS_TEST_SYSFS_ROOT), else "" */
static const char *sys_root(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    if (!testing() || !r || r[0] != '/' || !r[1] || strlen(r) >= 200) return "";
    return r;
}

static const char *kind_name(int k)
{
    switch (k) {
    case CPK_BOOST: return "Boost by core count";
    case CPK_STRETCH: return "Clock stretch & frequency";
    case CPK_VF: return "V/F picture";
    case CPK_EFF: return "Efficiency";
    }
    return "CPU check";
}

/* ---------------------------------------------------------------- pure */

int cpk_cppc_order(const cpm_sample *s, int *order)
{
    int i, j, n = s->ncore > 0 ? (s->ncore < CT_MAX_CORES ? s->ncore : CT_MAX_CORES) : 0;
    for (i = 0; i < n; i++) order[i] = i;
    for (i = 1; i < n; i++) {   /* insertion sort: rank high to low (no rank = last), ties by core number */
        int v = order[i];
        for (j = i; j > 0; j--) {
            int u = order[j - 1];
            int ru = s->rank[u] > 0 ? s->rank[u] : -1, rv = s->rank[v] > 0 ? s->rank[v] : -1;
            if (ru > rv || (ru == rv && s->core[u] <= s->core[v])) break;
            order[j] = u;
        }
        order[j] = v;
    }
    return n;
}

/* the effective clock of core index k in a sample: the PM table's when read, else cpufreq's; -1 = none */
static double eff_mhz(const cpm_sample *s, int k)
{
    double m = cpm_core_mhz(s, CPMC_CLK_EFF, k);
    if (m > 0) return m;
    return s->cur_mhz[k] > 0 ? s->cur_mhz[k] : -1;
}

int cpk_boost_rows(const cpk_point *p, int n, cpk_boost_row *rows, int max)
{
    int nr = 0, last = 0;
    if (!p || n <= 0 || !rows || max <= 0) return 0;
    while (nr < max) {
        int i, k, step = 0, nclk = 0, nv = 0, np = 0, nt = 0, lim_n[8] = { 0 }, sum = 0, unwatched = 0;
        double sclk = 0, sv = 0, sp = 0, st = 0, lo = -1;
        cpk_boost_row *r = &rows[nr];
        for (i = 0; i < n; i++)   /* the next step number above the last one */
            if (p[i].step > last && (!step || p[i].step < step)) step = p[i].step;
        if (!step) break;
        memset(r, 0, sizeof *r);
        r->avg_mhz = r->min_mhz = r->vcore = r->ppt = r->thm = -1;
        r->limiter = CPM_LIM_UNKNOWN;
        r->mce = -1;
        for (i = 0; i < n; i++) {
            const cpk_point *q = &p[i];
            double v;
            if (q->step != step) continue;
            if (q->nbusy > r->nbusy) r->nbusy = q->nbusy;
            if (q->wrong) r->wrong = 1;
            if (q->did_not_run) r->did_not_run = 1;
            if (q->stopped_early) r->stopped_early = 1;
            if (q->mce < 0) unwatched = 1;
            else { sum += q->mce; if (q->mce > 0 && q->mce_boundary) r->mce_boundary = 1; }
            if (q->load < 0) continue;   /* a step's end marker: not under load, its readings never count */
            for (k = 0; k < q->s.ncore && k < CT_MAX_CORES; k++) {
                double m;
                if (!q->busy[k] || (m = eff_mhz(&q->s, k)) <= 0) continue;
                sclk += m; nclk++;
                if (lo < 0 || m < lo) lo = m;
            }
            if (q->s.pm_ok && cpm_get(&q->s.pm, CPMF_VCORE, &v) == CPM_OK) { sv += v; nv++; }
            if (q->s.pm_ok && cpm_get(&q->s.pm, CPMF_PPT, &v) == CPM_OK) { sp += v; np++; }
            if (q->s.tctl >= 0) { st += q->s.tctl; nt++; }
            if (q->s.limiter > CPM_LIM_UNKNOWN && q->s.limiter < 8) lim_n[q->s.limiter]++;
        }
        /* machine checks: never 0 when part of the step was not watched; errors seen with a part not watched are "at least" */
        r->mce = sum > 0 ? sum : unwatched ? -1 : 0;
        r->mce_missed = sum > 0 && unwatched;
        if (nclk) { r->avg_mhz = sclk / nclk; r->min_mhz = lo; }
        if (nv) r->vcore = sv / nv;
        if (np) r->ppt = sp / np;
        if (nt) r->thm = st / nt;
        for (k = CPM_LIM_NONE; k < 8; k++) if (lim_n[k] > (r->limiter > CPM_LIM_UNKNOWN ? lim_n[r->limiter] : 0)) r->limiter = k;
        last = step;
        nr++;
    }
    return nr;
}


/* ---- Clock stretch & frequency: the pure parts ---- */

int cpk_stretch_verdict(double gap_a_pct, double gap_b_pct)
{
    double g;
    if (!(gap_a_pct >= 0) && !(gap_b_pct >= 0)) return CPK_NOT_MEASURED;   /* a measure that is missing is < 0 (or not a number) */
    g = gap_a_pct >= 0 && gap_a_pct >= gap_b_pct ? gap_a_pct : gap_b_pct;
    if (g < CPK_TH_MAYBE) return CPK_NO_STRETCH;
    return g < CPK_TH_SEEN ? CPK_MAYBE_STRETCH : CPK_STRETCH_SEEN;
}

double cpk_target_mhz(int highest_perf, int nominal_perf, double nominal_mhz, double ratio)
{
    if (highest_perf <= 0 || nominal_perf <= 0 || !(nominal_mhz > 0)) return -1;
    return nominal_mhz * highest_perf / nominal_perf * (ratio > 0 ? ratio : 1.0);
}

/* the PM table's requested clock of core index k, real MHz on the basis cpm_core_mhz uses; -1 = none. Only a "clk_req" row of
   the table's own version counts (C1-2: there is none in 4.0): never 317, 325 or scaling_cur_freq */
static double req_mhz_of(const cpm_sample *s, int k)
{
    const cpm_cfield *cf;
    double v;
    if (!s->pm_ok || k < 0 || k >= CPM_MAXC) return -1;
    cf = cpm_cfield_by_key(s->pm.version, "clk_req");
    if (!cf || cf->id < 0 || cf->id >= CPMC_N || s->pm.chave[cf->id][k] != CPM_OK) return -1;
    v = s->pm.c[cf->id][k];
    if (v < 0.05) return -1;
    return v * 1000.0 * (s->pm_clk_100 && s->ratio > 0 ? s->ratio : 1.0);
}

static double gap_pct(double got, double want)   /* 1 - got / want in %, never below 0; -1 = a side missing */
{
    double g;
    if (!(got > 0) || !(want > 0)) return -1;
    g = (1.0 - got / want) * 100.0;
    return g > 0 ? g : 0;
}

int cpk_stretch_rows(const cpk_point *p, int n, cpk_stretch_row *rows, int max)
{
    int nr = 0, last = 0;
    if (!p || n <= 0 || !rows || max <= 0) return 0;
    while (nr < max) {
        int i, step = 0, core = -1, k, npm = 0, ncpu = 0, nreq = 0, npair = 0, sum = 0, unwatched = 0;
        double spm = 0, scpu = 0, sreq = 0, pe = 0, pr = 0, best = -1, work = -1, tgt = -1, ratio = 1;
        int pm100 = 0, bpm = 0, bcpu = 0;
        cpk_stretch_row *r = &rows[nr];
        for (i = 0; i < n; i++)
            if (p[i].step > last && (!step || p[i].step < step)) step = p[i].step;
        if (!step) break;
        memset(r, 0, sizeof *r);
        r->core = -1;
        r->req_mhz = r->eff_mhz = r->work_mhz = r->rep_mhz = r->gap_a = r->gap_b = r->target_mhz = r->best_mhz = -1;
        r->mce = -1;
        for (i = 0; i < n; i++)   /* the step's core: the one busy core of its points */
            if (p[i].step == step && core < 0)
                for (k = 0; k < p[i].s.ncore && k < CT_MAX_CORES; k++)
                    if (p[i].busy[k]) { core = k; r->core = p[i].s.core[k]; break; }
        for (i = 0; i < n; i++) {
            const cpk_point *q = &p[i];
            double e, pm, rq;
            if (q->step != step) continue;
            if (q->wrong) r->wrong = 1;
            if (q->did_not_run) r->did_not_run = 1;
            if (q->stopped_early) r->stopped_early = 1;
            if (q->mce < 0) unwatched = 1;
            else { sum += q->mce; if (q->mce > 0 && q->mce_boundary) r->mce_boundary = 1; }
            if (core >= 0 && core < CT_MAX_CORES && q->work_mhz[core] > 0) work = q->work_mhz[core];   /* the chain's result rides on a marker */
            if (q->load < 0 || core < 0 || core >= q->s.ncore) continue;   /* a marker: its readings never count */
            pm = cpm_core_mhz(&q->s, CPMC_CLK_EFF, core);
            rq = q->req_mhz[core];
            if (pm > 0) { spm += pm; npm++; }
            else if (q->s.cur_mhz[core] > 0) { scpu += q->s.cur_mhz[core]; ncpu++; }
            if ((e = eff_mhz(&q->s, core)) > best) best = e;
            if (pm > 0) bpm = 1; else if (q->s.cur_mhz[core] > 0) bcpu = 1;
            ratio = q->s.ratio > 0 ? q->s.ratio : 1.0; pm100 = q->s.pm_clk_100;
            if (rq > 0) { sreq += rq; nreq++; }
            if (rq > 0 && pm > 0) { pe += pm; pr += rq; npair++; }   /* (a) compares each reading with its own request */
            if (q->target_mhz[core] > 0) tgt = q->target_mhz[core];
        }
        r->mce = sum > 0 ? sum : unwatched ? -1 : 0;
        r->mce_missed = sum > 0 && unwatched;
        if (npm) { r->eff_mhz = spm / npm; r->eff_src = CPK_SRC_PM; }
        else if (ncpu) { r->eff_mhz = scpu / ncpu; r->eff_src = CPK_SRC_CPUFREQ; }
        if (nreq) r->req_mhz = r->rep_mhz = sreq / nreq;
        r->work_mhz = work;
        r->target_mhz = tgt;
        r->best_mhz = best;
        r->best_src = bpm && bcpu ? CPK_SRC_MIXED : bpm ? CPK_SRC_PM : bcpu ? CPK_SRC_CPUFREQ : CPK_SRC_NONE;
        r->ratio = ratio; r->pm_clk_100 = pm100;
        if (npair) r->gap_a = gap_pct(pe / npair, pr / npair);
        r->gap_b = gap_pct(work, r->rep_mhz);   /* the chain against the REQUESTED clock only: no request, no measure */
        if (fabs(ratio - 1.0) > 1e-6 && !pm100) r->gap_b = -1;   /* eCLK != 100 and the PM clock's basis unconfirmed: the request is on that basis, the chain is real: waits for C-1 */
        /* a step that did not run, or whose chain stopped responding, is never a clean row, whatever its gaps */
        r->verdict = r->did_not_run || r->wrong || r->stopped_early ? CPK_NOT_MEASURED : cpk_stretch_verdict(r->gap_a, r->gap_b);
        last = step;
        nr++;
    }
    return nr;
}

static void mhz_commas(char *b, size_t n, double v)   /* 5040.4 -> "5,040" */
{
    long m = (long)(v + 0.5);
    if (m >= 1000) snprintf(b, n, "%ld,%03ld", m / 1000, m % 1000);
    else snprintf(b, n, "%ld", m);
}

void cpk_stretch_words(const cpk_stretch_row *r, char *out, size_t n)
{
    char a[32], t[32], clause[260], fr[160], hint[160] = "", src[40] = "";
    if (!n) return;
    if (r->did_not_run) { snprintf(out, n, "did not run: no result for this core."); return; }
    if (r->stopped_early) { snprintf(out, n, "Stopped early (a partial step): no result for this core."); return; }
    if (r->wrong) { snprintf(out, n, "the timed chain stopped responding: no stretching result for this core."); return; }
    if (r->verdict == CPK_NOT_MEASURED)
        snprintf(clause, sizeof clause, "Clock stretching: not available in 4.0 (the CPU's requested clock is not confirmed yet).");
    else {
        const char *v = r->verdict == CPK_NO_STRETCH ? "no stretching seen" : r->verdict == CPK_MAYBE_STRETCH ? "possible stretching" : "stretching";
        const char *how = r->gap_a >= 0 && r->gap_b >= 0 ? "the requested vs effective clock and the timed chain"
                          : r->gap_a >= 0 ? "the requested vs effective clock only" : "the timed dependency chain only";
        double g = r->gap_a >= r->gap_b ? r->gap_a : r->gap_b;
        snprintf(clause, sizeof clause, "Clock stretching: %s (largest gap %.1f %%, by %s).", v, g, how);
        if (r->verdict == CPK_STRETCH_SEEN)
            snprintf(hint, sizeof hint, " Stretching is a sign of too little voltage: often a Curve Optimizer value too far negative. Nothing was changed.");
    }
    {   /* the percentage needs both on one basis: a PM clock (or a mix) at eCLK != 100 with the PM basis unconfirmed has none */
        int pm_inv = r->best_src == CPK_SRC_PM || r->best_src == CPK_SRC_MIXED;
        int open_basis = pm_inv && fabs(r->ratio - 1.0) > 1e-6 && !r->pm_clk_100;
        if (r->best_mhz > 0 && r->target_mhz > 0) {
            mhz_commas(a, sizeof a, r->best_mhz);
            mhz_commas(t, sizeof t, r->target_mhz);
            if (open_basis) snprintf(fr, sizeof fr, "Frequency: best %s MHz, boost target %s MHz (no percentage until the owner's C-1 check settles the PM clock's basis)", a, t);
            else snprintf(fr, sizeof fr, "Frequency: reaches %s of %s MHz (%.1f %%)", a, t, r->best_mhz / r->target_mhz * 100.0);
        } else if (r->best_mhz > 0) {
            mhz_commas(a, sizeof a, r->best_mhz);
            snprintf(fr, sizeof fr, "Frequency: best %s MHz (its boost target is not known)", a);
        } else snprintf(fr, sizeof fr, "Frequency: not read");
    }
    if (r->best_src == CPK_SRC_PM) snprintf(src, sizeof src, " Clock: the PM table's.");
    else if (r->best_src == CPK_SRC_CPUFREQ) snprintf(src, sizeof src, " Clock: cpufreq's.");
    else if (r->best_src == CPK_SRC_MIXED) snprintf(src, sizeof src, " Clock: mixed (the PM table's and cpufreq's).");
    snprintf(out, n, "%s%s%s %s.%s", r->stopped_early ? "Stopped early (a partial step). " : "", clause, hint, fr, src);
}

/* ---------------------------------------------------------------- the runner's state */

static struct {
    pthread_mutex_t mu;
    int running, thread_live;   /* running: the runner still works; thread_live: not joined yet */
    pthread_t th, sth;
    int kind, nsteps, nsel;
    double secs, t0;
    int sel_core[CT_MAX_CORES], sel_cpu[CT_MAX_CORES];   /* the chosen cores in CPPC order, and their first threads */
    int lock_fd;
    int stop;                   /* __atomic: Stop */
    int quit;                   /* __atomic: the sampler ends */
    int step, load;             /* the step loading now (load -1 = between steps) */
    double step_t0, step_left;
    char status[200], warn[160], end_why[200], mce_warn[200], other_warn[100];
    int stopped, wrong, mce_total;
    cpk_point *pts; int npts, cap;
    /* machine checks: mc is used under mcmu only (the sampler during a step, the runner at a step's end, where it holds
       mcmu across "load = -1" and the forced rebuild, so no count of step k can slip into step k + 1). The counts found
       wait in pend_* (under mu) for the next point of the step, or for the step's end marker */
    pthread_mutex_t mcmu;
    mcm *mc; int mce_watched, mce_lost, lost0, pend_mce, pend_boundary;
    char sysroot[200];
    double tgt[CT_MAX_CORES];   /* the boost target of sel_core[k] (real MHz, -1 = not known) */
    char stretch_warn[100];
    unsigned long long cpu_busy0, cpu_tot0, self0; int have_cpu0; double other_max;
} g = { .mu = PTHREAD_MUTEX_INITIALIZER, .mcmu = PTHREAD_MUTEX_INITIALIZER, .lock_fd = -1 };

static void set_warn_locked(void)
{
    snprintf(g.warn, sizeof g.warn, "%s%s%s%s%s", g.stretch_warn, g.stretch_warn[0] && (g.mce_warn[0] || g.other_warn[0]) ? "; " : "",
             g.mce_warn, g.mce_warn[0] && g.other_warn[0] ? "; " : "", g.other_warn);
}

/* ---------------------------------------------------------------- another program's CPU use */

static int read_cpu_times(unsigned long long *busy, unsigned long long *tot, unsigned long long *self)
{
    unsigned long long v[10] = { 0 }, ut = 0, st = 0;
    char line[512], *p;
    FILE *f = fopen("/proc/stat", "r");
    int i;
    if (!f) return -1;
    if (!fgets(line, sizeof line, f) || strncmp(line, "cpu ", 4)) { fclose(f); return -1; }
    fclose(f);
    p = line + 4;
    for (i = 0; i < 10; i++) v[i] = strtoull(p, &p, 10);
    /* user nice system idle iowait irq softirq steal (guest time is already in user) */
    *busy = v[0] + v[1] + v[2] + v[5] + v[6] + v[7];
    *tot = *busy + v[3] + v[4];
    if (!(f = fopen("/proc/self/stat", "r"))) return -1;
    if (!fgets(line, sizeof line, f)) { fclose(f); return -1; }
    fclose(f);
    if (!(p = strrchr(line, ')'))) return -1;
    /* after ") ": state(3) ppid pgrp session tty_nr tpgid flags minflt cminflt majflt cmajflt utime(14) stime(15) */
    for (i = 0, p++; i < 11 && p; i++) p = strchr(p + 1, ' ');
    if (!p || sscanf(p, " %llu %llu", &ut, &st) != 2) return -1;
    *self = ut + st;
    return 0;
}

/* another program's share of all CPUs since the last call, in % (-1 = not known yet) */
static double other_pct(void)
{
    unsigned long long b, t, s;
    double h = hook_num("SRS_TEST_CPUSEE_OTHER_PCT"), pct = -1;
    if (h >= 0) return h;
    if (read_cpu_times(&b, &t, &s)) return -1;
    if (g.have_cpu0 && t > g.cpu_tot0) {
        double db = (double)(b - g.cpu_busy0), ds = (double)(s - g.self0), dt = (double)(t - g.cpu_tot0);
        pct = (db - ds) / dt * 100.0;
        if (pct < 0) pct = 0;
    }
    g.cpu_busy0 = b; g.cpu_tot0 = t; g.self0 = s; g.have_cpu0 = 1;
    return pct;
}

/* ---------------------------------------------------------------- points */

/* append a point (under g.mu); the array was sized at the start, never grows */
static void add_point_locked(const cpk_point *p)
{
    if (g.npts < g.cap) g.pts[g.npts++] = *p;
}

static void fill_busy(cpk_point *p, int step)
{
    int i, k, lo = g.kind == CPK_STRETCH ? step - 1 : 0;   /* Clock stretch: the step's one core; Boost: the first step cores */
    p->nbusy = 0;
    memset(p->busy, 0, sizeof p->busy);
    for (i = 0; i < p->s.ncore && i < CT_MAX_CORES; i++)
        for (k = lo; k < step && k < g.nsel; k++)
            if (p->s.core[i] == g.sel_core[k]) { p->busy[i] = 1; p->nbusy++; break; }
}

/* one point of step / load, read now (machine checks: set by the caller from the pending counts) */
static void read_point(cpk_point *p, int step, int load, double step_t0, int flags)
{
    int i;
    double t = now_s();   /* stamped when it is taken, before the (slower) read */
    memset(p, 0, sizeof *p);
    /* NULL: cpm_report_dir() (SRS_RSMU_DIR in a test, never the real driver); the PM table through cpu_pm.c's limiter */
    cpm_sample_read_opts(NULL, g.sysroot, &p->s, flags);
    p->step = step;
    p->load = load;
    p->t_s = t - g.t0;
    p->step_t_s = step_t0 - g.t0;
    for (i = 0; i < CT_MAX_CORES; i++) { p->work_mhz[i] = -1; p->req_mhz[i] = -1; p->target_mhz[i] = -1; }
    for (i = 0; i < p->s.ncore && i < CT_MAX_CORES; i++) {
        int k;
        p->req_mhz[i] = req_mhz_of(&p->s, i);
        for (k = 0; k < g.nsel; k++) if (g.sel_core[k] == p->s.core[i]) p->target_mhz[i] = g.tgt[k];
    }
    fill_busy(p, step);
}

/* the "around the step boundary" width: CPK_MCE_EDGE_S, or a quarter of the step when steps are shorter (tests) */
static double mce_edge(double secs)
{
    return secs / 4 < CPK_MCE_EDGE_S ? secs / 4 : CPK_MCE_EDGE_S;
}

/* read the kernel log (now = 1: rebuild the counts at once) and put what is new on the pending count. Call with g.mcmu held.
   step_t0 / secs: the step the lines arrived in; post = 1: after the last load (always around a boundary) */
static void mce_take_locked(int now, double step_t0, double secs, int post)
{
    mcm_counts k;
    double first = -1, last = -1, edge = mce_edge(secs);
    int d;
    if (!g.mc) return;
    memset(&k, 0, sizeof k);
    d = mcm_poll_at(g.mc, now, &k, &first, &last);
    pthread_mutex_lock(&g.mu);
    if ((!k.checked || k.lost > g.lost0) && !g.mce_lost) {   /* never "no errors" when the log was not fully read */
        g.mce_lost = 1;
        snprintf(g.mce_warn, sizeof g.mce_warn, "machine checks may have been missed from step %d on: the kernel log %s", g.step,
                 k.checked ? "overran or could not be read to the end (lines were lost)" : "could not be read");
        set_warn_locked();
    }
    if (d > 0) {
        g.pend_mce += d;
        g.mce_total += d;
        if (post || first < step_t0 + edge || last > step_t0 + secs - edge) g.pend_boundary = 1;
    }
    pthread_mutex_unlock(&g.mu);
}

/* the pending machine checks into p (under g.mu): -1 = not watched (no log, or lost and none seen) */
static void take_pending_locked(cpk_point *p)
{
    if (!g.mc) p->mce = -1;
    else if (g.pend_mce > 0) p->mce = g.pend_mce;
    else p->mce = g.mce_lost ? -1 : 0;
    p->mce_boundary = g.pend_mce > 0 && g.pend_boundary;
    g.pend_mce = 0;
    g.pend_boundary = 0;
}

static void *sampler(void *arg)
{
    int last_step = 0;
    double next = 0;
    (void)arg;
    while (!__atomic_load_n(&g.quit, __ATOMIC_SEQ_CST)) {
        int step, load, stop;
        double t, o, t0s, secs;
        cpk_point p;
        /* the log first: under mcmu, with the step read under it (the runner changes "load" to -1 only holding mcmu) */
        pthread_mutex_lock(&g.mcmu);
        pthread_mutex_lock(&g.mu);
        step = g.step; load = g.load; t0s = g.step_t0; secs = g.secs;
        if (g.kind == CPK_STRETCH && load >= 0) { double l = t0s + secs - now_s(); g.step_left = l > 0 ? l : 0; }   /* no ctest tick here */
        pthread_mutex_unlock(&g.mu);
        if (load >= 0) mce_take_locked(0, t0s, secs, 0);
        pthread_mutex_unlock(&g.mcmu);
        stop = __atomic_load_n(&g.stop, __ATOMIC_SEQ_CST);
        if (step != last_step && load >= 0) {   /* a new step: its first sample once the load has settled a little */
            double first = (double)CPK_SAMPLE_MS / 1000.0;
            if (first > secs / 2) first = secs / 2;
            next = t0s + first;
            last_step = step;
        }
        t = now_s();
        /* no sample between steps, after Stop, or within 0.25 s of the step's end: the load may already be dropping */
        if (load < 0 || stop || t < next || t > t0s + secs - 0.25) { nap(0.02); continue; }
        {   /* PLATYPUS: wait for the limiter rather than take its cached table (which may be from before this step) */
            double w = cpm_read_wait_s(NULL);
            if (w > 0) { next = t + w; nap(0.02); continue; }   /* past the step's last 0.25 s: no more samples in it */
        }
        next += (double)CPK_SAMPLE_MS / 1000.0;
        if (next < t) next = t + (double)CPK_SAMPLE_MS / 1000.0;
        read_point(&p, step, load, t0s, 0);
        if (p.s.pm_ok && p.t_s - p.s.pm_age_s < p.step_t_s) continue;   /* another reader's table from before this step: not
                                                                         this step's reading (it would pull its row toward idle) */
        o = other_pct();
        pthread_mutex_lock(&g.mu);
        /* kept only if its step still loads and nobody pressed Stop meanwhile (else the reading may be of a dropping load) */
        if (g.step == step && g.load >= 0 && !__atomic_load_n(&g.stop, __ATOMIC_SEQ_CST)) {
            take_pending_locked(&p);
            add_point_locked(&p);
        }
        if (o >= CPK_OTHER_WARN_PCT && o >= g.other_max) {
            g.other_max = o;
            snprintf(g.other_warn, sizeof g.other_warn, "another program is using %.0f %% CPU: results will be lower", o);
            set_warn_locked();
        }
        pthread_mutex_unlock(&g.mu);
    }
    return NULL;
}

/* ---------------------------------------------------------------- the run record and the text */

static void jesc(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fprintf(f, "\\%c", *s);
        else if ((unsigned char)*s >= 0x20) fputc(*s, f);
    }
    fputc('"', f);
}

static void jnum(FILE *f, double v, int d)   /* not read (-1) = null; the same in every locale */
{
    char t[64], *c;
    if (!isfinite(v) || v < 0) { fputs("null", f); return; }
    snprintf(t, sizeof t, "%.*f", d, v);
    for (c = t; *c; c++) if (*c == ',') *c = '.';
    fputs(t, f);
}

static const char *lim_word(int lim)
{
    const char *w = cpm_limiter_word(lim);
    if (w && *w) return w;
    return lim == CPM_LIM_NONE ? "none" : "not known";
}

/* the other checks' keys of an existing record, copied as they are (",\"key\": value" each); a damaged record is moved
   aside to .bad and nothing is kept */
static void keep_other_keys(FILE *out, const char *path, const char *mine)
{
    char *t = NULL, bad[620];
    const char *p;
    struct stat sb;
    FILE *f = fopen(path, "r");
    size_t n;
    if (!f) return;
    if (fstat(fileno(f), &sb) || sb.st_size <= 0 || sb.st_size > (4 << 20) || !(t = malloc((size_t)sb.st_size + 1))) { fclose(f); return; }
    n = fread(t, 1, (size_t)sb.st_size, f);
    fclose(f);
    t[n] = 0;
    p = tj_ws(t);
    if (*p != '{' || !tj_skip(p, 0)) goto damaged;
    p = tj_ws(p + 1);
    while (*p && *p != '}') {
        const char *k = p, *ke = tj_skip_str(p), *v, *ve;
        if (!ke) goto damaged;
        p = tj_ws(ke);
        if (*p != ':') goto damaged;
        v = tj_ws(p + 1);
        if (!(ve = tj_skip(v, 0))) goto damaged;
        if (!((size_t)(ke - k) == strlen(mine) + 2 && !strncmp(k + 1, mine, strlen(mine))))
            fprintf(out, ", %.*s: %.*s", (int)(ke - k), k, (int)(ve - v), v);
        p = tj_ws(ve);
        if (*p == ',') p = tj_ws(p + 1);
    }
    free(t);
    return;
damaged:
    free(t);
    snprintf(bad, sizeof bad, "%s.bad", path);
    if (rename(path, bad)) { /* written over below anyway */ }
}

static const char *verdict_key(int v)
{
    return v == CPK_NO_STRETCH ? "none" : v == CPK_MAYBE_STRETCH ? "maybe" : v == CPK_STRETCH_SEEN ? "seen" : "not_measured";
}

static void write_record(const cpk_boost_row *r, int nr, const cpk_stretch_row *sr, int nsr)
{
    const int st = g.kind == CPK_STRETCH;
    char path[600], *body = NULL;
    size_t len = 0;
    FILE *f;
    int i;
    rr_state_path(path, sizeof path, REC_NAME, 1);
    if (!(f = open_memstream(&body, &len))) return;
    fprintf(f, "{\"%s\": {\"when\": %lld, \"secs\": ", st ? "stretch" : "boost", (long long)time(NULL));
    jnum(f, g.secs, 1);
    fputs(", \"cores\": [", f);
    for (i = 0; i < g.nsel; i++) fprintf(f, "%s%d", i ? ", " : "", g.sel_core[i]);
    fprintf(f, "], \"steps\": %d, \"stopped\": %s, \"wrong\": %s, \"mce_watched\": %s, \"end_why\": ", g.nsteps,
            g.stopped ? "true" : "false", g.wrong ? "true" : "false", g.mce_watched && !g.mce_lost ? "true" : "false");
    jesc(f, g.end_why);
    fputs(", \"rows\": [", f);
    for (i = 0; st && i < nsr; i++) {
        const cpk_stretch_row *q = &sr[i];
        fprintf(f, "%s{\"core\": %d, \"verdict\": \"%s\", \"req_mhz\": ", i ? ", " : "", q->core, verdict_key(q->verdict));
        jnum(f, q->req_mhz, 0); fputs(", \"eff_mhz\": ", f);
        jnum(f, q->eff_mhz, 0); fputs(", \"work_mhz\": ", f);
        jnum(f, q->work_mhz, 0); fputs(", \"rep_mhz\": ", f);
        jnum(f, q->rep_mhz, 0); fputs(", \"gap_a\": ", f);
        jnum(f, q->gap_a, 2); fputs(", \"gap_b\": ", f);
        jnum(f, q->gap_b, 2); fputs(", \"target_mhz\": ", f);
        jnum(f, q->target_mhz, 0); fputs(", \"best_mhz\": ", f);
        jnum(f, q->best_mhz, 0);
        fprintf(f, ", \"clock\": \"%s\", \"mce\": ", q->best_src == CPK_SRC_PM ? "pm" : q->best_src == CPK_SRC_CPUFREQ ? "cpufreq" : q->best_src == CPK_SRC_MIXED ? "mixed" : "none");
        if (q->mce < 0) fputs("null", f); else fprintf(f, "%d", q->mce);
        fprintf(f, ", \"wrong\": %s, \"did_not_run\": %s, \"stopped_early\": %s, \"mce_missed\": %s}",
                q->wrong ? "true" : "false", q->did_not_run ? "true" : "false", q->stopped_early ? "true" : "false", q->mce_missed ? "true" : "false");
    }
    for (i = 0; !st && i < nr; i++) {
        fprintf(f, "%s{\"busy\": %d, \"avg_mhz\": ", i ? ", " : "", r[i].nbusy);
        jnum(f, r[i].avg_mhz, 0); fputs(", \"min_mhz\": ", f);
        jnum(f, r[i].min_mhz, 0); fputs(", \"vcore\": ", f);
        jnum(f, r[i].vcore, 3); fputs(", \"ppt\": ", f);
        jnum(f, r[i].ppt, 1); fputs(", \"thm\": ", f);
        jnum(f, r[i].thm, 1); fputs(", \"limiter\": ", f);
        jesc(f, lim_word(r[i].limiter));
        fputs(", \"mce\": ", f);
        if (r[i].mce < 0) fputs("null", f); else fprintf(f, "%d", r[i].mce);
        fprintf(f, ", \"wrong\": %s, \"did_not_run\": %s, \"stopped_early\": %s, \"mce_boundary\": %s, \"mce_missed\": %s}",
                r[i].wrong ? "true" : "false", r[i].did_not_run ? "true" : "false", r[i].stopped_early ? "true" : "false",
                r[i].mce_boundary ? "true" : "false", r[i].mce_missed ? "true" : "false");
    }
    fputs("]}", f);
    keep_other_keys(f, path, st ? "stretch" : "boost");
    fputs("}\n", f);
    fclose(f);
    if (body && rr_write_synced(path, body) == -1) {
        pthread_mutex_lock(&g.mu);
        snprintf(g.other_warn + strlen(g.other_warn), sizeof g.other_warn - strlen(g.other_warn), "%sthe result could not be saved (%s)",
                 g.other_warn[0] ? "; " : "", strerror(errno));
        set_warn_locked();
        pthread_mutex_unlock(&g.mu);
    }
    free(body);
}

static void cell_num(char *b, size_t n, double v, int d, const char *unit)
{
    char *c;
    if (v < 0) { snprintf(b, n, "not read"); return; }
    snprintf(b, n, "%.*f%s", d, v, unit);
    for (c = b; *c; c++) if (*c == ',') *c = '.';
}

static char *stretch_report_text(const cpk_status *st)
{
    cpk_stretch_row r[CT_MAX_CORES];
    char *buf = NULL, w[600], req[32], eff[32], wk[32], mc[48];
    size_t len = 0;
    FILE *f;
    int i, nr;
    if (!(f = open_memstream(&buf, &len))) return NULL;
    fprintf(f, "%s (4.0)\n%s\n", kind_name(st->kind), st->status);
    if (st->warn[0]) fprintf(f, "Warning: %s\n", st->warn);
    nr = cpk_stretch_rows(st->pts, st->npts, r, CT_MAX_CORES);
    fputs("\nOne core at a time, one thread, its sibling idle. Clock stretching needs the CPU's requested clock, which is not\n"
          "confirmed in 4.0; the frequency line (best clock against the boost target) does not.\n\n", f);
    for (i = 0; i < nr; i++) {
        if (r[i].did_not_run) {
            fprintf(f, "Core %d: did not run: %s\n", r[i].core, st->end_why[0] ? st->end_why : "the step could not start");
            continue;
        }
        cpk_stretch_words(&r[i], w, sizeof w);
        cell_num(req, sizeof req, r[i].req_mhz, 0, " MHz");
        cell_num(eff, sizeof eff, r[i].eff_mhz, 0, " MHz");
        cell_num(wk, sizeof wk, r[i].work_mhz, 0, " MHz");
#if !defined(__x86_64__)
        snprintf(wk, sizeof wk, "not measured on this CPU");
#endif
        if (r[i].req_mhz < 0) snprintf(req, sizeof req, "not available in 4.0");
        if (r[i].mce < 0) snprintf(mc, sizeof mc, "not watched");
        else if (r[i].mce_missed) snprintf(mc, sizeof mc, "at least %d", r[i].mce);
        else snprintf(mc, sizeof mc, "%d", r[i].mce);
        fprintf(f, "Core %d: %s\n          effective %s, requested %s, timed chain %s; machine checks %s%s%s%s\n", r[i].core, w, eff, req, wk, mc,
                r[i].mce_boundary ? " (some around the step boundary)" : "", r[i].wrong ? "; WRONG RESULT or not responding" : "",
                r[i].stopped_early ? "; stopped early (a partial step)" : "");
    }
    if (!nr) fputs("(no rows)\n", f);
    fputs("\nThe PM table's clock is shown as read: whether it includes the eCLK is not confirmed until the owner's check.\n"
          "Machine checks are placed in a step by when SRS read their line from the kernel log, not by when the error happened.\n", f);
    fclose(f);
    return buf;
}

char *cpk_report_text(const cpk_status *st)
{
    cpk_boost_row r[CT_MAX_CORES];
    char *buf = NULL, a[32], m[32], v[32], p[32], t[32], e[48];
    size_t len = 0;
    FILE *f;
    int i, nr;
    if (st && st->kind == CPK_STRETCH) return stretch_report_text(st);
    if (!st || !(f = open_memstream(&buf, &len))) return NULL;
    fprintf(f, "%s (4.0)\n%s\n", kind_name(st->kind), st->status);
    if (st->warn[0]) fprintf(f, "Warning: %s\n", st->warn);
    nr = cpk_boost_rows(st->pts, st->npts, r, CT_MAX_CORES);
    fprintf(f, "\n%-10s  %-11s  %-10s  %-8s  %-8s  %-8s  %-12s  %s\n", "Busy cores", "Average MHz", "Lowest MHz", "VCORE",
            "PPT", "Tctl", "Held back by", "Machine checks");
    for (i = 0; i < nr; i++) {
        if (r[i].did_not_run) {   /* no readings: never cells that look like a measured step */
            fprintf(f, "%-10d  did not run: %s\n", r[i].nbusy, st->end_why[0] ? st->end_why : "the step could not start");
            continue;
        }
        cell_num(a, sizeof a, r[i].avg_mhz, 0, "");
        cell_num(m, sizeof m, r[i].min_mhz, 0, "");
        cell_num(v, sizeof v, r[i].vcore, 3, " V");
        cell_num(p, sizeof p, r[i].ppt, 1, " W");
        cell_num(t, sizeof t, r[i].thm, 1, " C");
        if (r[i].mce < 0) snprintf(e, sizeof e, "not watched");
        else if (r[i].mce_missed) snprintf(e, sizeof e, "at least %d", r[i].mce);
        else snprintf(e, sizeof e, "%d", r[i].mce);
        fprintf(f, "%-10d  %-11s  %-10s  %-8s  %-8s  %-8s  %-12s  %s%s%s%s\n", r[i].nbusy, a, m, v, p, t, lim_word(r[i].limiter), e,
                r[i].mce_boundary ? " (some around the step boundary)" : "", r[i].wrong ? "  WRONG RESULT or not responding" : "",
                r[i].stopped_early ? "  stopped early (a partial step)" : "");
    }
    if (!nr) fputs("(no rows)\n", f);
    fputs("\nMachine checks are placed in a step by when SRS read their line from the kernel log, not by when the error happened.\n"
          "One read just after a step starts or just before it ends (or after the last load) is marked \"around the step boundary\".\n"
          "A machine check the kernel logs more than about 1 s late may be counted in a later step's row.\n", f);
    fclose(f);
    return buf;
}

int cpk_save(const cpk_status *st, char *path, size_t pn)
{
    char d[500], *t, own[600];
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    time_t now = time(NULL);
    struct tm tm;
    FILE *f;
    int e;
    if (!path || !pn) { path = own; pn = sizeof own; }
    path[0] = 0;
    if (x && *x == '/') snprintf(d, sizeof d, "%s/srs", x);
    else snprintf(d, sizeof d, "%s/.cache/srs", h && *h ? h : ".");
    {   /* the folder and its parents */
        char q[500];
        size_t i;
        snprintf(q, sizeof q, "%s", d);
        for (i = 1; q[i]; i++) if (q[i] == '/') { q[i] = 0; mkdir(q, 0700); q[i] = '/'; }
        if (mkdir(q, 0700) && errno != EEXIST) return -1;
    }
    if (!(t = cpk_report_text(st))) { errno = ENOMEM; return -1; }
    localtime_r(&now, &tm);
    snprintf(path, pn, "%s/cpu-check-%04d%02d%02d-%02d%02d%02d.txt", d, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
             tm.tm_min, tm.tm_sec);
    if (!(f = fopen(path, "w"))) { e = errno; free(t); errno = e; return -1; }
    fputs(t, f);
    free(t);
    if (fclose(f)) return -1;
    return 0;
}

/* ---------------------------------------------------------------- the runner */

static int step_tick(void *arg, double elapsed_s, double left_s)
{
    (void)arg; (void)elapsed_s;
    pthread_mutex_lock(&g.mu);
    g.step_left = left_s > 0 ? left_s : 0;
    pthread_mutex_unlock(&g.mu);
    return 0;
}

/* "Core 1" or "one of Cores 1, 0 (this check cannot tell which; the Core Cycler can)" */
static void cores_words(char *b, size_t n, int k)
{
    size_t l;
    int i;
    if (k == 1) { snprintf(b, n, "Core %d", g.sel_core[0]); return; }
    l = (size_t)snprintf(b, n, "one of Cores");
    for (i = 0; i < k && l < n; i++) l += (size_t)snprintf(b + l, n - l, "%s %d", i ? "," : "", g.sel_core[i]);
    if (l < n) snprintf(b + l, n - l, " (this check cannot tell which; the Core Cycler can)");
}

/* the end marker of a step (load -1: its readings never count): what the step's end found. Takes g.mcmu and g.mu itself */
static void end_marker(int step, double step_t0, int wrong, int did_not_run, int stopped_early, int post, double work_mhz)
{
    cpk_point p;
    int i;
    read_point(&p, step, -1, step_t0, CPM_SAMPLE_NO_PM);   /* its readings never count: no PM table read at a step's end */
    if (work_mhz > 0 && g.kind == CPK_STRETCH && step >= 1 && step <= g.nsel)   /* the timed chain's clock rides on the marker */
        for (i = 0; i < p.s.ncore && i < CT_MAX_CORES; i++) if (p.s.core[i] == g.sel_core[step - 1]) p.work_mhz[i] = work_mhz;
    p.wrong = wrong; p.did_not_run = did_not_run; p.stopped_early = stopped_early;
    pthread_mutex_lock(&g.mcmu);
    mce_take_locked(1, step_t0, g.secs, post);   /* the counts rebuilt NOW: the step's row closes with every line read so far */
    pthread_mutex_lock(&g.mu);
    take_pending_locked(&p);
    if (post) p.mce_boundary = p.mce > 0;
    add_point_locked(&p);
    pthread_mutex_unlock(&g.mu);
    pthread_mutex_unlock(&g.mcmu);
}

static void *runner(void *arg)
{
    cpk_boost_row rows[CT_MAX_CORES];
    cpk_stretch_row srows[CT_MAX_CORES];
    int k, nr, nsr = 0, last_step = 0, sampler_ok;
    double last_t0 = 0;
    (void)arg;
    sampler_ok = !pthread_create(&g.sth, NULL, sampler, NULL);
    for (k = 1; k <= g.nsteps; k++) {
        ctest_req rq;
        ctest_out out;
        char cw[200];
        int wrong = 0, dnr = 0, early = 0, stretch = g.kind == CPK_STRETCH;
        double t0s, spin = -1;
        char wk_why[160] = "";
        if (__atomic_load_n(&g.stop, __ATOMIC_SEQ_CST)) { pthread_mutex_lock(&g.mu); g.stopped = 1; pthread_mutex_unlock(&g.mu); break; }
        pthread_mutex_lock(&g.mu);
        g.step = k; g.load = stretch ? CPK_LOAD_SPIN : CL_INT; g.step_t0 = t0s = now_s(); g.step_left = g.secs;
        if (stretch) snprintf(g.status, sizeof g.status, "%s (4.0): core %d of %d (Core %d), one thread", kind_name(g.kind), k, g.nsteps, g.sel_core[k - 1]);
        else snprintf(g.status, sizeof g.status, "%s (4.0): step %d of %d, %d busy core%s", kind_name(g.kind), k, g.nsteps, k, k > 1 ? "s" : "");
        pthread_mutex_unlock(&g.mu);
        last_step = k; last_t0 = t0s;
        memset(&rq, 0, sizeof rq);
        memset(&out, 0, sizeof out);
        if (stretch) {   /* the timed chain on the core's first thread alone (its sibling idles); the sampler reads the PM table meanwhile */
            cpk_work_req wr;
            cpk_work_out wo;
            memset(&wr, 0, sizeof wr);
            wr.cpus = &g.sel_cpu[k - 1]; wr.ncpu = 1; wr.work = CPK_WORK_SPIN; wr.secs = g.secs; wr.stop = &g.stop;
            cpk_worker_run(&wr, &wo);
            out.after_s = wo.secs; out.cpu = g.sel_cpu[k - 1];
            if (wo.failed) { out.verdict = CTEST_NOPIN; snprintf(wk_why, sizeof wk_why, "%s", wo.why); }
            else if (wo.hung) out.verdict = CTEST_HANG;
            else if (__atomic_load_n(&g.stop, __ATOMIC_SEQ_CST) && wo.secs < g.secs - 0.1) out.verdict = CTEST_STOP;
            else out.verdict = CTEST_PASS;
            if (out.verdict == CTEST_PASS || out.verdict == CTEST_STOP) spin = wo.spin_mhz[0];
        } else {
            rq.cpus = g.sel_cpu; rq.ncpu = k; rq.load = CL_INT; rq.secs = g.secs; rq.watchdog_s = CPK_WATCHDOG_S;
            rq.stop = &g.stop; rq.tick = step_tick;
            ctest_run(&rq, &out);
        }
        pthread_mutex_lock(&g.mcmu);   /* "load = -1" under mcmu: the sampler cannot be counting this step's log meanwhile */
        pthread_mutex_lock(&g.mu);
        g.load = -1;
        if (stretch) snprintf(cw, sizeof cw, "Core %d", g.sel_core[k - 1]);   /* one core per step: never "one of Cores ..." */
        else cores_words(cw, sizeof cw, k);
        switch (out.verdict) {
        case CTEST_PASS: break;
        case CTEST_STOP: g.stopped = 1; early = 1; break;
        case CTEST_WRONG:
            g.wrong = wrong = 1;
            snprintf(g.end_why, sizeof g.end_why, "a load computed a wrong result on %s after %.1f s; the check stopped", cw, out.after_s);
            break;
        case CTEST_HANG:
            g.wrong = wrong = 1;
            snprintf(g.end_why, sizeof g.end_why, "a load stopped responding on %s after %.1f s; the check stopped", cw, out.after_s);
            break;
        case CTEST_NOPIN:
            dnr = 1;
            if (wk_why[0]) snprintf(g.end_why, sizeof g.end_why, "%s; the check stopped", wk_why);
            else snprintf(g.end_why, sizeof g.end_why, "CPU %d is not available; the check stopped", out.cpu);
            break;
        case CTEST_NOLOAD: dnr = 1; snprintf(g.end_why, sizeof g.end_why, "the load could not start (out of memory); the check stopped"); break;
        case CTEST_NOTHREAD: dnr = 1; snprintf(g.end_why, sizeof g.end_why, "the load could not start (out of memory or threads); the check stopped"); break;
        default: dnr = 1; snprintf(g.end_why, sizeof g.end_why, "the step could not run (%d); the check stopped", out.verdict); break;
        }
        pthread_mutex_unlock(&g.mu);
        pthread_mutex_unlock(&g.mcmu);
        end_marker(k, t0s, wrong, dnr, early, 0, spin);   /* every step closes its row with a forced recount */
        if (out.verdict != CTEST_PASS) break;
    }
    __atomic_store_n(&g.quit, 1, __ATOMIC_SEQ_CST);
    if (sampler_ok) pthread_join(g.sth, NULL);
    /* machine checks the kernel logs a little after the last load: wait the boundary width (not after Stop), then one forced
       recount; whatever it finds is the last step's, "around the step boundary" */
    if (g.mc && last_step) {
        if (!g.stopped) nap(mce_edge(g.secs));
        end_marker(last_step, last_t0, 0, 0, 0, 1, -1);
    }
    pthread_mutex_lock(&g.mu);
    if (g.stopped && !g.end_why[0]) snprintf(g.end_why, sizeof g.end_why, "stopped");
    if (g.stopped) snprintf(g.status, sizeof g.status, "%s (4.0) stopped: the rows so far are kept.", kind_name(g.kind));
    else if (g.end_why[0]) snprintf(g.status, sizeof g.status, "%s", g.end_why);
    else {
        snprintf(g.end_why, sizeof g.end_why, "all %d %ss ran", g.nsteps, g.kind == CPK_STRETCH ? "core" : "step");
        snprintf(g.status, sizeof g.status, "%s (4.0) finished: %d %s%s.", kind_name(g.kind), g.nsteps, g.kind == CPK_STRETCH ? "core" : "step",
                 g.nsteps > 1 ? "s" : "");
    }
    if (g.mce_total > 0) {
        size_t l = strlen(g.status);
        snprintf(g.status + l, sizeof g.status - l, " %d machine-check error%s logged during the check (see the rows).", g.mce_total,
                 g.mce_total > 1 ? "s were" : " was");
    }
    if (g.mce_lost || !g.mc) {
        size_t l = strlen(g.status);
        snprintf(g.status + l, sizeof g.status - l, " Machine checks were not fully watched (see the warning).");
    }
    g.step_left = 0;
    nr = g.kind == CPK_STRETCH ? 0 : cpk_boost_rows(g.pts, g.npts, rows, CT_MAX_CORES);
    if (g.kind == CPK_STRETCH) {
        char who[80] = "";
        int i;
        nsr = cpk_stretch_rows(g.pts, g.npts, srows, CT_MAX_CORES);
        for (i = 0; i < nsr; i++)   /* warns, changes nothing */
            if (srows[i].verdict == CPK_STRETCH_SEEN && strlen(who) < 40)
                snprintf(who + strlen(who), sizeof who - strlen(who), "%s%d", who[0] ? ", " : "", srows[i].core);
        if (who[0]) {
            snprintf(g.stretch_warn, sizeof g.stretch_warn, "stretching seen on Core %s: often a Curve Optimizer value too far negative (nothing changed)", who);
            set_warn_locked();
        }
    }
    pthread_mutex_unlock(&g.mu);
    write_record(rows, nr, srows, nsr);
    pthread_mutex_lock(&g.mcmu);
    if (g.mc) { mcm_close(g.mc); g.mc = NULL; }
    pthread_mutex_unlock(&g.mcmu);
    pthread_mutex_lock(&g.mu);
    if (g.lock_fd >= 0) { close(g.lock_fd); g.lock_fd = -1; }   /* let go when the check ends, not at the next tick */
    g.running = 0;
    pthread_mutex_unlock(&g.mu);
    return NULL;
}

/* ---------------------------------------------------------------- the interface */

static void reap(void)   /* join a runner that has ended (call with g.mu not held) */
{
    int live;
    pthread_mutex_lock(&g.mu);
    live = g.thread_live && !g.running;
    if (live) g.thread_live = 0;
    pthread_mutex_unlock(&g.mu);
    if (live) pthread_join(g.th, NULL);
}

/* one CPPC number of a CPU (sysfs, under the test root), else CPU 0's (nominal_freq / nominal_perf are one value per package);
   -1 = not there */
static double cpu_num(int cpu, const char *rel)
{
    char p[400], b[64];
    int tries[2], i;
    tries[0] = cpu; tries[1] = 0;
    for (i = 0; i < (cpu == 0 ? 1 : 2); i++) {
        FILE *f;
        snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpu%d/%s", g.sysroot, tries[i], rel);
        if ((f = fopen(p, "r"))) {
            char *e;
            double d = -1;
            if (fgets(b, sizeof b, f)) { d = strtod(b, &e); if (e == b) d = -1; }
            fclose(f);
            if (d > 0) return d;
        }
    }
    return -1;
}

int cpk_start(const cpk_cfg *c, char *why, size_t n)
{
    cpm_sample *s0;
    ct_core *cores;
    mcm_counts mk;
    int order[CT_MAX_CORES], i, j, no, nsel = 0, fd, ncores;
    double secs, h;
    if (n) why[0] = 0;
    if (!c) { if (n) snprintf(why, n, "no check was chosen"); return -1; }
    reap();
    if (cpk_active()) { if (n) snprintf(why, n, BUSY_WORDS); return -1; }
    if (c->kind != CPK_BOOST && c->kind != CPK_STRETCH) {
        if (n) snprintf(why, n, "%s is not available in this build yet", kind_name(c->kind));
        return -1;
    }
    if (c->secs > CPK_MAX_SECS) { if (n) snprintf(why, n, "a step can be at most %d s", CPK_MAX_SECS); return -1; }
    secs = c->secs > 0 ? c->secs : c->kind == CPK_STRETCH ? CPK_STRETCH_SECS : CPK_BOOST_SECS;
    if ((h = hook_num("SRS_TEST_CPUSEE_SECS")) > 0 && h <= CPK_MAX_SECS) secs = h;
    /* the cores and their CPPC order, from one CPU monitor sample */
    if (!(s0 = malloc(sizeof *s0))) { if (n) snprintf(why, n, "out of memory"); return -1; }
    snprintf(g.sysroot, sizeof g.sysroot, "%s", sys_root());
    cpm_sample_read_opts(NULL, g.sysroot, s0, CPM_SAMPLE_NO_PM);   /* cores, ranks and first threads only: no PM table read */
    no = cpk_cppc_order(s0, order);
    for (i = 0; i < no; i++) {
        int core = s0->core[order[i]], want = c->ncores <= 0;
        for (j = 0; !want && j < c->ncores && j < CT_MAX_CORES; j++) want = c->cores[j] == core;
        if (want) { g.sel_core[nsel] = core; g.sel_cpu[nsel] = s0->cpu0[order[i]]; nsel++; }
    }
    for (i = 0; i < nsel; i++) {   /* each core's boost target: highest_perf -> MHz on the eCLK basis (nominal_freq is a 100 MHz-basis figure) */
        double hp = cpu_num(g.sel_cpu[i], "cpufreq/amd_pstate_highest_perf");
        if (hp < 0) hp = cpu_num(g.sel_cpu[i], "acpi_cppc/highest_perf");
        g.tgt[i] = cpk_target_mhz((int)hp, (int)cpu_num(g.sel_cpu[i], "acpi_cppc/nominal_perf"), cpu_num(g.sel_cpu[i], "acpi_cppc/nominal_freq"), s0->ratio);
    }
    free(s0);
    if (!nsel) {
        if (n) {
            if (!no) snprintf(why, n, "no core to run: the CPU's cores could not be read");
            else snprintf(why, n, "no core to run: none of the chosen cores is on this CPU");
        }
        return -1;
    }
    /* the gate (F5): our own lock FIRST, then lg_blocked, then lg_ask; the lock is let go on every refusal */
    if ((fd = rr_lock_take("cpu-check.lock")) < 0) {
        if (n) {
            if (errno == EWOULDBLOCK) snprintf(why, n, BUSY_WORDS);
            else snprintf(why, n, "the CPU check's run lock cannot be made in the state folder (%s), so another check could not see this one", strerror(errno));
        }
        return -1;
    }
    if (lg_blocked(LG_CPU_CHECK, why, n)) { close(fd); return -1; }
    if (!c->asked && lg_ask(LG_CPU_CHECK, why, n)) { close(fd); return CPK_ASK; }
    if (n) why[0] = 0;
    /* the machine-check monitor, from the kernel log's oldest record */
    cores = calloc(CT_MAX_CORES, sizeof *cores);
    ncores = cores ? ct_cores(cores, CT_MAX_CORES) : -1;
    pthread_mutex_lock(&g.mu);
    free(g.pts);
    g.cap = nsel * ((int)(secs * 1000.0 / CPK_SAMPLE_MS) + 6) + 4;   /* the samples, each step's end marker, the last recount */
    g.pts = calloc((size_t)g.cap, sizeof *g.pts);
    g.npts = 0;
    pthread_mutex_unlock(&g.mu);
    if (!g.pts) { free(cores); close(fd); g.cap = 0; if (n) snprintf(why, n, "out of memory"); return -1; }
    memset(&mk, 0, sizeof mk);
    g.mc = mcm_open(cores, ncores > 0 ? ncores : 0, &mk);
    free(cores);
    pthread_mutex_lock(&g.mu);
    g.kind = c->kind; g.nsel = nsel; g.nsteps = nsel; g.secs = secs;
    g.lock_fd = fd;
    g.stop = 0; g.quit = 0; g.step = 0; g.load = -1; g.step_left = 0;
    g.stopped = g.wrong = g.mce_total = 0;
    g.status[0] = g.warn[0] = g.end_why[0] = g.mce_warn[0] = g.other_warn[0] = g.stretch_warn[0] = 0;
    g.have_cpu0 = 0; g.other_max = 0;
    other_pct();   /* the baseline for another program's CPU use (before the sampler exists: it is the only other user) */
    g.mce_watched = g.mc != NULL;
    g.mce_lost = 0; g.lost0 = mk.lost; g.pend_mce = 0; g.pend_boundary = 0;
    if (!g.mc) snprintf(g.mce_warn, sizeof g.mce_warn, "machine checks are not watched: %s", mk.why[0] ? mk.why : "the kernel log could not be read");
    set_warn_locked();
    snprintf(g.status, sizeof g.status, "%s (4.0): starting", kind_name(g.kind));
    g.t0 = now_s();
    g.running = 1;
    g.thread_live = 1;
    if (pthread_create(&g.th, NULL, runner, NULL)) {
        g.running = g.thread_live = 0;
        close(g.lock_fd); g.lock_fd = -1;
        pthread_mutex_unlock(&g.mu);
        if (g.mc) { mcm_close(g.mc); g.mc = NULL; }
        if (n) snprintf(why, n, "the check could not start (out of threads)");
        return -1;
    }
    pthread_mutex_unlock(&g.mu);
    return 0;
}

int cpk_tick(cpk_status *st)
{
    cpk_status z;
    if (!st) st = &z;
    memset(st, 0, sizeof *st);
    reap();
    pthread_mutex_lock(&g.mu);
    st->running = g.running;
    st->kind = g.kind; st->step = g.step; st->nsteps = g.nsteps; st->step_left_s = g.step_left;
    snprintf(st->status, sizeof st->status, "%s", g.status);
    snprintf(st->warn, sizeof st->warn, "%s", g.warn);
    snprintf(st->end_why, sizeof st->end_why, "%s", g.end_why);
    st->stopped = g.stopped; st->wrong = g.wrong;
    st->npts = g.npts; st->pts = g.pts;
    pthread_mutex_unlock(&g.mu);
    return st->running;
}

void cpk_stop(void) { __atomic_store_n(&g.stop, 1, __ATOMIC_SEQ_CST); }

int cpk_active(void)
{
    int r;
    pthread_mutex_lock(&g.mu);
    r = g.running;
    pthread_mutex_unlock(&g.mu);
    return r;
}

/* ---------------------------------------------------------------- C's own pinned worker */

/* one worker's block: shared by the worker and cpk_worker_run, freed by whichever lets go of it last (a worker left
   behind never touches freed memory) */
typedef struct {
    int refs;                   /* __atomic */
    int cpu, work, seen;
    int fail;                   /* 1 = could not be pinned (the CPU is not there), 2 = its load could not be allocated */
    int run;                    /* 1 = go on (cl_pass's run flag) */
    int done;                   /* __atomic */
    long long beat_ns;          /* __atomic: the last finished pass */
    long long pass_ns;          /* __atomic: the longest pass */
    double passes, spin;
    double spin_sum, spin_last; int spin_n;   /* the timed chain: each 0.1 s slice after the warm-up, averaged */
    long long t0_ns, warm_ns;
    long wrong;
} cpk_wk;

static long long ns_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void wk_put(cpk_wk *w)
{
    if (__atomic_sub_fetch(&w->refs, 1, __ATOMIC_ACQ_REL) == 0) free(w);
}

static void *wk_main(void *arg)
{
    cpk_wk *w = arg;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(w->cpu, &set);
    if (!pthread_setaffinity_np(pthread_self(), sizeof set, &set)) {
        w->seen = sched_getcpu();
        if (w->work == CPK_WORK_INT) {
            cl_state *s = cl_new_checked(CL_INT);   /* after pinning: its memory is local */
            if (!s) w->fail = 2;
            while (s && __atomic_load_n(&w->run, __ATOMIC_SEQ_CST) == 1) {
                long long t0 = ns_now(), d;
                long bad = 0;
                cl_pass(s, (volatile int *)&w->run, &bad);
                w->wrong += bad;   /* the last pass, cut short by Stop, counts its wrong results too */
                if (__atomic_load_n(&w->run, __ATOMIC_SEQ_CST) == 1) w->passes += 1;   /* whole passes only */
                d = ns_now() - t0;
                if (d > __atomic_load_n(&w->pass_ns, __ATOMIC_SEQ_CST)) __atomic_store_n(&w->pass_ns, d, __ATOMIC_SEQ_CST);
                __atomic_store_n(&w->beat_ns, ns_now(), __ATOMIC_SEQ_CST);
            }
            cl_free(s);
        } else {
            while (__atomic_load_n(&w->run, __ATOMIC_SEQ_CST) == 1) {
                double m = cpk_spin_mhz((volatile int *)&w->run, 0.1);
                if (m > 0) {
                    w->spin_last = m;
                    if (ns_now() - w->t0_ns >= w->warm_ns) { w->spin_sum += m; w->spin_n++; }   /* the clock's ramp-up is not counted */
                }
                __atomic_store_n(&w->beat_ns, ns_now(), __ATOMIC_SEQ_CST);
                if (m < 0) nap(0.05);   /* not available here: idle until the end */
            }
            w->spin = w->spin_n ? w->spin_sum / w->spin_n : w->spin_last;
        }
    } else { w->seen = -1; w->fail = 1; }
    __atomic_store_n(&w->done, 1, __ATOMIC_SEQ_CST);
    wk_put(w);
    return NULL;
}

void cpk_worker_run(const cpk_work_req *rq, cpk_work_out *out)
{
    cpk_wk *w[CT_MAX_CORES] = { 0 };
    pthread_t th[CT_MAX_CORES];
    int i, n, left, live[CT_MAX_CORES] = { 0 }, nostart = 0, nostart_cpu = -1, failing;
    long long t0, deadline;
    memset(out, 0, sizeof *out);
    for (i = 0; i < CT_MAX_CORES; i++) { out->spin_mhz[i] = -1; out->cpu_seen[i] = -1; }
    if (!rq || !rq->cpus || rq->ncpu <= 0 || !(rq->secs > 0) || !isfinite(rq->secs)) return;
    n = rq->ncpu < CT_MAX_CORES ? rq->ncpu : CT_MAX_CORES;
    t0 = ns_now();
    for (i = 0; i < n; i++) {
        if (!(w[i] = calloc(1, sizeof *w[i]))) { nostart++; if (nostart_cpu < 0) nostart_cpu = rq->cpus[i]; continue; }
        w[i]->refs = 2;
        w[i]->cpu = rq->cpus[i]; w[i]->work = rq->work; w[i]->run = 1; w[i]->seen = -1;
        w[i]->beat_ns = t0;
        w[i]->t0_ns = t0; w[i]->warm_ns = (long long)((rq->secs / 4 < 1.0 ? rq->secs / 4 : 1.0) * 1e9);
        if (pthread_create(&th[i], NULL, wk_main, w[i])) { free(w[i]); w[i] = NULL; nostart++; if (nostart_cpu < 0) nostart_cpu = rq->cpus[i]; continue; }
        live[i] = 1;
    }
    for (failing = nostart > 0; !failing;) {   /* every 50 ms: the time, Stop, a worker that could not run, the watchdog (3 x the
                                                  longest pass, at least 1.5 s) */
        long long now;
        nap(0.05);
        now = ns_now();
        for (i = 0; i < n; i++)   /* one worker that could not run: the run is no result; end it at once */
            if (live[i] && __atomic_load_n(&w[i]->done, __ATOMIC_SEQ_CST) && w[i]->fail) failing = 1;
        if (failing) break;
        if ((double)(now - t0) / 1e9 >= rq->secs || (rq->stop && __atomic_load_n(rq->stop, __ATOMIC_SEQ_CST))) break;
        for (i = 0; i < n; i++) {
            long long pass, wd;
            if (!live[i] || __atomic_load_n(&w[i]->done, __ATOMIC_SEQ_CST)) continue;
            pass = __atomic_load_n(&w[i]->pass_ns, __ATOMIC_SEQ_CST);
            wd = 3 * (pass > 500000000LL ? pass : 500000000LL);
            if (now - __atomic_load_n(&w[i]->beat_ns, __ATOMIC_SEQ_CST) > wd) {   /* stopped responding: left behind */
                out->hung = 1;
                __atomic_store_n(&w[i]->run, 0, __ATOMIC_SEQ_CST);
                pthread_detach(th[i]);
                live[i] = 0;
                wk_put(w[i]);
                w[i] = NULL;
            }
        }
        if (out->hung) break;
    }
    for (i = 0; i < n; i++) if (w[i]) __atomic_store_n(&w[i]->run, 0, __ATOMIC_SEQ_CST);
    deadline = ns_now() + 2000000000LL;   /* all of them together get 2 s to end */
    do {
        left = 0;
        for (i = 0; i < n; i++) if (live[i] && !__atomic_load_n(&w[i]->done, __ATOMIC_SEQ_CST)) left++;
        if (left) nap(0.01);
    } while (left && ns_now() < deadline);
    for (i = 0; i < n; i++) {
        if (!w[i]) continue;
        if (live[i] && !__atomic_load_n(&w[i]->done, __ATOMIC_SEQ_CST)) {   /* left behind: frees its own block */
            out->hung = 1;
            pthread_detach(th[i]);
            wk_put(w[i]);
            continue;
        }
        if (live[i]) pthread_join(th[i], NULL);
        if (w[i]->fail) {
            if (!out->failed) {
                if (w[i]->fail == 1) snprintf(out->why, sizeof out->why, "CPU %d is not available", w[i]->cpu);
                else snprintf(out->why, sizeof out->why, "the load could not start on CPU %d (out of memory)", w[i]->cpu);
            }
            out->failed++;
        }
        out->passes += w[i]->passes;
        out->wrong += w[i]->wrong;
        out->cpu_seen[i] = w[i]->seen;
        if (w[i]->spin > 0) out->spin_mhz[i] = w[i]->spin;
        wk_put(w[i]);
    }
    if (nostart) {
        if (!out->failed) snprintf(out->why, sizeof out->why, "a worker could not be started for CPU %d (out of memory or threads)", nostart_cpu);
        out->failed += nostart;
    }
    out->secs = (double)(ns_now() - t0) / 1e9;
}

/* the timed dependency chain (x86-64): a block is 64 dependent "add $1, reg" on one register, 1 cycle each on Zen 4, so adds
   per second are the core's real clock in Hz. The asm is volatile and the register an in / out operand, so the compiler can
   neither drop the block nor fold the adds, and the final value goes to a volatile sink. The loop counter lives in another
   register and its branch is not on the chain. The time is CLOCK_MONOTONIC, looked at every 2048 blocks (about 26 us) */
#if defined(__x86_64__)
static volatile unsigned long g_spin_sink;

static inline unsigned long spin_block(unsigned long x)
{
    __asm__ volatile (".rept 64\n\tadd $1, %0\n\t.endr" : "+r"(x));
    return x;
}

double cpk_spin_mhz(volatile int *run, double secs)
{
    unsigned long x = 0, blocks = 0;
    long long t0, t1;
    int j;
    if (!run || !(secs > 0) || !isfinite(secs)) return -1;
    t0 = t1 = ns_now();
    while (__atomic_load_n(run, __ATOMIC_SEQ_CST) == 1 && (double)(t1 - t0) / 1e9 < secs) {
        for (j = 0; j < 2048; j++) x = spin_block(x);
        blocks += 2048;
        t1 = ns_now();
    }
    g_spin_sink = x;
    if (t1 - t0 < 10000000LL || !blocks) return -1;   /* under 10 ms of it: no result */
    return (double)blocks * 64.0 / ((double)(t1 - t0) / 1e9) / 1e6;
}
#else
double cpk_spin_mhz(volatile int *run, double secs)
{
    (void)run; (void)secs;
    return -1;   /* not measured on this CPU */
}
#endif
