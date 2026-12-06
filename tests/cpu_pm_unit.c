/* tests/cpu_pm_unit.c - cpu_pm.c, the PM table map and reader (SRS 4.0, chain C task 2), on made-up tables and folders.
 *
 *   dist/test/cpu-pm-unit PATH-TO-fake-sysfs.so      (make test-cpu-see runs it so)
 *
 * SAFETY: every folder is a scratch folder (mkdtemp). The real-driver test runs this program again with the shim preloaded;
 * the shim refuses and logs (BLOCKED) any open of the real /sys/kernel/ryzen_smu_drv. Nothing real is read.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_pm.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 1e-4)

static const char *shim_so;
static char scratch[200];

static void put(const char *dir, const char *name, const void *b, size_t n)
{
    char p[400];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if ((f = fopen(p, "wb"))) { fwrite(b, 1, n, f); fclose(f); }
}

static void t_cpm_known(void)
{
    float t[1024] = { 0 };
    cpm_vals v;
    char why[200] = "";
    int i, rc;
    t[2] = 140; t[3] = 55.5f; t[11] = 61.2f; t[271] = 1.25f; t[275] = 1.2f;
    for (i = 0; i < 8; i++) { t[301 + i] = 1.0f + i / 100.0f; t[309 + i] = 40.0f + i; t[317 + i] = 4.5f + i / 10.0f; }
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
    CHECK(v.chave[CPMC_CLK_EFF][0] == CPM_OK && NEAR(v.c[CPMC_CLK_EFF][0], 4.5), "t_cpm_known: core 0 effective clock (317)");
    CHECK(v.chave[CPMC_CLK_EFF][7] == CPM_OK && NEAR(v.c[CPMC_CLK_EFF][7], 4.5 + 0.7), "t_cpm_known: core 7 effective clock (324)");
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
    for (i = 0; i < 8; i++) t[317 + i] = 4.5f;
    t[317 + 7] = 0.0f;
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
        chmod(p, 0);
        rc = cpm_read_dir(d, &ver, &cn, back, 1024, &n, &eacc, why, sizeof why);
        CHECK(rc == -1 && !strcmp(why, "pm_table not readable") && eacc == 1, "t_cpm_read_dir: mode 0000 pm_table is not readable, eacces 1");
        chmod(p, 0644);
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

/* child: runs under the shim */
static int real_child(void)
{
    char why[200] = "";
    float t[1024];
    unsigned ver;
    int cn, n, eacc = 0, rc;
    rc = cpm_read_dir("/sys/kernel/ryzen_smu_drv", &ver, &cn, t, 1024, &n, &eacc, why, sizeof why);
    return rc == -1 ? 0 : 1;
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
    snprintf(cmd, sizeof cmd, "ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 LD_PRELOAD='%s' FAKE_SYSFS_ROOT='%s' FAKE_SYSFS_LOG='%s' '%s' --real-child",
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
    shim_so = argc > 1 ? argv[1] : NULL;
    snprintf(scratch, sizeof scratch, "/tmp/cpu-pm-unit-XXXXXX");
    if (!mkdtemp(scratch)) { perror("mkdtemp"); return 2; }
    t_cpm_known(); t_cpm_range(); t_cpm_version(); t_cpm_cores(); t_cpm_rest_zero();
    t_cpm_read_dir(); t_cpm_fabric_gate(); t_cpm_report_dir_test_mode();
    if (shim_so) t_cpm_real_blocked(); else CHECK(0, "t_cpm_real_blocked: needs the path of fake-sysfs.so as the argument");
    { char c[300]; snprintf(c, sizeof c, "rm -rf '%s'", scratch); if (system(c)) { /* nothing to do */ } }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
