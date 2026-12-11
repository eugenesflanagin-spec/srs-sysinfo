/* cpu_mon.c - one CPU monitor sample and the [cpu-monitor] page (SRS 4.0 "see everything", chain C, task 4). See cpu_mon.h.
 *
 * Reads as the user, never writes: sysfs (cpufreq, CPPC rank, k10temp Tctl) and the ryzen_smu PM table through cpu_pm.c.
 * Every PM field goes through cpm_get(), never cpm_vals.v[] / have[]: a provisional row (C1-1) is "not read" until the
 * owner's check on a real CPU, and a field that is not CPM_OK is never shown as a number. No MSR is read here.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_mon.h"

#include "cpu_clock.h"
#include "cpu_hwread.h"   /* 4.0 task 9: the PM table through SRS's GPU service when this user cannot read it */
#include "cpu_smu.h"
#include "sec.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#include <unistd.h>

#define S_UNCHECKED "(not checked on a real CPU yet)"
#define S_NOT_READ "not read (waits for a check on a real CPU)"
#define S_UNMAPPED "not mapped"
#define S_RANGE "out of range"

/* the PM per-core clocks' basis (Task 1 item 5), decided at C-1 (2026-12-06, owner BIOS eCLK 102 confirmed 2026-12-07): 317 against
   scaling_cur_freq on 72 busy samples = 0.9807 (0.977-0.985) = 1 / 1.0197, so the REQUESTED clock (317+i) is worked out at 100 MHz and is
   multiplied by cpu_clock_ratio(). (Release fix 2026-12-10, C11) the EFFECTIVE clock (325+i) is measured and already real MHz (C-1 row c;
   raw 325 = 5.158 GHz against scaling_cur_freq 5.151 at eCLK 102): it is never multiplied. The basis is per field (cpmc_per_100) */
#define PM_CLOCK_100_BASED 1
int cpmc_per_100(int cpmc) { return cpmc == CPMC_CLK_REQ; }

static int rd(const char *root, const char *rel, char *b, size_t n)   /* first line, trimmed; 1 = read */
{
    char p[600];
    ssize_t got;
    int fd;
    snprintf(p, sizeof p, "%s%s", root, rel);
    fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    got = read(fd, b, n - 1);
    close(fd);
    if (got <= 0) return 0;
    b[got] = 0;
    b[strcspn(b, "\r\n")] = 0;
    while (*b == ' ' && b[1]) memmove(b, b + 1, strlen(b));
    return b[0] != 0;
}

static double k10temp_tctl(const char *root)
{
    char d[300], p[400], v[64];
    DIR *dir;
    struct dirent *e;
    double tctl = -1;
    snprintf(d, sizeof d, "%s/sys/class/hwmon", root);
    if (!(dir = opendir(d))) return -1;
    while ((e = readdir(dir)) && tctl < 0) {
        int t;
        if (strncmp(e->d_name, "hwmon", 5)) continue;
        snprintf(p, sizeof p, "/sys/class/hwmon/%s/name", e->d_name);
        if (!rd(root, p, v, sizeof v) || strcmp(v, "k10temp")) continue;
        for (t = 1; t <= 16; t++) {
            snprintf(p, sizeof p, "/sys/class/hwmon/%s/temp%d_label", e->d_name, t);
            if (!rd(root, p, v, sizeof v) || strcmp(v, "Tctl")) continue;
            snprintf(p, sizeof p, "/sys/class/hwmon/%s/temp%d_input", e->d_name, t);
            if (rd(root, p, v, sizeof v)) tctl = atof(v) / 1000.0;
            break;
        }
    }
    closedir(dir);
    return tctl;
}

/* a pm_table this user cannot open: SRS's GPU service reads it (task 9: cpu_hwread_client.c chr_pm_read, srs-burnerd's
   cpu_pm_read, at most one fresh read per user a second). 0 = s->pm decoded from the service's table; -1 = why says why */
static int pm_ask_service(cpm_sample *s, float *t, int max, char *why, size_t wn)
{
    chr_status st;
    unsigned ver = 0;
    int n = 0;
    if (chr_pm_read(&ver, t, max, &n, &st) != 0) { snprintf(why, wn, "%s", st.why); return -1; }
    if (cpm_gate(ver, s->ncore, why, wn) != 0 || cpm_decode(ver, t, n, s->ncore, &s->pm, why, wn) != 0) return -1;
    cpm_decode_fabric(ver, 20, t, n, &s->pm, why, wn);   /* 0x5401xx: no codename needed; a bad clock is marked, the rest stays */
    s->pm_age_s = st.age_ms > 0 ? st.age_ms / 1000.0 : 0;
    return 0;
}

static void read_pm(const char *pmdir, cpm_sample *s)
{
    char why[200] = "", rw[200];
    const char *dir = pmdir;
    float t[1024];
    unsigned ver;
    int cn, n, eacces = 0;
    memset(&s->pm, 0, sizeof s->pm);
    s->pm_ok = 0; s->pm_via_service = 0; s->pm_why[0] = 0; s->pm_age_s = -1;
    if (!dir) dir = cpm_report_dir(why, sizeof why);   /* SRS_RSMU_DIR; the real driver never in a test */
    if (!dir) { snprintf(s->pm_why, sizeof s->pm_why, "%s", why); return; }
    if (cpm_read_header(dir, &ver, &cn, why, sizeof why) != 0 || cpm_gate(ver, s->ncore, why, sizeof why) != 0) {   /* before pm_table is opened */
        snprintf(s->pm_why, sizeof s->pm_why, "%s", why);
        return;
    }
    if (cpm_read_table_aged(dir, t, 1024, &n, &eacces, why, sizeof why, &s->pm_age_s) != 0) {   /* PLATYPUS: at most once a second */
        s->pm_age_s = -1;
        if (eacces) {
            if (!pm_ask_service(s, t, 1024, rw, sizeof rw)) {
                s->pm_ok = s->pm_via_service = 1;
                snprintf(s->pm_why, sizeof s->pm_why, "read through SRS's GPU service");
                return;
            }
            memset(&s->pm, 0, sizeof s->pm);
            s->pm_age_s = -1;
            snprintf(s->pm_why, sizeof s->pm_why, "pm_table not readable as this user; %s", rw);
        } else snprintf(s->pm_why, sizeof s->pm_why, "%s", why);
        return;
    }
    if (cpm_decode(ver, t, n, s->ncore, &s->pm, why, sizeof why) != 0) { snprintf(s->pm_why, sizeof s->pm_why, "%s", why); return; }
    cpm_decode_fabric(ver, cn, t, n, &s->pm, why, sizeof why);   /* FCLK / UCLK / MCLK of the same table; a bad one is marked out of range, the rest stays */
    s->pm_ok = 1;
    snprintf(s->pm_why, sizeof s->pm_why, "read as this user");
}

int cpm_sample_read(const char *pmdir, const char *sysroot, cpm_sample *s) { return cpm_sample_read_opts(pmdir, sysroot, s, 0); }

int cpm_sample_read_opts(const char *pmdir, const char *sysroot, cpm_sample *s, int flags)
{
    ct_core cores[CT_MAX_CORES];
    struct timespec ts;
    char b[64], p[400];
    int i, n, got = 0;
    static const int lim_f[4] = { CPMF_PPT, CPMF_TDC, CPMF_EDC, CPMF_THM_LIMIT };
    static const int lim_l[4] = { CPMF_PPT_LIMIT, CPMF_TDC_LIMIT, CPMF_EDC_LIMIT, CPMF_THM_LIMIT };
    const char *root = sysroot ? sysroot : "";
    memset(s, 0, sizeof *s);
    clock_gettime(CLOCK_MONOTONIC, &ts);
    s->t_s = (double)ts.tv_sec + ts.tv_nsec / 1e9;
    for (i = 0; i < 4; i++) { s->use[i] = -1; s->limit_value[i] = s->limit_limit[i] = -1; }
    s->pm_age_s = -1;
    s->base_mhz = cpu_clock_base_mhz(NULL, NULL);
    s->ratio = cpu_clock_ratio();
    s->pm_clk_100 = PM_CLOCK_100_BASED;
    s->tctl = k10temp_tctl(root);
    n = ct_cores_at(root, cores, CT_MAX_CORES);
    s->ncore = n > 0 ? n : 0;
    for (i = 0; i < s->ncore; i++) {
        int c0 = cores[i].cpu[0];
        s->core[i] = cores[i].index; s->cpu0[i] = c0;
        s->cur_mhz[i] = -1; s->rank[i] = -1;
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", c0);
        if (rd(root, p, b, sizeof b) && atol(b) > 0) { s->cur_mhz[i] = (int)(atol(b) / 1000); got = 1; }   /* already real: never scaled */
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/amd_pstate_prefcore_ranking", c0);
        if (rd(root, p, b, sizeof b)) s->rank[i] = atoi(b);
        else {
            snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/amd_pstate_highest_perf", c0);
            if (rd(root, p, b, sizeof b)) s->rank[i] = atoi(b);
        }
        if (s->rank[i] > 0) got = 1;
    }
    if (s->ncore) {
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/energy_performance_preference", s->cpu0[0]);
        rd(root, p, s->epp, sizeof s->epp);
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_driver", s->cpu0[0]);
        rd(root, p, s->driver, sizeof s->driver);
    }
    if (flags & CPM_SAMPLE_NO_PM) snprintf(s->pm_why, sizeof s->pm_why, "not read for this sample");   /* no PM table read at all */
    else read_pm(pmdir, s);
    if (s->pm_ok) got = 1;
    /* the limiter rule (R-j): use = value / limit x 100, every PM value and limit through cpm_get; THM's value is Tctl */
    for (i = 0; i < 4; i++) {
        double v = -1, l = -1;
        int ok = s->pm_ok;
        if (ok) ok = cpm_get(&s->pm, lim_l[i], &l) == CPM_OK;
        if (ok && i == CPM_USE_THM) { if (s->tctl >= 0) v = s->tctl; else ok = 0; }
        else if (ok) ok = cpm_get(&s->pm, lim_f[i], &v) == CPM_OK;
        if (ok && l > 0) { s->use[i] = v / l * 100.0; s->limit_value[i] = v; s->limit_limit[i] = l; }
    }
    s->limiter = cpm_limiter(s->use);
    return got ? 0 : -1;
}

int cpm_limiter(const double use[4])
{
    int i, best = -1;
    for (i = 0; i < 4; i++) {
        if (use[i] < 0) continue;
        if (best < 0 || use[i] > use[best]) best = i;   /* a tie keeps the first */
    }
    if (best < 0) return CPM_LIM_UNKNOWN;
    return use[best] >= CPM_LIMIT_PCT ? CPM_LIM_PPT + best : CPM_LIM_NONE;
}

const char *cpm_limiter_word(int lim)
{
    switch (lim) {
    case CPM_LIM_PPT: return "PPT";
    case CPM_LIM_TDC: return "TDC";
    case CPM_LIM_EDC: return "EDC";
    case CPM_LIM_THM: return "THM";
    default: return "";
    }
}

double cpm_core_mhz(const cpm_sample *s, int cpmc, int k)
{
    if ((cpmc != CPMC_CLK_EFF && cpmc != CPMC_CLK_REQ) || k < 0 || k >= CPM_MAXC || !s->pm_ok || s->pm.chave[cpmc][k] != CPM_OK) return -1;
    if (s->pm.c[cpmc][k] < 0.05) return -1;   /* 0 = the core slept the whole interval */
    return s->pm.c[cpmc][k] * 1000.0 * (cpmc_per_100(cpmc) && s->pm_clk_100 && s->ratio > 0 ? s->ratio : 1.0);
}

/* ---------------------------------------------------------------- the page */

static void num(char *b, size_t n, double v, const char *unit)
{
    if (!strcmp(unit, "V")) snprintf(b, n, "%.3f V", v);
    else if (!strcmp(unit, "C")) snprintf(b, n, "%.1f°C", v);
    else snprintf(b, n, "%.1f %s", v, unit);
}

/* a PM field as the page says it: a number only for CPM_OK */
static void field_text(const cpm_sample *s, const cpm_field *f, char *b, size_t n)
{
    double v;
    switch (cpm_get(&s->pm, f->id, &v)) {
    case CPM_OK: num(b, n, v, f->unit); if (!f->checked) { size_t l = strlen(b); snprintf(b + l, n - l, " %s", S_UNCHECKED); } break;
    case CPM_OUT_OF_RANGE: snprintf(b, n, "%s", S_RANGE); break;
    case CPM_NOT_READ: snprintf(b, n, "%s", S_NOT_READ); break;
    default: snprintf(b, n, "%s", S_UNMAPPED); break;
    }
}

static const char *const lim_label[4] = { "Package power (PPT)", "Current (TDC)", "Peak current (EDC)", "Temperature (k10temp Tctl, THM limit)" };
static const char *const lim_unit[4] = { "W", "A", "A", "°C" };

static void limit_line(srs_out *o, const cpm_sample *s, int i)
{
    static const int lf[4] = { CPMF_PPT, CPMF_TDC, CPMF_EDC, -1 }, ll[4] = { CPMF_PPT_LIMIT, CPMF_TDC_LIMIT, CPMF_EDC_LIMIT, CPMF_THM_LIMIT };
    double v;
    int st_l, st_v = CPM_OK, unchecked = 0, k;
    char b[160];
    if (!s->pm_ok) { so_kv(o, lim_label[i], C_GRAY, "not known (the PM table is not read)"); return; }
    st_l = cpm_get(&s->pm, ll[i], &v);
    if (lf[i] >= 0) st_v = cpm_get(&s->pm, lf[i], &v);
    else if (s->tctl < 0) st_v = CPM_NOT_MAPPED;
    for (k = 0; k < 2; k++) {
        int id = k ? lf[i] : ll[i];
        const cpm_field *f = NULL;
        int j, nf;
        const cpm_field *all = cpm_fields(s->pm.version, &nf);
        for (j = 0; id >= 0 && all && j < nf; j++) if (all[j].id == id) f = &all[j];
        if (f && !f->checked) unchecked = 1;
    }
    if (st_l == CPM_NOT_READ || st_v == CPM_NOT_READ) snprintf(b, sizeof b, "%s", S_NOT_READ);
    else if (st_l == CPM_OUT_OF_RANGE || st_v == CPM_OUT_OF_RANGE) snprintf(b, sizeof b, "%s", S_RANGE);
    else if (st_l != CPM_OK || st_v != CPM_OK) snprintf(b, sizeof b, "%s", S_UNMAPPED);
    else if (s->use[i] < 0) snprintf(b, sizeof b, "not known");
    else {
        snprintf(b, sizeof b, "%.1f of %.0f %s (%.0f %%)", s->limit_value[i], s->limit_limit[i], lim_unit[i], s->use[i]);
        if (unchecked) { size_t l = strlen(b); snprintf(b + l, sizeof b - l, " %s", S_UNCHECKED); }
    }
    so_kv(o, lim_label[i], C_BLACK, b);
}

/* the rows behind the four limits: 1 = every one is checked on a real CPU (the map's flag) */
static int limit_rows_checked(const cpm_sample *s)
{
    static const int ids[7] = { CPMF_PPT_LIMIT, CPMF_PPT, CPMF_TDC_LIMIT, CPMF_TDC, CPMF_EDC_LIMIT, CPMF_EDC, CPMF_THM_LIMIT };
    int i, k, nf;
    const cpm_field *f = s->pm_ok ? cpm_fields(s->pm.version, &nf) : NULL;
    if (!f) return 0;
    for (k = 0; k < 7; k++) {
        int found = 0;
        for (i = 0; i < nf; i++) if (f[i].id == ids[k]) { found = 1; if (!f[i].checked) return 0; }
        if (!found) return 0;
    }
    return 1;
}

int cpm_held_back_with(const cpm_sample *s, int assume_checked, char *b, size_t n)
{
    static const char *const nm[4] = { "PPT", "TDC", "EDC", "THM" };
    int i, known = 0;
    for (i = 0; i < 4; i++) known += s->use[i] >= 0;
    if (s->limiter == CPM_LIM_UNKNOWN) { snprintf(b, n, "not known (the limits are not read)"); return CPM_HELD_UNKNOWN; }
    if (s->limiter != CPM_LIM_NONE) {
        int u = s->limiter - CPM_LIM_PPT;
        snprintf(b, n, "%s (%.0f of %.0f %s)", cpm_limiter_word(s->limiter), s->limit_value[u], s->limit_limit[u], lim_unit[u]);
        return CPM_HELD_NAMED;
    }
    if (known == 4 && (assume_checked || limit_rows_checked(s))) {
        snprintf(b, n, "Not held by a power, current or temperature limit (the boost curve, Fmax or the load decides)");
        return CPM_HELD_CLEAN;
    }
    snprintf(b, n, "Not held back by the limits that were read (%d of 4 read", known);
    if (known < 4) {
        size_t l = strlen(b);
        int first = 1;
        snprintf(b + l, n - l, "; ");
        for (i = 0; i < 4; i++) if (s->use[i] < 0) { l = strlen(b); snprintf(b + l, n - l, "%s%s", first ? "" : ", ", nm[i]); first = 0; }
        l = strlen(b);
        snprintf(b + l, n - l, " not read");
    }
    if (!assume_checked && !limit_rows_checked(s)) { size_t l = strlen(b); snprintf(b + l, n - l, "; not all checked on a real CPU yet"); }
    { size_t l = strlen(b); snprintf(b + l, n - l, ")"); }
    return CPM_HELD_PARTIAL;
}

int cpm_held_back(const cpm_sample *s, char *b, size_t n) { return cpm_held_back_with(s, 0, b, n); }

const char *cpm_limiter_state(const cpm_sample *s, char *b, size_t n)
{
    static const char *const un[4] = { "ppt", "tdc", "edc", "thm" };
    int i, known = 0;
    for (i = 0; i < 4; i++) known += s->use[i] >= 0;
    if (s->limiter == CPM_LIM_UNKNOWN) snprintf(b, n, "unknown");
    else if (s->limiter != CPM_LIM_NONE) snprintf(b, n, "%s", un[s->limiter - CPM_LIM_PPT]);
    else if (known < 4) snprintf(b, n, "partial (%d of 4 read)", known);
    else snprintf(b, n, "none");
    return b;
}

static void cell_state(const cpm_sample *s, int cpmc, int k, char *b, size_t n)
{
    const cpm_cfield *cf = NULL;
    int j, ncf;
    const cpm_cfield *all = s->pm_ok ? cpm_cfields(s->pm.version, &ncf) : NULL;
    double v;
    for (j = 0; all && j < ncf; j++) if (all[j].id == cpmc) cf = &all[j];
    if (!s->pm_ok || !cf) { snprintf(b, n, "-"); return; }
    switch (s->pm.chave[cpmc][k]) {
    case CPM_OK:
        v = s->pm.c[cpmc][k];
        if (cpmc == CPMC_CLK_EFF || cpmc == CPMC_CLK_REQ) {
            double m = cpm_core_mhz(s, cpmc, k);
            if (m < 0) snprintf(b, n, "resting (0)"); else snprintf(b, n, "%.0f MHz", m);
        } else if (cpmc == CPMC_VOLT) snprintf(b, n, "%.3f V", v);
        else snprintf(b, n, "%.1f°C", v);
        if (!cf->checked) { size_t l = strlen(b); snprintf(b + l, n - l, " %s", S_UNCHECKED); }
        break;
    case CPM_OUT_OF_RANGE: snprintf(b, n, "%s", S_RANGE); break;
    case CPM_NOT_READ: snprintf(b, n, "%s", S_NOT_READ); break;
    default: snprintf(b, n, "%s", S_UNMAPPED); break;
    }
}

int cpm_percore_shown(const cpm_sample *s, int pcol)
{
    int k, n;
    /* per-core power and C0: no PM table SRS knows has a checked place for them, so no core ever has a value */
    if (pcol != CPM_PCOL_REQ || !s || !s->pm_ok) return 0;
    n = s->ncore < CPM_MAXC ? s->ncore : CPM_MAXC;
    for (k = 0; k < n; k++) if (s->pm.chave[CPMC_CLK_REQ][k] == CPM_OK) return 1;
    return 0;
}

void cpm_percore_hidden(const cpm_sample *s, char *b, size_t n)
{
    int req = cpm_percore_shown(s, CPM_PCOL_REQ), pw = cpm_percore_shown(s, CPM_PCOL_POWER), c0 = cpm_percore_shown(s, CPM_PCOL_C0);
    b[0] = 0;
    if (!pw || !c0)   /* (today always both) no PM table SRS knows has a checked place for them */
        snprintf(b, n, "%s not shown: no core has a value for %s (no PM table SRS knows has a checked place for %s yet).",
                 !pw && !c0 ? "Per-core power and C0 are" : !pw ? "Per-core power is" : "C0 is", !pw && !c0 ? "them" : "it", !pw && !c0 ? "them" : "it");
    if (!req) {
        size_t l = strlen(b);
        snprintf(b + l, n - l, "%sThe requested clock is not shown: no core has a value for it in this reading%s.", l ? " " : "",
                 s && s->pm_ok ? "" : " (the PM table was not read)");
    }
}

void cpm_render_monitor(struct srs_out *o, const cpm_sample *s, const struct cs_read_s *co)
{
    /* the per-core table's columns and their widths (pixels; text = 1 column a 7 px): Power, C0 and Requested only when a core has
       a value for them (n2), CO only with a CO read; the tab stops follow the columns that are shown */
    static const int width[10] = { 130, 100, 130, 90, 110, 80, 60, 100, 80, 0 };
    int i, nf, withco = co && co->state == COS_OK, col[10], ncol = 0, tabs[10], x = 0, req = cpm_percore_shown(s, CPM_PCOL_REQ);
    char b[256];
    const cpm_field *f;
    so_siv_header(o, "CPU Monitor");
    so_par(o);
    so_b(o, C_VALUE, "What holds the CPU back");
    so_par(o);
    for (i = 0; i < 4; i++) limit_line(o, s, i);
    {
        int kind = cpm_held_back(s, b, sizeof b);
        so_kv(o, "Held back by", kind == CPM_HELD_CLEAN ? C_GREEN : kind == CPM_HELD_NAMED ? C_ORANGE : C_GRAY, b);
    }
    so_par(o);
    so_b(o, C_VALUE, "Clocks and policy");
    so_par(o);
    if (s->base_mhz > 0) so_kvf(o, "Base clock (eCLK)", C_BLACK, "%.1f MHz (x %.3f of 100 MHz)", s->base_mhz, s->ratio);
    else so_kv(o, "Base clock (eCLK)", C_GRAY, "not measured (needs an invariant TSC and ACPI CPPC nominal_freq)");
    so_kv(o, "Frequency driver", C_ORANGE, s->driver[0] ? s->driver : "-");
    so_kv(o, "Energy performance preference", C_TEAL, s->epp[0] ? s->epp : "-");
    so_par(o);
    so_b(o, C_VALUE, "Per core");
    so_par(o);
    for (i = 0; i < 10; i++) {
        if (i == 5 && !cpm_percore_shown(s, CPM_PCOL_POWER)) continue;
        if (i == 6 && !cpm_percore_shown(s, CPM_PCOL_C0)) continue;
        if (i == 7 && !req) continue;
        if (i == 9 && !withco) continue;
        col[ncol++] = i;
    }
    for (i = 0; i + 1 < ncol; i++) { x += width[col[i]]; tabs[i] = x; }
    so_tabs(o, tabs, ncol - 1);
    {
        static const char *const h[10] = { "Core", "Clock now (cpufreq)", "Effective (SMU)", "Voltage", "Temperature", "Power", "C0", "Requested", "Rank", "CO" };
        const char *cells[10];
        int cl[10];
        for (i = 0; i < ncol; i++) { cells[i] = h[col[i]]; cl[i] = C_LABEL; }
        so_row(o, ncol, cells, cl);
    }
    for (i = 0; i < s->ncore; i++) {
        static const int color[10] = { C_LABEL, C_BLACK, C_BLACK, C_BLACK, C_BLACK, C_GRAY, C_GRAY, C_BLACK, C_ORANGE, C_BLACK };
        char c[10][110];
        const char *cells[10];
        int j, coval, cl[10];
        snprintf(c[0], sizeof c[0], "Core %d (CPU %d)", s->core[i], s->cpu0[i]);
        if (s->cur_mhz[i] >= 0) snprintf(c[1], sizeof c[1], "%d MHz", s->cur_mhz[i]); else snprintf(c[1], sizeof c[1], "-");
        cell_state(s, CPMC_CLK_EFF, i, c[2], sizeof c[2]);
        cell_state(s, CPMC_VOLT, i, c[3], sizeof c[3]);
        cell_state(s, CPMC_TEMP, i, c[4], sizeof c[4]);
        snprintf(c[5], sizeof c[5], "%s", S_UNMAPPED);   /* per-core power and C0 have no checked place in the table (never shown today) */
        snprintf(c[6], sizeof c[6], "%s", S_UNMAPPED);
        cell_state(s, CPMC_CLK_REQ, i, c[7], sizeof c[7]);   /* clk_req = 317+i (C-1), as the CPU Tuning window's Per core table shows it */
        if (s->rank[i] >= 0) snprintf(c[8], sizeof c[8], "%d", s->rank[i]); else snprintf(c[8], sizeof c[8], "-");
        if (withco && cs_co_of(co, s->core[i], &coval)) snprintf(c[9], sizeof c[9], "%d", coval); else snprintf(c[9], sizeof c[9], "-");
        for (j = 0; j < ncol; j++) { cells[j] = c[col[j]]; cl[j] = color[col[j]]; }
        so_row(o, ncol, cells, cl);
    }
    cpm_percore_hidden(s, b, sizeof b);
    if (b[0]) so_note(o, b);
    so_par(o);
    so_b(o, C_VALUE, "From the SMU PM table");
    so_par(o);
    if (!s->pm_ok) so_kv(o, "SMU PM table", C_GRAY, s->pm_why);
    else {
        so_kv(o, "SMU PM table", C_GRAY, s->pm_via_service ? "read through the SRS service" : "read as this user");
        f = cpm_fields(s->pm.version, &nf);
        for (i = 0; f && i < nf; i++) { field_text(s, &f[i], b, sizeof b); so_kv(o, f[i].label, C_BLACK, b); }
        so_kv(o, "SoC power / current", C_GRAY, S_UNMAPPED);
        so_kv(o, "Memory voltage (VDDIO_MEM)", C_GRAY, S_UNMAPPED);
    }
    so_par(o);
    so_note(o, "The Held back by line names the limit whose use is at 95 % or more: use = value / limit x 100. The temperature "
               "line compares k10temp's Tctl (the kernel's k10temp driver) with the THM limit. The PM table's \"THM (the SMU's own "
               "reading)\" is a second Tctl reading, from the SMU itself and read at a different moment (and about 1.5 °C lower even "
               "at the same moment), so the two temperatures can differ. A field marked \"not checked on a real CPU yet\" has not "
               "been compared with real hardware; \"not read\" means SRS will not show it until it has been.");
    /* (n3) only the clocks that are shown are explained: the effective clock with a PM table, the requested clock with its column */
    snprintf(b, sizeof b, "Clocks: cpufreq's current clock is measured (APERF/MPERF x the TSC rate) and already includes the base clock%s",
             s->pm_ok ? "; the SMU's effective clock is measured too and is already real MHz." : ".");
    so_note(o, b);
    if (req) so_note(o, "The SMU's requested clock is worked out at a 100 MHz base clock (checked on a Ryzen 7 7800X3D), so it is multiplied by the measured base clock (eCLK).");
}

/* ---------------------------------------------------------------- JSON */

typedef struct { char *p; size_t n, cap; } jb;
static void jadd(jb *j, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void jadd(jb *j, const char *fmt, ...)
{
    char t[600];
    va_list ap;
    size_t l;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    l = strlen(t);
    if (!j->p) return;
    if (j->n + l + 1 > j->cap) {
        char *q = realloc(j->p, j->cap * 2 + l + 1);
        if (!q) { free(j->p); j->p = NULL; return; }
        j->p = q; j->cap = j->cap * 2 + l + 1;
    }
    memcpy(j->p + j->n, t, l + 1);
    j->n += l;
}
/* a number in JSON: '.' in every locale, null for -1 / not finite */
static void jnum(jb *j, double v, int d)
{
    char t[64], *c;
    if (!isfinite(v) || v < 0) { jadd(j, "null"); return; }
    snprintf(t, sizeof t, "%.*f", d, v);
    for (c = t; *c; c++) if (*c == ',') *c = '.';
    jadd(j, "%s", t);
}
static void jstr(jb *j, const char *s)
{
    jadd(j, "\"");
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') jadd(j, "\\%c", *s);
        else if ((unsigned char)*s >= 0x20) jadd(j, "%c", *s);
    }
    jadd(j, "\"");
}

char *cpm_sample_json(const cpm_sample *s, const struct cs_read_s *co)
{
    jb j = { malloc(1024), 0, 1024 };
    int i, nf;
    const cpm_field *f;
    static const char *const st[] = { "not_mapped", "ok", "out_of_range", "not_read" };
    static const char *const un[4] = { "ppt", "tdc", "edc", "thm" };
    if (!j.p) return NULL;
    j.p[0] = 0;
    jadd(&j, "{\"t_s\":%.3f,\"pm_ok\":%d,\"pm_via_service\":%d,\"pm_why\":", s->t_s, s->pm_ok, s->pm_via_service);
    jstr(&j, s->pm_why);
    jadd(&j, ",\"pm_age_s\":"); jnum(&j, s->pm_age_s, 3);   /* 0 = read for this sample; > 0 = the limiter's cached table; null = none */
    jadd(&j, ",\"base_mhz\":"); jnum(&j, s->base_mhz, 2);
    jadd(&j, ",\"ratio\":"); jnum(&j, s->ratio, 4);
    jadd(&j, ",\"driver\":"); jstr(&j, s->driver);
    jadd(&j, ",\"epp\":"); jstr(&j, s->epp);
    jadd(&j, ",\"tctl\":"); jnum(&j, s->tctl, 1);
    { char lw[64]; jadd(&j, ",\"limiter\":"); jstr(&j, cpm_limiter_state(s, lw, sizeof lw)); }
    jadd(&j, ",\"use\":{");
    for (i = 0; i < 4; i++) { jadd(&j, "%s\"%s\":", i ? "," : "", un[i]); jnum(&j, s->use[i], 1); }
    jadd(&j, "},\"cores\":[");
    for (i = 0; i < s->ncore; i++) {
        int coval;
        jadd(&j, "%s{\"core\":%d,\"cpu\":%d,\"mhz\":", i ? "," : "", s->core[i], s->cpu0[i]);
        jnum(&j, cpm_core_mhz(s, CPMC_CLK_EFF, i), 0);
        jadd(&j, ",\"cur_mhz\":"); jnum(&j, s->cur_mhz[i], 0);
        jadd(&j, ",\"volt\":"); jnum(&j, s->pm_ok && s->pm.chave[CPMC_VOLT][i] == CPM_OK ? s->pm.c[CPMC_VOLT][i] : -1, 3);
        jadd(&j, ",\"temp\":"); jnum(&j, s->pm_ok && s->pm.chave[CPMC_TEMP][i] == CPM_OK ? s->pm.c[CPMC_TEMP][i] : -1, 1);
        jadd(&j, ",\"rank\":"); jnum(&j, s->rank[i], 0);
        jadd(&j, ",\"co\":");
        if (co && co->state == COS_OK && cs_co_of(co, s->core[i], &coval)) jadd(&j, "%d", coval); else jadd(&j, "null");
        jadd(&j, "}");
    }
    jadd(&j, "],\"fields\":[");
    f = s->pm_ok ? cpm_fields(s->pm.version, &nf) : NULL;
    for (i = 0; f && i < nf; i++) {
        double v = 0;
        int state = cpm_get(&s->pm, f[i].id, &v);
        jadd(&j, "%s{\"key\":", i ? "," : "");
        jstr(&j, f[i].key);
        jadd(&j, ",\"label\":"); jstr(&j, f[i].label);
        jadd(&j, ",\"unit\":"); jstr(&j, f[i].unit);
        jadd(&j, ",\"state\":\"%s\",\"checked\":%d,\"value\":", st[state], f[i].checked);
        if (state == CPM_OK && v >= 0) jnum(&j, v, 4); else if (state == CPM_OK) jadd(&j, "%.4f", v); else jadd(&j, "null");
        jadd(&j, "}");
    }
    jadd(&j, "]}");
    return j.p;
}
