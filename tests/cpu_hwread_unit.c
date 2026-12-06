/* tests/cpu_hwread_unit.c - SRS 4.0 chain C, task 9: the CPU hardware reads' allow-lists (cpu_hwread.c), the request reader's
 * new fields and methods (burnerd_req.c), and the service's cpu_pm_read cache per user (burnerd_hwread.c, called through
 * bd_answer with ctx.uid set: the socket test cannot switch the caller's user id while the service runs).
 *
 *   cpu-hwread-unit      (make test-cpu-see)
 *
 * Made-up folders in a scratch directory only; SRS_TESTING=1 is set, so an empty root reads nothing. No SMN select, no MSR, no
 * real /sys.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "burnerd_api.h"
#include "burnerd_hwread.h"
#include "burnerd_req.h"
#include "cpu_hwread.h"
#include "cpu_pm.h"
#include "tjson.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int checks, fails;
#define CHECK(c, msg) do { checks++; if (c) printf("  ok    %s\n", msg); else { printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); fails++; } } while (0)

static void t_umc_family(void)
{
    int nch = -1;
    CHECK(chr_umc_family_ok(0x19, 0x61, &nch) == 1 && nch == 2, "t_umc_family: 19h model 0x61 (Raphael): 1, two channels");
    nch = -1;
    CHECK(chr_umc_family_ok(0x19, 0x21, &nch) == 0 && nch == 0, "t_umc_family: 19h model 0x21 (Vermeer): 0");
    CHECK(chr_umc_family_ok(0x1A, 0x44, &nch) == 1 && nch == 2, "t_umc_family: 1Ah model 0x44 (Granite Ridge): 1, two channels");
    CHECK(chr_umc_family_ok(0x19, 0x60, NULL) && chr_umc_family_ok(0x19, 0x7F, NULL) && !chr_umc_family_ok(0x19, 0x80, NULL) &&
          !chr_umc_family_ok(0x19, 0x5F, NULL), "t_umc_family: 19h 60h-7Fh inclusive, not 5Fh or 80h");
    CHECK(chr_umc_family_ok(0x1A, 0x40, NULL) && chr_umc_family_ok(0x1A, 0x4F, NULL) && !chr_umc_family_ok(0x1A, 0x50, NULL) &&
          !chr_umc_family_ok(0x17, 0x71, NULL), "t_umc_family: 1Ah 40h-4Fh inclusive; 17h (Zen 2) never");
    CHECK(chr_umc_addr(0, 0x50204) == 0x50204 && chr_umc_addr(1, 0x50204) == 0x150204 && chr_umc_addr(3, 0x50DF4) == 0x350DF4,
          "t_umc_family: the address is (ch << 20) | off");
}

static void t_umc_off(void)
{
    int n = 0, i, sorted = 1, aligned = 1, inside = 1, named = 1;
    const chr_umc_reg *R = chr_umc_named(&n);
    CHECK(chr_umc_off_ok(0x50204) && chr_umc_off_ok(0x50DF0), "t_umc_off: 0x50204 and 0x50DF0 are named");
    CHECK(!chr_umc_off_ok(0x50004) && !chr_umc_off_ok(0x50002) && !chr_umc_off_ok(0x51000) && !chr_umc_off_ok(0x50FFC) &&
          !chr_umc_off_ok(0x4FFFC), "t_umc_off (C1-5): the unnamed 0x50004, 0x50002, 0x51000, 0x50FFC, 0x4FFFC are not");
    CHECK(R && n > 0 && n <= CHR_UMC_MAX, "t_umc_off: the list fits CHR_UMC_MAX");
    for (i = 0; R && i < n; i++) {
        if (i && R[i].off <= R[i - 1].off) sorted = 0;
        if (R[i].off & 3) aligned = 0;
        if (R[i].off < CHR_UMC_LO || R[i].off > CHR_UMC_HI) inside = 0;
        if (!R[i].name || !R[i].name[0] || !R[i].fields) named = 0;
    }
    CHECK(sorted, "t_umc_off: sorted and unique");
    CHECK(aligned, "t_umc_off: 4-aligned");
    CHECK(inside, "t_umc_off: inside 0x50000 .. 0x50FFC");
    CHECK(named, "t_umc_off: every entry has a name");
    CHECK(n == 57, "t_umc_off: 57 named registers (the note's section 7 table + the Linux EDAC names, 0x50100 and 0x50DF4 once)");
    CHECK(chr_umc_reg_of(0x50000) && !strcmp(chr_umc_reg_of(0x50000)->name, "UMCCH_BASE_ADDR") &&
          chr_umc_reg_of(0x5014C) && !strcmp(chr_umc_reg_of(0x5014C)->name, "UMCCH_ECC_CTRL") &&
          chr_umc_reg_of(0x50204) && !strcmp(chr_umc_reg_of(0x50204)->fields, "RCDWR RCDRD RAS CL"),
          "t_umc_off: the EDAC names and ZenStates-Core's field names are there");
}

/* one request line: rc 0 / -1, and for -1 the sentence holds want */
static void req(const char *line, const char *want_err, int want_method, const char *msg)
{
    bd_request rq;
    char err[1000] = "";
    int rc = bd_parse(line, strlen(line), &rq, err, sizeof err);
    if (want_err) CHECK(rc == -1 && strstr(err, want_err), msg);
    else CHECK(rc == 0 && rq.method == want_method, msg);
    if (want_err && !(rc == -1 && strstr(err, want_err))) printf("        got rc %d: %s\n", rc, err);
}

static void t_parse(void)
{
    bd_request rq;
    char err[300];
    req("{\"method\":\"cpu_pm_read\"}", NULL, BDM_CPU_PM_READ, "t_parse: cpu_pm_read, no fields");
    req("{\"method\":\"cpu_pm_read\",\"dir\":\"/sys\"}", "unknown request field: dir", 0, "t_parse: cpu_pm_read takes no field (dir)");
    req("{\"method\":\"cpu_pm_read\",\"channel\":0}", "unknown request field: channel", 0, "t_parse: cpu_pm_read takes no channel");
    req("{\"method\":\"umc_read\",\"channel\":0}", NULL, BDM_UMC_READ, "t_parse: umc_read channel 0");
    CHECK(!bd_parse("{\"method\":\"umc_read\",\"channel\":15}", strlen("{\"method\":\"umc_read\",\"channel\":15}"), &rq, err, sizeof err) && rq.has_channel && rq.channel == 15,
          "t_parse: umc_read channel 15 (the parser's top; the service checks the CPU's own count)");
    req("{\"method\":\"umc_read\",\"channel\":16}", "the field channel must be a whole number", 0, "t_parse: channel 16 refused");
    req("{\"method\":\"umc_read\",\"channel\":-1}", "the field channel must be a whole number", 0, "t_parse: channel -1 refused");
    req("{\"method\":\"umc_read\",\"channel\":\"0\"}", "the field channel must be a whole number", 0, "t_parse: channel \"0\" (a string) refused");
    req("{\"method\":\"umc_read\",\"channel\":0.5}", "the field channel must be a whole number", 0, "t_parse: channel 0.5 refused");
    req("{\"method\":\"umc_read\",\"channel\":1e0}", "the field channel must be a whole number", 0, "t_parse: channel 1e0 refused");
    req("{\"method\":\"umc_read\",\"channel\":00}", "not valid JSON", 0, "t_parse: channel 00 refused");
    req("{\"method\":\"umc_read\",\"channel\":true}", "the field channel must be a whole number", 0, "t_parse: channel true refused");
    req("{\"method\":\"umc_read\",\"channel\":null}", "the field channel must be a whole number", 0, "t_parse: channel null refused");
    req("{\"method\":\"umc_read\",\"channel\":99999999999999999999}", "the field channel must be a whole number", 0, "t_parse: a huge channel refused");
    req("{\"method\":\"umc_read\"}", "the field channel is required", 0, "t_parse: umc_read without a channel refused");
    req("{\"method\":\"umc_read\",\"channel\":0,\"addr\":\"0x50204\"}", "unknown request field: addr", 0, "t_parse: an address (addr) refused");
    req("{\"method\":\"umc_read\",\"channel\":0,\"value\":1}", "unknown request field: value", 0, "t_parse: a value refused");
    req("{\"method\":\"umc_read\",\"channel\":0,\"off\":\"0x50204\"}", "unknown request field: off", 0, "t_parse: an offset refused");
    req("{\"method\":\"umc_read\",\"channel\":0,\"channel\":1}", "appears twice", 0, "t_parse: channel twice refused");
    req("{\"method\":\"msr_read\"}", NULL, BDM_MSR_READ, "t_parse: msr_read (no fields until task 10)");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC0010299\"}", "unknown request field: msr", 0, "t_parse: msr_read names no MSR yet");
    req("{\"method\":\"ec_read\"}", NULL, BDM_EC_READ, "t_parse: ec_read (no fields)");
    req("{\"method\":\"ec_read\",\"off\":1}", "unknown request field: off", 0, "t_parse: ec_read takes no offset");
    req("{\"method\":\"smn_read\",\"addr\":\"0x50204\"}", "unknown method", 0, "t_parse: a raw SMN read is an unknown method");
    req("{\"method\":\"umc_write\",\"channel\":0}", "unknown method", 0, "t_parse: a UMC write is an unknown method");
    req("{\"method\":\"nope\"}", "cpu_co_read, cpu_pm_read, msr_read, umc_read and ec_read)", 0, "t_parse: the unknown-method sentence lists the four reads");
    CHECK(BDM_IS_HWREAD(BDM_CPU_PM_READ) && BDM_IS_HWREAD(BDM_MSR_READ) && BDM_IS_HWREAD(BDM_UMC_READ) && BDM_IS_HWREAD(BDM_EC_READ) &&
          !BDM_IS_HWREAD(BDM_CPU_CO_READ) && !BDM_IS_HWREAD(BDM_STATUS) && BDM_CPU_PM_READ == BDM_CPU_CO_READ + 1 &&
          BDM_MSR_READ == BDM_CPU_PM_READ + 1 && BDM_UMC_READ == BDM_MSR_READ + 1 && BDM_EC_READ == BDM_UMC_READ + 1,
          "t_parse: BDM_IS_HWREAD is the four, in order, right after cpu_co_read");
    CHECK(!strcmp(bd_method_name(BDM_CPU_PM_READ), "cpu_pm_read") && !strcmp(bd_method_name(BDM_MSR_READ), "msr_read") &&
          !strcmp(bd_method_name(BDM_UMC_READ), "umc_read") && !strcmp(bd_method_name(BDM_EC_READ), "ec_read"), "t_parse: the wire names");
}

/* ------------------------------------------------------------------ the service side through bd_answer */
static char root[300];

static void put(const char *rel, const void *b, size_t n)
{
    char p[600];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", root, rel);
    f = fopen(p, "wb");
    if (f) { fwrite(b, 1, n, f); fclose(f); }
}

static void table(float first)
{
    float t[426];
    int i;
    for (i = 0; i < 426; i++) t[i] = (float)i * 0.25f;
    t[0] = first;
    put("sys/kernel/ryzen_smu_drv/pm_table", t, sizeof t);
}

/* bd_answer as user uid; the answer's result (malloc'd text) */
static char *ask(const char *line, unsigned uid)
{
    bd_ctx ctx;
    bd_buf o = { 0 };
    char *r;
    memset(&ctx, 0, sizeof ctx);
    ctx.root = root;
    ctx.test_build = 1;
    ctx.uid = uid;
    bd_answer(&ctx, line, strlen(line), &o);
    r = o.b ? strdup(o.b) : strdup("");
    bd_buf_free(&o);
    return r;
}

/* the first float of a cpu_pm_read answer, and its age */
static int first_float(const char *a, float *f, int *age)
{
    char hx[16] = "";
    const char *res = tj_key(a, "result"), *fl;
    unsigned char b[4];
    int k;
    if (!res || !(fl = tj_key(res, "floats")) || *fl != '"') return -1;
    for (k = 0; k < 4; k++) { if (sscanf(fl + 1 + 2 * k, "%2hhx", &b[k]) != 1) return -1; }
    memcpy(f, b, 4);
    (void)hx;
    return tj_num(tj_key(res, "age_ms"), age) ? 0 : -1;
}

static void sleep_ms(int ms) { struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }

static void t_pm_cache(void)
{
    char *a;
    float f = 0;
    int age = -1;
    unsigned ver = 0x540104;
    table(11.0f);
    put("sys/kernel/ryzen_smu_drv/pm_table_version", &ver, 4);
    put("sys/kernel/ryzen_smu_drv/codename", "20\n", 3);
    setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "0", 1);   /* cpu_pm.c's own limiter off: what is cached here is this file's per-user cache */
    cpm_read_limit_reset();
    a = ask("{\"method\":\"cpu_pm_read\"}", 1000);
    CHECK(!first_float(a, &f, &age) && f == 11.0f && age == 0, "t_pm_cache: user 1000's first ask: read now (age 0)");
    CHECK(strstr(a, "\"version\":\"0x00540104\"") && strstr(a, "\"n\":426") && strstr(a, "\"codename\":20"), "t_pm_cache: version, codename and n");
    free(a);
    table(22.0f);   /* the table changes: only a fresh read can see it */
    sleep_ms(20);
    a = ask("{\"method\":\"cpu_pm_read\"}", 1000);
    CHECK(!first_float(a, &f, &age) && f == 11.0f && age > 0 && age < 1000, "t_pm_cache: user 1000 again within the second: the cached table, age > 0");
    free(a);
    a = ask("{\"method\":\"cpu_pm_read\"}", 1001);
    CHECK(!first_float(a, &f, &age) && f == 22.0f && age == 0, "t_pm_cache: user 1001 within the same second: its own read (cached separately)");
    free(a);
    a = ask("{\"method\":\"cpu_pm_read\"}", 1000);
    CHECK(!first_float(a, &f, &age) && f == 11.0f, "t_pm_cache: ... user 1000 still gets its own cached table");
    free(a);
    sleep_ms(1050);
    a = ask("{\"method\":\"cpu_pm_read\"}", 1000);
    CHECK(!first_float(a, &f, &age) && f == 22.0f && age == 0, "t_pm_cache: user 1000 after a second: a fresh read");
    free(a);
    unsetenv("SRS_TEST_CPUSEE_PM_MIN_MS");
    cpm_read_limit_reset();
    sleep_ms(1050);
    table(33.0f);
    a = ask("{\"method\":\"cpu_pm_read\"}", 1002);
    CHECK(!first_float(a, &f, &age) && f == 33.0f && age == 0, "t_pm_cache: with cpu_pm.c's limiter on, a new user reads now");
    free(a);
    table(44.0f);
    a = ask("{\"method\":\"cpu_pm_read\"}", 1003);
    CHECK(!first_float(a, &f, &age) && f == 33.0f && age >= 0, "t_pm_cache: ... another user within the second gets the limiter's table (one real read a second for the service)");
    free(a);
}

static void t_refusals(void)
{
    char *a;
    a = ask("{\"method\":\"msr_read\"}", 1000);
    CHECK(strstr(a, "\"ok\":false") && strstr(a, "\"code\":\"not-here\"") && strstr(a, "not built yet"), "t_refusals: msr_read: not-here, not built yet");
    free(a);
    a = ask("{\"method\":\"ec_read\"}", 1000);
    CHECK(strstr(a, "\"code\":\"not-here\"") && strstr(a, "ec_read is not built yet"), "t_refusals: ec_read: not-here, not built yet");
    free(a);
    a = ask("{\"method\":\"umc_read\",\"channel\":0}", 1000);   /* no /proc/cpuinfo in the made-up root */
    CHECK(strstr(a, "\"code\":\"not-here\"") && strstr(a, "Ryzen 7000 / 9000 desktop"), "t_refusals: umc_read without a known CPU: not-here");
    free(a);
    {   /* test mode with an empty root: nothing is read */
        bd_ctx ctx;
        bd_buf o = { 0 };
        memset(&ctx, 0, sizeof ctx);
        ctx.root = "";
        ctx.uid = 4242;
        bd_answer(&ctx, "{\"method\":\"cpu_pm_read\"}", strlen("{\"method\":\"cpu_pm_read\"}"), &o);
        CHECK(o.b && strstr(o.b, "\"code\":\"not-asked\"") && strstr(o.b, "test mode"), "t_refusals: SRS_TESTING=1 with the real root: not-asked, nothing read");
        bd_buf_free(&o);
        bd_answer(&ctx, "{\"method\":\"umc_read\",\"channel\":0}", strlen("{\"method\":\"umc_read\",\"channel\":0}"), &o);
        CHECK(o.b && strstr(o.b, "\"code\":\"not-asked\""), "t_refusals: ... umc_read too");
        bd_buf_free(&o);
        ctx.root = "/tmp/..";
        bd_answer(&ctx, "{\"method\":\"cpu_pm_read\"}", strlen("{\"method\":\"cpu_pm_read\"}"), &o);
        CHECK(o.b && strstr(o.b, "\"code\":\"not-asked\""), "t_refusals: a made-up root that is really / (\"/tmp/..\"): not-asked");
        bd_buf_free(&o);
    }
}

int main(void)
{
    const char *t = getenv("TMPDIR");
    setenv("SRS_TESTING", "1", 1);
    printf("== cpu_hwread: the allow-lists\n");
    t_umc_family();
    t_umc_off();
    printf("== burnerd_req: the four reads\n");
    t_parse();
    printf("== burnerd_hwread: cpu_pm_read per user, the refusals\n");
    snprintf(root, sizeof root, "%s/srs-hwread-unit.XXXXXX", t && t[0] == '/' && strlen(t) < 200 ? t : "/tmp");
    if (!mkdtemp(root)) { printf("  FAIL  no scratch folder\n"); return 1; }
    {
        char p[600];
        snprintf(p, sizeof p, "%s/sys", root); mkdir(p, 0755);
        snprintf(p, sizeof p, "%s/sys/kernel", root); mkdir(p, 0755);
        snprintf(p, sizeof p, "%s/sys/kernel/ryzen_smu_drv", root); mkdir(p, 0755);
    }
    t_pm_cache();
    t_refusals();
    {
        char cmd[400];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
        if (strstr(root, "srs-hwread-unit.") && system(cmd)) { /* left behind: harmless */ }
    }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
