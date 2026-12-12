/* cpu_pm.c - the SMU PM table map and reader (SRS 4.0 "see everything", chain C, tasks 2 and 3). See cpu_pm.h.
 *
 * The checked fields (2.6.0). Only the layout checked on real hardware is trusted: PM table version 0x540104 (Zen 4 desktop, Raphael), up to 8 cores,
 * whose per-core lists have 8 places. Positions (32-bit floats): 2 PPT limit (W), 3 PPT now (W), 11 hotspot (C), 70 / 74 / 78
 * FCLK / UCLK / MCLK (MHz), 271 VCORE (V, telemetry), 275 VID (V, requested), 301-308 core voltage, 309-316 core temperature,
 * 317-324 core effective clock (GHz). Checked on a 7800X3D against the Super-I/O Vcore, k10temp Tctl and cpufreq; indices as
 * listed by QTuxTimings / TuxTimings (facts only). The driver has no lock around the PM buffer, so every value is range-checked.
 * 4.0 adds the rows of the project's PM table research (public sources; the note is not in the repository; index = byte
 * offset / 4; the table is 0x6A8 bytes = 426 floats): MAPPED rows (both named sources agree), checked = 0 until step C-1, and
 * PROVISIONAL rows (ruling C1-1: ZenSMU plus a source that is not a ZenStates-Core copy plus the ZenSMU-#3 dump agree), which
 * cpm_get() reports CPM_NOT_READ until a commit after C-1 clears prov (cpu_pm.h). Source short names as in the note's section 1:
 * ZenSMU = brauliobo/zensmu, SMUDebugTool = irusanov/SMUDebugTool, Saku = Erruar/Saku-Overclock.Core, LHM =
 * LibreHardwareMonitor, zenthusiast = linuxxxer/zenthusiast; ZenSMU-#3 = the 0x540004 dump in ZenSMU's issue #3.
 * The ryzen_smu codename numbers are the driver's own list (enum smu_processor_codename in its smu.h, leogx9r / amkillam fork).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_pm.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SRC "checked on a Ryzen 7 7800X3D (2.6.0); QTuxTimings / TuxTimings index list (facts)"
#define PROV "was provisional in 4.0 (C1-1): "
/* the C-1 results (the checks on a Ryzen 7 7800X3D of 2026-12-06 and 2026-12-07: the author's BIOS answers and check C-2 1), cited in each
   unlocked row's source */
#define C1_PPT_LIM "C-1 2026-12-07: index 2 = 1000 W = the BIOS PBO \"Motherboard\" value (owner) - PASS; "
#define C1_PPT "C-1 2026-12-07: index 3 rises with load 35.0 -> 71.5 W (90.1 W vs [cpu-volts] PPT under load 2026-12-06), index 7 reads 0 - PASS; "
#define C1_TDC_LIM "C-1 2026-12-07: index 8 = 1000 A = the BIOS PBO \"Motherboard\" value (owner) - PASS; "
#define C1_TDC "C-1 2026-12-07: index 9 rises 3.4 -> 35.7 A and equals index 48 (VDD rail current) within 0.013 A (50.67 vs 50.67 on 2026-12-06) - PASS; "
#define C1_THM_LIM "C-1 2026-12-07: index 10 = 89 C = the owner's BIOS 89 C setting - PASS; "
#define C1_EDC_LIM "C-1 2026-12-07: index 61 = 1000 A = the BIOS PBO \"Motherboard\" value (owner) - PASS; "
#define C1_EDC "C-1 2026-12-07: index 62 >= TDC value in 100 % of 123 samples (18.5 A at 1 core -> 42.5 A at 8), index 63 only 16 % - PASS; "
#define RSMU_REAL "/sys/kernel/ryzen_smu_drv"

/* { id, key, label, unit, index, lo, hi, checked, source, prov, alt_index } */
static const cpm_field fields_540104[] = {
    /* the 2.6.0 fields; PPT limit (2) and PPT (3) are also PROVISIONAL for every 4.0 view (the 3.2 report keeps reading them
       through v[] / have[]). The PPT limit's lo is > 0 since task 3 (IR-17; was 10) */
    { CPMF_PPT_LIMIT, "ppt_limit", "PPT limit",           "W",   2,    0, 1000, 1,
      SRC "; " C1_PPT_LIM PROV "ZenSMU crates/zensmu-core/src/ops/pm_table/layouts.rs:193@e5ebbd4 (0x008); SMUDebugTool Utils/PowerLimitMap.cs:112-115@30e3c49; "
      "ZenSMU-#3 dump", 0, -1 },
    { CPMF_PPT,       "ppt",       "Package power (PPT)", "W",   3,    0, 1000, 1,
      SRC "; " C1_PPT PROV "ZenSMU layouts.rs:194@e5ebbd4 (0x00C); Saku SensorIndexResolver.cs:233-236@41b994e; LHM 0x540004 RyzenSMU.cs:106@9e2d677; "
      "the other candidate, 7 (SMUDebugTool Utils/PowerLimitMap.cs:112-115@30e3c49), read 0", 0, -1 },
    { CPMF_HOTSPOT,   "hotspot",   "THM (the SMU's own reading)", "C",  11,    1,  125, 1, SRC "; C-1 2026-12-07: 1.2-2.0 C below k10temp Tctl at the same moment (about 1.5 C low) - the SMU Tctl", 0, -1 },
    { CPMF_FCLK,      "fclk",      "FCLK",                "MHz", 70, 400, 4000, 1, SRC, 0, -1 },
    { CPMF_UCLK,      "uclk",      "UCLK",                "MHz", 74, 400, 4000, 1, SRC, 0, -1 },
    { CPMF_MCLK,      "mclk",      "MCLK",                "MHz", 78, 400, 4500, 1, SRC, 0, -1 },
    { CPMF_VCORE,     "vcore",     "VCORE (SMU telemetry)", "V", 271, 0.2, 1.7, 1, SRC, 0, -1 },
    { CPMF_VID,       "vid",       "VID (voltage requested)", "V", 275, 0.2, 1.7, 1, SRC, 0, -1 },
    /* MAPPED (note section 10): both named sources agree on index and unit; checked = 0 until C-1 */
    { CPMF_VDDCR_SOC,  "vddcr_soc",  "SoC voltage (VDDCR_SOC)", "V", 52,  0.5, 1.6, 0,
      "ZenStates-Core Hardware/PowerTable.cs:309@869b7e8 (0xD0, SVI3 SoC rail, measured); "
      "ZenSMU crates/zensmu-core/src/ops/pm_table/layouts.rs:214@e5ebbd4 (0x0D0)", 0, -1 },
    { CPMF_VDD_MISC,   "vdd_misc",   "VDD_MISC voltage",        "V", 57,  0.5, 1.6, 0,
      "ZenStates-Core Hardware/PowerTable.cs:309@869b7e8 (0xE4, SVI3 MISC rail, measured); "
      "ZenSMU crates/zensmu-core/src/ops/pm_table/layouts.rs:214@e5ebbd4 (0x0E4)", 0, -1 },
    { CPMF_CLDO_VDDP,  "cldo_vddp",  "CLDO VDDP voltage",       "V", 268, 0.5, 1.6, 0,
      "ZenStates-Core Hardware/PowerTable.cs:309@869b7e8 (0x430); ZenSMU layouts.rs:214@e5ebbd4 (0x430)", 0, -1 },
    /* PROVISIONAL (C1-1, note section 2 rows 8-13): read only through cpm_get, CPM_NOT_READ until a post-C-1 commit. The
       limit rows' ranges are IR-17's (> lo, hi inclusive). The TDC / EDC limits go to 1000 A (integrator ruling from D's
       research: a public 7950X3D dump shows 1000.000 A for both under the BIOS "Motherboard" PBO setting); the TDC / EDC
       values (a real current): 0 .. 500 A */
    { CPMF_TDC_LIMIT, "tdc_limit", "TDC limit",           "A",   8,    0, 1000, 1,
      C1_TDC_LIM PROV "ZenSMU layouts.rs:195@e5ebbd4 (0x020); SMUDebugTool Utils/PowerLimitMap.cs:112-115@30e3c49; "
      "Saku SensorIndexResolver.cs:412-415@41b994e; zenthusiast chips/raphael.h:123@42d3419", 0, -1 },
    { CPMF_TDC,       "tdc",       "Current (TDC)",       "A",   9,    0,  500, 1,
      C1_TDC PROV "ZenSMU layouts.rs:196@e5ebbd4 (0x024); SMUDebugTool Utils/PowerLimitMap.cs:112-115@30e3c49; "
      "Saku SensorIndexResolver.cs:478-481@41b994e; zenthusiast chips/raphael.h:124@42d3419", 0, -1 },
    { CPMF_THM_LIMIT, "thm_limit", "Thermal limit (THM)", "C",  10,    0,  115, 1,
      C1_THM_LIM PROV "ZenSMU layouts.rs:197@e5ebbd4 (0x028); Saku SensorIndexResolver.cs:1042-1045@41b994e; zenthusiast chips/raphael.h:125@42d3419", 0, -1 },
    { CPMF_EDC_LIMIT, "edc_limit", "EDC limit",           "A",  61,    0, 1000, 1,
      C1_EDC_LIM PROV "ZenSMU layouts.rs:198@e5ebbd4 (0x0F4); SMUDebugTool Utils/PowerLimitMap.cs:112-115@30e3c49; "
      "Saku SensorIndexResolver.cs:543@41b994e; zenthusiast chips/raphael.h:130@42d3419", 0, -1 },
    { CPMF_EDC,       "edc",       "Peak current (EDC)",  "A",  62,    0,  500, 1,
      C1_EDC PROV "ZenSMU layouts.rs:199@e5ebbd4 (0x0F8); SMUDebugTool Utils/PowerLimitMap.cs:112-115@30e3c49; zenthusiast chips/raphael.h:131@42d3419; "
      "the other candidate, 63 (Saku SensorIndexResolver.cs:609@41b994e), was >= TDC in only 16 % of samples", 0, -1 },
};
static const cpm_cfield cfields_540104[] = {
    { CPMC_VOLT,    "volt",    "Core voltage",         "V",   301, 0.2, 1.7, 1, SRC, 0, -1 },
    { CPMC_TEMP,    "temp",    "Core temperature",     "C",   309,   1, 125, 1, SRC, 0, -1 },
    { CPMC_CLK_EFF, "clk_eff", "Core effective clock", "GHz", 325,   0, 7.5, 1,
      SRC "; C-1 (C1-2) 2026-12-07: 325+i is the sleep-inclusive clock (idle core 2: 317 x C0 17.72 % = 0.798 GHz vs 325 = 0.763; core 6: 0.661 vs 0.619)", 0, -1 },   /* 0 = the core slept the whole interval (valid) */
    { CPMC_CLK_REQ, "clk_req", "Core requested clock", "GHz", 317,   0, 7.5, 1,
      SRC "; C-1 (C1-2) 2026-12-07: 317+i is the busy / requested-side clock on a 100 MHz basis (4.503 GHz on an idle core 2, vs scaling_cur_freq 0.9807 at eCLK 102)", 0, -1 },
};
#define NF ((int)(sizeof fields_540104 / sizeof fields_540104[0]))
#define NCF ((int)(sizeof cfields_540104 / sizeof cfields_540104[0]))

const cpm_field *cpm_fields(unsigned version, int *n)
{
    if (version != 0x540104u) { if (n) *n = 0; return NULL; }
    if (n) *n = NF;
    return fields_540104;
}

const cpm_cfield *cpm_cfields(unsigned version, int *n)
{
    if (version != 0x540104u) { if (n) *n = 0; return NULL; }
    if (n) *n = NCF;
    return cfields_540104;
}

const cpm_field *cpm_field_by_key(unsigned version, const char *key)
{
    int i, n;
    const cpm_field *f = cpm_fields(version, &n);
    for (i = 0; f && key && i < n; i++) if (!strcmp(f[i].key, key)) return &f[i];
    return NULL;
}

const cpm_cfield *cpm_cfield_by_key(unsigned version, const char *key)
{
    int i, n;
    const cpm_cfield *f = cpm_cfields(version, &n);
    for (i = 0; f && key && i < n; i++) if (!strcmp(f[i].key, key)) return &f[i];
    return NULL;
}

static int in_range(double x, double lo, double hi) { return x >= lo && x <= hi; }

/* IR-17: the four limit rows are valid above lo (0 W / A / C is no limit), hi inclusive; every other row is lo..hi inclusive
   (a PPT of 0 W and a core clock of 0 GHz are real readings) */
static int lo_open(int id) { return id == CPMF_PPT_LIMIT || id == CPMF_TDC_LIMIT || id == CPMF_EDC_LIMIT || id == CPMF_THM_LIMIT; }
/* the SMU writes the BIOS "Motherboard" 1000 W / 1000 A limits as the float word 0x447A0001 (1000.00006), one ULP above 1000.0f:
   a limit row's top is inclusive up to CPM_LIM_EPS above hi (every consumer rounds to whole W / A / C and matches within 0.5) */
#define CPM_LIM_EPS 0.01
static int f_in_range(const cpm_field *f, double x) { return in_range(x, f->lo, f->hi + (lo_open(f->id) ? CPM_LIM_EPS : 0)) && !(lo_open(f->id) && x <= f->lo); }

int cpm_gate(unsigned version, int ncore, char *why, size_t wn)
{
    if (!cpm_fields(version, NULL) || !cpm_cfields(version, NULL)) {
        snprintf(why, wn, "not known for PM table version 0x%06X (only 0x540104, Zen 4 desktop, is checked)", version);
        return -1;
    }
    if (ncore < 1 || ncore > CPM_MAXC) { snprintf(why, wn, "not known for %d cores with this table (its per-core lists have %d places)", ncore, CPM_MAXC); return -1; }
    return 0;
}

int cpm_gate_fabric(unsigned version, int codename, char *why, size_t wn)
{
    char cn[32], nm[128];
    if ((version & 0xFFFF00u) == 0x540100u || (!version && codename == 20)) return 0;
    if (codename < 0) snprintf(cn, sizeof cn, "-"); else snprintf(cn, sizeof cn, "%d", codename);
    cpm_codename_text(cn, nm, sizeof nm);
    snprintf(why, wn, "PM table layout not known (codename %s, version 0x%06X)", nm, version);
    return -1;
}

int cpm_decode(unsigned version, const float *t, int nfloat, int ncore, cpm_vals *out, char *why, size_t wn)
{
    int i, k, nf;
    const cpm_field *f = cpm_fields(version, &nf);
    const cpm_cfield *cf = cpm_cfields(version, &k);
    memset(out, 0, sizeof *out);
    if (cpm_gate(version, ncore, why, wn) != 0) return -1;
    if (nfloat < 333) { snprintf(why, wn, "pm_table too short"); return -1; }
    out->version = version;
    for (i = 0; i < nf; i++) {
        int id = f[i].id;
        if (id == CPMF_FCLK || id == CPMF_UCLK || id == CPMF_MCLK) continue;   /* the fabric group has its own gate */
        if (f[i].prov) {   /* the raw candidates, for C-1's raw dump; cpm_get decides what a 4.0 view sees */
            out->cand[id][0] = t[f[i].index];
            out->cand[id][1] = f[i].alt_index >= 0 ? t[f[i].alt_index] : NAN;
        }
        if (f[i].prov && id != CPMF_PPT_LIMIT && id != CPMF_PPT) { out->have[id] = CPM_NOT_READ; continue; }
        /* checked and MAPPED rows; and the legacy PPT limit / PPT, decoded as in task 2 for the 3.2 report (sec_cpu.c) */
        out->v[id] = t[f[i].index];
        out->have[id] = f_in_range(&f[i], t[f[i].index]) ? CPM_OK : CPM_OUT_OF_RANGE;
    }
    out->ncore = ncore;
    for (k = 0; k < NCF; k++)
        for (i = 0; i < ncore; i++) {
            double x = t[cf[k].index0 + i];
            out->c[cf[k].id][i] = x;
            out->chave[cf[k].id][i] = in_range(x, cf[k].lo, cf[k].hi) ? CPM_OK : CPM_OUT_OF_RANGE;
        }
    /* the whole-table refusal is today's rule only: VCORE, PPT and hotspot all invalid at once */
    if (out->have[CPMF_VCORE] != CPM_OK && out->have[CPMF_PPT] != CPM_OK && out->have[CPMF_HOTSPOT] != CPM_OK) {
        snprintf(why, wn, "PM table values out of range (layout differs)");
        return -1;
    }
    return 0;
}

/* the test hook (SRS_TESTING=1 only): SRS_TEST_CPUSEE_CONFIRMED=key[=index],... names provisional rows to treat as confirmed.
   Returns the candidate (0 = index, 1 = alt_index) or -1 = not confirmed. A key matches whole ("ppt" is not "ppt_limit"); an
   index that is neither candidate confirms nothing. Never read outside a test: a user's PC cannot unlock a field. */
int cpm_test_roots_safe(char *why, size_t wn)
{
    static const char *const names[] = { "SRS_RSMU_DIR", "SRS_TEST_SYSFS_ROOT" };
    size_t i;
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        const char *d = getenv(names[i]);
        char rp[PATH_MAX];
        if (!d || !*d) continue;
        if (!realpath(d, rp)) snprintf(rp, sizeof rp, "%s", d);
        if (!strncmp(rp, "/sys/", 5) || !strcmp(rp, "/sys") || !strcmp(rp, "/") || !strncmp(d, "/sys/", 5) || !strcmp(d, "/sys")) {
            if (why) snprintf(why, wn, "test switches are off: %s names the real %s (a test never runs on real hardware)", names[i], rp);
            return -1;
        }
    }
    return 0;
}

static int hook_candidate(const cpm_field *f)
{
    const char *t = getenv("SRS_TESTING"), *s = getenv("SRS_TEST_CPUSEE_CONFIRMED");
    size_t kl = strlen(f->key);
    if (!t || strcmp(t, "1") || !s) return -1;
    {   /* review M-13: never on a real /sys path; says so once */
        static int said;
        char why[300];
        if (cpm_test_roots_safe(why, sizeof why)) {
            if (!said) { said = 1; fprintf(stderr, "srs: %s\n", why); }
            return -1;
        }
    }
    while (*s) {
        const char *e = strchr(s, ','), *end = e ? e : s + strlen(s);
        while (s < end && *s == ' ') s++;
        if ((size_t)(end - s) >= kl && !strncmp(s, f->key, kl) && (s + kl == end || s[kl] == '=')) {
            if (s + kl == end) return 0;
            {
                char num[16], *x;
                size_t nl = (size_t)(end - (s + kl + 1));
                long ix;
                if (nl == 0 || nl >= sizeof num) return -1;
                memcpy(num, s + kl + 1, nl);
                num[nl] = 0;
                ix = strtol(num, &x, 10);
                while (*x == ' ') x++;
                if (*x) return -1;
                if (ix == f->index) return 0;
                if (f->alt_index >= 0 && ix == f->alt_index) return 1;
                return -1;
            }
        }
        if (!e) break;
        s = e + 1;
    }
    return -1;
}

int cpm_get(const cpm_vals *v, int id, double *out)
{
    int i, n, st, k;
    const cpm_field *f, *row = NULL;
    double x;
    if (!v || id < 0 || id >= CPMF_N) return CPM_NOT_MAPPED;
    st = v->have[id];
    if (st == CPM_NOT_MAPPED) return CPM_NOT_MAPPED;   /* not decoded: the decoders fill a field only where its map and gate apply */
    /* the row: the decoded version's, or (fabric clocks of another 0x5401xx table) the one map there is */
    f = cpm_fields(v->version, &n);
    if (!f) f = cpm_fields(0x540104u, &n);
    for (i = 0; f && i < n; i++) if (f[i].id == id) row = &f[i];
    if (!row) return CPM_NOT_MAPPED;
    if (row->prov) {
        if ((k = hook_candidate(row)) < 0) return CPM_NOT_READ;
        x = v->cand[id][k];
        if (isnan(x)) return CPM_NOT_READ;
        if (!f_in_range(row, x)) return CPM_OUT_OF_RANGE;
        if (out) *out = x;
        return CPM_OK;
    }
    if (st != CPM_OK) return st;
    if (out) *out = v->v[id];
    return CPM_OK;
}

int cpm_field_state(unsigned version, int id)
{
    cpm_vals v;
    const cpm_field *f;
    int i, n;
    if (id < 0 || id >= CPMF_N) return CPM_NOT_MAPPED;
    if (!(f = cpm_fields(version, &n))) return CPM_NOT_MAPPED;
    memset(&v, 0, sizeof v);
    v.version = version;
    for (i = 0; i < n; i++)
        if (f[i].id == id) {
            double mid = f[i].hi > f[i].lo ? (f[i].lo + f[i].hi) / 2.0 : 1.0;   /* a value in the row's range, for either candidate */
            v.have[id] = CPM_OK; v.v[id] = mid; v.cand[id][0] = v.cand[id][1] = mid;
            return cpm_get(&v, id, NULL);
        }
    return CPM_NOT_MAPPED;
}

int cpm_decode_fabric(unsigned version, int codename, const float *t, int nfloat, cpm_vals *out, char *why, size_t wn)
{
    static const int ids[3] = { CPMF_FCLK, CPMF_UCLK, CPMF_MCLK };
    int i, j, nf, ok = 1;
    const cpm_field *f = fields_540104;
    nf = NF;
    if (cpm_gate_fabric(version, codename, why, wn) != 0) return -1;
    if (nfloat < 79) { snprintf(why, wn, "pm_table too short"); return -1; }
    for (i = 0; i < 3; i++)
        for (j = 0; j < nf; j++)
            if (f[j].id == ids[i]) {
                out->v[ids[i]] = t[f[j].index];
                out->have[ids[i]] = in_range(t[f[j].index], f[j].lo, f[j].hi) ? CPM_OK : CPM_OUT_OF_RANGE;
                if (out->have[ids[i]] != CPM_OK) ok = 0;
            }
    /* UCLK and MCLK are coupled: 1:1 or 1:2 */
    if (ok && !(fabs(out->v[CPMF_UCLK] - out->v[CPMF_MCLK]) < 5 || fabs(out->v[CPMF_UCLK] * 2 - out->v[CPMF_MCLK]) < 5)) {
        out->have[CPMF_UCLK] = out->have[CPMF_MCLK] = CPM_OUT_OF_RANGE;
        ok = 0;
    }
    if (!ok) { snprintf(why, wn, "PM table values out of range (layout differs)"); return -1; }
    out->version = version;
    return 0;
}

void cpm_codename_text(const char *num, char *out, size_t sz)
{
    static const char *const names[] = {
        NULL, "Colfax: Threadripper 1000/2000, Zen / Zen+", "Renoir: Ryzen 4000 APU, Zen 2", "Picasso: Ryzen 3000 APU, Zen+",
        "Matisse: Ryzen 3000, Zen 2", "Threadripper", "Castle Peak: Threadripper 3000, Zen 2", "Raven Ridge: Ryzen 2000 APU, Zen",
        "Raven Ridge 2: Zen", "Summit Ridge: Ryzen 1000, Zen", "Pinnacle Ridge: Ryzen 2000, Zen+", "Rembrandt: Ryzen 6000 mobile, Zen 3+",
        "Vermeer: Ryzen 5000, Zen 3", "Van Gogh: Steam Deck APU, Zen 2", "Cezanne: Ryzen 5000 APU, Zen 3", "Milan: EPYC 7003, Zen 3",
        "Dali: Zen", "Lucienne: Ryzen 5000 mobile, Zen 2", "Naples: EPYC 7001, Zen", "Chagall: Threadripper PRO 5000, Zen 3",
        "Raphael: Ryzen 7000, Zen 4", "Phoenix: Ryzen 7040 / 8000G, Zen 4", "Strix Point: Ryzen AI 300, Zen 5",
        "Granite Ridge: Ryzen 9000, Zen 5", "Hawk Point: Ryzen 8040, Zen 4", "Storm Peak: Threadripper 7000, Zen 4",
        "Strix Halo: Ryzen AI Max, Zen 5" };
    char *e;
    long n = strtol(num, &e, 10);
    if (*num && (*e == 0 || *e == '\n') && n > 0 && n < (long)(sizeof names / sizeof names[0]) && names[n])
        snprintf(out, sz, "%ld (%s)", n, names[n]);
    else snprintf(out, sz, "%s", *num ? num : "-");
}

/* up to cap bytes of one file with open / read (never fopen); returns the byte count, or -1 with errno when it cannot be
   opened. A read error ends the file there, as fread did in 3.2 (a failed SMU fetch gives a short or empty table, and the
   pages say so in their old words: "pm_table too short", "0 bytes") */
static ssize_t slurp(const char *p, void *buf, size_t cap)
{
    size_t got = 0;
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    while (got < cap) {
        ssize_t r = read(fd, (char *)buf + got, cap - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    return (ssize_t)got;
}

ssize_t cpm_read_file(const char *dir, const char *name, void *buf, size_t cap)
{
    char p[400];
    if (!strcmp(name, "pm_table")) return cpm_read_pm(dir, buf, cap, NULL);   /* every pm_table read through the limiter */
    snprintf(p, sizeof p, "%s/%s", dir, name);
    return slurp(p, buf, cap);
}

/* ---- PLATYPUS: the PM table at most once a second PER USER (see cpu_pm.h) ----
   Two layers. (1) In this process: CPM_SLOTS folders, each the time of its last real read and what that read gave (the raw bytes,
   or the error). (2) Across processes: a state file per folder under $XDG_RUNTIME_DIR/srs/ (mode 0600, in a 0700 folder, opened
   O_NOFOLLOW, flock'd for the whole real read), so the CPU Tuning window, `cpu monitor`, a report and the Checks of one user share
   one real read a second. A caller that finds a read younger than the second, in the process or in the file, gets that copy with
   its age and never reads. Where the folder cannot be used (no XDG_RUNTIME_DIR, not ours, a symlink, not writable) the limiter
   falls back to layer (1) and says so once on stderr when SRS_DEBUG_PM=1 (cpm_limiter_mode() says it too); it never reads faster.
   The files are SRS's own bookkeeping in the user's runtime folder: the one place cpu_pm.c opens anything for writing, and never
   anything of the hardware. */
typedef struct {
    int have, err;
    double at;                  /* CLOCK_BOOTTIME seconds when the last real read began (the same clock in every process, suspend included) */
    ssize_t got;
    char dir[PATH_MAX];
    unsigned char buf[CPM_CACHE_BYTES];
} lim_slot;
#define CPM_SLOTS 8
static struct {
    pthread_mutex_t mu;
    lim_slot s[CPM_SLOTS];
    int said;
    char mode[240];
} lim = { .mu = PTHREAD_MUTEX_INITIALIZER };

static double mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_BOOTTIME, &ts);   /* keeps counting while the PC is suspended: a table from before a suspend is never fresh */
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static int pm_testing(void)
{
    const char *t = getenv("SRS_TESTING");
    return t && !strcmp(t, "1");
}

/* the folder as one spelling (so "/x/./y" and "/x/y/" are the same table) */
static void canon(const char *dir, char *out, size_t n)
{
    char rp[PATH_MAX];
    if (realpath(dir, rp)) snprintf(out, n, "%s", rp);
    else snprintf(out, n, "%s", dir);
}

/* the shortest time between two real reads of folder cd */
static double min_gap(const char *cd)
{
    const char *h = pm_testing() ? getenv("SRS_TEST_CPUSEE_PM_MIN_MS") : NULL;
    if (h && *h && strncmp(cd, "/sys/", 5)) {   /* a made-up table in a test only, never the real driver */
        char *e;
        long ms = strtol(h, &e, 10);
        if (!*e && ms >= 0 && ms <= 1000) return (double)ms / 1000.0;
    }
    return CPM_READ_MIN_S;
}

/* where the shared state lives: the user's runtime folder. In test mode (SRS_TESTING=1) only the test's own SRS_TEST_PM_LIMIT_DIR
   (a made-up folder), so a test never writes into the real one */
static const char *shared_root(void)
{
    const char *r = pm_testing() ? getenv("SRS_TEST_PM_LIMIT_DIR") : getenv("XDG_RUNTIME_DIR");
    return r && *r == '/' ? r : NULL;
}

static unsigned long long fnv1a(const char *s)
{
    unsigned long long h = 1469598103934665603ULL;
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ULL; }
    return h;
}

typedef struct { char magic[8]; unsigned long long dirhash; double at; long long got; int err, pad; } lim_hdr;
#define LIM_MAGIC "SRSPM001"

static void set_mode(const char *m)
{
    if (strcmp(lim.mode, m)) snprintf(lim.mode, sizeof lim.mode, "%s", m);
}

/* no shared folder: the per-process limiter alone, and the one debug line */
static void say_fallback(const char *why)
{
    char m[240];
    snprintf(m, sizeof m, "per process only (%s)", why);
    set_mode(m);
    if (!lim.said) {
        const char *d = getenv("SRS_DEBUG_PM");
        lim.said = 1;
        if (d && !strcmp(d, "1")) fprintf(stderr, "srs: PM table read limiter: %s; one real read a second still holds inside this process\n", m);
    }
}

/* the state file of folder cd, created if needed: a descriptor (not locked yet), or -1 with why */
static int shared_open(const char *cd, char *why, size_t wn)
{
    const char *root = shared_root();
    struct stat st;
    char name[64];
    int rfd, dfd, fd;
    if (!root) { snprintf(why, wn, pm_testing() ? "test mode" : "XDG_RUNTIME_DIR is not set or not absolute"); return -1; }
    {   /* isolation guard: a test, a fake-hardware run or a made-up folder never writes into the user's REAL runtime folder */
        char real[64];
        struct stat rs, qs;
        snprintf(real, sizeof real, "/run/user/%u", (unsigned)geteuid());
        if (!stat(real, &rs) && !stat(root, &qs) && rs.st_dev == qs.st_dev && rs.st_ino == qs.st_ino &&
            (pm_testing() || getenv("FAKE_SYSFS_ROOT") || getenv("SRS_TEST_SYSFS_ROOT") || strncmp(cd, "/sys/", 5))) {
            snprintf(why, wn, "test mode or a made-up folder: the real %s is never used", real);
            return -1;
        }
    }
    if ((rfd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) < 0) { snprintf(why, wn, "%s: %s", root, strerror(errno)); return -1; }
    if (fstat(rfd, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 022)) {
        close(rfd);
        snprintf(why, wn, "%s is not a folder of this user that only this user can write", root);
        return -1;
    }
    if (mkdirat(rfd, "srs", 0700) && errno != EEXIST) { snprintf(why, wn, "cannot create %s/srs: %s", root, strerror(errno)); close(rfd); return -1; }
    dfd = openat(rfd, "srs", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    close(rfd);
    if (dfd < 0) { snprintf(why, wn, "%s/srs cannot be opened: %s", root, strerror(errno)); return -1; }
    if (fstat(dfd, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 022)) {
        close(dfd);
        snprintf(why, wn, "%s/srs is not a folder of this user that only this user can write", root);
        return -1;
    }
    snprintf(name, sizeof name, "pm-read-%016llx.state", fnv1a(cd));
    fd = openat(dfd, name, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    close(dfd);
    if (fd < 0) { snprintf(why, wn, "%s/srs/%s cannot be opened: %s", root, name, strerror(errno)); return -1; }
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || st.st_nlink != 1 || (st.st_mode & 077)) {
        close(fd);
        snprintf(why, wn, "%s/srs/%s is not this user's private file", root, name);
        return -1;
    }
    return fd;
}

/* the state file's path for folder dir (tests: where to plant things); 0 = given */
int cpm_limit_state_path(const char *dir, char *out, size_t n)
{
    const char *root = shared_root();
    char cd[PATH_MAX];
    if (!root) return -1;
    canon(dir, cd, sizeof cd);
    snprintf(out, n, "%s/srs/pm-read-%016llx.state", root, fnv1a(cd));
    return 0;
}

const char *cpm_limiter_mode(void)
{
    return lim.mode;
}

/* flock for at most ~3 s; 0 = held. A reader that hangs in the kernel must not hold every other SRS process for ever */
static int lock_wait(int fd)
{
    int i;
    for (i = 0; i < 150; i++) {
        struct timespec ts = { 0, 20 * 1000000L };
        if (!flock(fd, LOCK_EX | LOCK_NB)) return 0;
        if (errno != EWOULDBLOCK && errno != EINTR) return -1;
        nanosleep(&ts, NULL);
    }
    errno = EBUSY;
    return -1;
}

static int load_state(int fd, unsigned long long h, double now, double gap, lim_slot *sl)
{
    lim_hdr hd;
    if (pread(fd, &hd, sizeof hd, 0) != (ssize_t)sizeof hd) return 0;
    if (memcmp(hd.magic, LIM_MAGIC, 8) || hd.dirhash != h || !(hd.at <= now) || now - hd.at >= gap) return 0;
    if (hd.got < 0 || hd.got > (long long)sizeof sl->buf) return 0;
    {   /* the body must be exactly what the header says (a half-written update is not served) */
        struct stat st;
        if (fstat(fd, &st) || st.st_size != (off_t)(sizeof hd + (hd.got > 0 ? (size_t)hd.got : 0))) return 0;
    }
    if (hd.got > 0 && pread(fd, sl->buf, (size_t)hd.got, (off_t)sizeof hd) != (ssize_t)hd.got) return 0;
    sl->at = hd.at;
    sl->got = (ssize_t)hd.got;
    sl->err = hd.err;
    return 1;
}

/* tests (cpm_test_store_stop_after): a stand-in for a crash of the writer, counted in pwrite calls */
static int store_stop, store_writes;
void cpm_test_store_stop_after(int n) { store_stop = n; store_writes = 0; }
static int store_pwrite(int fd, const void *b, size_t n, off_t off)
{
    if (store_stop && store_writes >= store_stop) return -1;   /* "crashed" before this write */
    store_writes++;
    return pwrite(fd, b, n, off) == (ssize_t)n ? 0 : -1;
}

static int store_state(int fd, unsigned long long h, const lim_slot *sl)
{
    lim_hdr hd, bad;
    size_t n = sl->got > 0 ? (size_t)sl->got : 0;
    memset(&hd, 0, sizeof hd);
    memcpy(hd.magic, LIM_MAGIC, 8);
    hd.dirhash = h;
    hd.at = sl->at;
    hd.got = sl->got;
    hd.err = sl->err;
    /* polish wave: header made INVALID first, then the body, then the valid header last: a crash in between leaves a file that
       load_state refuses (so the next process reads for real), never an old table under a new time */
    memset(&bad, 0, sizeof bad);
    if (store_pwrite(fd, &bad, sizeof bad, 0)) return -1;
    if (n && store_pwrite(fd, sl->buf, n, (off_t)sizeof hd)) return -1;
    if (ftruncate(fd, (off_t)(sizeof hd + n))) return -1;
    if (store_pwrite(fd, &hd, sizeof hd, 0)) return -1;
    return 0;
}

static lim_slot *slot_for(const char *cd)
{
    int i, o = 0;
    double w;
    for (i = 0; i < CPM_SLOTS; i++) if (lim.s[i].have && !strcmp(lim.s[i].dir, cd)) return &lim.s[i];
    for (i = 0; i < CPM_SLOTS; i++) if (!lim.s[i].have) return &lim.s[i];
    for (i = 1; i < CPM_SLOTS; i++) if (lim.s[i].at < lim.s[o].at) o = i;
    /* the oldest goes, but never before its second is over: reusing the slot early would let its folder be read twice in one second */
    w = lim.s[o].at + min_gap(lim.s[o].dir) - mono_s();
    if (w > 0) {
        struct timespec ts = { (time_t)w, (long)((w - (double)(time_t)w) * 1e9) + 1000000L };
        nanosleep(&ts, NULL);
    }
    lim.s[o].have = 0;
    return &lim.s[o];
}

ssize_t cpm_read_pm(const char *dir, void *buf, size_t cap, double *age_s)
{
    char cd[PATH_MAX], p[PATH_MAX + 16], why[300];
    double now, gap;
    ssize_t got;
    int err, fd;
    lim_slot *sl;
    canon(dir, cd, sizeof cd);
    gap = min_gap(cd);
    pthread_mutex_lock(&lim.mu);   /* held across the real read: callers in other threads wait and get its table */
    sl = slot_for(cd);
    now = mono_s();
    if (!sl->have || strcmp(sl->dir, cd) || now - sl->at >= gap) {
        int served = 0, shared = 0;
        unsigned long long h = fnv1a(cd);
        char why2[300];
        fd = shared_open(cd, why, sizeof why);
        if (fd >= 0) {
            if (lock_wait(fd)) {   /* another SRS process holds the read for too long: no read from here, never a faster one */
                int e = errno;
                close(fd);
                pthread_mutex_unlock(&lim.mu);
                errno = e;
                return -1;
            }
            shared = 1;
            set_mode("shared (one real read a second for this user, across processes)");
            now = mono_s();
            if (load_state(fd, h, now, gap, sl)) served = 1;   /* another process read it within the second: its copy */
        } else say_fallback(why);
        if (!served) {
            snprintf(p, sizeof p, "%s/pm_table", dir);
            sl->at = now;
            sl->got = slurp(p, sl->buf, sizeof sl->buf);
            sl->err = sl->got < 0 ? errno : 0;
            if (shared && store_state(fd, h, sl)) { snprintf(why2, sizeof why2, "the shared state file cannot be written"); say_fallback(why2); }
        }
        if (fd >= 0) close(fd);   /* closing releases the flock */
        sl->have = 1;
        snprintf(sl->dir, sizeof sl->dir, "%s", cd);
    }
    if (age_s) *age_s = now - sl->at > 0 ? now - sl->at : 0;   /* 0 = read now */
    got = sl->got;
    err = sl->err;
    if (got > 0) {
        if ((size_t)got > cap) got = (ssize_t)cap;
        memcpy(buf, sl->buf, (size_t)got);
    }
    pthread_mutex_unlock(&lim.mu);
    if (got < 0) { errno = err; return -1; }
    return got;
}

double cpm_read_wait_s(const char *dir)
{
    char why[200], cd[PATH_MAX];
    double w = 0;
    int i;
    if (!dir && !(dir = cpm_report_dir(why, sizeof why))) return 0;
    canon(dir, cd, sizeof cd);
    pthread_mutex_lock(&lim.mu);
    for (i = 0; i < CPM_SLOTS; i++) if (lim.s[i].have && !strcmp(lim.s[i].dir, cd)) w = lim.s[i].at + min_gap(cd) - mono_s();
    pthread_mutex_unlock(&lim.mu);
    return w > 0 ? w : 0;
}

void cpm_read_limit_reset(void)
{
    const char *root;
    int i;
    if (!pm_testing()) return;
    pthread_mutex_lock(&lim.mu);
    for (i = 0; i < CPM_SLOTS; i++) lim.s[i].have = 0;
    if ((root = shared_root())) {   /* the shared state of the test's own made-up folder too */
        char d[PATH_MAX + 16], f[PATH_MAX + 64];
        struct dirent *e;
        DIR *dp;
        snprintf(d, sizeof d, "%s/srs", root);
        if ((dp = opendir(d))) {
            while ((e = readdir(dp)))
                if (!strncmp(e->d_name, "pm-read-", 8)) { snprintf(f, sizeof f, "%s/%s", d, e->d_name); unlink(f); }
            closedir(dp);
        }
    }
    pthread_mutex_unlock(&lim.mu);
}

int cpm_read_header(const char *dir, unsigned *ver, int *codename, char *why, size_t wn)
{
    char p[400], cn[32] = "";
    unsigned char raw[4];
    struct stat st;
    ssize_t got;
    char *nl;
    *ver = 0; *codename = -1;
    snprintf(p, sizeof p, "%s/pm_table", dir);
    if (stat(p, &st) != 0) { snprintf(why, wn, "needs the ryzen_smu driver (%s)", dir); return -1; }   /* stat: no SMU transfer */
    if (cpm_read_file(dir, "pm_table_version", raw, 4) == 4) memcpy(ver, raw, 4);
    got = cpm_read_file(dir, "codename", cn, sizeof cn - 1);
    if (got > 0) {
        cn[got] = 0;
        if ((nl = strchr(cn, '\n'))) *nl = 0;
        if (cn[0]) *codename = atoi(cn);
    }
    return 0;
}

int cpm_read_table(const char *dir, float *t, int max, int *n, int *eacces, char *why, size_t wn)
{
    return cpm_read_table_aged(dir, t, max, n, eacces, why, wn, NULL);
}

int cpm_read_table_aged(const char *dir, float *t, int max, int *n, int *eacces, char *why, size_t wn, double *age_s)
{
    ssize_t tbytes;
    if (eacces) *eacces = 0;
    *n = 0;
    tbytes = cpm_read_pm(dir, t, (size_t)max * sizeof(float), age_s);
    if (tbytes < 0) {
        if (errno == ENOENT || errno == ENOTDIR) snprintf(why, wn, "needs the ryzen_smu driver (%s)", dir);
        else { snprintf(why, wn, "pm_table not readable"); if (eacces && (errno == EACCES || errno == EPERM)) *eacces = 1; }
        return -1;
    }
    *n = (int)((size_t)tbytes / sizeof(float));
    return 0;
}

int cpm_read_dir(const char *dir, unsigned *ver, int *codename, float *t, int max, int *n, int *eacces, char *why, size_t wn)
{
    if (eacces) *eacces = 0;
    *n = 0;
    if (cpm_read_header(dir, ver, codename, why, wn) != 0) return -1;
    return cpm_read_table(dir, t, max, n, eacces, why, wn);
}

int cpm_load(const char *dir, int ncore, cpm_vals *out, char *why, size_t wn)
{
    float t[1024];
    unsigned ver;
    int cn, n;
    memset(out, 0, sizeof *out);
    if (cpm_read_header(dir, &ver, &cn, why, wn) != 0) return -1;
    if (cpm_gate(ver, ncore, why, wn) != 0) return -1;            /* before any pm_table read */
    if (cpm_read_table(dir, t, 1024, &n, NULL, why, wn) != 0) return -1;
    return cpm_decode(ver, t, n, ncore, out, why, wn);
}

int cpm_load_fabric(const char *dir, cpm_vals *out, char *why, size_t wn)
{
    float t[1024];
    unsigned ver;
    int cn, n;
    memset(out, 0, sizeof *out);
    if (cpm_read_header(dir, &ver, &cn, why, wn) != 0) return -1;
    if (cpm_gate_fabric(ver, cn, why, wn) != 0) return -1;       /* before any pm_table read */
    if (cpm_read_table(dir, t, 1024, &n, NULL, why, wn) != 0) return -1;
    return cpm_decode_fabric(ver, cn, t, n, out, why, wn);
}

const char *cpm_report_dir(char *why, size_t wn)
{
    const char *d = getenv("SRS_RSMU_DIR"), *t = getenv("SRS_TESTING");
    if (t && !strcmp(t, "1") && cpm_test_roots_safe(why, wn)) return NULL;   /* review M-13: test mode never reads a real /sys path */
    if (d && *d) return d;
    if ((t && *t) || getenv("SRS_TEST_PRIVATE_BUS") || getenv("SRS_TEST_ALIGN_DUMP") || getenv("SRS_TEST_SYSFS_ROOT") ||
        getenv("SRS_BURNERD_SOCKET")) {
        snprintf(why, wn, "test mode: the real CPU is never read");
        return NULL;
    }
    return RSMU_REAL;
}
