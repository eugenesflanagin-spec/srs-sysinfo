/* cpu_pstate.c - reads the kernel's amd_pstate / cpufreq files, the expect rule and the match rule (see cpu_pstate.h).
 * Linked into the client AND srs-burnerd. It writes nothing: the writers are in cpu_pstate_w.c (srs-burnerd only).
 * The rules follow the Linux kernel source (v7.4-rc5: drivers/cpufreq/cpufreq.c, amd-pstate.c). Facts only, no code copied.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_pstate.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CPU_DIR "/sys/devices/system/cpu/"

static const char *rootp(const char *root) { return root ? root : ""; }

/* one file's text (first line, trimmed); 0 = read, -1 = missing */
static int rd_str(const char *root, const char *fmt, int cpu, char *out, size_t n)
{
    char rel[200], p[600];
    FILE *f;
    size_t l;
    snprintf(rel, sizeof rel, fmt, cpu);
    snprintf(p, sizeof p, "%s" CPU_DIR "%s", rootp(root), rel);
    if (!(f = fopen(p, "r"))) return -1;
    if (!fgets(out, (int)n, f)) { fclose(f); out[0] = 0; return -1; }
    fclose(f);
    l = strlen(out);
    while (l && (out[l - 1] == '\n' || out[l - 1] == '\r' || out[l - 1] == ' ')) out[--l] = 0;
    return 0;
}
static int rd_long(const char *root, const char *fmt, int cpu, long *v)
{
    char b[64], *e;
    long x;
    if (rd_str(root, fmt, cpu, b, sizeof b) || !b[0]) return -1;
    x = strtol(b, &e, 10);
    if (*e) return -1;
    *v = x;
    return 0;
}
static void why_set(cpw_ps_state *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void why_set(cpw_ps_state *s, const char *fmt, ...)
{
    va_list ap;
    if (!s->ok && s->why[0]) return;   /* the first reason stays */
    va_start(ap, fmt);
    vsnprintf(s->why, sizeof s->why, fmt, ap);
    va_end(ap);
    s->ok = 0;
}

int cpw_ps_read(const char *root, cpw_ps_state *s)
{
    ct_core cores[CT_MAX_CORES];
    int n, i, j, first = 1, gov_perf = 0, gov_mixed = 0, epp_found = 0;
    long v;
    char g[24], e[CPW_EPP_MAX];
    if (!s) return -1;
    memset(s, 0, sizeof *s);
    s->ok = 1;
    s->boost = -1;
    n = ct_cores_at(rootp(root), cores, CT_MAX_CORES);
    if (n <= 0) { s->ok = 0; snprintf(s->why, sizeof s->why, "the CPU list could not be read"); return -1; }
    s->n = n;
    if (rd_str(root, "amd_pstate/status", 0, s->mode, sizeof s->mode)) s->mode[0] = 0;
    if (rd_long(root, "cpufreq/boost", 0, &v) == 0 && (v == 0 || v == 1)) s->boost = (int)v;
    if (rd_long(root, "cpu0/acpi_cppc/nominal_freq", 0, &v) == 0 && v > 0) s->nominal_khz = v * 1000;
    for (i = 0; i < n; i++) {
        long mx = 0, mn = 0, tp = 0, fl = 0, pm = 0, sm = 0;
        s->core[i] = cores[i].core_id;
        for (j = 0; j < cores[i].ncpu; j++) {
            int cpu = cores[i].cpu[j];
            long m2 = 0, t2 = 0, n2 = 0, f2 = 0, p2 = 0, s2 = 0;
            if (rd_long(root, "cpufreq/policy%d/scaling_max_freq", cpu, &m2)) { why_set(s, "cpu%d's scaling_max_freq could not be read", cpu); m2 = 0; }
            if (rd_long(root, "cpufreq/policy%d/cpuinfo_max_freq", cpu, &t2)) { why_set(s, "cpu%d's cpuinfo_max_freq could not be read", cpu); t2 = 0; }
            if (rd_long(root, "cpufreq/policy%d/amd_pstate_lowest_nonlinear_freq", cpu, &n2)) n2 = 0;
            if (rd_long(root, "cpufreq/policy%d/cpuinfo_min_freq", cpu, &f2)) f2 = 0;
            if (rd_long(root, "cpufreq/policy%d/amd_pstate_max_freq", cpu, &p2)) p2 = 0;
            if (rd_long(root, "cpufreq/policy%d/scaling_min_freq", cpu, &s2)) s2 = 0;
            if (j == 0) { mx = m2; tp = t2; mn = n2; fl = f2; pm = p2; sm = s2; }
            else if (m2 != mx) why_set(s, "the two threads of core %d have different highest clocks", cores[i].index);
            else if (t2 != tp) why_set(s, "the two threads of core %d have different top clocks", cores[i].index);
            if (rd_str(root, "cpufreq/policy%d/scaling_governor", cpu, g, sizeof g) == 0) {
                if (first) snprintf(s->governor, sizeof s->governor, "%s", g);
                else if (strcmp(g, s->governor)) gov_mixed = 1;
                if (!strcmp(g, "performance")) gov_perf = 1;
            }
            if (rd_long(root, "cpufreq/policy%d/boost", cpu, &v) == 0 && s->boost >= 0 && v != s->boost) s->boost_mixed = 1;
            if (rd_str(root, "cpufreq/policy%d/energy_performance_preference", cpu, e, sizeof e) == 0) {
                epp_found = 1;
                if (first) snprintf(s->epp, sizeof s->epp, "%s", e);
                else if (strcmp(e, s->epp)) s->epp_mixed = 1;
            }
            if (first) {
                if (rd_str(root, "cpufreq/policy%d/scaling_driver", cpu, s->driver, sizeof s->driver)) s->driver[0] = 0;
                if (rd_str(root, "cpufreq/policy%d/energy_performance_available_preferences", cpu, s->epp_avail, sizeof s->epp_avail)) s->epp_avail[0] = 0;
                first = 0;
            }
        }
        s->max_khz[i] = mx; s->min_khz[i] = mn; s->top_khz[i] = tp; s->floor_khz[i] = fl; s->pmax_khz[i] = pm; s->smin_khz[i] = sm;
    }
    if (gov_mixed) snprintf(s->governor, sizeof s->governor, "mixed");
    /* EPP: only in active mode; the performance governor holds it at performance (Part B.2) */
    if (!epp_found) {
        s->epp_locked = 1;
        snprintf(s->epp_why, sizeof s->epp_why, (s->mode[0] || !strncmp(s->driver, "amd-pstate", 10)) ? "EPP is used only in amd_pstate's active mode" : "this PC's CPU driver has no EPP setting");
    } else if (gov_perf) {
        s->epp_locked = 1;
        snprintf(s->epp_why, sizeof s->epp_why, "the 'performance' governor holds EPP at performance");
    }
    if (!strncmp(s->driver, "amd-pstate", 10) && s->mode[0] && strcmp(s->mode, "active"))
        why_set(s, "amd_pstate is in %s mode; SRS changes boost, EPP and the highest clock only in active mode", s->mode);
    else if (strcmp(s->driver, "amd-pstate-epp")) why_set(s, "this PC does not use the amd-pstate-epp driver (it uses %s)", s->driver[0] ? s->driver : "none");
    else if (!s->mode[0]) why_set(s, "amd_pstate's mode could not be read");
    return 0;
}

static long clampl(long v, long lo, long hi) { v = v < lo ? lo : v; return v > hi ? hi : v; }
static long minl(long a, long b) { return a < b ? a : b; }

/* the shown max / min of core i from the requests, under top: the kernel's clamp (research B.3) */
static void apply_requests(cpw_ps_state *x, int i, long top)
{
    long req = x->req_max_khz[i] > 0 ? x->req_max_khz[i] : x->pmax_khz[i] ? x->pmax_khz[i] : top;
    long rmin = x->req_min_khz[i] > 0 ? x->req_min_khz[i] : 0;
    long lo = x->floor_khz[i];
    x->top_khz[i] = top;
    x->max_khz[i] = clampl(minl(req, top), lo, top);
    x->smin_khz[i] = minl(clampl(rmin, lo, top), x->max_khz[i]);
}

void cpw_ps_expect(const cpw_ps_state *before, int what, int on, const char *epp, int core, long khz, cpw_ps_state *expect)
{
    cpw_ps_state x = *before;
    int i;
    /* the requests the kernel keeps: the caller's if it knows them, else what is shown now */
    for (i = 0; i < x.n; i++) {
        if (x.req_max_khz[i] <= 0) x.req_max_khz[i] = x.max_khz[i];
        if (x.req_min_khz[i] <= 0) x.req_min_khz[i] = x.smin_khz[i];
    }
    if (what == CPW_W_BOOST) {
        x.boost = on ? 1 : 0;
        x.boost_mixed = 0;
        for (i = 0; i < x.n; i++) {
            long top = on ? (x.pmax_khz[i] ? x.pmax_khz[i] : x.top_khz[i]) : (x.nominal_khz ? x.nominal_khz : x.top_khz[i]);
            apply_requests(&x, i, top);
        }
    } else if (what == CPW_W_EPP) {
        if (epp) snprintf(x.epp, sizeof x.epp, "%s", epp);
        x.epp_mixed = 0;
    } else if (what == CPW_W_MAX) {
        for (i = 0; i < x.n; i++)
            if (i == core) {   /* "Core N" = the cpu_topo index */
                x.req_max_khz[i] = khz;
                apply_requests(&x, i, x.top_khz[i]);
            }
    }
    *expect = x;
}

int cpw_ps_equal(const cpw_ps_state *a, const cpw_ps_state *b)
{
    int i;
    if (a->ok != b->ok || a->n != b->n || a->boost != b->boost || a->boost_mixed != b->boost_mixed || a->epp_mixed != b->epp_mixed ||
        strcmp(a->epp, b->epp) || strcmp(a->governor, b->governor) || a->nominal_khz != b->nominal_khz) return 0;
    for (i = 0; i < a->n; i++)
        if (a->max_khz[i] != b->max_khz[i] || a->top_khz[i] != b->top_khz[i] || a->min_khz[i] != b->min_khz[i] ||
            a->smin_khz[i] != b->smin_khz[i] || a->floor_khz[i] != b->floor_khz[i] || a->pmax_khz[i] != b->pmax_khz[i]) return 0;
    return 1;
}

int cpw_ps_same(const cpw_ps_state *got, const cpw_ps_state *expect, char *diff, size_t n)
{
    int i;
#define DIFF(...) do { if (diff && n) snprintf(diff, n, __VA_ARGS__); return 0; } while (0)
    if (diff && n) diff[0] = 0;
    if (got->n != expect->n) DIFF("the number of cores is %d, expected %d", got->n, expect->n);
    if (got->boost != expect->boost) DIFF("boost reads %d, expected %d", got->boost, expect->boost);
    if (got->boost_mixed) DIFF("the policies' own boost files differ from the global boost switch");
    if (got->epp_mixed) DIFF("two policies show different EPP words");
    if (expect->epp[0] && strcmp(got->epp, expect->epp)) DIFF("EPP reads '%s', expected '%s'", got->epp, expect->epp);
    for (i = 0; i < got->n; i++) {
        long d = got->max_khz[i] - expect->max_khz[i];
        if (d < 0) d = -d;
        if (d > CPW_MAX_TOL_KHZ) DIFF("Core %d's highest clock reads %ld kHz, expected %ld kHz", i, got->max_khz[i], expect->max_khz[i]);
        if (got->top_khz[i] != expect->top_khz[i]) DIFF("Core %d's top clock reads %ld kHz, expected %ld kHz", i, got->top_khz[i], expect->top_khz[i]);
        if (got->min_khz[i] != expect->min_khz[i]) DIFF("Core %d's lowest clock reads %ld kHz, expected %ld kHz", i, got->min_khz[i], expect->min_khz[i]);
        /* the shown minimum: the kernel keeps the REQUESTED minimum and shows min(request, max), so after a rise of the maximum it
           may be higher than the caller could know; it is never lower than expected, and never above the maximum */
        if (expect->smin_khz[i] && got->smin_khz[i] &&
            (got->smin_khz[i] < expect->smin_khz[i] || got->smin_khz[i] > got->max_khz[i]))
            DIFF("Core %d's shown minimum clock reads %ld kHz, expected %ld kHz", i, got->smin_khz[i], expect->smin_khz[i]);
    }
#undef DIFF
    return 1;
}

int cpw_ps_epp_word_ok(const char *word)
{
    size_t i, l;
    if (!word) return 0;
    l = strlen(word);
    if (l < 1 || l > CPW_EPP_MAX - 1) return 0;
    for (i = 0; i < l; i++)
        if (!((word[i] >= 'a' && word[i] <= 'z') || word[i] == '_')) return 0;
    return 1;
}

int cpw_ps_max_allowed(const cpw_ps_state *now, int core, long khz, long start_khz, char *why, size_t n)
{
    int i;
    if (why && n) why[0] = 0;
    if (core < 0 || core >= now->n) { if (why && n) snprintf(why, n, "Core %d does not exist", core); return 0; }
    i = core;
    if (start_khz > 0 && khz == start_khz) return 1;
    if (khz < now->min_khz[i]) { if (why && n) snprintf(why, n, "%ld kHz is below this core's lowest clock (%ld kHz)", khz, now->min_khz[i]); return 0; }
    if (khz > now->top_khz[i]) {
        if (why && n) snprintf(why, n, "%ld kHz is above the highest clock in effect now (%ld kHz%s)", khz, now->top_khz[i], now->boost == 0 ? "; boost is off" : "");
        return 0;
    }
    return 1;
}
