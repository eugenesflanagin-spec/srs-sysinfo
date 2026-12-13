/* tests/cpu_pm_unit.c - cpu_pm.c, the PM table map and reader (SRS 4.0, chain C tasks 2 and 3), on made-up tables and folders.
 *
 *   dist/test/cpu-pm-unit PATH-TO-fake-sysfs.so PATH-TO-tests/fixtures/pm-540104-sentinel.py      (make test-cpu-see runs it so)
 *
 * SAFETY: every folder is a scratch folder (mkdtemp). The real-driver test runs this program again with the shim preloaded;
 * the shim refuses and logs (BLOCKED) any open of the real /sys/kernel/ryzen_smu_drv. Nothing real is read.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_pm.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 1e-4)

static const char *shim_so;
static char scratch[200];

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

static void put(const char *dir, const char *name, const void *b, size_t n)
{
    char p[400];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if ((f = fopen(p, "wb"))) { fwrite(b, 1, n, f); fclose(f); }
    pm_fresh();
}

static void t_cpm_known(void)
{
    float t[1024] = { 0 };
    cpm_vals v;
    char why[200] = "";
    int i, rc;
    t[2] = 140; t[3] = 55.5f; t[11] = 61.2f; t[271] = 1.25f; t[275] = 1.2f;
    for (i = 0; i < 8; i++) { t[301 + i] = 1.0f + i / 100.0f; t[309 + i] = 40.0f + i; t[317 + i] = 4.9f + i / 10.0f; t[325 + i] = 4.5f + i / 10.0f; }
    rc = cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why);
    CHECK(rc == 0, "t_cpm_known: decodes 0x540104 with 8 cores");
    CHECK(v.have[CPMF_PPT_LIMIT] == CPM_OK && NEAR(v.v[CPMF_PPT_LIMIT], 140), "t_cpm_known: PPT limit (2)");
    CHECK(v.have[CPMF_PPT] == CPM_OK && NEAR(v.v[CPMF_PPT], 55.5), "t_cpm_known: PPT now (3)");
    CHECK(v.have[CPMF_HOTSPOT] == CPM_OK && NEAR(v.v[CPMF_HOTSPOT], 61.2), "t_cpm_known: hotspot (11)");
    CHECK(v.have[CPMF_VCORE] == CPM_OK && NEAR(v.v[CPMF_VCORE], 1.25), "t_cpm_known: VCORE (271)");
    CHECK(v.have[CPMF_VID] == CPM_OK && NEAR(v.v[CPMF_VID], 1.2), "t_cpm_known: VID (275)");
    CHECK(v.ncore == 8, "t_cpm_known: ncore");
    CHECK(v.chave[CPMC_VOLT][0] == CPM_OK && NEAR(v.c[CPMC_VOLT][0], 1.0), "t_cpm_known: core 0 voltage (301)");
    CHECK(v.chave[CPMC_TEMP][0] == CPM_OK && NEAR(v.c[CPMC_TEMP][0], 40.0), "t_cpm_known: core 0 temperature (309)");
    CHECK(v.chave[CPMC_CLK_EFF][0] == CPM_OK && NEAR(v.c[CPMC_CLK_EFF][0], 4.5), "t_cpm_known: core 0 effective clock (325, C-1)");
    CHECK(v.chave[CPMC_CLK_EFF][7] == CPM_OK && NEAR(v.c[CPMC_CLK_EFF][7], 4.5 + 0.7), "t_cpm_known: core 7 effective clock (332)");
    CHECK(v.chave[CPMC_CLK_REQ][0] == CPM_OK && NEAR(v.c[CPMC_CLK_REQ][0], 4.9) && v.chave[CPMC_CLK_REQ][7] == CPM_OK && NEAR(v.c[CPMC_CLK_REQ][7], 5.6), "t_cpm_known: requested clock (317..324, clk_req, C-1)");
}

static void t_cpm_range(void)
{
    float t[1024] = { 0 };
    cpm_vals v;
    char why[200] = "";
    t[3] = -5; t[11] = 900; t[271] = 9;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == -1, "t_cpm_range: refused");
    CHECK(!strcmp(why, "PM table values out of range (layout differs)"), "t_cpm_range: the words");
}

static void t_cpm_version(void)
{
    float t[1024] = { 0 };
    cpm_vals v;
    char why[200] = "";
    CHECK(cpm_decode(0x540108, t, 1024, 8, &v, why, sizeof why) == -1, "t_cpm_version: 0x540108 refused");
    CHECK(!strcmp(why, "not known for PM table version 0x540108 (only 0x540104, Zen 4 desktop, is checked)"), "t_cpm_version: the words");
}

static void t_cpm_cores(void)
{
    float t[1024] = { 0 };
    cpm_vals v;
    char why[200] = "";
    CHECK(cpm_decode(0x540104, t, 1024, 9, &v, why, sizeof why) == -1, "t_cpm_cores: 9 cores refused");
    CHECK(!strcmp(why, "not known for 9 cores with this table (its per-core lists have 8 places)"), "t_cpm_cores: the words");
    CHECK(cpm_decode(0x540104, t, 100, 8, &v, why, sizeof why) == -1 && !strcmp(why, "pm_table too short"), "t_cpm_cores: a short table");
}

static void t_cpm_rest_zero(void)
{
    float t[1024] = { 0 };
    cpm_vals v;
    char why[200] = "";
    int i;
    t[3] = 20;
    for (i = 0; i < 8; i++) t[325 + i] = 4.5f;
    t[325 + 7] = 0.0f;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0, "t_cpm_rest_zero: decodes");
    CHECK(v.chave[CPMC_CLK_EFF][7] == CPM_OK && v.c[CPMC_CLK_EFF][7] == 0.0, "t_cpm_rest_zero: clock 0.0 is valid, value 0");
}

static void t_cpm_read_dir(void)
{
    char d[260], none[260], why[200] = "";
    float t[1024] = { 0 }, back[1024];
    unsigned ver = 0, v = 0x540104;
    int cn = 0, n = 0, eacc = 0, rc;
    t[3] = 12.5f;
    snprintf(d, sizeof d, "%s/a", scratch);
    mkdir(d, 0755);
    put(d, "pm_table", t, sizeof t);
    put(d, "pm_table_version", &v, 4);
    put(d, "codename", "20\n", 3);
    rc = cpm_read_dir(d, &ver, &cn, back, 1024, &n, &eacc, why, sizeof why);
    CHECK(rc == 0 && ver == 0x540104 && cn == 20 && n == 1024 && NEAR(back[3], 12.5), "t_cpm_read_dir: version, codename and table read");
    snprintf(none, sizeof none, "%s/none", scratch);
    rc = cpm_read_dir(none, &ver, &cn, back, 1024, &n, &eacc, why, sizeof why);
    CHECK(rc == -1 && !strcmp(why, "needs the ryzen_smu driver (")  == 0 && strstr(why, "needs the ryzen_smu driver (") == why &&
          strstr(why, none) && eacc == 0, "t_cpm_read_dir: a missing folder needs the driver");
    if (geteuid() != 0) {
        char p[300];
        snprintf(p, sizeof p, "%s/pm_table", d);
        chmod(p, 0); pm_fresh();
        rc = cpm_read_dir(d, &ver, &cn, back, 1024, &n, &eacc, why, sizeof why);
        CHECK(rc == -1 && !strcmp(why, "pm_table not readable") && eacc == 1, "t_cpm_read_dir: mode 0000 pm_table is not readable, eacces 1");
        chmod(p, 0644); pm_fresh();
    }
}

static void t_cpm_fabric_gate(void)
{
    float t[1024] = { 0 };
    cpm_vals v, w;
    char why[200] = "";
    t[70] = 2000; t[74] = 3000; t[78] = 3000;
    CHECK(cpm_decode(0x540108, t, 1024, 16, &w, why, sizeof why) == -1, "t_cpm_fabric_gate: the core decode refuses 0x540108");
    memset(&v, 0, sizeof v);
    CHECK(cpm_decode_fabric(0x540108, 20, t, 1024, &v, why, sizeof why) == 0, "t_cpm_fabric_gate: fabric accepts 0x540108 (16 cores)");
    CHECK(v.have[CPMF_FCLK] == CPM_OK && NEAR(v.v[CPMF_FCLK], 2000) && NEAR(v.v[CPMF_UCLK], 3000) && NEAR(v.v[CPMF_MCLK], 3000), "t_cpm_fabric_gate: FCLK / UCLK / MCLK");
    CHECK(v.have[CPMF_VCORE] == CPM_NOT_MAPPED, "t_cpm_fabric_gate: nothing else filled");
    memset(&v, 0, sizeof v);
    CHECK(cpm_decode_fabric(0, 20, t, 1024, &v, why, sizeof why) == 0, "t_cpm_fabric_gate: version 0 with codename 20");
    CHECK(cpm_decode_fabric(0, 99, t, 1024, &v, why, sizeof why) == -1 &&
          !strcmp(why, "PM table layout not known (codename 99, version 0x000000)"), "t_cpm_fabric_gate: unknown codename, the words");
    CHECK(cpm_decode_fabric(0x540104, 20, t, 50, &v, why, sizeof why) == -1 && !strcmp(why, "pm_table too short"), "t_cpm_fabric_gate: too short");
    t[78] = 1500;
    CHECK(cpm_decode_fabric(0x540104, 20, t, 1024, &v, why, sizeof why) == -1 &&
          !strcmp(why, "PM table values out of range (layout differs)"), "t_cpm_fabric_gate: UCLK / MCLK not coupled");
    t[74] = 1500;
    CHECK(cpm_decode_fabric(0x540104, 20, t, 1024, &v, why, sizeof why) == 0, "t_cpm_fabric_gate: UCLK = MCLK is fine");
}

static void t_cpm_report_dir_test_mode(void)
{
    char why[200] = "";
    const char *d;
    unsetenv("SRS_RSMU_DIR");
    setenv("SRS_TESTING", "1", 1);
    d = cpm_report_dir(why, sizeof why);
    CHECK(d == NULL && !strcmp(why, "test mode: the real CPU is never read"), "t_cpm_report_dir_test_mode: NULL without SRS_RSMU_DIR");
    setenv("SRS_RSMU_DIR", "/nonexistent-made-up", 1);
    d = cpm_report_dir(why, sizeof why);
    CHECK(d && !strcmp(d, "/nonexistent-made-up"), "t_cpm_report_dir_test_mode: SRS_RSMU_DIR wins");
    unsetenv("SRS_RSMU_DIR");
    unsetenv("SRS_TESTING");
    setenv("SRS_BURNERD_SOCKET", "/x", 1);
    CHECK(cpm_report_dir(why, sizeof why) == NULL, "t_cpm_report_dir_test_mode: a test marker also refuses");
    unsetenv("SRS_BURNERD_SOCKET");
}


/* ---- task 3: the researched rows ---- */

static const char *sentinel_py;
static char sent_dir[260];
static float sent[CPM_NFLOAT];
static int sent_n;

/* the sentinels of tests/fixtures/pm-540104-sentinel.py, by id (the indices are the note's; the values are the fixture's) */
static const struct { int id; double val; } want_plain[] = {   /* checked and MAPPED rows: through cpm_get */
    { CPMF_HOTSPOT, 61.0 }, { CPMF_FCLK, 2000.0 }, { CPMF_UCLK, 1500.0 }, { CPMF_MCLK, 3000.0 }, { CPMF_VCORE, 1.271 },
    { CPMF_VID, 1.275 }, { CPMF_VDDCR_SOC, 1.052 }, { CPMF_VDD_MISC, 1.057 }, { CPMF_CLDO_VDDP, 1.268 },
};
static const struct { int id; double c0, c1; } want_prov[] = {   /* provisional rows: cand[id][0] and [1] (NAN = no second candidate) */
    { CPMF_PPT_LIMIT, 142.0, NAN }, { CPMF_PPT, 53.0, 57.0 }, { CPMF_TDC_LIMIT, 108.0, NAN }, { CPMF_TDC, 49.0, NAN },
    { CPMF_THM_LIMIT, 90.0, NAN }, { CPMF_EDC_LIMIT, 161.0, NAN }, { CPMF_EDC, 72.0, 73.0 },
};
#define NWP ((int)(sizeof want_plain / sizeof want_plain[0]))
#define NWV ((int)(sizeof want_prov / sizeof want_prov[0]))

static int load_sentinel(void)
{
    char cmd[800], why[200];
    unsigned ver;
    int cn, eacc;
    snprintf(sent_dir, sizeof sent_dir, "%s/sentinel", scratch);
    snprintf(cmd, sizeof cmd, "python3 -I '%s' '%s'", sentinel_py ? sentinel_py : "/nonexistent", sent_dir);
    if (!sentinel_py || system(cmd) != 0) return 0;
    return cpm_read_dir(sent_dir, &ver, &cn, sent, CPM_NFLOAT, &sent_n, &eacc, why, sizeof why) == 0 && ver == 0x540104 && sent_n == CPM_NFLOAT;
}

/* the sentinel table decoded by both groups */
static int decode_sentinel(cpm_vals *v)
{
    char why[200] = "";
    if (cpm_decode(0x540104, sent, sent_n, 8, v, why, sizeof why) != 0) return 0;
    return cpm_decode_fabric(0x540104, 20, sent, sent_n, v, why, sizeof why) == 0;
}

static const cpm_field *row(int id)
{
    int n, i;
    const cpm_field *f = cpm_fields(0x540104, &n);
    for (i = 0; f && i < n; i++) if (f[i].id == id) return &f[i];
    return NULL;
}

static void hook(const char *testing, const char *confirmed)
{
    if (testing) setenv("SRS_TESTING", testing, 1); else unsetenv("SRS_TESTING");
    if (confirmed) setenv("SRS_TEST_CPUSEE_CONFIRMED", confirmed, 1); else unsetenv("SRS_TEST_CPUSEE_CONFIRMED");
}

static void t_cpm_sentinels(void)
{
    cpm_vals v;
    char msg[200];
    int i, k, n, ok, covered = 0;
    double x;
    CHECK(load_sentinel(), "t_cpm_sentinels: the fixture writes a 426-float 0x540104 folder");
    hook(NULL, NULL);
    CHECK(decode_sentinel(&v), "t_cpm_sentinels: both groups decode the sentinel table");
    for (i = 0; i < NWP; i++) {
        x = -1;
        snprintf(msg, sizeof msg, "t_cpm_sentinels: id %d decodes its own sentinel %g", want_plain[i].id, want_plain[i].val);
        CHECK(cpm_get(&v, want_plain[i].id, &x) == CPM_OK && NEAR(x, want_plain[i].val), msg);
    }
    for (i = 0; i < NWV; i++) {
        int id = want_prov[i].id;
        x = -1;
        snprintf(msg, sizeof msg, "t_cpm_sentinels: C-1 confirmed id %d reads its own index's sentinel %g through cpm_get (no second candidate)", id, want_prov[i].c0);
        CHECK(cpm_get(&v, id, &x) == CPM_OK && NEAR(x, want_prov[i].c0) && row(id)->alt_index == -1, msg);
    }
    CHECK(NEAR(v.v[CPMF_PPT_LIMIT], 142.0) && v.have[CPMF_PPT_LIMIT] == CPM_OK && NEAR(v.v[CPMF_PPT], 53.0) && v.have[CPMF_PPT] == CPM_OK,
          "t_cpm_sentinels: the legacy v[] of PPT limit (2) and PPT (3) as Task 2 decodes them");
    for (k = 0, ok = 1; k < 8; k++)
        ok &= v.chave[CPMC_VOLT][k] == CPM_OK && NEAR(v.c[CPMC_VOLT][k], 1.301 + k / 1000.0) &&
              v.chave[CPMC_TEMP][k] == CPM_OK && NEAR(v.c[CPMC_TEMP][k], 40.5 + k) &&
              v.chave[CPMC_CLK_EFF][k] == CPM_OK && NEAR(v.c[CPMC_CLK_EFF][k], 4.325 + k / 1000.0) &&
              v.chave[CPMC_CLK_REQ][k] == CPM_OK && NEAR(v.c[CPMC_CLK_REQ][k], 4.317 + k / 1000.0);
    CHECK(ok, "t_cpm_sentinels: the per-core lists 301 / 309 / 317 (clk_req) / 325 (clk_eff) (8 places each) decode their sentinels");
    /* every row of the map is one of the checked ids above */
    {
        const cpm_field *f = cpm_fields(0x540104, &n);
        for (i = 0; f && i < n; i++) {
            for (k = 0; k < NWP; k++) if (want_plain[k].id == f[i].id) covered++;
            for (k = 0; k < NWV; k++) if (want_prov[k].id == f[i].id) covered++;
        }
        CHECK(f && n == CPMF_N && covered == CPMF_N, "t_cpm_sentinels: every id has one row and every row is checked here");
    }
}

static void t_cpm_mapped_rows(void)
{
    static const struct { int id; const char *key, *label; int index; const char *src; } m[] = {
        { CPMF_VDDCR_SOC, "vddcr_soc", "SoC voltage (VDDCR_SOC)", 52,
          "ZenStates-Core Hardware/PowerTable.cs:309@869b7e8 (0xD0, SVI3 SoC rail, measured); "
          "ZenSMU crates/zensmu-core/src/ops/pm_table/layouts.rs:214@e5ebbd4 (0x0D0)" },
        { CPMF_VDD_MISC, "vdd_misc", "VDD_MISC voltage", 57,
          "ZenStates-Core Hardware/PowerTable.cs:309@869b7e8 (0xE4, SVI3 MISC rail, measured); "
          "ZenSMU crates/zensmu-core/src/ops/pm_table/layouts.rs:214@e5ebbd4 (0x0E4)" },
        { CPMF_CLDO_VDDP, "cldo_vddp", "CLDO VDDP voltage", 268,
          "ZenStates-Core Hardware/PowerTable.cs:309@869b7e8 (0x430); ZenSMU layouts.rs:214@e5ebbd4 (0x430)" },
    };
    float t[1024] = { 0 };
    cpm_vals v;
    char why[200] = "", msg[200];
    int i;
    double x;
    t[3] = 20; t[271] = 1.25f; t[52] = 1.234f; t[57] = 1.092f; t[268] = 0.9f;
    hook(NULL, NULL);
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0, "t_cpm_mapped_rows: decodes");
    for (i = 0; i < 3; i++) {
        const cpm_field *f = row(m[i].id);
        snprintf(msg, sizeof msg, "t_cpm_mapped_rows: %s row: key, label, V, index %d, 0.5..1.6, checked 0, not provisional, the sources", m[i].key, m[i].index);
        CHECK(f && !strcmp(f->key, m[i].key) && !strcmp(f->label, m[i].label) && !strcmp(f->unit, "V") && f->index == m[i].index &&
              f->lo == 0.5 && f->hi == 1.6 && f->checked == 0 && f->prov == 0 && f->alt_index == -1 && !strcmp(f->source, m[i].src), msg);
        x = -1;
        snprintf(msg, sizeof msg, "t_cpm_mapped_rows: %s is CPM_OK through cpm_get", m[i].key);
        CHECK(cpm_get(&v, m[i].id, &x) == CPM_OK && NEAR(x, t[m[i].index]), msg);
    }
    t[52] = 2.5f;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0 && cpm_get(&v, CPMF_VDDCR_SOC, &x) == CPM_OUT_OF_RANGE,
          "t_cpm_mapped_rows: VDDCR_SOC 2.5 V is out of range, the table is not refused");
}

/* C-1 confirmation commit (2026-12-07, Ryzen 7 7800X3D): the seven limit / value rows are no longer provisional. cpm_get gives their
   numbers with no hook; the unlock mechanism (prov, alt_index, SRS_TEST_CPUSEE_CONFIRMED) is kept for the next table but 0x540104 has
   no provisional row left, so the hook can change nothing here (the CPM_NOT_READ state itself is tested in cpu_mon_unit.c) */
static void t_cpm_provisional_hidden(void)
{
    cpm_vals v;
    char msg[200];
    int i, n, k, bad = 0;
    double x;
    const cpm_field *f;
    hook(NULL, NULL);
    CHECK(sent_n == CPM_NFLOAT && decode_sentinel(&v), "t_cpm_c1_unlocked: the sentinel table decodes");
    for (i = 0; i < NWV; i++) {
        f = row(want_prov[i].id);
        x = -12345;
        snprintf(msg, sizeof msg, "t_cpm_c1_unlocked: %s is confirmed (prov 0, checked 1, alt_index -1, the C-1 result in source) and reads its value", f ? f->key : "?");
        CHECK(f && f->prov == 0 && f->checked == 1 && f->alt_index == -1 && strstr(f->source, "C-1 2026-12-07") &&
              cpm_get(&v, want_prov[i].id, &x) == CPM_OK && NEAR(x, want_prov[i].c0), msg);
    }
    CHECK(v.have[CPMF_TDC_LIMIT] == CPM_OK && v.have[CPMF_TDC] == CPM_OK && v.have[CPMF_THM_LIMIT] == CPM_OK &&
          v.have[CPMF_EDC_LIMIT] == CPM_OK && v.have[CPMF_EDC] == CPM_OK && NEAR(v.v[CPMF_TDC], 49) && NEAR(v.v[CPMF_EDC], 72),
          "t_cpm_c1_unlocked: have[] / v[] carry the unlocked rows");
    f = cpm_fields(0x540104, &n);
    for (k = 0; f && k < n; k++) if (f[k].prov) bad++;
    CHECK(f && !bad, "t_cpm_c1_unlocked: no provisional row is left on 0x540104");
    f = row(CPMF_CLDO_VDDP);
    CHECK(f && f->checked == 0 && f->prov == 0 && strstr(f->source, "C-1") == NULL, "t_cpm_c1_unlocked: VDDP is NOT unlocked (BIOS Auto, nothing to compare): checked 0");
    CHECK(!strcmp(row(CPMF_HOTSPOT)->label, "THM (the SMU's own reading)"), "t_cpm_c1_unlocked: index 11 is labelled THM (the SMU's own reading) (4.0.1, n1)");
    CHECK(cpm_field_state(0x540104, CPMF_PPT) == CPM_OK && cpm_field_state(0x540104, CPMF_EDC) == CPM_OK && cpm_field_state(0x540104, CPMF_THM_LIMIT) == CPM_OK,
          "t_cpm_c1_unlocked: cpm_field_state says CPM_OK before any table is read");
}

/* the hook (SRS_TESTING=1 + SRS_TEST_CPUSEE_CONFIRMED) has nothing to unlock any more; it must change nothing, in either direction */
static void t_cpm_provisional_unlock(void)
{
    cpm_vals v;
    double x;
    CHECK(sent_n == CPM_NFLOAT && decode_sentinel(&v), "t_cpm_provisional_unlock: the sentinel table decodes");
    hook("1", "ppt=7,edc=63,tdc_limit");
    x = -1; CHECK(cpm_get(&v, CPMF_PPT, &x) == CPM_OK && NEAR(x, 53), "t_cpm_provisional_unlock: ppt=7 changes nothing: the value is index 3's");
    x = -1; CHECK(cpm_get(&v, CPMF_EDC, &x) == CPM_OK && NEAR(x, 72), "t_cpm_provisional_unlock: edc=63 changes nothing: the value is index 62's");
    x = -1; CHECK(cpm_get(&v, CPMF_VDDCR_SOC, &x) == CPM_OK && NEAR(x, 1.052), "t_cpm_provisional_unlock: a MAPPED key in the hook changes nothing");
    CHECK(NEAR(v.v[CPMF_PPT], 53), "t_cpm_provisional_unlock: the legacy v[PPT] stays index 3's");
    hook(NULL, NULL);
    x = -1; CHECK(cpm_get(&v, CPMF_PPT, &x) == CPM_OK && NEAR(x, 53), "t_cpm_provisional_unlock: no hook: the same values");
}

/* review M-13: the test switch refuses to work when SRS_RSMU_DIR (or a link to it) is the REAL /sys, with a message */
static void t_cpm_hook_refuses_real_sys(void)
{
    cpm_vals v;
    double x;
    char why[300] = "", link[300];
    const char *d;
    CHECK(sent_n == CPM_NFLOAT && decode_sentinel(&v), "t_cpm_hook_refuses_real_sys: the sentinel table decodes");
    hook("1", "ppt_limit,tdc_limit");
    setenv("SRS_RSMU_DIR", "/sys/kernel/ryzen_smu_drv", 1);
    CHECK(cpm_test_roots_safe(why, sizeof why) == -1 && strstr(why, "real"), "t_cpm_hook_refuses_real_sys: SRS_RSMU_DIR = the real driver folder: refused, with the reason");
    x = -1; CHECK(cpm_get(&v, CPMF_PPT_LIMIT, &x) == CPM_OK && NEAR(x, 142), "t_cpm_hook_refuses_real_sys: ... and the confirmed PPT limit reads on its own, hook or not");
    setenv("SRS_TESTING", "1", 1);
    d = cpm_report_dir(why, sizeof why);
    CHECK(d == NULL && strstr(why, "never"), "t_cpm_hook_refuses_real_sys: test mode: cpm_report_dir will not name the real folder");
    snprintf(link, sizeof link, "%s/to-sys", scratch);
    if (!symlink("/sys/kernel", link)) {   /* a link to the real /sys is the same thing */
        setenv("SRS_RSMU_DIR", link, 1);
        CHECK(cpm_test_roots_safe(why, sizeof why) == -1, "t_cpm_hook_refuses_real_sys: a link to /sys/kernel: refused too");
    }
    setenv("SRS_RSMU_DIR", scratch, 1);
    CHECK(cpm_test_roots_safe(why, sizeof why) == 0, "t_cpm_hook_refuses_real_sys: a made-up folder: the switches are allowed");
    unsetenv("SRS_RSMU_DIR");
    hook(NULL, NULL);
}

static void t_cpm_no_unlock_outside_tests(void)
{
    cpm_vals v;
    double x;
    CHECK(sent_n == CPM_NFLOAT && decode_sentinel(&v), "t_cpm_no_unlock_outside_tests: the sentinel table decodes");
    hook(NULL, "ppt=7,edc=63,tdc_limit,tdc,thm_limit,edc_limit,ppt_limit,cldo_vddp");
    CHECK(row(CPMF_CLDO_VDDP)->checked == 0 && row(CPMF_CLDO_VDDP)->prov == 0, "t_cpm_no_unlock_outside_tests: no hook marks VDDP checked (the map is a flag in the row, not a switch)");
    x = -1; CHECK(cpm_get(&v, CPMF_PPT, &x) == CPM_OK && NEAR(x, 53), "t_cpm_no_unlock_outside_tests: no SRS_TESTING: PPT is index 3's, the hook does nothing");
    hook("0", "ppt=7,tdc_limit");
    x = -1; CHECK(cpm_get(&v, CPMF_PPT, &x) == CPM_OK && NEAR(x, 53), "t_cpm_no_unlock_outside_tests: SRS_TESTING=0: the same");
    hook("yes", "ppt=7,tdc_limit");
    x = -1; CHECK(cpm_get(&v, CPMF_PPT, &x) == CPM_OK && NEAR(x, 53), "t_cpm_no_unlock_outside_tests: SRS_TESTING=yes: the same");
    hook(NULL, NULL);
}

static void t_cpm_unmapped_version(void)
{
    static const char *const none[] = { "tjmax", "fmax", "pbo_scalar", "thm", "soc_power", "soc_current", "vddio_mem", NULL };
    float t[1024] = { 0 };
    cpm_vals v;
    char why[200] = "", msg[200];
    int i, bad = 0;
    double x = -12345;
    const cpm_field *f;
    for (i = 0; none[i]; i++) {
        snprintf(msg, sizeof msg, "t_cpm_unmapped_version: cpm_field_by_key(\"%s\") is NULL", none[i]);
        CHECK(cpm_field_by_key(0x540104, none[i]) == NULL, msg);
    }
    CHECK(cpm_field_by_key(0x540108, "ppt") == NULL && cpm_field_by_key(0, "fclk") == NULL, "t_cpm_unmapped_version: no row for another version");
    f = cpm_field_by_key(0x540104, "edc");
    CHECK(f && f->id == CPMF_EDC && f->index == 62 && f->alt_index == -1, "t_cpm_unmapped_version: by key: edc = 62 (C-1), no second candidate");
    f = cpm_field_by_key(0x540104, "ppt");
    CHECK(f && f->id == CPMF_PPT && f->index == 3 && f->alt_index == -1, "t_cpm_unmapped_version: by key: ppt = 3 (C-1), no second candidate");
    memset(&v, 0, sizeof v);
    hook("1", "ppt,edc,tdc_limit");
    for (i = 0; i < CPMF_N; i++) if (cpm_get(&v, i, &x) != CPM_NOT_MAPPED) bad++;
    CHECK(!bad && x == -12345, "t_cpm_unmapped_version: nothing decoded: every id CPM_NOT_MAPPED and no number (also with the hook)");
    CHECK(cpm_get(&v, CPMF_N, &x) == CPM_NOT_MAPPED && cpm_get(&v, -1, &x) == CPM_NOT_MAPPED, "t_cpm_unmapped_version: ids outside the list");
    t[70] = 2000; t[74] = 1500; t[78] = 3000; t[52] = 1.2f; t[62] = 50;
    memset(&v, 0, sizeof v);
    CHECK(cpm_decode_fabric(0x540108, 20, t, 1024, &v, why, sizeof why) == 0, "t_cpm_unmapped_version: fabric decodes 0x540108");
    x = -12345;
    CHECK(cpm_get(&v, CPMF_VDDCR_SOC, &x) == CPM_NOT_MAPPED && cpm_get(&v, CPMF_EDC, &x) == CPM_NOT_MAPPED && x == -12345,
          "t_cpm_unmapped_version: 0x540108: VDDCR_SOC and EDC are CPM_NOT_MAPPED, never a number");
    CHECK(cpm_get(&v, CPMF_FCLK, &x) == CPM_OK && NEAR(x, 2000), "t_cpm_unmapped_version: 0x540108: FCLK (its own gate) is read");
    hook(NULL, NULL);
}

static void t_cpm_sources(void)
{
    int n, i, bad = 0;
    const cpm_field *f = cpm_fields(0x540104, &n);
    const cpm_cfield *c;
    for (i = 0; f && i < n; i++)
        if (!f[i].source || !*f[i].source || !(f[i].lo < f[i].hi) || f[i].index < 0 || f[i].index >= CPM_NFLOAT ||
            !(f[i].alt_index == -1 || (f[i].alt_index >= 0 && f[i].alt_index < CPM_NFLOAT)) || !f[i].key || !*f[i].key) {
            printf("        row %s\n", f[i].key ? f[i].key : "?");
            bad++;
        }
    CHECK(f && n > 0 && !bad, "t_cpm_sources: every field row: a source, lo < hi, index < 426, alt_index -1 or < 426");
    c = cpm_cfields(0x540104, &n);
    for (i = 0, bad = 0; c && i < n; i++)
        if (!c[i].source || !*c[i].source || !(c[i].lo < c[i].hi) || c[i].index0 < 0 || c[i].index0 + CPM_MAXC > CPM_NFLOAT ||
            c[i].alt_index != -1 || c[i].prov != 0) bad++;
    CHECK(c && n == CPMC_N && !bad, "t_cpm_sources: every per-core row: a source, lo < hi, its 8 places < 426, not provisional");
}

/* a valid base table: VCORE / PPT / hotspot fine */
static void base_table(float *t)
{
    memset(t, 0, 1024 * sizeof *t);
    t[3] = 55.5f; t[11] = 61.2f; t[271] = 1.25f; t[275] = 1.2f;
}

static void t_cpm_limit_ranges(void)
{
    static const struct { int id; double hi; } L[] = { { CPMF_PPT_LIMIT, 1000 }, { CPMF_TDC_LIMIT, 1000 }, { CPMF_EDC_LIMIT, 1000 }, { CPMF_THM_LIMIT, 115 } };
    float t[1024];
    cpm_vals v;
    char why[200] = "", msg[200];
    int i;
    double x;
    for (i = 0; i < 4; i++) {
        const cpm_field *f = row(L[i].id);
        snprintf(msg, sizeof msg, "t_cpm_limit_ranges: %s: lo 0 (exclusive), hi %g", f ? f->key : "?", L[i].hi);
        CHECK(f && f->lo == 0 && f->hi == L[i].hi, msg);
    }
    hook("1", "ppt_limit,tdc_limit,edc_limit,thm_limit");
    base_table(t);
    t[2] = 1000; t[8] = 1000; t[61] = 1000; t[10] = 115;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0, "t_cpm_limit_ranges: 1000 / 1000 / 1000 / 115 decodes");
    for (i = 0; i < 4; i++) {
        x = -1;
        snprintf(msg, sizeof msg, "t_cpm_limit_ranges: id %d at its hi (inclusive) is CPM_OK", L[i].id);
        CHECK(cpm_get(&v, L[i].id, &x) == CPM_OK && NEAR(x, L[i].hi), msg);
    }
    /* integrator ruling (D's research): a public 7950X3D dump shows TDC / EDC limits of 1000.000 A under the BIOS "Motherboard"
       PBO setting, so 1000 A is in range and just above it is not; the TDC / EDC values keep 0 .. 500 A */
    {   /* the real 7800X3D table under "Motherboard" (2026-12-10): 0x447A0001 = 1000.00006, one float step above 1000.0f */
        unsigned w = 0x447A0001u;
        memcpy(&t[2], &w, 4); memcpy(&t[8], &w, 4); memcpy(&t[61], &w, 4);
        CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0, "t_cpm_limit_ranges: 0x447A0001 limits decode");
        for (i = 0; i < 3; i++) {
            x = -1;
            snprintf(msg, sizeof msg, "t_cpm_limit_ranges: id %d at 0x447A0001 (1000.00006, the SMU's own 1000) is CPM_OK", L[i].id);
            CHECK(cpm_get(&v, L[i].id, &x) == CPM_OK && NEAR(x, 1000), msg);
        }
    }
    t[8] = 1000.5f; t[61] = 1000.5f;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0 && cpm_get(&v, CPMF_TDC_LIMIT, &x) == CPM_OUT_OF_RANGE &&
          cpm_get(&v, CPMF_EDC_LIMIT, &x) == CPM_OUT_OF_RANGE, "t_cpm_limit_ranges: TDC / EDC limit 1000.5 A is out of range");
    {
        const cpm_field *tv = row(CPMF_TDC), *ev = row(CPMF_EDC);
        CHECK(tv && ev && tv->hi == 500 && ev->hi == 500, "t_cpm_limit_ranges: the TDC / EDC values stay 0 .. 500 A");
    }
    t[2] = 162; t[8] = 120; t[61] = 180; t[10] = 89;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0, "t_cpm_limit_ranges: BIOS-style 162 W / 120 A / 180 A / 89 C decodes");
    x = -1; CHECK(cpm_get(&v, CPMF_PPT_LIMIT, &x) == CPM_OK && NEAR(x, 162), "t_cpm_limit_ranges: PPT limit 162 W");
    x = -1; CHECK(cpm_get(&v, CPMF_TDC_LIMIT, &x) == CPM_OK && NEAR(x, 120), "t_cpm_limit_ranges: TDC limit 120 A");
    x = -1; CHECK(cpm_get(&v, CPMF_EDC_LIMIT, &x) == CPM_OK && NEAR(x, 180), "t_cpm_limit_ranges: EDC limit 180 A");
    x = -1; CHECK(cpm_get(&v, CPMF_THM_LIMIT, &x) == CPM_OK && NEAR(x, 89), "t_cpm_limit_ranges: THM limit 89 C");
    hook(NULL, NULL);
}

static void t_cpm_limit_one_out(void)
{
    float t[1024];
    cpm_vals v;
    char why[200] = "";
    double x;
    hook("1", "ppt_limit,tdc_limit,edc_limit,thm_limit");
    base_table(t);
    t[2] = 5000; t[8] = 120; t[61] = 180; t[10] = 89;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0, "t_cpm_limit_one_out: PPT limit 5000: cpm_decode returns 0");
    CHECK(cpm_get(&v, CPMF_PPT_LIMIT, &x) == CPM_OUT_OF_RANGE, "t_cpm_limit_one_out: PPT limit 5000 is CPM_OUT_OF_RANGE");
    CHECK(cpm_get(&v, CPMF_TDC_LIMIT, &x) == CPM_OK && cpm_get(&v, CPMF_EDC_LIMIT, &x) == CPM_OK && cpm_get(&v, CPMF_THM_LIMIT, &x) == CPM_OK &&
          cpm_get(&v, CPMF_VCORE, &x) == CPM_OK && cpm_get(&v, CPMF_HOTSPOT, &x) == CPM_OK, "t_cpm_limit_one_out: the others stay CPM_OK");
    CHECK(v.have[CPMF_PPT_LIMIT] == CPM_OUT_OF_RANGE, "t_cpm_limit_one_out: the legacy have[] is out of range too (3.2 shows no limit)");
    t[2] = 0;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0 && cpm_get(&v, CPMF_PPT_LIMIT, &x) == CPM_OUT_OF_RANGE &&
          v.have[CPMF_PPT_LIMIT] == CPM_OUT_OF_RANGE, "t_cpm_limit_one_out: PPT limit 0 is CPM_OUT_OF_RANGE (> 0)");
    t[2] = 5;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0 && v.have[CPMF_PPT_LIMIT] == CPM_OK && NEAR(v.v[CPMF_PPT_LIMIT], 5),
          "t_cpm_limit_one_out: PPT limit 5 W is valid now (lo widened from 10 to > 0)");
    t[2] = 162; t[10] = 0;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0 && cpm_get(&v, CPMF_THM_LIMIT, &x) == CPM_OUT_OF_RANGE &&
          cpm_get(&v, CPMF_PPT_LIMIT, &x) == CPM_OK, "t_cpm_limit_one_out: THM limit 0 alone is out of range");
    t[10] = 89; t[3] = 0;
    hook("1", "ppt");
    x = -1;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0 && cpm_get(&v, CPMF_PPT, &x) == CPM_OK && x == 0,
          "t_cpm_limit_one_out: PPT value 0 stays valid (only the limits are > 0)");
    hook(NULL, NULL);
}

static void t_cpm_whole_table_rule(void)
{
    float t[1024];
    cpm_vals v;
    char why[200] = "";
    base_table(t);
    t[3] = -5; t[11] = 900; t[271] = 9;
    t[2] = 162; t[8] = 120; t[61] = 180; t[10] = 89; t[52] = 1.2f;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == -1 && !strcmp(why, "PM table values out of range (layout differs)"),
          "t_cpm_whole_table_rule: VCORE, PPT and hotspot all invalid: refused (good limits do not save it)");
    base_table(t);
    t[2] = 5000; t[8] = 0; t[61] = 900; t[10] = 200; t[9] = -1; t[62] = -1; t[63] = -1; t[7] = -1;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0, "t_cpm_whole_table_rule: every limit out of range alone: not refused");
    base_table(t);
    t[3] = -5; t[271] = 9; t[52] = 9; t[57] = 9; t[268] = 9;
    CHECK(cpm_decode(0x540104, t, 1024, 8, &v, why, sizeof why) == 0, "t_cpm_whole_table_rule: two of the three (and the MAPPED rows) invalid: not refused");
}

/* M1: header, gate, then the table - an unknown layout never opens pm_table (no SMU transfer) */
static void t_cpm_load_order(void)
{
    char d[300], p[400], why[200] = "";
    float t[1024] = { 0 };
    unsigned v1 = 0x540108, v2 = 0x540104, v3 = 0x530001, ver = 1;
    int cn = 0;
    cpm_vals v;
    t[3] = 20; t[271] = 1.25f; t[70] = 2000; t[74] = 1500; t[78] = 3000;
    snprintf(d, sizeof d, "%s/order", scratch);
    mkdir(d, 0755);
    put(d, "pm_table", t, sizeof t);
    put(d, "pm_table_version", &v1, 4);
    put(d, "codename", "20\n", 3);
    CHECK(cpm_read_header(d, &ver, &cn, why, sizeof why) == 0 && ver == 0x540108 && cn == 20, "t_cpm_load_order: the header reader: version and codename");
    snprintf(p, sizeof p, "%s/none", scratch);
    CHECK(cpm_read_header(p, &ver, &cn, why, sizeof why) == -1 && strstr(why, "needs the ryzen_smu driver (") == why,
          "t_cpm_load_order: the header reader without a folder: needs the driver");
    CHECK(cpm_load(p, 8, &v, why, sizeof why) == -1 && strstr(why, "needs the ryzen_smu driver (") == why,
          "t_cpm_load_order: cpm_load without a folder: needs the driver");
    if (geteuid() == 0) { printf("  skip  t_cpm_load_order: the mode-0000 cases (running as root)\n"); return; }
    snprintf(p, sizeof p, "%s/pm_table", d);
    chmod(p, 0); pm_fresh();
    CHECK(cpm_read_header(d, &ver, &cn, why, sizeof why) == 0 && ver == 0x540108, "t_cpm_load_order: the header reader does not open pm_table (mode 0000)");
    CHECK(cpm_load(d, 8, &v, why, sizeof why) == -1 &&
          !strcmp(why, "not known for PM table version 0x540108 (only 0x540104, Zen 4 desktop, is checked)"),
          "t_cpm_load_order: unknown version + unreadable pm_table: \"not known\" first (pm_table never opened)");
    put(d, "pm_table_version", &v2, 4);
    CHECK(cpm_load(d, 9, &v, why, sizeof why) == -1 && !strcmp(why, "not known for 9 cores with this table (its per-core lists have 8 places)"),
          "t_cpm_load_order: 9 cores + unreadable pm_table: \"not known for 9 cores\" first");
    CHECK(cpm_load(d, 8, &v, why, sizeof why) == -1 && !strcmp(why, "pm_table not readable"),
          "t_cpm_load_order: a known layout: then \"pm_table not readable\"");
    put(d, "pm_table_version", &v3, 4);
    put(d, "codename", "99\n", 3);
    CHECK(cpm_load_fabric(d, &v, why, sizeof why) == -1 && !strcmp(why, "PM table layout not known (codename 99, version 0x530001)"),
          "t_cpm_load_order: fabric: unknown layout + unreadable pm_table: \"layout not known\" first");
    put(d, "pm_table_version", &v2, 4);
    put(d, "codename", "20\n", 3);
    CHECK(cpm_load_fabric(d, &v, why, sizeof why) == -1 && !strcmp(why, "pm_table not readable"), "t_cpm_load_order: fabric, a known layout: then not readable");
    chmod(p, 0644); pm_fresh();
    CHECK(cpm_load(d, 8, &v, why, sizeof why) == 0 && v.have[CPMF_VCORE] == CPM_OK && NEAR(v.v[CPMF_VCORE], 1.25), "t_cpm_load_order: readable: cpm_load decodes");
    memset(&v, 0, sizeof v);
    CHECK(cpm_load_fabric(d, &v, why, sizeof why) == 0 && NEAR(v.v[CPMF_UCLK], 1500), "t_cpm_load_order: readable: cpm_load_fabric decodes");
}

static void t_cpm_read_file(void)
{
    char d[300], b[64] = "";
    ssize_t n;
    snprintf(d, sizeof d, "%s/rf", scratch);
    mkdir(d, 0755);
    put(d, "drv_version", "0.1.7\n", 6);
    n = cpm_read_file(d, "drv_version", b, sizeof b - 1);
    CHECK(n == 6 && !memcmp(b, "0.1.7\n", 6), "t_cpm_read_file: reads a ryzen_smu attribute");
    errno = 0;
    CHECK(cpm_read_file(d, "nope", b, sizeof b) == -1 && errno == ENOENT, "t_cpm_read_file: a missing one: -1, ENOENT");
}

/* a read error ends the file, as fread did in 3.2: a pm_table that opens but cannot be read (here a folder: EISDIR) is a short
   table ("pm_table too short"), not an unreadable one */
static void t_cpm_read_error(void)
{
    char d[300], p[400], why[200] = "";
    unsigned v1 = 0x540104;
    float t[16];
    int n = -1, eacc = -1;
    cpm_vals v;
    snprintf(d, sizeof d, "%s/rerr", scratch);
    mkdir(d, 0755);
    snprintf(p, sizeof p, "%s/pm_table", d);
    mkdir(p, 0755);
    put(d, "pm_table_version", &v1, 4);
    put(d, "codename", "20\n", 3);
    CHECK(cpm_read_file(d, "pm_table", t, sizeof t) == 0, "t_cpm_read_error: a read error after the open: 0 bytes, not -1");
    CHECK(cpm_read_table(d, t, 16, &n, &eacc, why, sizeof why) == 0 && n == 0 && eacc == 0, "t_cpm_read_error: the table reader: 0 floats");
    CHECK(cpm_load(d, 8, &v, why, sizeof why) == -1 && !strcmp(why, "pm_table too short"), "t_cpm_read_error: cpm_load: \"pm_table too short\" (3.2's words)");
    CHECK(cpm_load_fabric(d, &v, why, sizeof why) == -1 && !strcmp(why, "pm_table too short"), "t_cpm_read_error: cpm_load_fabric: \"pm_table too short\"");
}

/* child: runs under the shim */
static int real_child(void)
{
    char why[200] = "";
    float t[1024];
    unsigned ver;
    int cn, n, eacc = 0, rc;
    cpm_vals v;
    rc = cpm_read_dir("/sys/kernel/ryzen_smu_drv", &ver, &cn, t, 1024, &n, &eacc, why, sizeof why);
    if (rc != -1) return 1;
    if (cpm_read_table("/sys/kernel/ryzen_smu_drv", t, 1024, &n, &eacc, why, sizeof why) != -1) return 1;
    if (cpm_load("/sys/kernel/ryzen_smu_drv", 8, &v, why, sizeof why) != -1) return 1;
    if (cpm_read_file("/sys/kernel/ryzen_smu_drv", "pm_table", t, sizeof t) != -1) return 1;
    return 0;
}

/* ---- review I-2 (owner's PLATYPUS rule): at most one real PM-table read a second PER USER, across processes ---- */
static void wtable(const char *dir, float v)   /* a made-up table, written without touching the limiter */
{
    char p[400];
    float t[426];
    FILE *f;
    int i;
    for (i = 0; i < 426; i++) t[i] = (float)i * 0.25f;
    t[0] = v;
    snprintf(p, sizeof p, "%s/pm_table", dir);
    if ((f = fopen(p, "wb"))) { fwrite(t, sizeof t[0], 426, f); fclose(f); }
}

/* child: one or two reads of DIR through the limiter, in production mode (SRS_TESTING unset) */
static int pm_child(const char *dir, int twice)
{
    unsigned char b[2048];
    float f0;
    double age = -1;
    ssize_t n = cpm_read_pm(dir, b, sizeof b, &age);
    int e = errno;
    if (n < 0) { printf("rc=-1 errno=%d mode=%s\n", e, cpm_limiter_mode()); return 0; }
    memcpy(&f0, b, 4);
    printf("val=%g age_ms=%d mode=%s", f0, (int)(age * 1000), cpm_limiter_mode());
    if (twice) {   /* the table changes between the two reads; the limiter must still hand back the first */
        float g;
        wtable(dir, 99.0f);
        n = cpm_read_pm(dir, b, sizeof b, &age);
        memcpy(&g, b, 4);
        printf(" second=%g", g);
    }
    printf("\n");
    return 0;
}

/* run self --pm-child DIR [--twice] with XDG_RUNTIME_DIR=xdg (NULL = unset); the one output line */
static void run_child(const char *xdg, const char *dir, int twice, int debug, char *out, size_t on)
{
    char cmd[1600], self[300];
    ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
    FILE *f;
    out[0] = 0;
    if (sl < 0) return;
    self[sl] = 0;
    snprintf(cmd, sizeof cmd, "env -u SRS_TESTING -u SRS_TEST_PM_LIMIT_DIR -u SRS_TEST_CPUSEE_PM_MIN_MS -u SRS_DEBUG_PM -u XDG_RUNTIME_DIR %s%s%s %s ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 '%s' --pm-child '%s' %s 2>&1",
             xdg ? "XDG_RUNTIME_DIR='" : "", xdg ? xdg : "", xdg ? "'" : "", debug ? "SRS_DEBUG_PM=1" : "",
             self, dir, twice ? "--twice" : "");
    if ((f = popen(cmd, "r"))) {
        char l[600];
        while (fgets(l, sizeof l, f)) { if (strlen(out) + strlen(l) + 1 < on) strcat(out, l); }
        pclose(f);
    }
}

static void t_cpm_shared_limit(void)
{
    char xdg[300], d[300], line[1200], sp[400], tgt[400];
    struct stat st;
    snprintf(xdg, sizeof xdg, "%s/xdg", scratch);
    snprintf(d, sizeof d, "%s/shared-tab", scratch);
    mkdir(xdg, 0700); mkdir(d, 0700);
    chmod(xdg, 0700);
    wtable(d, 11.0f);
    run_child(xdg, d, 0, 0, line, sizeof line);
    CHECK(strstr(line, "val=11 age_ms=0") && strstr(line, "mode=shared"), "t_cpm_shared_limit: process 1: a real read (11), the shared limiter in force");
    snprintf(sp, sizeof sp, "%s/srs", xdg);
    CHECK(!stat(sp, &st) && S_ISDIR(st.st_mode) && (st.st_mode & 0777) == 0700, "t_cpm_shared_limit: the state folder $XDG_RUNTIME_DIR/srs is 0700");
    {
        DIR *dp = opendir(sp);
        struct dirent *e;
        int nf = 0, okmode = 1;
        char fp[500];
        while (dp && (e = readdir(dp))) if (!strncmp(e->d_name, "pm-read-", 8)) { nf++; snprintf(fp, sizeof fp, "%s/%s", sp, e->d_name); if (stat(fp, &st) || (st.st_mode & 0777) != 0600) okmode = 0; }
        if (dp) closedir(dp);
        CHECK(nf == 1 && okmode, "t_cpm_shared_limit: one state file for the folder, mode 0600");
    }
    wtable(d, 22.0f);   /* the table changes: only a real read can see it */
    run_child(xdg, d, 0, 0, line, sizeof line);
    CHECK(strstr(line, "val=11") && !strstr(line, "age_ms=0 "), "t_cpm_shared_limit: process 2 within the second: process 1's copy (11) with an age, not a new read");
    usleep(1100000);
    run_child(xdg, d, 0, 0, line, sizeof line);
    CHECK(strstr(line, "val=22 age_ms=0"), "t_cpm_shared_limit: process 3 after the second: a real read (22)");
    run_child(xdg, d, 1, 0, line, sizeof line);
    CHECK(strstr(line, "val=22") && strstr(line, "second=22"), "t_cpm_shared_limit: ... and inside one process the table is not read again either");
    /* a held lock longer than the wait: no read at all, never a faster one */
    {
        char fp[500];
        int fd;
        usleep(1100000);
        wtable(d, 33.0f);
        if (cpm_limit_state_path(d, fp, sizeof fp) != 0) { /* the child's state path is XDG based: build it by listing */
            DIR *dp = opendir(sp);
            struct dirent *e;
            fp[0] = 0;
            while (dp && (e = readdir(dp))) if (!strncmp(e->d_name, "pm-read-", 8)) snprintf(fp, sizeof fp, "%s/%s", sp, e->d_name);
            if (dp) closedir(dp);
        }
        fd = fp[0] ? open(fp, O_RDWR) : -1;
        CHECK(fd >= 0 && !flock(fd, LOCK_EX), "t_cpm_shared_limit: (the test holds the state lock)");
        run_child(xdg, d, 0, 0, line, sizeof line);
        CHECK(strstr(line, "rc=-1") && strstr(line, "errno=16"), "t_cpm_shared_limit: another process holds the lock for too long: no read, EBUSY (never a faster read)");
        if (fd >= 0) close(fd);
    }
    /* the fallbacks: each says so, none reads faster than once a second in the process */
    run_child("/nonexistent-runtime-dir", d, 1, 1, line, sizeof line);
    CHECK(strstr(line, "per process only") && strstr(line, "srs: PM table read limiter") && strstr(line, "second=") && !strstr(line, "second=99"),
          "t_cpm_shared_limit: XDG_RUNTIME_DIR unusable: per process only, said in a debug line, the second read in the process is the first's");
    run_child(NULL, d, 0, 0, line, sizeof line);
    CHECK(strstr(line, "per process only") && !strstr(line, "srs: PM table"), "t_cpm_shared_limit: no XDG_RUNTIME_DIR: per process only (the debug line only with SRS_DEBUG_PM=1)");
    {   /* isolation guard: the user's REAL runtime folder is never used for a made-up folder's state */
        char real[64];
        snprintf(real, sizeof real, "/run/user/%u", (unsigned)geteuid());
        if (!access(real, F_OK)) {
            run_child(real, d, 0, 1, line, sizeof line);
            CHECK(strstr(line, "per process only") && strstr(line, "never used"), "t_cpm_shared_limit: the real /run/user/UID with a made-up folder: refused, per process only (debug line says so)");
        }
    }
    {   /* a runtime folder others can write */
        char bad[300];
        snprintf(bad, sizeof bad, "%s/xdg-open", scratch);
        mkdir(bad, 0777); chmod(bad, 0777);
        run_child(bad, d, 0, 0, line, sizeof line);
        CHECK(strstr(line, "per process only"), "t_cpm_shared_limit: a runtime folder others can write: not used");
    }
    {   /* a state file that is a symlink: never followed */
        char xdg2[300], sd[400], fp[500], base[300];
        FILE *f;
        char buf[64] = "";
        snprintf(xdg2, sizeof xdg2, "%s/xdg2", scratch);
        mkdir(xdg2, 0700); chmod(xdg2, 0700);
        snprintf(sd, sizeof sd, "%s/srs", xdg2);
        mkdir(sd, 0700);
        run_child(xdg2, d, 0, 0, line, sizeof line);   /* creates the real name */
        fp[0] = 0;
        {
            DIR *dp = opendir(sd);
            struct dirent *e;
            while (dp && (e = readdir(dp))) if (!strncmp(e->d_name, "pm-read-", 8)) { snprintf(fp, sizeof fp, "%s/%s", sd, e->d_name); snprintf(base, sizeof base, "%s", e->d_name); }
            if (dp) closedir(dp);
        }
        snprintf(tgt, sizeof tgt, "%s/victim", scratch);
        if ((f = fopen(tgt, "w"))) { fputs("keep", f); fclose(f); }
        if (fp[0]) { unlink(fp); if (symlink(tgt, fp)) perror("symlink"); }
        usleep(1100000);
        run_child(xdg2, d, 0, 0, line, sizeof line);
        if ((f = fopen(tgt, "r"))) { if (!fgets(buf, sizeof buf, f)) buf[0] = 0; fclose(f); }
        CHECK(fp[0] && strstr(line, "per process only") && !strcmp(buf, "keep"), "t_cpm_shared_limit: a state file that is a symlink: not followed, not written, per process only");
    }
}

/* polish wave: store_state used to write the header (with the NEW time) before the body, so a crash in between left an old table
   that looked fresh. Now the header is made invalid first and valid last. cpm_test_store_stop_after(K) stands in for a crash after
   K of the writes (the rest never happen); another process then reads the folder: it must get a real read (22), never the old
   table (11) as fresh. Production mode (SRS_TESTING unset), a made-up runtime folder */
static void t_cpm_store_crash_safe(void)
{
    int k;
    for (k = 1; k <= 2; k++) {
        char xdg[300], d[300], line[1200], msg[200];
        unsigned char b[2048];
        double age;
        snprintf(xdg, sizeof xdg, "%s/xdg-crash%d", scratch, k);
        snprintf(d, sizeof d, "%s/crash-tab%d", scratch, k);
        mkdir(xdg, 0700); chmod(xdg, 0700); mkdir(d, 0700);
        wtable(d, 11.0f);
        run_child(xdg, d, 0, 0, line, sizeof line);
        CHECK(strstr(line, "val=11 age_ms=0"), "t_cpm_store_crash_safe: process 1 reads 11 and stores it");
        usleep(1100000);
        wtable(d, 22.0f);
        unsetenv("SRS_TESTING");
        setenv("XDG_RUNTIME_DIR", xdg, 1);
        pm_fresh();
        cpm_test_store_stop_after(k);
        cpm_read_pm(d, b, sizeof b, &age);   /* real read of 22; the store "crashes" after write number k */
        cpm_test_store_stop_after(0);
        unsetenv("XDG_RUNTIME_DIR");
        run_child(xdg, d, 0, 0, line, sizeof line);
        snprintf(msg, sizeof msg, "t_cpm_store_crash_safe: a crash after write %d of the state file: the next process reads for real (22), never serves the old 11 as fresh", k);
        CHECK(strstr(line, "val=22"), msg);
    }
}

/* polish wave: the limiter's clock keeps counting while the PC is suspended (CLOCK_BOOTTIME), as CLOCK_MONOTONIC does not, so a table
   from before a suspend is never taken for fresh. The source must not use CLOCK_MONOTONIC for the freshness time */
static void t_cpm_boottime_clock(void)
{
    FILE *f = fopen("cpu_pm.c", "r");
    char l[600];
    int mono = 0, boot = 0;
    if (f) {
        while (fgets(l, sizeof l, f)) {
            if (strstr(l, "clock_gettime(CLOCK_MONOTONIC")) mono++;
            if (strstr(l, "clock_gettime(CLOCK_BOOTTIME")) boot++;
        }
        fclose(f);
    }
    CHECK(f && mono == 0 && boot == 1, "t_cpm_boottime_clock: cpu_pm.c reads CLOCK_BOOTTIME (once) and no CLOCK_MONOTONIC for its freshness time");
}

/* the in-process limiter keeps every folder it reads (it kept one before): alternating folders cannot get past it */
static void t_cpm_many_folders(void)
{
    char a[300], b[300];
    unsigned char buf[2048];
    float f0;
    double age;
    snprintf(a, sizeof a, "%s/fold-a", scratch);
    snprintf(b, sizeof b, "%s/fold-b", scratch);
    mkdir(a, 0700); mkdir(b, 0700);
    unsetenv("XDG_RUNTIME_DIR");
    unsetenv("SRS_TESTING");
    wtable(a, 1.0f); wtable(b, 2.0f);
    cpm_read_pm(a, buf, sizeof buf, &age);
    cpm_read_pm(b, buf, sizeof buf, &age);
    wtable(a, 7.0f);
    cpm_read_pm(a, buf, sizeof buf, &age);
    memcpy(&f0, buf, 4);
    CHECK(f0 == 1.0f && age > 0, "t_cpm_many_folders: folder A, folder B, folder A again within the second: A's cached table (1), not a second real read");
}

static void t_cpm_real_blocked(void)
{
    char log[300], cmd[1200], line[400], self[300];
    ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
    FILE *f;
    int st, blocked = 0;
    snprintf(log, sizeof log, "%s/fake.log", scratch);
    if (sl < 0) { CHECK(0, "t_cpm_real_blocked: own path"); return; }
    self[sl] = 0;
    /* the BLOCKED opens this child provokes are the test's point: not for the gate's alert log (env -u FAKE_SYSFS_ALERT_LOG) */
    snprintf(cmd, sizeof cmd, "env -u FAKE_SYSFS_ALERT_LOG ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 LD_PRELOAD='%s' FAKE_SYSFS_ROOT='%s' FAKE_SYSFS_LOG='%s' '%s' --real-child",
             shim_so, scratch, log, self);
    st = system(cmd);
    CHECK(st != -1 && WIFEXITED(st) && WEXITSTATUS(st) == 0, "t_cpm_real_blocked: the reader fails on the real driver path under the shim");
    if ((f = fopen(log, "r"))) {
        while (fgets(line, sizeof line, f)) if (strstr(line, "ryzen_smu_drv") && strstr(line, "BLOCKED")) blocked = 1;
        fclose(f);
    }
    CHECK(blocked, "t_cpm_real_blocked: the fake log has a BLOCKED line (the reader uses open)");
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--real-child")) return real_child();
    if (argc > 2 && !strcmp(argv[1], "--pm-child")) return pm_child(argv[2], argc > 3 && !strcmp(argv[3], "--twice"));
    shim_so = argc > 1 ? argv[1] : NULL;
    sentinel_py = argc > 2 ? argv[2] : NULL;
    unsetenv("XDG_RUNTIME_DIR");   /* the parent keeps to its own process limiter; the children are given a made-up runtime folder */
    snprintf(scratch, sizeof scratch, "/tmp/cpu-pm-unit-XXXXXX");
    if (!mkdtemp(scratch)) { perror("mkdtemp"); return 2; }
    t_cpm_known(); t_cpm_range(); t_cpm_version(); t_cpm_cores(); t_cpm_rest_zero();
    t_cpm_read_dir(); t_cpm_fabric_gate(); t_cpm_report_dir_test_mode();
    t_cpm_sentinels(); t_cpm_mapped_rows(); t_cpm_provisional_hidden(); t_cpm_provisional_unlock(); t_cpm_hook_refuses_real_sys(); t_cpm_no_unlock_outside_tests();
    t_cpm_unmapped_version(); t_cpm_sources(); t_cpm_limit_ranges(); t_cpm_limit_one_out(); t_cpm_whole_table_rule();
    t_cpm_load_order(); t_cpm_read_file(); t_cpm_read_error();
    t_cpm_shared_limit(); t_cpm_many_folders(); t_cpm_store_crash_safe(); t_cpm_boottime_clock();
    if (shim_so) t_cpm_real_blocked(); else CHECK(0, "t_cpm_real_blocked: needs the path of fake-sysfs.so as the argument");
    { char c[300]; snprintf(c, sizeof c, "rm -rf '%s'", scratch); if (system(c)) { /* nothing to do */ } }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
