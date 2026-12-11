/* tests/cpu_mon_unit.c - cpu_mon.c, the CPU monitor sample and its [cpu-monitor] page (SRS 4.0, chain C task 4), on made-up
 * folders: a made-up /sys (3 cores) under a scratch root and a made-up ryzen_smu folder. Nothing real is read.
 *
 *   dist/test/cpu-mon-unit        (make test-cpu-see runs it)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_mon.h"
#include "cpu_smu.h"
#include "sec.h"
#include "tjson.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 1e-3)

/* the report goes through sec_core.c's text output; its section registry is not part of this test */
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1],
               sec_bus[1], sec_siv[1];

static char root[200], pmd[260];

/* task 9: cpu_mon.c asks SRS's GPU service (cpu_hwread_client.c -> gpu_tune.c's gtune_bd_send) for a pm_table this user cannot
   open. This unit has no service and does not link gpu_tune.c: a stand-in that records the request and gives stub_reply (NULL =
   "no socket", as gtune_bd_send's -1) */
int gtune_bd_send(const char *sock, const char *req, int wait_ms, char **reply);
static const char *stub_reply;
static char stub_req[200];
int gtune_bd_send(const char *sock, const char *req, int wait_ms, char **reply)
{
    (void)sock; (void)wait_ms;
    snprintf(stub_req, sizeof stub_req, "%s", req);
    *reply = stub_reply ? strdup(stub_reply) : NULL;
    return stub_reply ? 0 : -1;
}

static void put(const char *rel, const char *text)   /* under root, parents created */
{
    char p[600], *s;
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", root, rel);
    for (s = p + strlen(root) + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(p, 0755); *s = '/'; }
    if ((f = fopen(p, "w"))) { fputs(text, f); fputc('\n', f); fclose(f); }
}

static void mkcpu(int n, const char *cur, const char *rank, const char *highest)
{
    char p[200];
    snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/core_id", n);               put(p, (char[]){ (char)('0' + n), 0 });
    snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/physical_package_id", n);   put(p, "0");
    snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/topology/die_id", n);                put(p, "0");
    snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", n);       if (cur) put(p, cur);
    snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/cpufreq/amd_pstate_prefcore_ranking", n); if (rank) put(p, rank);
    snprintf(p, sizeof p, "sys/devices/system/cpu/cpu%d/cpufreq/amd_pstate_highest_perf", n);     if (highest) put(p, highest);
}

static void mktree(void)
{
    mkcpu(0, "5000000", "231", "166");
    mkcpu(1, "4000000", NULL, "190");
    mkcpu(2, "800000", NULL, NULL);
    put("sys/devices/system/cpu/cpu0/cpufreq/energy_performance_preference", "balance_performance");
    put("sys/devices/system/cpu/cpu0/cpufreq/scaling_driver", "amd-pstate-epp");
    put("sys/class/hwmon/hwmon3/name", "k10temp");
    put("sys/class/hwmon/hwmon3/temp1_label", "Tctl");
    put("sys/class/hwmon/hwmon3/temp1_input", "63000");
}

/* PLATYPUS: cpu_pm.c keeps a table for 1 s (at most one real read a second). A test that changes a made-up table says so, so
   the next read is of the new table (cpm_read_limit_reset works in test mode only) */
static void pm_fresh(void)
{
    const char *o = getenv("SRS_TESTING");
    char keep[16] = "";
    int had = o != NULL;
    if (o) snprintf(keep, sizeof keep, "%s", o);
    setenv("SRS_TESTING", "1", 1);
    cpm_read_limit_reset();
    if (had) setenv("SRS_TESTING", keep, 1); else unsetenv("SRS_TESTING");
}

static void mkpm(float t[1024])   /* the made-up ryzen_smu folder: sentinel values at the map's indexes */
{
    char p[400];
    FILE *f;
    unsigned ver = 0x540104;
    int i;
    for (i = 0; i < 1024; i++) t[i] = -777.0f;
    t[2] = 142; t[3] = 53; t[8] = 108; t[9] = 49; t[10] = 90; t[11] = 71; t[61] = 161; t[62] = 72; t[63] = 73;
    t[52] = 1.052f; t[57] = 1.057f; t[268] = 1.268f; t[271] = 1.271f; t[275] = 1.275f; t[70] = 2000; t[74] = 1500; t[78] = 3000;
    for (i = 0; i < 8; i++) { t[301 + i] = 1.0f + i / 100.0f; t[309 + i] = 40.0f + i; t[325 + i] = 4.5f + i / 10.0f; t[317 + i] = 4.7f + i / 10.0f; }
    mkdir(pmd, 0755);
    snprintf(p, sizeof p, "%s/pm_table", pmd);         if ((f = fopen(p, "wb"))) { fwrite(t, 4, 1024, f); fclose(f); }
    pm_fresh();
    snprintf(p, sizeof p, "%s/pm_table_version", pmd); if ((f = fopen(p, "wb"))) { fwrite(&ver, 4, 1, f); fclose(f); }
    snprintf(p, sizeof p, "%s/codename", pmd);         if ((f = fopen(p, "w"))) { fputs("20\n", f); fclose(f); }
    pm_fresh();
}

static char *render(const cpm_sample *s)
{
    char *buf = NULL;
    size_t n = 0;
    srs_out o;
    FILE *f = open_memstream(&buf, &n);
    memset(&o, 0, sizeof o);
    so_text_init(&o, f);
    cpm_render_monitor(&o, s, NULL);
    fclose(f);
    return buf;
}

static int line_has(const char *text, const char *key, const char *want)   /* some line with key also has want */
{
    char *c = strdup(text), *l, *sv = NULL;
    int hit = 0;
    for (l = strtok_r(c, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv))
        if (strstr(l, key) && strstr(l, want)) hit = 1;
    free(c);
    return hit;
}
static int line_with(const char *text, const char *key)
{
    char *c = strdup(text), *l, *sv = NULL;
    int hit = 0;
    for (l = strtok_r(c, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv)) if (strstr(l, key)) hit = 1;
    free(c);
    return hit;
}

#define UNCHK "(not checked on a real CPU yet)"
#define NOTREAD "not read (waits for a check on a real CPU)"
#define ALLCONF "ppt_limit,ppt,tdc_limit,tdc,edc_limit,edc,thm_limit"

static void t_cpm_limiter(void)
{
    double a[4] = { 100, 60, 70, 80 }, b[4] = { 94, 90, 10, 50 }, c[4] = { -1, -1, -1, -1 }, d[4] = { 80, 97, 97, 96 },
           e[4] = { -1, 30, 99, 99 }, f[4] = { 95, 10, 10, 10 };
    CHECK(cpm_limiter(a) == CPM_LIM_PPT, "t_cpm_limiter: {100, 60, 70, 80} gives PPT");
    CHECK(cpm_limiter(b) == CPM_LIM_NONE, "t_cpm_limiter: {94, 90, 10, 50} gives NONE");
    CHECK(cpm_limiter(c) == CPM_LIM_UNKNOWN, "t_cpm_limiter: all -1 gives UNKNOWN");
    CHECK(cpm_limiter(d) == CPM_LIM_TDC, "t_cpm_limiter: the highest use wins (TDC 97 over THM 96)");
    CHECK(cpm_limiter(e) == CPM_LIM_EDC, "t_cpm_limiter: a tie goes to the first in PPT, TDC, EDC, THM order (EDC over THM)");
    CHECK(cpm_limiter(f) == CPM_LIM_PPT, "t_cpm_limiter: 95 % names the limiter");
}

/* fix round 1 (review I-4), C-1 commit 2026-12-07: ONE rule for "Held back by": green only with all four limits read AND checked; the report,
   the Expert item and the window's band all call cpm_held_back. The four limit rows are checked now (PBO Motherboard / 89 C), so a full
   read is CLEAN without the test hook; one limit not read is PARTIAL, and a row that is not checked still stops the green line. */
static void t_cpm_held_back(void)
{
    cpm_sample s;
    float t[1024];
    char *r, b[300];
    mkpm(t);
    setenv("SRS_TESTING", "1", 1);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
    cpm_sample_read(pmd, root, &s);
    r = render(&s);
    CHECK(s.use[0] >= 0 && s.use[1] >= 0 && s.use[2] >= 0 && s.use[3] >= 0 && s.limiter == CPM_LIM_NONE, "t_cpm_held_back: all four read (no hook) and under 95 %");
    CHECK(cpm_held_back(&s, b, sizeof b) == CPM_HELD_CLEAN && strstr(b, "Not held by a power, current or temperature limit"),
          "t_cpm_held_back: ... every row checked at C-1: CLEAN, the one green line");
    CHECK(line_has(r, "Held back by", "Not held by a power, current or temperature limit"), "t_cpm_held_back: the report shows the green line");
    free(r);
    s.use[CPM_USE_TDC] = -1;
    s.limiter = CPM_LIM_NONE;
    CHECK(cpm_held_back(&s, b, sizeof b) == CPM_HELD_PARTIAL && strstr(b, "(3 of 4 read; TDC not read"), "t_cpm_held_back: one limit not read: PARTIAL, and it names it");
    {   /* review M-5: the machine-readable limiter never says "none" when only some limits were read */
        char w[80];
        CHECK(!strcmp(cpm_limiter_state(&s, w, sizeof w), "partial (3 of 4 read)"), "t_cpm_held_back (M-5): cpm_limiter_state: \"partial (3 of 4 read)\", not \"none\"");
    }
    s.use[CPM_USE_TDC] = 40;
    CHECK(cpm_held_back_with(&s, 0, b, sizeof b) == CPM_HELD_CLEAN, "t_cpm_held_back: a full read stays clean on the real rows");
}

/* (release fix 2026-12-10, C11) the owner's raw PM floats at eCLK 102 (ratio 1.0197): raw 317 = 5.0499, raw 325 = 5.1579, the real clock
   5151 (scaling_cur_freq, perf). Both clocks must come out within 0.5 % of it and of each other (the bug showed the effective clock at 5260) */
static void t_cpm_eclk_raw_c11(void)
{
    static cpm_sample s;
    double e, q;
    memset(&s, 0, sizeof s);
    s.pm_ok = 1; s.ratio = 1.0197; s.pm_clk_100 = 1;
    s.pm.chave[CPMC_CLK_REQ][0] = s.pm.chave[CPMC_CLK_EFF][0] = CPM_OK;
    s.pm.c[CPMC_CLK_REQ][0] = 5.0499f; s.pm.c[CPMC_CLK_EFF][0] = 5.1579f;
    e = cpm_core_mhz(&s, CPMC_CLK_EFF, 0); q = cpm_core_mhz(&s, CPMC_CLK_REQ, 0);
    CHECK(fabs(e / 5151.0 - 1) < 0.005, "t_cpm_eclk_raw_c11: the effective clock is within 0.5 % of the real 5151 MHz (was 5260)");
    CHECK(fabs(q / 5151.0 - 1) < 0.005, "t_cpm_eclk_raw_c11: the requested clock is within 0.5 % of the real 5151 MHz");
    CHECK(fabs(e / q - 1) < 0.005, "t_cpm_eclk_raw_c11: the two are within 0.5 % of each other on a busy core");
}

/* 4.0.1 (owner note n2 / n3): the per-core columns Requested, Power and C0 are shown only while a core has a value for them (the one
   rule, cpm_percore_shown, for the text page and the window), the page says which were left out, and the clock note explains only
   the clocks that are shown */
static int header_has(const char *r, const char *col)   /* the per-core table's heading line has this column */
{
    char *c = strdup(r), *l, *sv = NULL;
    int hit = 0;
    for (l = strtok_r(c, "\n", &sv); l; l = strtok_r(NULL, "\n", &sv))
        if (strstr(l, "Clock now (cpufreq)") && strstr(l, col)) hit = 1;
    free(c);
    return hit;
}
static void t_cpm_percore_cols(void)
{
    static cpm_sample s;
    float t[1024];
    char *r;
    int k;
    mkpm(t);
    CHECK(cpm_sample_read(pmd, root, &s) == 0 && s.pm_ok && s.ncore == 3, "t_cpm_percore_cols: the made-up table reads (3 cores)");
    /* every core has a requested clock: shown; per-core power and C0: no table has them, so never */
    CHECK(cpm_percore_shown(&s, CPM_PCOL_REQ) && !cpm_percore_shown(&s, CPM_PCOL_POWER) && !cpm_percore_shown(&s, CPM_PCOL_C0),
          "t_cpm_percore_cols: every core has a requested clock: Requested shown; Power and C0 never (no checked place in any table)");
    r = render(&s);
    CHECK(header_has(r, "Requested") && !header_has(r, "Power") && !header_has(r, "C0"), "t_cpm_percore_cols: the heading has Requested, not Power or C0");
    CHECK(line_has(r, "Core 0 (CPU 0)", "4888 MHz") && !strstr(r, "not mapped  "), "t_cpm_percore_cols: core 0's requested clock (4.7 GHz x 1.04 = 4888 MHz), no \"not mapped\" cells");
    CHECK(strstr(r, "Per-core power and C0 are not shown: no core has a value for them") && !strstr(r, "The requested clock is not shown"),
          "t_cpm_percore_cols: the page says Power and C0 were left out, and not the requested clock");
    CHECK(strstr(r, "The SMU's requested clock is worked out at a 100 MHz base clock") && strstr(r, "the SMU's effective clock is measured too"),
          "t_cpm_percore_cols: (n3) the note explains the requested clock while its column is shown");
    free(r);
    /* one core has a value: still shown, the other core's cell says why it has none */
    for (k = 0; k < s.ncore; k++) s.pm.chave[CPMC_CLK_REQ][k] = CPM_OUT_OF_RANGE;
    s.pm.chave[CPMC_CLK_REQ][1] = CPM_OK;
    CHECK(cpm_percore_shown(&s, CPM_PCOL_REQ), "t_cpm_percore_cols: one core with a requested clock: the column is shown");
    r = render(&s);
    CHECK(header_has(r, "Requested") && line_has(r, "Core 0 (CPU 0)", "out of range") && line_has(r, "Core 1 (CPU 1)", "4992 MHz"),
          "t_cpm_percore_cols: ... core 0 says out of range, core 1 has its clock (4.8 GHz x 1.04)");
    free(r);
    /* no core has a value: the column and its note go, the page says it was left out */
    s.pm.chave[CPMC_CLK_REQ][1] = CPM_NOT_MAPPED;
    CHECK(!cpm_percore_shown(&s, CPM_PCOL_REQ), "t_cpm_percore_cols: no core with a requested clock: the column is left out");
    r = render(&s);
    CHECK(!header_has(r, "Requested") && header_has(r, "Effective (SMU)") && header_has(r, "Rank"), "t_cpm_percore_cols: ... the heading has no Requested (the other columns stay)");
    CHECK(strstr(r, "The requested clock is not shown: no core has a value for it in this reading.") != NULL, "t_cpm_percore_cols: ... the page says so");
    CHECK(!strstr(r, "requested clock is worked out") && strstr(r, "the SMU's effective clock is measured too"),
          "t_cpm_percore_cols: (n3) ... and the note no longer explains the requested clock (the effective clock still is)");
    free(r);
    /* no PM table: neither SMU clock is explained */
    s.pm_ok = 0;
    r = render(&s);
    CHECK(!header_has(r, "Requested") && strstr(r, "(the PM table was not read)") && !strstr(r, "requested clock is worked out") && !strstr(r, "effective clock is measured"),
          "t_cpm_percore_cols: no PM table: no Requested column, the reason, and no SMU clock explained");
    free(r);
}

static void t_cpm_eclk(void)
{
    cpm_sample s;
    float t[1024];
    mkpm(t);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
    CHECK(cpm_sample_read(pmd, root, &s) == 0, "t_cpm_eclk: the sample reads");
    CHECK(NEAR(s.base_mhz, 104.0) && NEAR(s.ratio, 1.04), "t_cpm_eclk: base 104 MHz, ratio 1.04");
    CHECK(s.cur_mhz[0] == 5000 && s.cur_mhz[1] == 4000, "t_cpm_eclk: cur_mhz is scaling_cur_freq / 1000 and is never scaled");
    s.pm.chave[CPMC_CLK_EFF][0] = CPM_OK; s.pm.c[CPMC_CLK_EFF][0] = 5.0;
    s.pm_clk_100 = 0;
    CHECK(NEAR(cpm_core_mhz(&s, CPMC_CLK_EFF, 0), 5000.0), "t_cpm_eclk: pm_clk_100 = 0 shows the table's figure as it is");
    cpm_sample_read(pmd, root, &s);
    CHECK(s.pm_clk_100 == 1 && NEAR(cpm_core_mhz(&s, CPMC_CLK_EFF, 0), 4500.0), "t_cpm_eclk: (release fix C11) index 325, the effective clock, is measured and already real MHz: 4.5 GHz shows 4500 MHz at eCLK 104 (never x 1.04)");
    s.pm.chave[CPMC_CLK_REQ][0] = CPM_OK; s.pm.c[CPMC_CLK_REQ][0] = 4.5;
    CHECK(NEAR(cpm_core_mhz(&s, CPMC_CLK_REQ, 0), 4680.0), "t_cpm_eclk: index 317, the requested clock, is on the 100 MHz basis (C-1): 4.5 GHz shows x 1.04 = 4680 MHz");
    s.pm.chave[CPMC_CLK_EFF][0] = CPM_OK; s.pm.c[CPMC_CLK_EFF][0] = 5.0;
    s.pm.c[CPMC_CLK_REQ][0] = 5.0;
    s.pm_clk_100 = 1;
    CHECK(NEAR(cpm_core_mhz(&s, CPMC_CLK_REQ, 0), 5200.0) && NEAR(cpm_core_mhz(&s, CPMC_CLK_EFF, 0), 5000.0),
          "t_cpm_eclk: 5.0 GHz: the requested clock x 1.04 = 5200 MHz, the effective clock as it is, 5000 MHz");
    CHECK(cpmc_per_100(CPMC_CLK_REQ) == 1 && cpmc_per_100(CPMC_CLK_EFF) == 0, "t_cpm_eclk: the basis is per field (cpmc_per_100: requested 1, effective 0)");
    s.pm.c[CPMC_CLK_EFF][0] = 0.0;
    CHECK(cpm_core_mhz(&s, CPMC_CLK_EFF, 0) < 0, "t_cpm_eclk: a resting core (0) has no clock");
    CHECK(cpm_core_mhz(&s, CPMC_VOLT, 0) < 0, "t_cpm_eclk: only the effective clock column has MHz");
}

static void t_cpm_unchecked_mark(void)
{
    cpm_sample s;
    float t[1024];
    char *r;
    mkpm(t);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
    cpm_sample_read(pmd, root, &s);
    r = render(&s);
    CHECK(line_has(r, cpm_field_by_key(0x540104, "vddcr_soc")->label, UNCHK), "t_cpm_unchecked_mark: a MAPPED (checked 0) field has the mark");
    CHECK(line_has(r, cpm_field_by_key(0x540104, "vddcr_soc")->label, "1.052"), "t_cpm_unchecked_mark: ... and its value");
    CHECK(line_with(r, cpm_field_by_key(0x540104, "vcore")->label) && !line_has(r, cpm_field_by_key(0x540104, "vcore")->label, UNCHK),
          "t_cpm_unchecked_mark: a checked field has no mark");
    CHECK(!line_has(r, cpm_field_by_key(0x540104, "hotspot")->label, UNCHK), "t_cpm_unchecked_mark: the hotspot (checked) has no mark");
    free(r);
}

/* C-1 commit 2026-12-07: the limit rows are confirmed (no hook needed); VDDP (BIOS Auto, nothing to compare) is NOT, and a field the
   decoder marked CPM_NOT_READ still says "not read (waits for a check on a real CPU)" in the report */
static void t_cpm_provisional_not_read(void)
{
    cpm_sample s;
    float t[1024];
    char *r;
    int i;
    const char *keys[] = { "ppt_limit", "ppt", "tdc_limit", "tdc", "edc_limit", "edc", "thm_limit" };
    const char *want[] = { "142", "53", "108", "49", "161", "72", "90" };
    mkpm(t);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
    setenv("SRS_TESTING", "1", 1);
    cpm_sample_read(pmd, root, &s);
    r = render(&s);
    for (i = 0; i < 7; i++) {
        char m[160];
        const cpm_field *f = cpm_field_by_key(0x540104, keys[i]);
        snprintf(m, sizeof m, "t_cpm_c1_confirmed: %s shows %s, no \"not read\", no unchecked mark (prov 0, checked 1)", keys[i], want[i]);
        CHECK(f && f->prov == 0 && f->checked == 1 && f->alt_index == -1 && line_has(r, f->label, want[i]) && !line_has(r, f->label, NOTREAD) && !line_has(r, f->label, UNCHK), m);
    }
    CHECK(line_has(r, cpm_field_by_key(0x540104, "hotspot")->label, "71") && !strcmp(cpm_field_by_key(0x540104, "hotspot")->label, "THM (the SMU's own reading)"),
          "t_cpm_c1_confirmed: index 11 is labelled THM (the SMU's own reading) (4.0.1, owner note n1: was \"THM / Tctl\")");
    /* 4.0.1 (owner note n1): two temperatures, each named by its source - the limit line is k10temp's Tctl, the PM row the SMU's own */
    CHECK(line_has(r, "Temperature (k10temp Tctl, THM limit)", " of ") && !strstr(r, "THM / Tctl") && !strstr(r, "(THM, Tctl)") &&
          strstr(r, "compares k10temp's Tctl") && strstr(r, "a second Tctl reading, from the SMU itself"),
          "t_cpm_c1_confirmed: the limit line says k10temp Tctl, the PM row says the SMU's own reading, and the note explains both (n1)");
    CHECK(!line_has(r, "Held back by", "not known"), "t_cpm_c1_confirmed: \"Held back by\" knows its limits now");
    CHECK(cpm_cfield_by_key(0x540104, "clk_req") && cpm_cfield_by_key(0x540104, "clk_req")->index0 == 317 &&
          cpm_cfield_by_key(0x540104, "clk_eff")->index0 == 325, "t_cpm_c1_confirmed: clk_req = 317+i, clk_eff = 325+i");
    CHECK(s.pm.c[CPMC_CLK_REQ][1] > 4.79 && s.pm.c[CPMC_CLK_REQ][1] < 4.81 && s.pm.c[CPMC_CLK_EFF][1] > 4.59 && s.pm.c[CPMC_CLK_EFF][1] < 4.61,
          "t_cpm_c1_confirmed: the decoder reads 317+i into clk_req and 325+i into clk_eff");
    /* VDDP: mapped, NOT unlocked (BIOS Auto): still the unchecked mark, never silently confirmed; a hook cannot unlock it either */
    CHECK(cpm_field_by_key(0x540104, "cldo_vddp")->checked == 0 && cpm_field_by_key(0x540104, "cldo_vddp")->prov == 0 &&
          line_has(r, cpm_field_by_key(0x540104, "cldo_vddp")->label, UNCHK), "t_cpm_vddp_unchecked: VDDP still says \"not checked on a real CPU yet\"");
    free(r);
    /* the not-read state of a field the decoder could not give (a provisional row of a future table does this): the report says so */
    s.pm.have[CPMF_CLDO_VDDP] = CPM_NOT_READ;
    r = render(&s);
    CHECK(line_has(r, cpm_field_by_key(0x540104, "cldo_vddp")->label, NOTREAD) && !strstr(r, "1.268"),
          "t_cpm_vddp_unchecked: a field in the CPM_NOT_READ state still reads \"not read (waits for a check on a real CPU)\", with no number");
    free(r);
    t[3] = 142;   /* PPT at its limit */
    mkpm(t); { FILE *f; char p[300]; snprintf(p, sizeof p, "%s/pm_table", pmd); t[3] = 142; if ((f = fopen(p, "wb"))) { fwrite(t, 4, 1024, f); fclose(f); } pm_fresh(); }
    cpm_sample_read(pmd, root, &s);
    r = render(&s);
    CHECK(s.limiter == CPM_LIM_PPT && strstr(r, "Held back by") && line_has(r, "Held back by", "PPT (142 of 142 W)"),
          "t_cpm_c1_confirmed: PPT 142 of 142 W gives \"Held back by: PPT (142 of 142 W)\"");
    free(r);
}

static void t_cpm_thm_from_tctl(void)
{
    cpm_sample s;
    float t[1024];
    mkpm(t);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CPUSEE_CONFIRMED", ALLCONF, 1);
    cpm_sample_read(pmd, root, &s);
    CHECK(NEAR(s.tctl, 63.0), "t_cpm_thm_from_tctl: Tctl is read from k10temp (63 C)");
    CHECK(NEAR(s.use[CPM_USE_THM], 63.0 / 90 * 100), "t_cpm_thm_from_tctl: THM use = Tctl 63 / limit 90, not index 11 (71)");
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
}

static void t_cpm_out_of_range_shown(void)
{
    cpm_sample s;
    float t[1024];
    FILE *f;
    char p[300], *r;
    mkpm(t);
    t[3] = 9999;   /* PPT out of its range */
    snprintf(p, sizeof p, "%s/pm_table", pmd);
    if ((f = fopen(p, "wb"))) { fwrite(t, 4, 1024, f); fclose(f); }
    pm_fresh();
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CPUSEE_CONFIRMED", ALLCONF, 1);
    cpm_sample_read(pmd, root, &s);
    r = render(&s);
    CHECK(line_has(r, cpm_field_by_key(0x540104, "ppt")->label, "out of range"), "t_cpm_out_of_range_shown: the field reads \"out of range\"");
    CHECK(!strstr(r, "9999") && !line_has(r, cpm_field_by_key(0x540104, "ppt")->label, "not mapped"), "t_cpm_out_of_range_shown: never a number, never \"not mapped\"");
    CHECK(s.use[CPM_USE_PPT] < 0 && s.limiter == CPM_LIM_NONE, "t_cpm_out_of_range_shown: its use is -1 and the limiter ignores it");
    free(r);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
}

static void t_cpm_no_driver(void)
{
    cpm_sample s;
    char *r, none[300];
    snprintf(none, sizeof none, "%s/nodriver", root);
    CHECK(cpm_sample_read(none, root, &s) == 0, "t_cpm_no_driver: the cpufreq rows still count as read");
    CHECK(!s.pm_ok && strstr(s.pm_why, "needs the ryzen_smu driver"), "t_cpm_no_driver: pm_ok 0, \"needs the ryzen_smu driver\"");
    r = render(&s);
    CHECK(strstr(r, "needs the ryzen_smu driver") && !strstr(r, "142") && !strstr(r, "1.271"), "t_cpm_no_driver: the page says so and shows no SMU number");
    CHECK(strstr(r, "5000") != NULL, "t_cpm_no_driver: the cpufreq clock still shows (5000 MHz)");
    free(r);
}

static void t_cpm_not_readable(void)
{
    cpm_sample s;
    char p[300], *r;
    float t[1024];
    if (getuid() == 0) { printf("  skip  t_cpm_not_readable: root can read a mode-0000 file\n"); return; }
    mkpm(t);
    snprintf(p, sizeof p, "%s/pm_table", pmd);
    chmod(p, 0); pm_fresh();
    cpm_sample_read(pmd, root, &s);
    CHECK(!s.pm_ok && !s.pm_via_service && strstr(s.pm_why, "pm_table not readable as this user"), "t_cpm_not_readable: \"pm_table not readable as this user\"");
    CHECK(strstr(s.pm_why, "service") != NULL, "t_cpm_not_readable: ... plus the service's reason");
    r = render(&s);
    CHECK(strstr(r, "pm_table not readable as this user") != NULL, "t_cpm_not_readable: the page shows it");
    free(r);
    chmod(p, 0644); pm_fresh();
}

/* task 9: pm_table not readable as this user -> the table through SRS's GPU service (the stand-in above), decoded as usual */
static void t_cpm_via_service(void)
{
    cpm_sample s;
    char p[300], *r, *ans;
    float t[1024];
    const unsigned char *b = (const unsigned char *)t;
    size_t i, k;
    if (getuid() == 0) { printf("  skip  t_cpm_via_service: root can read a mode-0000 file\n"); return; }
    mkpm(t);
    ans = malloc(426 * 8 + 300);
    k = (size_t)sprintf(ans, "{\"ok\":true,\"result\":{\"version\":\"0x00540104\",\"codename\":20,\"n\":426,\"floats\":\"");
    for (i = 0; i < 426 * 4; i++) k += (size_t)sprintf(ans + k, "%02X", b[i]);
    sprintf(ans + k, "\",\"age_ms\":250}}");
    snprintf(p, sizeof p, "%s/pm_table", pmd);
    chmod(p, 0); pm_fresh();
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_BURNERD_SOCKET", "/nonexistent/srs-test.sock", 1);   /* a test socket (the stand-in answers; nothing real) */
    stub_reply = ans;
    cpm_sample_read(pmd, root, &s);
    CHECK(!strcmp(stub_req, "{\"method\":\"cpu_pm_read\"}\n"), "t_cpm_via_service: the request is {\"method\":\"cpu_pm_read\"}, nothing else");
    CHECK(s.pm_ok && s.pm_via_service && !strcmp(s.pm_why, "read through SRS's GPU service"), "t_cpm_via_service: decoded, via the service");
    CHECK(s.pm.have[CPMF_VDDCR_SOC] == CPM_OK && NEAR(s.pm.v[CPMF_VDDCR_SOC], 1.052) && NEAR(s.pm_age_s, 0.25),
          "t_cpm_via_service: VDDCR_SOC 1.052 from the service's table, its age 0.25 s");
    r = render(&s);
    CHECK(strstr(r, "read through the SRS service") != NULL, "t_cpm_via_service: the page says where the table came from");
    free(r);
    stub_reply = "{\"ok\":false,\"error\":\"unknown method: cpu_pm_read (this srs-burnerd knows status, ... and cpu_co_read)\",\"code\":\"bad-request\"}";
    cpm_sample_read(pmd, root, &s);
    CHECK(!s.pm_ok && strstr(s.pm_why, "older one that cannot read the PM table; it is replaced at its next start"), "t_cpm_via_service: an older service: said, nothing shown");
    stub_reply = "{\"ok\":true,\"result\":{\"version\":\"0x00540104\",\"codename\":20,\"n\":426,\"floats\":\"zz\",\"age_ms\":0}}";
    cpm_sample_read(pmd, root, &s);
    CHECK(!s.pm_ok && strstr(s.pm_why, "does not understand"), "t_cpm_via_service: a broken table text: not understood, nothing shown");
    stub_reply = NULL;
    unsetenv("SRS_BURNERD_SOCKET");
    cpm_sample_read(pmd, root, &s);
    CHECK(!s.pm_ok && strstr(s.pm_why, "test mode: no test socket named"), "t_cpm_via_service: a test without a test socket: nothing asked");
    unsetenv("SRS_TESTING");
    free(ans);
    chmod(p, 0644); pm_fresh();
}

static void t_cpm_rank_fallback(void)
{
    cpm_sample s;
    float t[1024];
    mkpm(t);
    cpm_sample_read(pmd, root, &s);
    CHECK(s.ncore == 3, "t_cpm_rank_fallback: 3 made-up cores");
    CHECK(s.rank[0] == 231, "t_cpm_rank_fallback: the prefcore ranking when there is one");
    CHECK(s.rank[1] == 190, "t_cpm_rank_fallback: amd_pstate_highest_perf when there is no ranking");
    CHECK(s.rank[2] == -1, "t_cpm_rank_fallback: neither gives -1 (shown \"-\")");
    CHECK(!strcmp(s.epp, "balance_performance") && !strcmp(s.driver, "amd-pstate-epp"), "t_cpm_rank_fallback: EPP and driver");
}

static void t_cpm_json_shape(void)
{
    cpm_sample s;
    float t[1024];
    char *j, w[64];
    const char *v;
    int n;
    mkpm(t);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CPUSEE_CONFIRMED", ALLCONF, 1);
    cpm_sample_read(pmd, root, &s);
    j = cpm_sample_json(&s, NULL);
    CHECK(j != NULL, "t_cpm_json_shape: built"); if (getenv("DBG")) puts(j);
    v = tj_key(j, "limiter");
    CHECK(v && tj_text(v, w, sizeof w) && !strcmp(w, "none"), "t_cpm_json_shape: key limiter (\"none\")");
    v = tj_key(j, "cores");
    CHECK(v && tj_at(v, 2) && !tj_at(v, 3), "t_cpm_json_shape: cores[] has 3 elements");
    v = tj_key(tj_at(tj_key(j, "cores"), 0), "mhz");
    CHECK(v && tj_num(v, &n) && n == 4500, "t_cpm_json_shape: cores[0].mhz = 4500 (index 325 = 4.5 GHz, the effective clock, already real MHz: release fix C11)");
    v = tj_key(tj_at(tj_key(j, "fields"), 0), "checked");
    CHECK(v != NULL, "t_cpm_json_shape: fields[0].checked");
    v = tj_key(tj_at(tj_key(j, "fields"), 3), "state");
    CHECK(v && tj_text(v, w, sizeof w) && !strcmp(w, "ok"), "t_cpm_json_shape: the fabric clocks are read (fields[3].state ok)");
    CHECK(strchr(j, ',') != NULL && !strstr(j, "nan") && !strstr(j, "inf"), "t_cpm_json_shape: no nan / inf");
    free(j);
    unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
}

int main(void)
{
    char tmpl[] = "/tmp/cpu-mon-unit-XXXXXX";
    char *d = mkdtemp(tmpl);
    if (!d) return 2;
    snprintf(root, sizeof root, "%s/root", d);
    snprintf(pmd, sizeof pmd, "%s/rsmu", d);
    mkdir(root, 0755);
    setenv("SRS_BASE_CLOCK_MHZ", "104", 1);
    mktree();
    t_cpm_limiter();
    t_cpm_held_back();
    t_cpm_eclk();
    t_cpm_eclk_raw_c11();
    t_cpm_percore_cols();
    t_cpm_unchecked_mark();
    t_cpm_provisional_not_read();
    t_cpm_thm_from_tctl();
    t_cpm_out_of_range_shown();
    t_cpm_no_driver();
    t_cpm_not_readable();
    t_cpm_via_service();
    t_cpm_rank_fallback();
    t_cpm_json_shape();
    { char c[400]; snprintf(c, sizeof c, "chmod -R u+rwX %s; rm -rf %s", d, d); if (system(c)) {} }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
