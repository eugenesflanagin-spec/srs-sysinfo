/* cpu_checks.c - the CPU checks runner (SRS 4.0 "see everything", chain C, task 6). See cpu_checks.h.
 *
 * Threads: cpk_start runs on the caller's thread (the gate: lock, lg_blocked, lg_ask) and starts the runner. The runner
 * runs the steps one after another through A's ctest_run and starts a sampler thread, which reads one CPU monitor sample
 * every CPK_SAMPLE_MS while a step loads and polls the machine-check monitor. Points are appended under g.mu into an
 * array allocated once at the start (it never moves), and are never changed after they are published, so cpk_tick hands
 * the array itself to the caller. The runner lets go of cpu-check.lock itself when the check ends; cpk_tick joins it.
 *
 * 4.3 Task 29: the interrupt note. A step that loads one core alone (every Clock stretch step, V/F's one-core steps) reads
 * /proc/interrupts for that core's loaded CPU once just before the step starts and once just after its load ends and
 * "load = -1" is set (irq_snap_take; never during the step, never for Boost or Efficiency, whose steps load several cores); irq_core_note's
 * sentence is kept per core (cpk_irq_note) and printed under the core's line. Informational only: never in warn, the
 * status, cpk_result, a verdict or the record. Under SRS_TESTING=1 a snapshot needs irq_map.c's made-up root
 * (SRS_TEST_PROC_ROOT): without it none is taken, so a test never reads the real /proc/interrupts.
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
#include "live_note.h"   /* 4.0 chain D: srs_live_note() */
#include "bench_cmp.h"   /* 4.3 Task 20: Efficiency's vs last / vs best (bench_cmp.c is in T43LIB: link-clean) */
#include "irq_map.h"     /* 4.3 Task 29: irq_snap_take, irq_core_note (irq_map.c is in T43LIB: link-clean) */

#include <dirent.h>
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

/* C-2 (the owner's check, 2026-12-07): both measures can only read LOW for other reasons too - the effective clock (325+i) counts
   the time the core slept, the timed chain the time another program took the core - so each is an upper bound on the stretching,
   and the smaller known gap is the verdict: a core is called stretching only when both measures show it. The effective clock
   alone can suggest stretching ("possible") but never confirm it; the chain alone (the work actually done) can */
int cpk_stretch_verdict(double gap_a_pct, double gap_b_pct)
{
    int a = gap_a_pct >= 0, b = gap_b_pct >= 0, v;   /* a measure that is missing is < 0 (or not a number) */
    double g;
    if (!a && !b) return CPK_NOT_MEASURED;
    g = a && b ? (gap_a_pct < gap_b_pct ? gap_a_pct : gap_b_pct) : a ? gap_a_pct : gap_b_pct;
    v = g < CPK_TH_MAYBE ? CPK_NO_STRETCH : g < CPK_TH_SEEN ? CPK_MAYBE_STRETCH : CPK_STRETCH_SEEN;
    if (a && !b && v == CPK_STRETCH_SEEN) v = CPK_MAYBE_STRETCH;
    return v;
}

double cpk_stretch_gap(const cpk_stretch_row *r)
{
    int a = r->gap_a >= 0, b = r->gap_b >= 0;
    if (a && b) return r->gap_a < r->gap_b ? r->gap_a : r->gap_b;
    return a ? r->gap_a : b ? r->gap_b : -1;
}

double cpk_target_mhz(int highest_perf, int nominal_perf, double nominal_mhz, double ratio)
{
    if (highest_perf <= 0 || nominal_perf <= 0 || !(nominal_mhz > 0)) return -1;
    return nominal_mhz * highest_perf / nominal_perf * (ratio > 0 ? ratio : 1.0);
}

/* the PM table's requested clock of core index k, real MHz on the basis cpm_core_mhz uses; -1 = none. Only a "clk_req" row of
   the table's own version counts (C1-2: 317+i, confirmed at C-1): never 325 or scaling_cur_freq */
double cpk_req_mhz(const cpm_sample *s, int k)
{
    const cpm_cfield *cf;
    if (!s->pm_ok || k < 0 || k >= CPM_MAXC) return -1;
    cf = cpm_cfield_by_key(s->pm.version, "clk_req");
    if (!cf || cf->id != CPMC_CLK_REQ) return -1;
    return cpm_core_mhz(s, CPMC_CLK_REQ, k);   /* (review M-g) the one place the basis is applied (cpmc_per_100) */
}
#define req_mhz_of cpk_req_mhz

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
        /* (release fix 2026-12-10, C11) a busy core's effective clock more than 1 % ABOVE its requested clock cannot be:
           the two are on different bases (a PM table or eCLK behaviour SRS does not know). Measure (a) is then not used, and the chain alone
           never says more than "possible stretching" (the chain also drops for time another program took the core) */
        if (npair && pe / npair > pr / npair * 1.01) { r->eff_over_pct = (pe / pr - 1.0) * 100.0; r->gap_a = -1; r->eff_unusable = 1; }
        r->gap_b = gap_pct(work, r->rep_mhz);   /* the chain against the REQUESTED clock only: no request, no measure */
        if (fabs(ratio - 1.0) > 1e-6 && !pm100) r->gap_b = -1;   /* eCLK != 100 and the PM clock's basis unconfirmed: the request is on that basis, the chain is real: waits for C-1 */
        /* a step that did not run, or whose chain stopped responding, is never a clean row, whatever its gaps */
        r->verdict = r->did_not_run || r->wrong || r->stopped_early ? CPK_NOT_MEASURED : cpk_stretch_verdict(r->gap_a, r->gap_b);
        if (r->eff_unusable && r->verdict == CPK_STRETCH_SEEN) r->verdict = CPK_MAYBE_STRETCH;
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
    char a[32], t[32], clause[320], fr[160], hint[400] = "", src[40] = "";
    if (!n) return;
    if (r->did_not_run) { snprintf(out, n, "did not run: no result for this core."); return; }
    if (r->stopped_early) { snprintf(out, n, "Stopped early (a partial step): no result for this core."); return; }
    if (r->wrong) { snprintf(out, n, "the timed chain stopped responding: no stretching result for this core."); return; }
    if (r->verdict == CPK_NOT_MEASURED)
        snprintf(clause, sizeof clause, "Clock stretching: not measured (this CPU's PM table has no confirmed requested clock).");
    else {
        const char *v = r->verdict == CPK_NO_STRETCH ? "no stretching seen" : r->verdict == CPK_MAYBE_STRETCH ? "possible stretching" : "stretching";
        if (r->gap_a >= 0 && r->gap_b >= 0)
            snprintf(clause, sizeof clause, "Clock stretching: %s (%.1f %%: the timed chain, the work actually done, ran %.1f %% under the requested clock "
                     "and the effective clock %.1f %%; the effective clock also counts the time the core slept, so the smaller gap counts).",
                     v, cpk_stretch_gap(r), r->gap_b, r->gap_a);
        else if (r->gap_b >= 0)
            snprintf(clause, sizeof clause, "Clock stretching: %s (%.1f %% under the requested clock, by the timed chain only).", v, r->gap_b);
        else
            snprintf(clause, sizeof clause, "Clock stretching: %s (%.1f %%, by the requested vs effective clock only: the effective clock also counts the time "
                     "the core slept, so on its own it can suggest stretching but not confirm it).", v, r->gap_a);
        if (r->verdict == CPK_STRETCH_SEEN)
            snprintf(hint, sizeof hint, " Stretching is a sign of too little voltage: often a Curve Optimizer value too far negative. Nothing was changed.");
    }
    {   /* the percentage needs both on one basis: a PM clock (or a mix) at eCLK != 100 with the PM basis unconfirmed has none */
        int pm_inv = r->best_src == CPK_SRC_PM || r->best_src == CPK_SRC_MIXED;
        int open_basis = pm_inv && fabs(r->ratio - 1.0) > 1e-6 && !r->pm_clk_100;
        if (r->best_mhz > 0 && r->target_mhz > 0) {
            mhz_commas(a, sizeof a, r->best_mhz);
            mhz_commas(t, sizeof t, r->target_mhz);
            if (open_basis) snprintf(fr, sizeof fr, "Frequency: best %s MHz, boost target %s MHz (no percentage: the PM clock's basis is not confirmed for this PM table, and the eCLK is not 100 MHz)", a, t);
            else snprintf(fr, sizeof fr, "Frequency: reaches %s of %s MHz (%.1f %%)", a, t, r->best_mhz / r->target_mhz * 100.0);
        } else if (r->best_mhz > 0) {
            mhz_commas(a, sizeof a, r->best_mhz);
            snprintf(fr, sizeof fr, "Frequency: best %s MHz (its boost target is not known)", a);
        } else snprintf(fr, sizeof fr, "Frequency: not read");
    }
    if (r->best_src == CPK_SRC_PM) snprintf(src, sizeof src, " Clock: the PM table's.");
    else if (r->best_src == CPK_SRC_CPUFREQ) snprintf(src, sizeof src, " Clock: cpufreq's.");
    else if (r->best_src == CPK_SRC_MIXED) snprintf(src, sizeof src, " Clock: mixed (the PM table's and cpufreq's).");
    if (r->eff_unusable)   /* (C11 rule) */
        snprintf(hint + strlen(hint), sizeof hint - strlen(hint), " The effective clock read %.1f %% above the requested clock, so it was not used (its "
                 "basis does not fit this PC); the timed chain alone gives at most \"possible stretching\".", r->eff_over_pct);
    snprintf(out, n, "%s%s%s %s.%s", r->stopped_early ? "Stopped early (a partial step). " : "", clause, hint, fr, src);
}


/* ---- V/F picture and Efficiency: the pure parts (task 8) ---- */

static int basis_is_open(const cpm_sample *s)   /* the PM clock is not scaled by the eCLK ratio and C-1 has not settled its basis */
{
    return s->ratio > 0 && fabs(s->ratio - 1.0) > 1e-6 && !s->pm_clk_100;
}

#define VF_BIN_MHZ 50.0
#define VF_NBIN 240                 /* 0 .. 12 GHz in 50 MHz steps (a clock above it counts in the last one) */
typedef struct { double x0, y0, sx, sy, sxx, sxy, xmin, xmax; int n; int hist[VF_NBIN]; } vf_acc;

/* the 10th to 90th percentile spread (nearest rank) of a histogram of n readings, in MHz; -1 = no reading */
static double vf_spread(const int *hist, int n)
{
    int k, c = 0, lo = -1, hi = -1, r10, r90;
    if (n <= 0) return -1;
    r10 = (n + 9) / 10;                  /* ceil(0.1 n) */
    r90 = (9 * n + 9) / 10;              /* ceil(0.9 n) */
    for (k = 0; k < VF_NBIN; k++) {
        c += hist[k];
        if (lo < 0 && c >= r10) lo = k;
        if (hi < 0 && c >= r90) { hi = k; break; }
    }
    return lo < 0 || hi < 0 ? -1 : (hi - lo) * VF_BIN_MHZ;
}

int cpk_vf(const cpk_point *p, int n, cpk_vf_core *out, int max)
{
    vf_acc *a;
    int i, k, nc = 0, any_volt = 0, wrong = 0, incomplete = 0, mce = 0, unwatched = 0;
    if (!p || n <= 0 || !out || max <= 0) return 0;
    if (!(a = calloc((size_t)max, sizeof *a))) return 0;
    for (i = 0; i < n; i++) {
        const cpk_point *q = &p[i];
        if (q->wrong) wrong = 1;
        if (q->did_not_run || q->stopped_early) incomplete = 1;
        if (q->mce < 0) unwatched = 1; else mce += q->mce;
        if (q->load < 0 || !q->s.pm_ok) continue;   /* a step's end marker: its readings never count */
        for (k = 0; k < q->s.ncore && k < CPM_MAXC && k < CT_MAX_CORES; k++) {
            double mhz, v, x, y, rq;
            int j, b;
            if (q->s.pm.chave[CPMC_VOLT][k] != CPM_OK) continue;
            any_volt = 1;
            if (!q->busy[k]) continue;   /* a core's points are its own, while it was loaded */
            mhz = cpm_core_mhz(&q->s, CPMC_CLK_EFF, k);
            v = q->s.pm.c[CPMC_VOLT][k];
            if (!(mhz > 0) || !(v > 0)) continue;
            for (j = 0; j < nc && out[j].core != q->s.core[k]; j++) { }
            if (j == nc) {
                if (nc == max) continue;
                memset(&out[nc], 0, sizeof out[nc]);
                out[nc].core = q->s.core[k];
                out[nc].slope_mv_per_100mhz = NAN;
                out[nc].top_mhz = out[nc].top_v = -1;
                out[nc].spread_mhz = -1;
                nc++;
            }
            /* C-2 V1: the fit takes only readings with the core awake the whole time. The effective clock (325+i) counts the
               time the core slept, while the voltage serves the clock it ran at, so a reading diluted by sleep (an Idle-to-load
               burst, a short wait) sits far left at the same voltage and flattens the line. Awake = at least CPK_VF_AWAKE of its
               own requested clock (clk_req 317+i, the same reading); a table without a requested clock keeps every reading */
            rq = q->req_mhz[k];
            if (!(rq > 0) || mhz >= CPK_VF_AWAKE * rq) {
                x = mhz / 100.0; y = v * 1000.0;
                if (!a[j].n) { a[j].x0 = x; a[j].y0 = y; a[j].xmin = a[j].xmax = x; }
                if (x < a[j].xmin) a[j].xmin = x;
                if (x > a[j].xmax) a[j].xmax = x;
                a[j].n++;
                a[j].sx += x - a[j].x0; a[j].sy += y - a[j].y0;
                a[j].sxx += (x - a[j].x0) * (x - a[j].x0); a[j].sxy += (x - a[j].x0) * (y - a[j].y0);
                b = (int)(mhz / VF_BIN_MHZ);
                a[j].hist[b < 0 ? 0 : b >= VF_NBIN ? VF_NBIN - 1 : b]++;
            }
            if (out[j].npt < 256) { out[j].mhz[out[j].npt] = mhz; out[j].volt[out[j].npt] = v; out[j].npt++; }
            out[j].nread++;
            if (mhz > out[j].top_mhz) { out[j].top_mhz = mhz; out[j].top_v = v; }
            if (basis_is_open(&q->s)) out[j].basis_open = 1;
        }
    }
    if (!any_volt) { free(a); return -1; }
    for (k = 0; k < nc; k++) {
        double d = a[k].n * a[k].sxx - a[k].sx * a[k].sx;
        out[k].nfit = a[k].n;
        out[k].spread_mhz = vf_spread(a[k].hist, a[k].n);
        /* a line needs real spread (C-2 V1): at least CPK_VF_MIN_POINTS awake readings whose 10th to 90th percentile clocks are
           CPK_VF_MIN_SPREAD_MHZ apart (so a few stray readings cannot make a line), and a variance above (10 MHz)^2 */
        if (a[k].n < CPK_VF_MIN_POINTS) out[k].no_slope = CPK_VF_FEW_POINTS;
        else if (out[k].spread_mhz < CPK_VF_MIN_SPREAD_MHZ || !(d > 1e-2 * a[k].n * a[k].n)) out[k].no_slope = CPK_VF_NARROW;
        else out[k].slope_mv_per_100mhz = (a[k].n * a[k].sxy - a[k].sx * a[k].sy) / d;
        out[k].wrong = wrong; out[k].incomplete = incomplete; out[k].mce = mce; out[k].mce_unwatched = unwatched;
    }
    free(a);
    return nc;
}

void cpk_vf_words(const cpk_vf_core *c, char *out, size_t n)
{
    char head[520], tail[400] = "", top[80];
    if (!n) return;
    if (c->basis_open)   /* the clock's basis is open (C-1): points, never a firm curve, no top and no slope */
        snprintf(head, sizeof head, "Core %d: %d observed point%s, unconfirmed: the PM clock's basis is not confirmed for this PM table and the eCLK is not 100 MHz, so no highest clock and no slope are stated.",
                 c->core, c->nread, c->nread == 1 ? "" : "s");
    else {
        char a[32];
        mhz_commas(a, sizeof a, c->top_mhz);
        snprintf(top, sizeof top, "Highest clock %s MHz at %.3f V", a, c->top_v);
        char slept[120] = "";
        if (c->nread > c->nfit)
            snprintf(slept, sizeof slept, " (%d reading%s where the core also slept %s left out)", c->nread - c->nfit, c->nread - c->nfit == 1 ? "" : "s", c->nread - c->nfit == 1 ? "is" : "are");
        if (!isnan(c->slope_mv_per_100mhz))
            snprintf(head, sizeof head, "Core %d (observed, %d point%s): %s; slope %.1f mV per 100 MHz, from %d readings with the core awake%s.",
                     c->core, c->nread, c->nread == 1 ? "" : "s", top, c->slope_mv_per_100mhz, c->nfit, slept);
        else if (c->no_slope == CPK_VF_NARROW)
            snprintf(head, sizeof head, "Core %d (observed, %d point%s): %s; no slope: not enough spread in clock to fit a slope (the core sat at its boost ceiling: "
                     "its readings with the core awake span %.0f MHz, a slope needs %.0f)%s.",
                     c->core, c->nread, c->nread == 1 ? "" : "s", top, c->spread_mhz > 0 ? c->spread_mhz : 0, CPK_VF_MIN_SPREAD_MHZ, slept);
        else
            snprintf(head, sizeof head, "Core %d (observed, %d point%s): %s; no slope: too few readings with the core awake (%d; a slope needs %d, %.0f MHz apart)%s.",
                     c->core, c->nread, c->nread == 1 ? "" : "s", top, c->nfit, CPK_VF_MIN_POINTS, CPK_VF_MIN_SPREAD_MHZ, slept);
    }
    if (c->incomplete) snprintf(tail + strlen(tail), sizeof tail - strlen(tail), " This is a partial picture: a step did not run or was stopped early.");
    if (c->wrong) snprintf(tail + strlen(tail), sizeof tail - strlen(tail), " A step's load gave a wrong result.");
    if (c->mce_unwatched) snprintf(tail + strlen(tail), sizeof tail - strlen(tail), " Machine checks: not watched.");
    if (c->mce > 0) snprintf(tail + strlen(tail), sizeof tail - strlen(tail), " Machine checks logged: %s%d.", c->mce_unwatched ? "at least " : "", c->mce);
    snprintf(out, n, "%s%s", head, tail);
}

const char *cpk_eff_why(int rc)
{
    if (rc == -1) return CPK_EFF_NO_PPT;
    if (rc == -2) return "the run was not a complete, clean one (stopped early, a wrong result, did not run, or no whole pass finished)";
    return "";
}

#define CPK_EFF_MIN_SAMPLES 3
static int eff_lax(void)   /* test hook (SRS_TESTING=1): runs under a second have one reading, so the thin-run rule is off */
{
    const char *t = getenv("SRS_TESTING"), *l = getenv("SRS_TEST_CPUSEE_EFF_LAX");
    char why[200];
    return t && !strcmp(t, "1") && l && !strcmp(l, "1") && cpm_test_roots_safe(why, sizeof why) == 0;   /* review M-13: not on a real /sys path */
}

int cpk_eff(const cpk_point *p, int n, double passes, cpk_eff_run *out)
{
    int i, k, nppt = 0, bad = 0, mce = 0, unwatched = 0, nclk = 0, bpm = 0, bcpu = 0, open = 0;
    double t_first = 0, t_last = 0, t_prev = 0, w_prev = 0, area = 0, mark_secs = -1, sclk = 0, w, first_w = 0;
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    out->per_joule = out->joules = out->avg_w = out->avg_mhz = -1;
    out->lim_ppt = out->lim_tdc = out->lim_edc = out->lim_thm = -1;
    out->mce = -1; out->passes = passes; out->secs = -1;
    if (!p || n <= 0) return -1;
    for (i = 0; i < n; i++) {
        const cpk_point *q = &p[i];
        if (q->wrong || q->did_not_run || q->stopped_early) bad = 1;
        if (q->mce < 0) unwatched = 1; else mce += q->mce;
        if (q->load < 0) {   /* the step's end marker: the step's real length; its readings never count */
            if (mark_secs < 0) mark_secs = q->t_s - q->step_t_s;
            continue;
        }
        for (k = 0; k < q->s.ncore && k < CT_MAX_CORES; k++) {   /* the busy cores' effective clock, the PM table's where read */
            double m = cpm_core_mhz(&q->s, CPMC_CLK_EFF, k);
            if (!q->busy[k]) continue;
            if (m > 0) { bpm = 1; if (basis_is_open(&q->s)) open = 1; }
            else if (q->s.cur_mhz[k] > 0) { m = q->s.cur_mhz[k]; bcpu = 1; }
            else continue;
            sclk += m; nclk++;
        }
        if (!q->s.pm_ok || cpm_get(&q->s.pm, CPMF_PPT, &w) != CPM_OK) continue;
        if (!nppt) {
            double v;
            first_w = w; t_first = q->t_s;
            if (cpm_get(&q->s.pm, CPMF_PPT_LIMIT, &v) == CPM_OK) out->lim_ppt = v;
            if (cpm_get(&q->s.pm, CPMF_TDC_LIMIT, &v) == CPM_OK) out->lim_tdc = v;
            if (cpm_get(&q->s.pm, CPMF_EDC_LIMIT, &v) == CPM_OK) out->lim_edc = v;
            if (cpm_get(&q->s.pm, CPMF_THM_LIMIT, &v) == CPM_OK) out->lim_thm = v;
        } else if (q->t_s > t_prev) area += (w + w_prev) / 2.0 * (q->t_s - t_prev);
        else continue;   /* time did not move forward: not a new reading */
        t_prev = t_last = q->t_s; w_prev = w;
        nppt++;
    }
    out->mce = mce > 0 ? mce : unwatched ? -1 : 0;
    if (bad) { snprintf(out->why, sizeof out->why, "%s", cpk_eff_why(-2)); return -2; }
    if (!nppt) { snprintf(out->why, sizeof out->why, "%s", CPK_EFF_NO_PPT); return -1; }
    out->nsamp = nppt;
    out->covered_s = t_last - t_first;
    out->avg_w = nppt >= 2 && t_last > t_first ? area / (t_last - t_first) : first_w;
    out->secs = mark_secs > 0 ? mark_secs : (nppt >= 2 ? t_last - t_first : -1);
    if (!(out->secs > 0)) { out->avg_w = -1; return -1; }   /* no way to say how long the run was */
    if (!eff_lax() && (nppt < CPK_EFF_MIN_SAMPLES || out->covered_s < 0.5 * out->secs)) {   /* too thin to stand for the whole run */
        snprintf(out->why, sizeof out->why, "too few package-power readings (%d, covering %.0f of the run's %.0f s; at least %d, covering half the run, are needed)",
                 nppt, out->covered_s, out->secs, CPK_EFF_MIN_SAMPLES);
        out->avg_w = -1;
        return -1;
    }
    out->avg_mhz = nclk ? sclk / nclk : -1;
    out->clk_src = bpm && bcpu ? CPK_SRC_MIXED : bpm ? CPK_SRC_PM : bcpu ? CPK_SRC_CPUFREQ : CPK_SRC_NONE;
    out->basis_open = open;
    out->when = (long long)time(NULL);
    if (!(passes > 0)) { out->avg_w = out->avg_mhz = -1; snprintf(out->why, sizeof out->why, "%s", cpk_eff_why(-2)); return -2; }   /* no whole pass finished: nothing was measured */
    out->joules = out->avg_w * out->secs;
    if (!(out->joules > 0)) { out->joules = out->avg_w = -1; return -1; }
    out->per_joule = passes / out->joules;
    return 0;
}

double cpk_eff_change_pct(const cpk_eff_run *now, const cpk_eff_run *before)
{
    if (!now || !before || !(now->per_joule > 0) || !(before->per_joule > 0)) return NAN;
    return (now->per_joule / before->per_joule - 1.0) * 100.0;
}

void cpk_eff_words(const cpk_eff_run *r, char *out, size_t n)
{
    char clk[120] = "", mc[100] = "", a[32];
    if (!n) return;
    if (!(r->per_joule > 0)) { snprintf(out, n, "Efficiency: no score."); return; }
    if (r->avg_mhz > 0) {
        mhz_commas(a, sizeof a, r->avg_mhz);
        snprintf(clk, sizeof clk, " at %s MHz (%s)", a,
                 r->clk_src == CPK_SRC_CPUFREQ ? "cpufreq's clock" :
                 r->basis_open ? "the PM table's clock, unconfirmed basis: C-1" : r->clk_src == CPK_SRC_MIXED ? "mixed clock sources" : "the PM table's clock");
    }
    if (r->mce < 0) snprintf(mc, sizeof mc, " Machine checks: not watched.");
    else if (r->mce > 0) snprintf(mc, sizeof mc, " WARNING: %d machine check%s logged during the run.", r->mce, r->mce > 1 ? "s were" : " was");
    snprintf(out, n, "Efficiency: %.4g passes per joule (%.0f passes, %.0f J from the PM table's PPT, average %.1f W%s over %.0f s).%s",
             r->per_joule, r->passes, r->joules, r->avg_w, clk, r->secs, mc);
}

/* ---------------------------------------------------------------- the runner's state */

#define CPK_MAX_STEPS (2 * CT_MAX_CORES + 3)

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
    char status[200], warn[CPK_WARN_LEN], end_why[200], mce_warn[240], other_warn[300];   /* mce_warn: 32 + mcm's why[200] */
    char busy_warn[200], busy_prog[16]; double busy_core_pct;   /* 4.3 Task 17: one program kept a core busy (set when the check ends) */
    char live_note[600];        /* 4.0 chain D: see live_sample */
    int stopped, wrong, mce_total;
    cpk_point *pts; int npts, cap;
    int stride, seen[CPK_MAX_STEPS + 2], last[CPK_MAX_STEPS + 2];   /* M-9: decimation (see cpk_plan_points) */
    /* machine checks: mc is used under mcmu only (the sampler during a step, the runner at a step's end, where it holds
       mcmu across "load = -1" and the forced rebuild, so no count of step k can slip into step k + 1). The counts found
       wait in pend_* (under mu) for the next point of the step, or for the step's end marker */
    pthread_mutex_t mcmu;
    mcm *mc; int mce_watched, mce_lost, lost0, pend_mce, pend_boundary;
    char sysroot[200];
    double tgt[CT_MAX_CORES];   /* the boost target of sel_core[k] (real MHz, -1 = not known) */
    char kind_warn[200];        /* a note of the check's own (a skipped load; Clock stretch's "stretching seen" with up to ~45 of core list) */
    /* the steps: busy cores = sel_*[st_lo .. st_hi) running st_load (a CL_* id, or CPK_LOAD_SPIN) */
    int st_load[CPK_MAX_STEPS], st_lo[CPK_MAX_STEPS], st_hi[CPK_MAX_STEPS];
    double passes; int eff_rc; cpk_eff_run eff; char co_line[300];   /* Efficiency */
    char eff_cmp[CPK_EFF_CMP_LEN];   /* 4.3 Task 20: see cpk_status */
    unsigned long long cpu_busy0, cpu_tot0, self0; int have_cpu0; double other_max;
    cpk_proc srs[CPK_SRS_PROCS]; int nsrs, srs_scan; cpk_other_win other_win;   /* C-2: SRS's own processes, the warning's window */
    int nirq; cpk_irq irq[CPK_IRQ_NOTES];   /* 4.3 Task 29: the cores' interrupt notes (under mu) */
} g = { .mu = PTHREAD_MUTEX_INITIALIZER, .mcmu = PTHREAD_MUTEX_INITIALIZER, .lock_fd = -1 };

/* warn = the parts that are set, "; " between them; CPK_WARN_LEN holds them all whole (each part at its longest, three
   separators and the end's 0) */
_Static_assert(sizeof g.warn >= (sizeof g.kind_warn - 1) + (sizeof g.mce_warn - 1) + (sizeof g.busy_warn - 1) + (sizeof g.other_warn - 1)
               + 3 * 2 + 1, "warn holds every part and the separators whole");
static void set_warn_locked(void)
{
    const char *part[4] = { g.kind_warn, g.mce_warn, g.busy_warn, g.other_warn };
    size_t l = 0;
    int i;
    g.warn[0] = 0;
    for (i = 0; i < 4; i++)
        if (part[i][0] && l < sizeof g.warn) l += (size_t)snprintf(g.warn + l, sizeof g.warn - l, "%s%s", l ? "; " : "", part[i]);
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

/* ---- SRS's own processes (C-2): not "another program" ---- */

/* one /proc/PID/stat: its name (comm, up to the LAST ")"), start time and utime + stime; 0 = read */
static int proc_stat(const char *proc_root, int pid, char *comm, size_t cn, unsigned long long *start, unsigned long long *ticks)
{
    char path[600], line[1024], *a, *z, *p;
    unsigned long long ut = 0, st = 0, sv = 0;
    FILE *f;
    int i, fd;
    size_t n;
    snprintf(path, sizeof path, "%s/%d/stat", proc_root, pid);
    if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0) return -1;
    if (!(f = fdopen(fd, "r"))) { close(fd); return -1; }
    if (!fgets(line, sizeof line, f)) { fclose(f); return -1; }
    fclose(f);
    if (!(a = strchr(line, '(')) || !(z = strrchr(line, ')')) || z < a) return -1;
    n = (size_t)(z - a - 1);
    if (comm && cn) { if (n >= cn) n = cn - 1; memcpy(comm, a + 1, n); comm[n] = 0; }
    /* after ") ": state(3) ... utime(14) stime(15) cutime cstime priority nice num_threads itrealvalue starttime(22) */
    for (i = 0, p = z + 1; i < 11 && p; i++) p = strchr(p + 1, ' ');
    if (!p || sscanf(p, " %llu %llu", &ut, &st) != 2) return -1;
    for (i = 0; i < 8 && p; i++) p = strchr(p + 1, ' ');
    if (!p || sscanf(p, " %llu", &sv) != 1) return -1;
    if (start) *start = sv;
    if (ticks) *ticks = ut + st;
    return 0;
}

static int srs_comm(const char *c)   /* the kernel keeps 15 characters of a name: "sysreport-search" is "sysreport-searc" */
{
    return !strcmp(c, "srs-gui") || !strcmp(c, "srs-burnerd") || !strncmp(c, "sysreport-searc", 15);
}

int cpk_srs_procs(const char *proc_root, int self_pid, cpk_proc *out, int max)
{
    DIR *dir;
    struct dirent *e;
    int n = 0;
    if (!proc_root || !out || max <= 0 || !(dir = opendir(proc_root))) return 0;
    while (n < max && (e = readdir(dir))) {
        char comm[64], *end;
        long pid = strtol(e->d_name, &end, 10);
        unsigned long long sv, tk;
        if (*end || pid <= 0 || pid == self_pid) continue;
        if (proc_stat(proc_root, (int)pid, comm, sizeof comm, &sv, &tk) || !srs_comm(comm)) continue;
        out[n].pid = (int)pid; out[n].start = sv; out[n].ticks = tk;
        n++;
    }
    closedir(dir);
    return n;
}

int cpk_srs_proc_reread(const char *proc_root, cpk_proc *p)
{
    char comm[64];
    unsigned long long sv, tk;
    if (!p || proc_stat(proc_root, p->pid, comm, sizeof comm, &sv, &tk) || sv != p->start || !srs_comm(comm)) return -1;
    p->ticks = tk;
    return 0;
}

unsigned long long cpk_srs_gain(const cpk_proc *prev, int np, const cpk_proc *now, int nn)
{
    unsigned long long sum = 0;
    int i, j;
    for (i = 0; i < nn; i++)
        for (j = 0; j < np; j++)
            if (prev[j].pid == now[i].pid && prev[j].start == now[i].start) {
                if (now[i].ticks > prev[j].ticks) sum += now[i].ticks - prev[j].ticks;
                break;
            }
    return sum;
}

double cpk_other_share(double d_busy, double d_total, double d_self, double d_srs)
{
    double pct;
    if (!(d_total > 0)) return -1;
    pct = (d_busy - d_self - d_srs) / d_total * 100.0;
    return pct > 0 ? pct : 0;
}

double cpk_other_push(cpk_other_win *w, double pct)
{
    double s[CPK_OTHER_WINDOW];
    int k, j;
    if (!w) return -1;
    if (pct >= 0) {
        w->v[w->i] = pct;
        w->i = (w->i + 1) % CPK_OTHER_WINDOW;
        if (w->n < CPK_OTHER_WINDOW) w->n++;
    }
    if (w->n < CPK_OTHER_WINDOW) return -1;
    for (k = 0; k < CPK_OTHER_WINDOW; k++) {   /* the median: sort the few readings (insertion sort) */
        double x = w->v[k];
        for (j = k; j > 0 && s[j - 1] > x; j--) s[j] = s[j - 1];
        s[j] = x;
    }
    return s[CPK_OTHER_WINDOW / 2];
}

#define SRS_RESCAN 5   /* SRS's own processes are looked for again every 5 readings (a known one is read every time) */

/* SRS's own processes' ticks gained since the last call (all of /proc is read only every SRS_RESCAN calls) */
static unsigned long long srs_gain(void)
{
    cpk_proc now[CPK_SRS_PROCS];
    int nn, i;
    unsigned long long gain;
    if (g.srs_scan-- <= 0) {
        nn = cpk_srs_procs("/proc", (int)getpid(), now, CPK_SRS_PROCS);
        g.srs_scan = SRS_RESCAN - 1;
    } else {
        for (i = nn = 0; i < g.nsrs; i++) { now[nn] = g.srs[i]; if (!cpk_srs_proc_reread("/proc", &now[nn])) nn++; }
    }
    gain = cpk_srs_gain(g.srs, g.nsrs, now, nn);
    memcpy(g.srs, now, (size_t)nn * sizeof now[0]);
    g.nsrs = nn;
    return gain;
}

/* another program's share of all CPUs since the last call, in % (-1 = not known yet): not this process, not SRS's own others */
static double other_raw(void)
{
    unsigned long long b, t, s, sg;
    double pct = -1;
    if (read_cpu_times(&b, &t, &s)) return -1;
    sg = srs_gain();
    if (g.have_cpu0 && t > g.cpu_tot0)
        pct = cpk_other_share((double)(b - g.cpu_busy0), (double)(t - g.cpu_tot0), (double)(s - g.self0), (double)sg);
    g.cpu_busy0 = b; g.cpu_tot0 = t; g.self0 = s; g.have_cpu0 = 1;
    return pct;
}

/* the warning's figure: the mean of the last CPK_OTHER_WINDOW readings (-1 = not yet). The test hook gives that figure itself */
static double other_pct(void)
{
    double h = hook_num("SRS_TEST_CPUSEE_OTHER_PCT");
    if (h >= 0) return h;
    return cpk_other_push(&g.other_win, other_raw());
}

/* ---------------------------------------------------------------- points */

int cpk_plan_points(int nsteps, double secs, int *stride)
{
    int sps = (int)(secs * 1000.0 / CPK_SAMPLE_MS) + 1, b, st, kept;
    if (nsteps < 1) nsteps = 1;
    b = CPK_MAX_POINTS / nsteps - 8;
    if (b < 4) b = 4;
    st = (sps + b - 1) / b;
    if (st < 1) st = 1;
    kept = (sps + st - 1) / st;
    if (stride) *stride = st;
    return nsteps * (kept + 6) + 4;   /* the kept samples, each step's end marker, the last recount */
}

/* a sample that is not kept still counts: its findings are folded into the point kept before it */
void cpk_fold_point(cpk_point *k, const cpk_point *d)
{
    if (d->mce > 0) k->mce = (k->mce > 0 ? k->mce : 0) + d->mce;
    if (d->wrong) k->wrong = 1;
    if (d->mce_boundary) k->mce_boundary = 1;
    if (d->did_not_run) k->did_not_run = 1;
    if (d->stopped_early) k->stopped_early = 1;
}

/* append a point (under g.mu); the array was sized at the start, never grows. With a stride > 1 only every stride-th sample of a step
   is kept (a step's end marker always is) and the others are folded into the kept one */
static void add_point_locked(const cpk_point *p)
{
    int s = p->step;
    if (g.stride > 1 && p->load >= 0 && s >= 1 && s <= CPK_MAX_STEPS) {
        if (g.seen[s]++ % g.stride) {
            if (g.last[s] >= 0 && g.last[s] < g.npts) cpk_fold_point(&g.pts[g.last[s]], p);
            return;
        }
    }
    if (g.npts < g.cap) {
        if (p->load >= 0 && s >= 1 && s <= CPK_MAX_STEPS) g.last[s] = g.npts;
        g.pts[g.npts++] = *p;
    }
}

void cpk_release_points(void)
{
    pthread_mutex_lock(&g.mu);
    if (!g.running) { free(g.pts); g.pts = NULL; g.npts = g.cap = 0; }
    pthread_mutex_unlock(&g.mu);
}

static void fill_busy(cpk_point *p, int step)
{
    int i, k, lo = 0, hi = 0;   /* the step's busy cores: sel[lo .. hi) (Boost: the first k; stretch and V/F single threads: one) */
    if (step >= 1 && step <= g.nsteps && step <= CPK_MAX_STEPS) { lo = g.st_lo[step - 1]; hi = g.st_hi[step - 1]; }
    p->nbusy = 0;
    memset(p->busy, 0, sizeof p->busy);
    for (i = 0; i < p->s.ncore && i < CT_MAX_CORES; i++)
        for (k = lo; k < hi && k < g.nsel; k++)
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
        if ((g.kind == CPK_STRETCH || g.kind == CPK_EFF) && load >= 0) { double l = t0s + secs - now_s(); g.step_left = l > 0 ? l : 0; }   /* no ctest tick here */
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


/* ---- task 8: the run record's "vf" and "eff" keys, and Efficiency's history ---- */

static const char *src_word(int s)
{
    return s == CPK_SRC_PM ? "pm" : s == CPK_SRC_CPUFREQ ? "cpufreq" : s == CPK_SRC_MIXED ? "mixed" : "none";
}

static void emit_run(FILE *f, const cpk_eff_run *r)
{
    fprintf(f, "{\"when\": %lld, \"secs\": ", r->when);
    jnum(f, r->secs, 2); fputs(", \"passes\": ", f);
    jnum(f, r->passes, 0); fputs(", \"joules\": ", f);
    jnum(f, r->joules, 1); fputs(", \"per_joule\": ", f);
    jnum(f, r->per_joule, 6); fputs(", \"avg_w\": ", f);
    jnum(f, r->avg_w, 2); fputs(", \"avg_mhz\": ", f);
    jnum(f, r->avg_mhz, 0); fputs(", \"co_line\": ", f);
    jesc(f, r->co_line);
    fputs(", \"limits\": {\"ppt\": ", f);
    jnum(f, r->lim_ppt, 1); fputs(", \"tdc\": ", f);
    jnum(f, r->lim_tdc, 1); fputs(", \"edc\": ", f);
    jnum(f, r->lim_edc, 1); fputs(", \"thm\": ", f);
    jnum(f, r->lim_thm, 1); fputs("}, \"mce\": ", f);
    if (r->mce < 0) fputs("null", f); else fprintf(f, "%d", r->mce);
    fprintf(f, ", \"nsamp\": %d, \"covered_s\": ", r->nsamp);
    jnum(f, r->covered_s, 1);
    fprintf(f, ", \"clock\": \"%s\", \"basis_open\": %s}", src_word(r->clk_src), r->basis_open ? "true" : "false");
}

static double jd(const char *obj, const char *key, double none)   /* a number of an object, "none" when missing or null */
{
    const char *v = obj ? tj_key(obj, key) : NULL, *e;
    double d;
    if (!v) return none;
    e = tj_decimal(v, &d);
    return e == v || !isfinite(d) ? none : d;
}

static void parse_run(const char *o, cpk_eff_run *r)
{
    const char *lim = tj_key(o, "limits"), *clk = tj_key(o, "clock");
    char w[24] = "";
    memset(r, 0, sizeof *r);
    r->when = (long long)jd(o, "when", 0);
    r->secs = jd(o, "secs", -1); r->passes = jd(o, "passes", -1); r->joules = jd(o, "joules", -1);
    r->per_joule = jd(o, "per_joule", -1); r->avg_w = jd(o, "avg_w", -1); r->avg_mhz = jd(o, "avg_mhz", -1);
    r->lim_ppt = jd(lim, "ppt", -1); r->lim_tdc = jd(lim, "tdc", -1); r->lim_edc = jd(lim, "edc", -1); r->lim_thm = jd(lim, "thm", -1);
    r->mce = (int)jd(o, "mce", -1); r->nsamp = (int)jd(o, "nsamp", 0); r->covered_s = jd(o, "covered_s", -1);
    if (tj_key(o, "co_line")) tj_text(tj_key(o, "co_line"), r->co_line, sizeof r->co_line);
    if (clk && tj_text(clk, w, sizeof w)) r->clk_src = !strcmp(w, "pm") ? CPK_SRC_PM : !strcmp(w, "cpufreq") ? CPK_SRC_CPUFREQ : !strcmp(w, "mixed") ? CPK_SRC_MIXED : CPK_SRC_NONE;
    r->basis_open = tj_true(tj_key(o, "basis_open"));
}

static pthread_mutex_t hist_mu = PTHREAD_MUTEX_INITIALIZER;   /* one history writer in this process (the runner, a front end) */

static char *rec_slurp(const char *path)   /* the record, NUL-ended; NULL = none / empty / too big */
{
    char *t = NULL;
    struct stat sb;
    FILE *f = fopen(path, "r");
    size_t n;
    if (!f) return NULL;
    if (fstat(fileno(f), &sb) || sb.st_size <= 0 || sb.st_size > (4 << 20) || !(t = malloc((size_t)sb.st_size + 1))) { fclose(f); return NULL; }
    n = fread(t, 1, (size_t)sb.st_size, f);
    fclose(f);
    t[n] = 0;
    return t;
}

static int rec_ok(const char *t)   /* one JSON object and nothing after it */
{
    const char *p = tj_ws(t), *e;
    return *p == '{' && (e = tj_skip(p, 0)) && !*tj_ws(e);
}

static int history_locked(cpk_eff_run *runs, int max)
{
    char path[600], bad[620], *t;
    const char *h, *o;
    int i, n = 0;
    if (!runs || max <= 0) return 0;
    rr_state_path(path, sizeof path, REC_NAME, 0);
    if (!(t = rec_slurp(path))) return 0;
    if (!rec_ok(t)) {   /* damaged: set aside, start empty */
        snprintf(bad, sizeof bad, "%s.bad", path);
        if (rename(path, bad)) { /* written over by the next save anyway */ }
        free(t);
        return 0;
    }
    if ((h = tj_key(t, "eff_history")))
        for (i = 0; i < CPK_HISTORY && n < max && (o = tj_at(h, i)); i++) parse_run(o, &runs[n++]);
    free(t);
    return n;
}

int cpk_eff_history(cpk_eff_run *runs, int max)
{
    int n;
    pthread_mutex_lock(&hist_mu);
    n = history_locked(runs, max);
    pthread_mutex_unlock(&hist_mu);
    return n;
}

/* the record with key "mine" = body (a JSON value) and the other keys as they are; atomic (rr_write_synced) */
static int save_keyed(const char *mine, const char *body_json)
{
    char path[600], *body = NULL;
    size_t len = 0;
    FILE *f;
    int rc;
    rr_state_path(path, sizeof path, REC_NAME, 1);
    if (!(f = open_memstream(&body, &len))) { errno = ENOMEM; return -1; }
    fprintf(f, "{\"%s\": %s", mine, body_json);
    keep_other_keys(f, path, mine);
    fputs("}\n", f);
    fclose(f);
    rc = body ? rr_write_synced(path, body) : -1;
    free(body);
    return rc == -2 ? 0 : rc;   /* -2 = in place, the folder not synced: the file is there */
}

int cpk_eff_save(const cpk_eff_run *r)
{
    cpk_eff_run *h;
    char *js = NULL;
    size_t len = 0;
    FILE *f;
    int n, i, rc;
    if (!r) return -1;
    if (!(h = calloc(CPK_HISTORY, sizeof *h))) { errno = ENOMEM; return -1; }
    pthread_mutex_lock(&hist_mu);
    n = history_locked(h, CPK_HISTORY - 1);   /* a damaged file is set aside here, so the rewrite starts empty */
    if (n > 0 && h[0].when == r->when && h[0].passes == r->passes && h[0].joules == r->joules) {   /* this very run again: nothing to add */
        pthread_mutex_unlock(&hist_mu); free(h); return 0;
    }
    if (!(f = open_memstream(&js, &len))) { pthread_mutex_unlock(&hist_mu); free(h); errno = ENOMEM; return -1; }
    fputc('[', f);
    emit_run(f, r);
    for (i = 0; i < n; i++) { fputs(", ", f); emit_run(f, &h[i]); }
    fputc(']', f);
    fclose(f);
    rc = js ? save_keyed("eff_history", js) : -1;
    pthread_mutex_unlock(&hist_mu);
    free(js);
    free(h);
    return rc;
}

static void note_save_failed(void)
{
    pthread_mutex_lock(&g.mu);
    snprintf(g.other_warn + strlen(g.other_warn), sizeof g.other_warn - strlen(g.other_warn), "%sthe result could not be saved (%s)",
             g.other_warn[0] ? "; " : "", strerror(errno));
    set_warn_locked();
    pthread_mutex_unlock(&g.mu);
}

/* the "vf" key: one row per core (the observed points' summary) */
static void write_vf_record(const cpk_vf_core *v, int nv)
{
    char *js = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&js, &len);
    int i;
    if (!f) return;
    fprintf(f, "{\"when\": %lld, \"secs\": ", (long long)time(NULL));
    jnum(f, g.secs, 1);
    fputs(", \"cores\": [", f);
    for (i = 0; i < g.nsel; i++) fprintf(f, "%s%d", i ? ", " : "", g.sel_core[i]);
    fprintf(f, "], \"steps\": %d, \"stopped\": %s, \"wrong\": %s, \"mce_watched\": %s, \"end_why\": ", g.nsteps,
            g.stopped ? "true" : "false", g.wrong ? "true" : "false", g.mce_watched && !g.mce_lost ? "true" : "false");
    jesc(f, g.end_why);
    fputs(", \"note\": \"observed: the PM table's effective clock and core voltage while the core was loaded; the SMU's own curve is not readable\", \"rows\": [", f);
    for (i = 0; i < nv; i++) {
        const cpk_vf_core *q = &v[i];
        int open = q->basis_open;
        fprintf(f, "%s{\"core\": %d, \"points\": %d, \"slope_mv_per_100mhz\": ", i ? ", " : "", q->core, q->nread);
        if (open || isnan(q->slope_mv_per_100mhz)) fputs("null", f); else jnum(f, q->slope_mv_per_100mhz, 2);   /* no slope on an open basis */
        fprintf(f, ", \"no_slope\": \"%s\", \"fit_points\": %d, \"spread_mhz\": ", open ? "unconfirmed" : !isnan(q->slope_mv_per_100mhz) ? "" :
                q->no_slope == CPK_VF_NARROW ? "narrow" : "few_points", q->nfit);   /* C-2 V1: why there is no slope, the awake readings it was fitted on */
        if (q->spread_mhz < 0) fputs("null", f); else jnum(f, q->spread_mhz, 0);
        fputs(", \"top_mhz\": ", f);
        if (open) fputs("null", f); else jnum(f, q->top_mhz, 0);
        fputs(", \"top_v\": ", f);
        if (open) fputs("null", f); else jnum(f, q->top_v, 3);
        fprintf(f, ", \"unconfirmed\": %s, \"incomplete\": %s, \"wrong\": %s, \"mce\": ", open ? "true" : "false", q->incomplete ? "true" : "false", q->wrong ? "true" : "false");
        if (q->mce_unwatched && !q->mce) fputs("null", f); else fprintf(f, "%d", q->mce);
        fprintf(f, ", \"mce_missed\": %s}", q->mce_unwatched && q->mce > 0 ? "true" : "false");
    }
    fputs("]}", f);
    fclose(f);
    if (js && save_keyed("vf", js) == -1) note_save_failed();
    free(js);
}

/* the "eff" key: the last result, or why there is none */
static void write_eff_record(void)
{
    char *js = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&js, &len);
    if (!f) return;
    fprintf(f, "{\"ok\": %s, \"stopped\": %s, \"wrong\": %s, \"mce_watched\": %s, \"passes\": ", g.eff_rc == 0 ? "true" : "false",
            g.stopped ? "true" : "false", g.wrong ? "true" : "false", g.mce_watched && !g.mce_lost ? "true" : "false");
    jnum(f, g.passes, 0);
    fputs(", \"why\": ", f);
    jesc(f, g.eff_rc == 0 ? "" : g.eff.why[0] ? g.eff.why : cpk_eff_why(g.eff_rc));
    fputs(", \"end_why\": ", f);
    jesc(f, g.end_why);
    fputs(", \"run\": ", f);
    if (g.eff_rc == 0) emit_run(f, &g.eff); else fputs("null", f);
    fputc('}', f);
    fclose(f);
    if (js && save_keyed("eff", js) == -1) note_save_failed();
    free(js);
}

static void cell_num(char *b, size_t n, double v, int d, const char *unit)
{
    char *c;
    if (v < 0) { snprintf(b, n, "not read"); return; }
    snprintf(b, n, "%.*f%s", d, v, unit);
    for (c = b; *c; c++) if (*c == ',') *c = '.';
}

const char *cpk_mce_line(const cpk_status *st)
{
    int i, sum = 0, unwatched = 0;
    if (!st || st->npts <= 0 || !st->pts) return "";
    for (i = 0; i < st->npts; i++) { if (st->pts[i].mce < 0) unwatched = 1; else sum += st->pts[i].mce; }
    if (sum > 0) return "";   /* the rows and the headline say so */
    return unwatched ? "Machine checks: not watched for all of the run, so SRS cannot say there were none."
                     : "Machine checks: none during the run.";
}

/* (n5) the run's machine-check line, then the start of the closing notes: "\n<line>\n" or "\n" */
/* the interrupt note under a core's line of the printed, copied and saved result. That text has no "hide identifiers"
   switch of its own (the command prints it as it is), so a network device named after its MAC address (enx..., wlx...)
   always keeps only the maker's half here */
static void irq_note_line(FILE *f, const char *note)
{
    char b[CPK_IRQ_NOTE_LEN + 8];
    if (!note || !note[0]) return;
    snprintf(b, sizeof b, "%s", note);
    irq_mask_mac_names(b);
    fprintf(f, "          Interrupts: %s\n", b);
}

static void mce_line_file(FILE *f, const cpk_status *st)
{
    const char *l = cpk_mce_line(st);
    fprintf(f, "\n%s%s", l, l[0] ? "\n" : "");
}

static char *stretch_report_text(const cpk_status *st)
{
    cpk_stretch_row r[CT_MAX_CORES];
    char *buf = NULL, w[600], req[32], eff[32], wk[32], mc[48];
    size_t len = 0;
    FILE *f;
    int i, nr;
    if (!(f = open_memstream(&buf, &len))) return NULL;
    fprintf(f, "%s\n%s\n", kind_name(st->kind), st->status);
    if (st->warn[0]) fprintf(f, "Warning: %s\n", st->warn);
    nr = cpk_stretch_rows(st->pts, st->npts, r, CT_MAX_CORES);
    fputs("\nOne core at a time, best-ranked core first (the CPPC order: the highest rank first; equal or no rank by core number),\n"
          "one thread, its sibling idle. Each core's requested clock (the PM table's) is compared with two measures of the clock it\n"
          "delivered: the timed chain (the work the core actually did) and the PM table's effective clock.\n"
          "Both read low for other reasons too (the effective clock counts the time the core slept, the chain the time another\n"
          "program took the core), so the smaller gap decides: a core is called stretching only when both measures show it.\n"
          "Under 1.5 % is \"no stretching seen\", 1.5 % \"possible stretching\", 3 % or more \"stretching\". The effective clock alone\n"
          "can only suggest stretching. The frequency line (best clock against the boost target) needs neither.\n\n", f);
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
        if (r[i].req_mhz < 0) snprintf(req, sizeof req, "not in this PM table");
        if (r[i].mce < 0) snprintf(mc, sizeof mc, "not watched");
        else if (r[i].mce_missed) snprintf(mc, sizeof mc, "at least %d", r[i].mce);
        else snprintf(mc, sizeof mc, "%d", r[i].mce);
        fprintf(f, "Core %d: %s\n          effective %s, requested %s, timed chain %s; machine checks %s%s%s%s\n", r[i].core, w, eff, req, wk, mc,
                r[i].mce_boundary ? " (some around the step boundary)" : "", r[i].wrong ? "; WRONG RESULT or not responding" : "",
                r[i].stopped_early ? "; stopped early (a partial step)" : "");
        irq_note_line(f, cpk_irq_note(st, r[i].core));   /* 4.3 Task 29 */
    }
    if (!nr) fputs("(no rows)\n", f);
    mce_line_file(f, st);
    fputs("The PM table's requested clock is worked out at a 100 MHz base clock (checked on a Ryzen 7 7800X3D) and is shown multiplied by the measured eCLK;\n"
          "its effective clock is measured and already real MHz.\n"
          "Machine checks are placed in a step by when SRS read their line from the kernel log, not by when the error happened.\n", f);
    srs_live_note_file(f, st->live_note);   /* 4.0 chain D (IR-10): the run's own live CPU settings note, one line at the end */
    fclose(f);
    return buf;
}

static char *vf_report_text(const cpk_status *st)
{
    cpk_vf_core *v = calloc(CT_MAX_CORES, sizeof *v);
    char *buf = NULL, w[700];
    size_t len = 0;
    FILE *f;
    int i, nv;
    if (!v) return NULL;
    if (!(f = open_memstream(&buf, &len))) { free(v); return NULL; }
    fprintf(f, "%s\n%s\n", kind_name(st->kind), st->status);
    if (st->warn[0]) fprintf(f, "Warning: %s\n", st->warn);
    nv = cpk_vf(st->pts, st->npts, v, CT_MAX_CORES);
    fputs("\nThis is the OBSERVED voltage against clock: what the PM table reported (a core's effective clock and core voltage in one\n"
          "reading) while that core was loaded, from light to heavy loads. The SMU's own curve cannot be read.\n\n", f);
    if (nv < 0) fprintf(f, "%s.\n", CPK_VF_NO_VOLT);
    else if (!nv) fputs("(no points: no core was read loaded with a clock and a voltage)\n", f);
    for (i = 0; i < nv; i++) {
        cpk_vf_words(&v[i], w, sizeof w);
        fprintf(f, "%s\n", w);
        irq_note_line(f, cpk_irq_note(st, v[i].core));   /* 4.3 Task 29 */
    }
    mce_line_file(f, st);
    fputs("Machine checks are placed in a step by when SRS read their line from the kernel log, not by when the error happened.\n", f);
    srs_live_note_file(f, st->live_note);   /* 4.0 chain D (IR-10): the run's own live CPU settings note, one line at the end */
    fclose(f);
    free(v);
    return buf;
}

/* 4.3 Task 20: Efficiency's "work per joule" row with vs last / vs best, once when a check with a score ends (the runner, beside
   cpk_eff_save; never in eff_report_text, which runs again for every view: a second save would make the run its own "last").
   Test "efficiency", options "seconds=S threads=N" (the run's length and its threads, one per core), row "work per joule"
   (passes per joule, higher is better). A check during which another program was busy (its own window: other programs'
   total or one program on a core) saves no row: it is never a last or a best; it is still compared. A row that is saved
   carries this check's own busy mark, 0 (bcmp_save_at), never busy_last()'s: that is the benchmarks' result, kept for a
   minute, and a benchmark that ended busy just before a short Efficiency check would mark its clean row busy. */
static void eff_compare(void)
{
    /* note holds its five parts whole, each at its longest (the explanation, the normal-variation line, the busy line, the
       settings note and the conditions note with their endings): the conditions note comes last and holds " → " (three
       bytes), so a short buffer cut it, possibly inside the arrow - half a character at the end of the report */
#define EFF_N_EXPL "vs last = the newest earlier Efficiency run of the same length with the same number of threads, vs best = the best " \
                   "one while no other program was busy; + = more work per joule (better).\n"
#define EFF_N_BUSY "(busy) vs last: that run was marked busy, so its result was likely lower.\n"
#define EFF_N_SEE  " - see Boot Check.\n"
#define EFF_N_KEPT "This run is not kept for later comparisons: another program was busy during it.\n"
    char opts[64], last[40], best[40], at[24] = "", *b, note[720] = "";
    _Static_assert(sizeof note >= (sizeof EFF_N_EXPL - 1) + 48 /* "~ = within normal variation (+/- N %).\n" */ + (sizeof EFF_N_BUSY - 1) +
                   (sizeof ((bcmp_cmp *)0)->settings_note - 1) + (sizeof EFF_N_SEE - 1) + (sizeof ((bcmp_cmp *)0)->cond_note - 1) + 1 + 1,
                   "note holds every part of Efficiency's comparison note whole");
    /* ... and eff_cmp the table's two lines (73 and at most 16 + 3 x 40 + 1 bytes), the note and the not-kept line */
    _Static_assert(sizeof g.eff_cmp >= 73 + 137 + (sizeof note - 1) + (sizeof EFF_N_KEPT - 1) + 1, "eff_cmp holds the table and its notes whole");
    _Static_assert(sizeof g.eff_cmp == sizeof ((cpk_status *)0)->eff_cmp, "cpk_status carries eff_cmp whole");
    size_t n, l = 0;
    bcmp_row row;
    bcmp_cmp k;
    int busy, have;
    pthread_mutex_lock(&g.mu);
    snprintf(opts, sizeof opts, "seconds=%.0f threads=%d", g.secs, g.nsel);
    memset(&row, 0, sizeof row);
    snprintf(row.row, sizeof row.row, "work per joule");
    row.v = g.eff.per_joule;
    row.dir = BCMP_HIGHER_BETTER;
    busy = g.other_max >= CPK_OTHER_WARN_PCT || g.busy_warn[0];
    pthread_mutex_unlock(&g.mu);
    if (!busy) bcmp_save_at("efficiency", opts, &row, 1, 0, at);
    have = bcmp_compare_at("efficiency", opts, &row, at, &k) == 1;   /* a busy check was not saved (at ""): nothing to drop */
    if (have) {
        bcmp_cells(&k, last, sizeof last, best, sizeof best);
        if (k.have_last && k.in_noise_last) strncat(last, " ~", sizeof last - strlen(last) - 1);
        if (k.have_best && k.in_noise_best) strncat(best, " ~", sizeof best - strlen(best) - 1);
        if (k.have_last && k.last_busy) strncat(last, " (busy)", sizeof last - strlen(last) - 1);
    } else { snprintf(last, sizeof last, "-"); snprintf(best, sizeof best, "-"); }
    pthread_mutex_lock(&g.mu);
    b = g.eff_cmp;
    n = sizeof g.eff_cmp;
    {
        char v[40];
        snprintf(v, sizeof v, "%.4g passes per joule", g.eff.per_joule);
        l += (size_t)snprintf(b + l, n - l, "%-16s %-28s %-18s %s\n", "", "This run", "vs last", "vs best");
        if (l < n) l += (size_t)snprintf(b + l, n - l, "%-16s %-28s %-18s %s\n", "Work per joule", v, last, best);
    }
    if (!have) snprintf(note, sizeof note, "Nothing to compare with yet: vs last and vs best start with the next Efficiency run of the same length with the same number of threads.\n");
    else {
        size_t m = 0;
        m += (size_t)snprintf(note + m, sizeof note - m, EFF_N_EXPL);
        if (m < sizeof note && ((k.have_last && k.in_noise_last) || (k.have_best && k.in_noise_best)))
            m += (size_t)snprintf(note + m, sizeof note - m, "~ = within normal variation (+/- %.1f %%).\n", k.noise_pct);
        if (m < sizeof note && k.have_last && k.last_busy)
            m += (size_t)snprintf(note + m, sizeof note - m, EFF_N_BUSY);
        if (m < sizeof note && k.settings_note[0]) m += (size_t)snprintf(note + m, sizeof note - m, "%s" EFF_N_SEE, k.settings_note);
        if (m < sizeof note && k.cond_note[0]) snprintf(note + m, sizeof note - m, "%s\n", k.cond_note);   /* 4.3 Task 36: like the settings note */
    }
    if (l < n) snprintf(b + l, n - l, "%s", note);
    if (busy && l < n) {
        l = strlen(b);
        snprintf(b + l, n - l, EFF_N_KEPT);
    }
#undef EFF_N_EXPL
#undef EFF_N_BUSY
#undef EFF_N_SEE
#undef EFF_N_KEPT
    pthread_mutex_unlock(&g.mu);
}

static char *eff_report_text(const cpk_status *st)
{
    char *buf = NULL, w[700];
    size_t len = 0;
    FILE *f;
    if (!(f = open_memstream(&buf, &len))) return NULL;
    fprintf(f, "%s\n%s\n", kind_name(st->kind), st->status);
    if (st->warn[0]) fprintf(f, "Warning: %s\n", st->warn);
    fputs("\nA fixed workload (all-core Integer, one thread per core). The score is its whole passes; the energy is the PM table's package\n"
          "power (PPT) over the run. A higher number of passes per joule is more work for the same energy.\n\n", f);
    if (st->eff_rc == 0) {
        cpk_eff_words(&st->eff, w, sizeof w);
        fprintf(f, "%s\n", w);
        if (st->eff.co_line[0]) fprintf(f, "Curve Optimizer when the run started: %s\n", st->eff.co_line);
        if (st->eff.lim_ppt > 0) fprintf(f, "PPT limit %.0f W.\n", st->eff.lim_ppt);
        if (st->eff_cmp[0]) fprintf(f, "\n%s", st->eff_cmp);   /* 4.3 Task 20: the work-per-joule row with vs last / vs best */
    } else fprintf(f, "No score: %s.\n", st->eff.why[0] ? st->eff.why : cpk_eff_why(st->eff_rc));
    mce_line_file(f, st);
    fputs("Machine checks are placed by when SRS read their line from the kernel log, not by when the error happened.\n", f);
    srs_live_note_file(f, st->live_note);   /* 4.0 chain D (IR-10): the run's own live CPU settings note, one line at the end */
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
    if (st && st->kind == CPK_VF) return vf_report_text(st);
    if (st && st->kind == CPK_EFF) return eff_report_text(st);
    if (!st || !(f = open_memstream(&buf, &len))) return NULL;
    fprintf(f, "%s\n%s\n", kind_name(st->kind), st->status);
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
    mce_line_file(f, st);
    fputs("Machine checks are placed in a step by when SRS read their line from the kernel log, not by when the error happened.\n"
          "One read just after a step starts or just before it ends (or after the last load) is marked \"around the step boundary\".\n"
          "A machine check the kernel logs more than about 1 s late may be counted in a later step's row.\n", f);
    srs_live_note_file(f, st->live_note);   /* 4.0 chain D (IR-10): the run's own live CPU settings note, one line at the end */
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

/* ---- 4.3 Task 29: the interrupt note (see the top of the file) ---- */
extern int cpk_test_irq_reads;
int cpk_test_irq_reads;   /* tests: /proc/interrupts snapshots taken */

/* may a snapshot read /proc/interrupts? Always, except under SRS_TESTING=1 without irq_map.c's made-up root (its own rule:
   SRS_TEST_PROC_ROOT absolute, under 200 characters): a test never reads the real file */
static int irq_ok(void)
{
    const char *r = getenv("SRS_TEST_PROC_ROOT");
    return !testing() || (r && r[0] == '/' && strlen(r) < 200);
}

static void irq_take(int cpu, irq_snap *s)
{
    irq_snap_take(cpu, s);
    __atomic_add_fetch(&cpk_test_irq_reads, 1, __ATOMIC_RELAXED);
}

/* the note over a step, worded for the core (irq_core_note_at: "core 4 (CPU 9) ..." when that is not the core's number,
   else "core 9 ..."). 1 = a note */
static int irq_note(const irq_snap *a, const irq_snap *b, int cpu, int core, char *out, size_t on)
{
    return irq_core_note_at(a, b, cpu, core, out, on);
}

/* g.mu held: a core's first note is kept (V/F loads a core alone in more than one step) */
static void irq_keep_locked(int core, const char *text)
{
    int i;
    for (i = 0; i < g.nirq; i++) if (g.irq[i].core == core) return;
    if (g.nirq >= CPK_IRQ_NOTES) return;
    g.irq[g.nirq].core = core;
    snprintf(g.irq[g.nirq].text, sizeof g.irq[g.nirq].text, "%s", text);
    g.nirq++;
}

const char *cpk_irq_note(const cpk_status *st, int core)
{
    int i;
    for (i = 0; st && i < st->nirq && i < CPK_IRQ_NOTES; i++) if (st->irq[i].core == core) return st->irq[i].text;
    return "";
}

static int step_tick(void *arg, double elapsed_s, double left_s)
{
    (void)arg; (void)elapsed_s;
    pthread_mutex_lock(&g.mu);
    g.step_left = left_s > 0 ? left_s : 0;
    pthread_mutex_unlock(&g.mu);
    return 0;
}

/* "Core 1" or "one of Cores 1, 0 (this check cannot tell which; the Core Cycler can)": the step's busy cores sel[lo .. hi) */
static void cores_words(char *b, size_t n, int lo, int hi)
{
    size_t l;
    int i;
    if (hi - lo == 1) { snprintf(b, n, "Core %d", g.sel_core[lo]); return; }
    l = (size_t)snprintf(b, n, "one of Cores");
    for (i = lo; i < hi && l < n; i++) l += (size_t)snprintf(b + l, n - l, "%s %d", i > lo ? "," : "", g.sel_core[i]);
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

/* 4.0 chain D: the check's live-CPU-settings note, sampled on its runner thread (never a window callback): at the start and at the end */
static void live_sample(int at_end)
{
    char t[600];
    snprintf(t, sizeof t, "%s", srs_live_note());
    pthread_mutex_lock(&g.mu);
    if (at_end) srs_live_merge(g.live_note, sizeof g.live_note, g.live_note, t);
    else snprintf(g.live_note, sizeof g.live_note, "%s", t);
    pthread_mutex_unlock(&g.mu);
}

static void *runner(void *arg)
{
    cpk_boost_row rows[CT_MAX_CORES];
    cpk_stretch_row srows[CT_MAX_CORES];
    int k, nr, nsr = 0, last_step = 0, sampler_ok;
    double last_t0 = 0;
    busy_win *bw;
    busy_result br;
    (void)arg;
    live_sample(0);
    if (g.kind == CPK_EFF) busy_cond_capture();   /* 4.3 Task 36: Efficiency saves a row (bcmp_save): its own run conditions */
    bw = busy_win_begin();   /* 4.3 Task 17: one /proc scan before the first load, one after the last (busy_win_end) */
    sampler_ok = !pthread_create(&g.sth, NULL, sampler, NULL);
    for (k = 1; k <= g.nsteps; k++) {
        ctest_req rq;
        ctest_out out;
        char cw[200];
        int wrong = 0, dnr = 0, early = 0, stretch = g.kind == CPK_STRETCH, eff = g.kind == CPK_EFF, lo = g.st_lo[k - 1], hi = g.st_hi[k - 1];
        double t0s, spin = -1;
        char wk_why[160] = "", inote[CPK_IRQ_NOTE_LEN] = "";
        irq_snap *irq = NULL;   /* 4.3 Task 29: [0] before the step, [1] after its load (about 70 KB each) */
        if (__atomic_load_n(&g.stop, __ATOMIC_SEQ_CST)) { pthread_mutex_lock(&g.mu); g.stopped = 1; pthread_mutex_unlock(&g.mu); break; }
        if ((stretch || g.kind == CPK_VF) && hi - lo == 1 && irq_ok() && (irq = malloc(2 * sizeof *irq)))
            irq_take(g.sel_cpu[lo], &irq[0]);   /* one core alone: its loaded CPU, before the step is shown as started */
        pthread_mutex_lock(&g.mu);
        g.step = k; g.load = g.st_load[k - 1]; g.step_t0 = t0s = now_s(); g.step_left = g.secs;
        if (stretch) snprintf(g.status, sizeof g.status, "%s: core %d of %d (Core %d), one thread", kind_name(g.kind), k, g.nsteps, g.sel_core[k - 1]);
        else if (g.kind == CPK_VF)
            snprintf(g.status, sizeof g.status, "%s: step %d of %d, %s on %s", kind_name(g.kind), k, g.nsteps, cl_name[g.load],
                     g.st_hi[k - 1] - g.st_lo[k - 1] > 1 ? "every core" : "one thread of one core");
        else if (g.kind == CPK_EFF)
            snprintf(g.status, sizeof g.status, "%s: the fixed workload (Integer) on %d core%s, one thread each", kind_name(g.kind), g.nsel, g.nsel > 1 ? "s" : "");
        else snprintf(g.status, sizeof g.status, "%s: step %d of %d, %d busy core%s", kind_name(g.kind), k, g.nsteps, k, k > 1 ? "s" : "");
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
        } else if (eff) {   /* the fixed workload: all-core CL_INT, one thread per core, counted in whole passes; the sampler reads the PM table meanwhile */
            cpk_work_req wr;
            cpk_work_out wo;
            memset(&wr, 0, sizeof wr);
            wr.cpus = g.sel_cpu; wr.ncpu = g.nsel; wr.work = CPK_WORK_INT; wr.secs = g.secs; wr.stop = &g.stop;
            cpk_worker_run(&wr, &wo);
            out.after_s = wo.secs; out.cpu = g.sel_cpu[0];
            if (wo.failed) { out.verdict = CTEST_NOPIN; snprintf(wk_why, sizeof wk_why, "%s", wo.why); }
            else if (wo.wrong > 0) out.verdict = CTEST_WRONG;
            else if (wo.hung) out.verdict = CTEST_HANG;
            else if (__atomic_load_n(&g.stop, __ATOMIC_SEQ_CST) && wo.secs < g.secs - 0.1) out.verdict = CTEST_STOP;
            else out.verdict = CTEST_PASS;
            pthread_mutex_lock(&g.mu);
            g.passes = wo.passes;
            pthread_mutex_unlock(&g.mu);
        } else {
            rq.cpus = &g.sel_cpu[lo]; rq.ncpu = hi - lo; rq.load = g.st_load[k - 1]; rq.secs = g.secs; rq.watchdog_s = CPK_WATCHDOG_S;
            rq.stop = &g.stop; rq.tick = step_tick;
            ctest_run(&rq, &out);
        }
        pthread_mutex_lock(&g.mcmu);   /* "load = -1" under mcmu: the sampler cannot be counting this step's log meanwhile */
        pthread_mutex_lock(&g.mu);
        g.load = -1;
        if (stretch) snprintf(cw, sizeof cw, "Core %d", g.sel_core[k - 1]);   /* one core per step: never "one of Cores ..." */
        else cores_words(cw, sizeof cw, lo, hi);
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
        if (irq) {   /* the load ran (a pass, a wrong result, a hang, Stop): read again - after "load = -1", so the sampler never takes
                        a "loaded" reading while the file is read - and keep the note if there is one */
            if (out.verdict == CTEST_PASS || out.verdict == CTEST_STOP || out.verdict == CTEST_WRONG || out.verdict == CTEST_HANG) {
                irq_take(g.sel_cpu[lo], &irq[1]);
                if (irq_note(&irq[0], &irq[1], g.sel_cpu[lo], g.sel_core[lo], inote, sizeof inote)) {
                    pthread_mutex_lock(&g.mu);
                    irq_keep_locked(g.sel_core[lo], inote);
                    pthread_mutex_unlock(&g.mu);
                }
            }
            free(irq);
        }
        end_marker(k, t0s, wrong, dnr, early, 0, spin);   /* every step closes its row with a forced recount */
        if (out.verdict != CTEST_PASS) break;
        if (k == 1 && g.kind == CPK_VF && g.nsteps > 1) {   /* no PM reading at all in the first step: the other steps would load the CPU for nothing */
            int i, any = 0;
            pthread_mutex_lock(&g.mu);
            for (i = 0; i < g.npts; i++) if (g.pts[i].step == 1 && g.pts[i].load >= 0 && g.pts[i].s.pm_ok) any = 1;
            if (!any) snprintf(g.end_why, sizeof g.end_why, "the PM table could not be read during the first step; the check stopped (no point to draw)");
            pthread_mutex_unlock(&g.mu);
            if (!any) break;
        }
    }
    __atomic_store_n(&g.quit, 1, __ATOMIC_SEQ_CST);
    if (sampler_ok) pthread_join(g.sth, NULL);
    busy_win_end(bw, &br);   /* the window is the loads' time: before the machine-check wait below (an idle wait would thin it) */
    /* machine checks the kernel logs a little after the last load: wait the boundary width (not after Stop), then one forced
       recount; whatever it finds is the last step's, "around the step boundary" */
    if (g.mc && last_step) {
        if (!g.stopped) nap(mce_edge(g.secs));
        end_marker(last_step, last_t0, 0, 0, 0, 1, -1);
    }
    pthread_mutex_lock(&g.mu);
    if (g.stopped && !g.end_why[0]) snprintf(g.end_why, sizeof g.end_why, "stopped");
    if (g.stopped) snprintf(g.status, sizeof g.status, "%s stopped: the rows so far are kept.", kind_name(g.kind));
    else if (g.end_why[0]) snprintf(g.status, sizeof g.status, "%s", g.end_why);
    else {
        snprintf(g.end_why, sizeof g.end_why, "all %d %ss ran", g.nsteps, g.kind == CPK_STRETCH ? "core" : "step");
        snprintf(g.status, sizeof g.status, "%s finished: %d %s%s.", kind_name(g.kind), g.nsteps, g.kind == CPK_STRETCH ? "core" : "step",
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
    /* 4.3 Task 17: the total warning did not fire, but one other program kept a core busy over the whole check: busy_warning's
       words (warn 2), the same sentence a benchmark gives */
    if (g.other_max < CPK_OTHER_WARN_PCT && br.valid && br.warn == 2 && busy_warning(&br, g.busy_warn, sizeof g.busy_warn)) {
        snprintf(g.busy_prog, sizeof g.busy_prog, "%s", br.prog);
        g.busy_core_pct = br.prog_core_pct;
        set_warn_locked();
    }
    g.step_left = 0;
    nr = g.kind == CPK_BOOST ? cpk_boost_rows(g.pts, g.npts, rows, CT_MAX_CORES) : 0;
    if (g.kind == CPK_EFF) {   /* the score: no sample, a stopped or wrong run, a step that did not run give none */
        g.eff_rc = cpk_eff(g.pts, g.npts, g.passes, &g.eff);
        if ((g.stopped || g.wrong) && g.eff_rc != -2) { g.eff_rc = -2; g.eff.per_joule = -1; }
        if (g.eff_rc == 0) snprintf(g.eff.co_line, sizeof g.eff.co_line, "%s", g.co_line);
        {
            size_t l = strlen(g.status);
            if (g.eff_rc == 0) snprintf(g.status + l, sizeof g.status - l, " %.4g passes per joule.", g.eff.per_joule);
            else if (!g.stopped && !g.wrong) snprintf(g.status + l, sizeof g.status - l, " No score: %s.", g.eff.why[0] ? g.eff.why : cpk_eff_why(g.eff_rc));
        }
    }
    if (g.kind == CPK_STRETCH) {
        char who[80] = "";
        int i;
        nsr = cpk_stretch_rows(g.pts, g.npts, srows, CT_MAX_CORES);
        for (i = 0; i < nsr; i++)   /* warns, changes nothing */
            if (srows[i].verdict == CPK_STRETCH_SEEN && strlen(who) < 40)
                snprintf(who + strlen(who), sizeof who - strlen(who), "%s%d", who[0] ? ", " : "", srows[i].core);
        if (who[0]) {
            snprintf(g.kind_warn, sizeof g.kind_warn, "stretching seen on Core %s: often a Curve Optimizer value too far negative (nothing changed)", who);
            set_warn_locked();
        }
    }
    pthread_mutex_unlock(&g.mu);
    if (g.kind == CPK_VF) {
        cpk_vf_core *vf = calloc(CT_MAX_CORES, sizeof *vf);
        int nv = vf ? cpk_vf(g.pts, g.npts, vf, CT_MAX_CORES) : -1;
        write_vf_record(vf, nv > 0 ? nv : 0);
        free(vf);
    } else if (g.kind == CPK_EFF) {
        if (g.eff_rc == 0 && cpk_eff_save(&g.eff) == -1) note_save_failed();   /* the history: a finished, clean run only */
        if (g.eff_rc == 0) eff_compare();   /* 4.3 Task 20 */
        write_eff_record();
    } else write_record(rows, nr, srows, nsr);
    pthread_mutex_lock(&g.mcmu);
    if (g.mc) { mcm_close(g.mc); g.mc = NULL; }
    pthread_mutex_unlock(&g.mcmu);
    live_sample(1);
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

/* V/F and Efficiency need a PM table field: V/F the per-core voltage, Efficiency the package power. Decided from the table's
   header alone (cpm_read_header: no pm_table read, no SMU transfer) and the field map: a table without the row, or no driver, says
   so; a provisional PPT (cpm_get gives CPM_NOT_READ until C-1's confirmation, or the test hook) says the C-1 words. 0 = go on */
static int pm_precheck(int kind, int ncore, char *why, size_t n)
{
    char w[200] = "", dw[200] = "";
    const char *dir = cpm_report_dir(dw, sizeof dw);
    unsigned ver = 0;
    int cn = -1;
    const char *what = kind == CPK_VF ? CPK_VF_NO_VOLT : "Efficiency " CPK_EFF_NO_PPT;
    if (!dir) { if (n) snprintf(why, n, "%s (%s)", what, dw); return -1; }
    if (cpm_read_header(dir, &ver, &cn, w, sizeof w) || !ver) {
        if (n) snprintf(why, n, "%s (%s)", what, w[0] ? w : "the PM table's layout is not known");
        return -1;
    }
    if (ncore > 0 && cpm_gate(ver, ncore, w, sizeof w) != 0) {   /* the sampler's own gate: more cores than the table's lists, or an unknown layout */
        if (n) snprintf(why, n, "%s (%s)", what, w);
        return -1;
    }
    if (kind == CPK_VF) {
        if (!cpm_cfield_by_key(ver, "volt")) { if (n) snprintf(why, n, "%s (not mapped for PM table version 0x%06X)", what, ver); return -1; }
        return 0;
    }
    {   /* the PPT row: a row of this table version, and readable through cpm_get (a provisional one is not until C-1) */
        int st;
        if (!cpm_field_by_key(ver, "ppt")) { if (n) snprintf(why, n, "%s (not mapped for PM table version 0x%06X)", what, ver); return -1; }
        st = cpm_field_state(ver, CPMF_PPT);   /* cpu_pm.c's own query: CPM_NOT_READ while the row is provisional */
        if (st == CPM_NOT_READ) { if (n) snprintf(why, n, "Efficiency " CPK_EFF_PROVISIONAL); return -1; }
        if (st != CPM_OK) { if (n) snprintf(why, n, "%s", what); return -1; }
    }
    return 0;
}

int cpk_start(const cpk_cfg *c, char *why, size_t n)
{
    cpm_sample *s0;
    ct_core *cores;
    mcm_counts mk;
    int order[CT_MAX_CORES], i, j, no, nsel = 0, fd, ncores, nsteps = 0;
    int sl[CPK_MAX_STEPS], slo[CPK_MAX_STEPS], shi[CPK_MAX_STEPS];
    char knote[100] = "";
    double secs, h;
    if (n) why[0] = 0;
    if (!c) { if (n) snprintf(why, n, "no check was chosen"); return -1; }
    reap();
    if (cpk_active()) { if (n) snprintf(why, n, BUSY_WORDS); return -1; }
    if (c->kind != CPK_BOOST && c->kind != CPK_STRETCH && c->kind != CPK_VF && c->kind != CPK_EFF) {
        if (n) snprintf(why, n, "%s is not available in this build yet", kind_name(c->kind));
        return -1;
    }
    if (c->secs > CPK_MAX_SECS) { if (n) snprintf(why, n, "a step can be at most %d s", CPK_MAX_SECS); return -1; }
    secs = c->secs > 0 ? c->secs : c->kind == CPK_STRETCH ? CPK_STRETCH_SECS : c->kind == CPK_VF ? CPK_VF_SECS : c->kind == CPK_EFF ? CPK_EFF_SECS : CPK_BOOST_SECS;
    if ((h = hook_num("SRS_TEST_CPUSEE_SECS")) > 0 && h <= CPK_MAX_SECS) secs = h;
    /* the cores and their CPPC order, from one CPU monitor sample */
    if (!(s0 = malloc(sizeof *s0))) { if (n) snprintf(why, n, "out of memory"); return -1; }
    snprintf(g.sysroot, sizeof g.sysroot, "%s", sys_root());
    cpm_sample_read_opts(NULL, g.sysroot, s0, CPM_SAMPLE_NO_PM);   /* cores, ranks and first threads only: no PM table read */
    if ((c->kind == CPK_VF || c->kind == CPK_EFF) && pm_precheck(c->kind, s0->ncore, why, n)) { free(s0); return -1; }   /* before the lock and any load */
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
    {   /* the steps: which load, and which of the chosen cores (sel[lo .. hi)) it runs on */
#define ADD_STEP(ld, a, b) do { sl[nsteps] = (ld); slo[nsteps] = (a); shi[nsteps] = (b); nsteps++; } while (0)
        int avx2 = cl_available(CL_AVX2), avx512 = cl_available(CL_AVX512);
        switch (c->kind) {
        case CPK_BOOST: for (i = 1; i <= nsel; i++) ADD_STEP(CL_INT, 0, i); break;
        case CPK_STRETCH: for (i = 0; i < nsel; i++) ADD_STEP(CPK_LOAD_SPIN, i, i + 1); break;
        case CPK_EFF: ADD_STEP(CL_INT, 0, nsel); break;
        default:   /* V/F: idle-to-load steps on every core, a single thread of INT (and AVX2) on each core in turn, then all-core INT (and AVX-512) */
            ADD_STEP(CL_STEPS, 0, nsel);
            for (i = 0; i < nsel; i++) ADD_STEP(CL_INT, i, i + 1);
            if (avx2) for (i = 0; i < nsel; i++) ADD_STEP(CL_AVX2, i, i + 1);
            ADD_STEP(CL_INT, 0, nsel);
            if (avx512) ADD_STEP(CL_AVX512, 0, nsel);
            if (!avx2 || !avx512)
                snprintf(knote, sizeof knote, "skipped, not on this CPU: %s%s%s", avx2 ? "" : "AVX2", !avx2 && !avx512 ? ", " : "", avx512 ? "" : "AVX-512");
            break;
        }
#undef ADD_STEP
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
    g.cap = cpk_plan_points(nsteps, secs, &g.stride);   /* the kept samples, each step's end marker, the last recount */
    g.pts = calloc((size_t)g.cap, sizeof *g.pts);
    g.npts = 0;
    memset(g.seen, 0, sizeof g.seen);
    memset(g.last, -1, sizeof g.last);
    pthread_mutex_unlock(&g.mu);
    if (!g.pts) { free(cores); close(fd); g.cap = 0; if (n) snprintf(why, n, "out of memory"); return -1; }
    memset(&mk, 0, sizeof mk);
    g.mc = mcm_open(cores, ncores > 0 ? ncores : 0, &mk);
    free(cores);
    pthread_mutex_lock(&g.mu);
    g.kind = c->kind; g.nsel = nsel; g.nsteps = nsteps; g.secs = secs;
    memcpy(g.st_load, sl, nsteps * sizeof sl[0]); memcpy(g.st_lo, slo, nsteps * sizeof slo[0]); memcpy(g.st_hi, shi, nsteps * sizeof shi[0]);
    g.live_note[0] = 0;   /* 4.0 chain D: a new check, a new note */
    g.passes = 0; g.eff_rc = -3; memset(&g.eff, 0, sizeof g.eff); g.eff.per_joule = -1; g.eff_cmp[0] = 0;
    snprintf(g.co_line, sizeof g.co_line, "%s", c->co_line);
    g.lock_fd = fd;
    g.stop = 0; g.quit = 0; g.step = 0; g.load = -1; g.step_left = 0;
    g.stopped = g.wrong = g.mce_total = 0;
    g.status[0] = g.warn[0] = g.end_why[0] = g.mce_warn[0] = g.other_warn[0] = g.kind_warn[0] = 0;
    g.busy_warn[0] = g.busy_prog[0] = 0; g.busy_core_pct = 0;
    g.nirq = 0;   /* 4.3 Task 29: no interrupt note yet */
    snprintf(g.kind_warn, sizeof g.kind_warn, "%s", knote);
    g.have_cpu0 = 0; g.other_max = 0;
    g.nsrs = 0; g.srs_scan = 0; memset(&g.other_win, 0, sizeof g.other_win);
    other_pct();   /* the baseline for another program's CPU use (before the sampler exists: it is the only other user) */
    g.mce_watched = g.mc != NULL;
    g.mce_lost = 0; g.lost0 = mk.lost; g.pend_mce = 0; g.pend_boundary = 0;
    if (!g.mc) snprintf(g.mce_warn, sizeof g.mce_warn, "machine checks are not watched: %s", mk.why[0] ? mk.why : "the kernel log could not be read");
    set_warn_locked();
    snprintf(g.status, sizeof g.status, "%s: starting", kind_name(g.kind));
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
    st->passes = g.passes; st->eff_rc = g.eff_rc; st->eff = g.eff;
    snprintf(st->eff_cmp, sizeof st->eff_cmp, "%s", g.eff_cmp);
    snprintf(st->live_note, sizeof st->live_note, "%s", g.live_note);
    snprintf(st->busy_prog, sizeof st->busy_prog, "%s", g.busy_prog); st->busy_core_pct = g.busy_core_pct;
    st->npts = g.npts; st->pts = g.pts;
    st->nirq = g.nirq;
    memcpy(st->irq, g.irq, (size_t)g.nirq * sizeof g.irq[0]);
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


/* ---- the one result rule (see cpu_checks.h) ---- */
/* warn says machine checks were not watched - outside the one-program sentence (4.3 Task 17): a program's name (up to 15
   characters of the kernel's comm, any bytes) could be "not watched" itself. That sentence is busy_warning's: it starts
   BUSY_LEAD and ends at the first BUSY_TAIL (both longer than any name, so a name holds neither) */
#define BUSY_LEAD "another program was busy during this run: "
#define BUSY_TAIL ": results will be lower"
static int warn_unwatched(const char *w)
{
    const char *b = strstr(w, BUSY_LEAD), *e = b ? strstr(b + sizeof BUSY_LEAD - 1, BUSY_TAIL) : NULL, *p;
    for (p = strstr(w, "not watched"); p; p = strstr(p + 1, "not watched"))
        if (!b || !e || p < b || p >= e) return 1;
    return 0;
}

int cpk_result(const cpk_status *st, char *msg, size_t mn, const char *sep, void (*adjust)(cpk_stretch_row *, int))
{
    int found = 0, notposs = 0, i, n;
    size_t room = mn;
    char *m = msg;
    char tmp[CPK_WARN_LEN + 200];   /* the longest reason is the whole warn */
    if (!sep) sep = "\n";
#define ADD(kind, ...) do { if (m && room) { size_t _l = strlen(m); snprintf(tmp, sizeof tmp, __VA_ARGS__); if (_l + 1 < room) snprintf(m + _l, room - _l, "%s%s", tmp, sep); } (kind) = 1; } while (0)
    if (m && room) m[0] = 0;
    if (st->wrong) ADD(found, "a load computed a wrong result or stopped responding");
    for (i = 0; i < st->npts; i++) {
        if (st->pts[i].mce > 0 && !found) ADD(found, "machine-check errors were logged during the check");
        if (st->pts[i].did_not_run && !notposs) ADD(notposs, "a step could not run: %s", st->end_why[0] ? st->end_why : "see the table");
    }
    if (st->kind == CPK_BOOST) {
        cpk_boost_row *r = calloc(CT_MAX_CORES, sizeof *r);
        n = r ? cpk_boost_rows(st->pts, st->npts, r, CT_MAX_CORES) : 0;
        if (!n && !found && !st->stopped && !notposs) ADD(notposs, "no step has a row");
        for (i = 0; i < n; i++) {
            if (r[i].wrong && !found) ADD(found, "a wrong result in a step");
            if (r[i].mce > 0 && !found) ADD(found, "machine-check errors in a step");
            if (!st->stopped && r[i].mce < 0 && !r[i].did_not_run) { ADD(notposs, "machine checks were not watched in a step"); break; }
            if (!r[i].did_not_run && !(r[i].avg_mhz > 0) && !notposs) ADD(notposs, "no core clock could be read in a step (no PM table clock and no cpufreq clock), so the table has no result for it");
        }
        free(r);
    } else if (st->kind == CPK_STRETCH) {
        cpk_stretch_row *r = calloc(CT_MAX_CORES, sizeof *r);
        int unmeasured = 0;
        n = r ? cpk_stretch_rows(st->pts, st->npts, r, CT_MAX_CORES) : 0;
        if (adjust && n > 0) adjust(r, n);
        for (i = 0; i < n; i++) {
            if (r[i].wrong && !found) ADD(found, "a wrong result in a step");
            if (r[i].mce > 0 && !found) ADD(found, "machine-check errors in a step");
            if (r[i].verdict == CPK_STRETCH_SEEN || r[i].verdict == CPK_MAYBE_STRETCH) ADD(found, "Core %d: %s stretching", r[i].core, r[i].verdict == CPK_STRETCH_SEEN ? "clock" : "possible clock");
            if (r[i].verdict == CPK_NOT_MEASURED && !r[i].did_not_run && !r[i].stopped_early) unmeasured = 1;
            if (!st->stopped && r[i].mce < 0 && !r[i].did_not_run && !notposs) ADD(notposs, "machine checks were not watched in a step");
        }
        if (unmeasured) ADD(notposs, "clock stretching could not be measured: this CPU's PM table has no confirmed requested clock, so \"no stretching\" cannot be said");
        free(r);
    } else if (st->kind == CPK_VF) {
        cpk_vf_core *vf = calloc(CT_MAX_CORES, sizeof *vf);
        n = vf ? cpk_vf(st->pts, st->npts, vf, CT_MAX_CORES) : -1;
        if (n < 0) ADD(notposs, "no per-core voltage could be read");
        for (i = 0; i < n; i++) {
            if (vf[i].wrong && !found) ADD(found, "a wrong result in a step");
            if (vf[i].mce > 0 && !found) ADD(found, "machine-check errors in a step");
            if ((vf[i].incomplete || vf[i].mce_unwatched) && !notposs) ADD(notposs, "the picture is not complete (a step did not run, or machine checks were not watched)");
            if (vf[i].basis_open && !notposs) ADD(notposs, "the PM clock's basis is not confirmed for this PM table (and the eCLK is not 100 MHz), so this is a set of observed points, not a firm curve");
        }
        free(vf);
    } else if (st->kind == CPK_EFF) {
        if (st->eff_rc == 0) {
            if (st->eff.mce > 0 && !found) ADD(found, "machine-check errors during the run");
            if (st->eff.mce < 0) ADD(notposs, "machine checks were not watched during the run");
            if (st->eff.basis_open) ADD(notposs, "the clock shown is on a basis not confirmed for this PM table (and the eCLK is not 100 MHz)");
        } else if (!st->stopped && !st->wrong) ADD(notposs, "no score: %s", st->eff.why[0] ? st->eff.why : cpk_eff_why(st->eff_rc));
    }
    if (st->warn[0] && warn_unwatched(st->warn) && !notposs && !st->stopped) ADD(notposs, "%s", st->warn);
#undef ADD
    if (found) return 1;
    if (st->stopped) return 130;
    if (notposs) return 3;
    return 0;
}
