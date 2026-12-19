/* cpu_pstate.c - reads the kernel's amd_pstate / cpufreq files, the expect rule and the match rule (see cpu_pstate.h).
 * Linked into the client AND srs-burnerd. It writes nothing: the writers are in cpu_pstate_w.c (srs-burnerd only).
 * The rules follow the Linux kernel source (v7.4-rc5: drivers/cpufreq/cpufreq.c, amd-pstate.c). Facts only, no code copied.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_pstate.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
static void why_set(cpw_ps_state *s, int hard, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
/* hard = the PC cannot be used at all (driver, mode, files); not hard = a core's threads disagree (the write is the repair) */
static void why_set(cpw_ps_state *s, int hard, const char *fmt, ...)
{
    va_list ap;
    if (hard) { if (!s->usable) return; s->usable = 0; }   /* the first hard reason stays; it replaces a soft one */
    else if (!s->ok) return;                               /* the first soft reason stays */
    s->ok = 0;
    va_start(ap, fmt);
    vsnprintf(s->why, sizeof s->why, fmt, ap);
    va_end(ap);
}

static const char *const CONCRETE_EPP[] = { "performance", "balance_performance", "balance_power", "power", NULL };
static int epp_code_of(const char *w)   /* 0..3, or -1 */
{
    int i;
    for (i = 0; CONCRETE_EPP[i]; i++) if (!strcmp(w, CONCRETE_EPP[i])) return i;
    return -1;
}

int cpw_ps_read(const char *root, cpw_ps_state *s)
{
    ct_core cores[CT_MAX_CORES];
    int n, i, j, first = 1, gov_perf = 0, gov_mixed = 0, epp_found = 0, epp_noncon = 0, bad_cpu = -1;
    char bad_word[CPW_EPP_MAX] = "";
    long v;
    char g[24], e[CPW_EPP_MAX], bad[40] = "";
    if (!s) return -1;
    memset(s, 0, sizeof *s);
    s->ok = 1;
    s->usable = 1;
    s->boost = -1;
    n = ct_cores_at(rootp(root), cores, CT_MAX_CORES);
    if (n <= 0) { s->ok = 0; s->usable = 0; snprintf(s->why, sizeof s->why, "the CPU list could not be read"); return -1; }
    s->n = n;
    if (rd_str(root, "amd_pstate/status", 0, s->mode, sizeof s->mode)) s->mode[0] = 0;
    if (rd_long(root, "cpufreq/boost", 0, &v) == 0 && (v == 0 || v == 1)) s->boost = (int)v;
    if (rd_long(root, "cpu0/acpi_cppc/nominal_freq", 0, &v) == 0 && v > 0) s->nominal_khz = v * 1000;
    for (i = 0; i < n; i++) {
        long f[6] = { 0 };   /* max, top, lowest_nonlinear, floor, pmax, smin of the first thread */
        s->core[i] = cores[i].core_id;
        s->ncpu[i] = cores[i].ncpu;
        for (j = 0; j < cores[i].ncpu; j++) {
            int cpu = cores[i].cpu[j], k;
            long x[6] = { 0 };
            s->cpu[i][j] = cpu;
            if (rd_long(root, "cpufreq/policy%d/scaling_max_freq", cpu, &x[0])) { why_set(s, 1, "cpu%d's scaling_max_freq could not be read", cpu); x[0] = 0; }
            if (rd_long(root, "cpufreq/policy%d/cpuinfo_max_freq", cpu, &x[1])) { why_set(s, 1, "cpu%d's cpuinfo_max_freq could not be read", cpu); x[1] = 0; }
            if (rd_long(root, "cpufreq/policy%d/amd_pstate_lowest_nonlinear_freq", cpu, &x[2])) x[2] = 0;
            if (rd_long(root, "cpufreq/policy%d/cpuinfo_min_freq", cpu, &x[3])) x[3] = 0;
            if (rd_long(root, "cpufreq/policy%d/amd_pstate_max_freq", cpu, &x[4])) x[4] = 0;
            if (rd_long(root, "cpufreq/policy%d/scaling_min_freq", cpu, &x[5])) x[5] = 0;
            if (j == 0) memcpy(f, x, sizeof f);
            else {   /* every thread of the core must show the same on every field (a thread that did not take a write is a mismatch) */
                static const char *const what[6] = { "highest clocks", "top clocks", "lowest clocks", "floor clocks", "amd_pstate top clocks", "minimum clocks" };
                for (k = 0; k < 6; k++)
                    if (x[k] != f[k]) { snprintf(bad, sizeof bad, "%s", what[k]); why_set(s, 0, "the two threads of core %d have different %s", cores[i].index, bad); break; }
            }
            if (rd_str(root, "cpufreq/policy%d/scaling_governor", cpu, g, sizeof g) == 0) {
                if (first) snprintf(s->governor, sizeof s->governor, "%s", g);
                else if (strcmp(g, s->governor)) gov_mixed = 1;
                if (!strcmp(g, "performance")) gov_perf = 1;
            }
            if (rd_long(root, "cpufreq/policy%d/boost", cpu, &v) == 0 && s->boost >= 0 && v != s->boost) s->boost_mixed = 1;
            s->epp_code[i][j] = -1;
            if (rd_str(root, "cpufreq/policy%d/energy_performance_preference", cpu, e, sizeof e) == 0) {
                epp_found = 1;
                s->epp_code[i][j] = (signed char)epp_code_of(e);
                if (s->epp_code[i][j] < 0) { if (!epp_noncon) { bad_cpu = cpu; snprintf(bad_word, sizeof bad_word, "%s", e); } epp_noncon = 1; }
                if (first) snprintf(s->epp, sizeof s->epp, "%s", e);
                else if (strcmp(e, s->epp)) s->epp_mixed = 1;
            }
            if (first) {
                if (rd_str(root, "cpufreq/policy%d/scaling_driver", cpu, s->driver, sizeof s->driver)) s->driver[0] = 0;
                if (rd_str(root, "cpufreq/policy%d/energy_performance_available_preferences", cpu, s->epp_avail, sizeof s->epp_avail)) s->epp_avail[0] = 0;
                first = 0;
            }
        }
        s->max_khz[i] = f[0]; s->top_khz[i] = f[1]; s->min_khz[i] = f[2]; s->floor_khz[i] = f[3]; s->pmax_khz[i] = f[4]; s->smin_khz[i] = f[5];
    }
    if (gov_mixed) snprintf(s->governor, sizeof s->governor, "mixed");
    /* EPP: only in active mode; the performance governor holds it at performance (Part B.2); and SRS changes EPP only when it can
       put the start value back: the four concrete words (a start of "default", "dynamic(profile:x)" or a number cannot be written back) */
    if (!epp_found) {
        s->epp_locked = 1;
        snprintf(s->epp_why, sizeof s->epp_why, (s->mode[0] || !strncmp(s->driver, "amd-pstate", 10)) ? "EPP is used only in amd_pstate's active mode" : "this PC's CPU driver has no EPP setting");
    } else if (epp_noncon) {
        s->epp_locked = 1;
        snprintf(s->epp_why, sizeof s->epp_why, "this PC's EPP is not one SRS can put back (policy%d reads '%.40s'); SRS changes EPP only when every policy reads performance, balance_performance, balance_power or power", bad_cpu, bad_word);
    } else if (gov_perf) {
        s->epp_locked = 1;
        s->epp_lock_gov = 1;
        snprintf(s->epp_why, sizeof s->epp_why, "the 'performance' governor holds EPP at performance");
    }
    if (!strncmp(s->driver, "amd-pstate", 10) && s->mode[0] && strcmp(s->mode, "active"))
        why_set(s, 1, "amd_pstate is in %s mode; SRS changes boost, EPP and the highest clock only in active mode", s->mode);
    else if (strcmp(s->driver, "amd-pstate-epp")) why_set(s, 1, "this PC does not use the amd-pstate-epp driver (it uses %s)", s->driver[0] ? s->driver : "none");
    else if (!s->mode[0]) why_set(s, 1, "amd_pstate's mode could not be read");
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
        x.smin_slack[i] = 0;
    }
    if (what == CPW_W_BOOST) {
        x.boost = on ? 1 : 0;
        x.boost_mixed = 0;
        for (i = 0; i < x.n; i++) {
            long top = on ? (x.pmax_khz[i] ? x.pmax_khz[i] : x.top_khz[i]) : (x.nominal_khz ? x.nominal_khz : x.top_khz[i]);
            apply_requests(&x, i, top);
        }
    } else if (what == CPW_W_EPP) {
        if (epp) {
            int c = epp_code_of(epp), k;
            snprintf(x.epp, sizeof x.epp, "%s", epp);
            for (i = 0; i < x.n; i++) for (k = 0; k < x.ncpu[i]; k++) x.epp_code[i][k] = (signed char)c;
        }
        x.epp_mixed = 0;
    } else if (what == CPW_W_MAX) {
        for (i = 0; i < x.n; i++)
            if (i == core) {   /* "Core N" = the cpu_topo index */
                x.req_max_khz[i] = khz;
                apply_requests(&x, i, x.top_khz[i]);
            }
    }
    /* a rising maximum brings back a minimum request that was pulled down with it: that core's shown minimum may then be higher
       than expected (only when the minimum sat on the old maximum, so the request may be hidden) */
    for (i = 0; i < x.n; i++)
        x.smin_slack[i] = x.max_khz[i] > before->max_khz[i] && before->smin_khz[i] >= before->max_khz[i];
    *expect = x;
}

int cpw_ps_equal(const cpw_ps_state *a, const cpw_ps_state *b)
{
    int i;
    if (a->ok != b->ok || a->n != b->n || a->boost != b->boost || a->boost_mixed != b->boost_mixed || a->epp_mixed != b->epp_mixed ||
        strcmp(a->epp, b->epp) || strcmp(a->governor, b->governor) || strcmp(a->driver, b->driver) || strcmp(a->mode, b->mode) ||
        a->nominal_khz != b->nominal_khz) return 0;
    for (i = 0; i < a->n; i++) {
        int k;
        for (k = 0; k < a->ncpu[i] && k < CT_MAX_SMT; k++) if (a->epp_code[i][k] != b->epp_code[i][k]) return 0;
    }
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
    if (!got->ok) DIFF("%s", got->why[0] ? got->why : "the power files could not be read");   /* a state that is not ok never matches */
    if (got->n != expect->n) DIFF("the number of cores is %d, expected %d", got->n, expect->n);
    if (strcmp(got->driver, expect->driver) || strcmp(got->mode, expect->mode)) DIFF("the driver or its mode changed (%s / %s, expected %s / %s)", got->driver, got->mode, expect->driver, expect->mode);
    if (strcmp(got->governor, expect->governor)) DIFF("the governor reads '%s', expected '%s' (another program changed it)", got->governor, expect->governor);
    if (got->boost != expect->boost) DIFF("boost reads %d, expected %d", got->boost, expect->boost);
    if (got->boost_mixed) DIFF("the policies' own boost files differ from the global boost switch");
    if (got->epp_mixed != expect->epp_mixed) DIFF("the policies' EPP words %s", got->epp_mixed ? "differ (two policies show different words)" : "no longer differ as at the start");
    if (expect->epp[0] && strcmp(got->epp, expect->epp)) DIFF("EPP reads '%s', expected '%s'", got->epp, expect->epp);
    for (i = 0; i < got->n; i++) {
        int k;
        for (k = 0; k < got->ncpu[i] && k < CT_MAX_SMT; k++)
            if (got->epp_code[i][k] != expect->epp_code[i][k]) DIFF("cpu%d's EPP reads a different word than expected", got->cpu[i][k]);
    }
    for (i = 0; i < got->n; i++) {
        long d = got->max_khz[i] - expect->max_khz[i];
        if (d < 0) d = -d;
        if (d > CPW_MAX_TOL_KHZ) DIFF("Core %d's highest clock reads %ld kHz, expected %ld kHz", i, got->max_khz[i], expect->max_khz[i]);
        if (got->top_khz[i] != expect->top_khz[i]) DIFF("Core %d's top clock reads %ld kHz, expected %ld kHz", i, got->top_khz[i], expect->top_khz[i]);
        if (got->min_khz[i] != expect->min_khz[i]) DIFF("Core %d's lowest clock reads %ld kHz, expected %ld kHz", i, got->min_khz[i], expect->min_khz[i]);
        if (got->floor_khz[i] != expect->floor_khz[i] || got->pmax_khz[i] != expect->pmax_khz[i]) DIFF("Core %d's cpuinfo_min_freq or amd_pstate_max_freq changed", i);
        /* the shown minimum: exact, except upward on a core whose maximum rose in this change (the kernel keeps the minimum REQUEST) */
        if (got->smin_khz[i] != expect->smin_khz[i] &&
            !(expect->smin_slack[i] && got->smin_khz[i] > expect->smin_khz[i] && got->smin_khz[i] <= got->max_khz[i]))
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
    if (now->min_khz[i] <= 0 || now->top_khz[i] <= 0) {   /* fail closed: no bound known = no new change */
        if (why && n) snprintf(why, n, "this core's lowest or highest clock is not known, so no new highest clock is set");
        return 0;
    }
    if (khz < now->min_khz[i]) { if (why && n) snprintf(why, n, "%ld kHz is below this core's lowest clock (%ld kHz)", khz, now->min_khz[i]); return 0; }
    if (khz > now->top_khz[i]) {
        if (why && n) snprintf(why, n, "%ld kHz is above the highest clock in effect now (%ld kHz%s)", khz, now->top_khz[i], now->boost == 0 ? "; boost is off" : "");
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ kernel-power programs (research B.4; moved here in 4.0 Task 8 so the client and srs-burnerd share one table) */
static const char *d_base(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
static void d_name_once(char *b, size_t n, const char *name)   /* ", "-separated, each name once */
{
    char tok[48], have[200];
    snprintf(tok, sizeof tok, ", %s,", name);
    snprintf(have, sizeof have, ", %s,", b);
    if (strstr(have, tok)) return;
    if (strlen(b) + strlen(name) + 3 < n) snprintf(b + strlen(b), n - strlen(b), "%s%s", b[0] ? ", " : "", name);
}
/* (4.3 Task 37) archmode (https://github.com/theofficalnoodles/ArchMode, idea only) is a bash script whose loop sub-commands
   rewrite the governor / mode every few seconds: "scaling" (5 s), "automode" (10 s), "charger" (2 s; the loops run as
   background copies of the script with the same command line). Only those are a conflict: "archmode status" (or any other
   one-off sub-command, or none) run by hand is not, so archmode has no row in known[] and is never matched by comm (a script
   started through its #! line has comm "archmode" whatever it runs). s = the script's argument, end = the end of cmdline */
static int d_archmode_loop(const char *s, const char *end)
{
    const char *sub;
    if (!s || strcmp(d_base(s), "archmode")) return 0;
    sub = s + strlen(s) + 1;
    if (sub >= end || !*sub) return 0;
    return !strcmp(sub, "scaling") || !strcmp(sub, "automode") || !strcmp(sub, "charger");
}
void cpw_pstate_programs(const char *root, char *b, size_t n)
{
    static const struct { const char *exe, *comm, *name; } known[] = {
        { "power-profiles-daemon", "power-profiles-", "power-profiles-daemon" }, { "tuned", "tuned", "tuned" }, { "tuned-ppd", "tuned-ppd", "tuned-ppd" },
        { "auto-cpufreq", "auto-cpufreq", "auto-cpufreq" }, { "cpufreqctl.auto-cpufreq", NULL, "auto-cpufreq" }, { "gamemoded", "gamemoded", "gamemoded" },
        { "cpugovctl", "cpugovctl", "gamemoded" }, { "tlp", "tlp", "TLP" }, { "system76-power", "system76-power", "system76-power" },
        { "cpupower-gui", "cpupower-gui", "cpupower-gui" }, { "cpupower-gui-helper", "cpupower-gui-he", "cpupower-gui" },
        { "corectrl_helper", "corectrl_helper", "CoreCtrl" },
    };
    char p[600], cl[2048], cm[32];
    DIR *d;
    struct dirent *e;
    pid_t me = getpid();
    if (!n) return;
    b[0] = 0;
    if (!root) return;
    snprintf(p, sizeof p, "%s/proc", root);
    if (!(d = opendir(p))) return;
    while ((e = readdir(d))) {
        char *end, *a0, *a1 = NULL;
        long pid = strtol(e->d_name, &end, 10);
        ssize_t r;
        int fd;
        size_t k;
        if (*end || pid <= 0 || pid == (long)me) continue;
        cl[0] = cm[0] = 0;
        snprintf(p, sizeof p, "%s/proc/%ld/cmdline", root, pid);
        if ((fd = open(p, O_RDONLY | O_CLOEXEC)) >= 0) {
            r = read(fd, cl, sizeof cl - 2);
            close(fd);
            if (r < 0) r = 0;
            cl[r] = cl[r + 1] = 0;
        }
        snprintf(p, sizeof p, "%s/proc/%ld/comm", root, pid);
        if ((fd = open(p, O_RDONLY | O_CLOEXEC)) >= 0) {
            r = read(fd, cm, sizeof cm - 1);
            close(fd);
            if (r < 0) r = 0;
            cm[r] = 0;
            cm[strcspn(cm, "\n")] = 0;
        }
        a0 = cl;
        {   /* an interpreter: its script is the program (python3 /usr/sbin/tuned, sh /usr/sbin/tlp) */
            const char *b0 = d_base(a0);
            if (!strncmp(b0, "python", 6) || !strcmp(b0, "sh") || !strcmp(b0, "bash") || !strcmp(b0, "perl") || !strcmp(b0, "env")) {
                char *q = a0 + strlen(a0) + 1;
                while (q < cl + sizeof cl - 1 && *q == '-') q += strlen(q) + 1;   /* its own options */
                if (q < cl + sizeof cl - 1 && *q) a1 = q;
            }
        }
        for (k = 0; k < sizeof known / sizeof known[0]; k++) {
            int hit = (a0[0] && !strcmp(d_base(a0), known[k].exe)) || (a1 && !strcmp(d_base(a1), known[k].exe)) || (known[k].comm && cm[0] && !strcmp(cm, known[k].comm));
            if (hit) d_name_once(b, n, known[k].name);
        }
        if (d_archmode_loop(a1 ? a1 : (a0[0] ? a0 : NULL), cl + sizeof cl - 1)) d_name_once(b, n, "archmode");
    }
    closedir(d);
}

