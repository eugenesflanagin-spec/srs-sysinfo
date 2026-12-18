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
#include "cpu_smu.h"
#include "tjson.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/sysmacros.h>
#include <sys/un.h>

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
    req("{\"method\":\"msr_read\"}", NULL, BDM_MSR_READ, "t_parse: msr_read without msr (the named list)");
    CHECK(!bd_parse("{\"method\":\"msr_read\"}", strlen("{\"method\":\"msr_read\"}"), &rq, err, sizeof err) && !rq.has_msr && !rq.msr,
          "t_parse (task 10): msr_read without msr: has_msr 0");
    CHECK(!bd_parse("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", strlen("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}"), &rq, err, sizeof err) &&
          rq.method == BDM_MSR_READ && rq.has_msr && rq.msr == 0xC0010015u, "t_parse (task 10): msr \"0xC0010015\" (HWCR)");
    CHECK(!bd_parse("{\"method\":\"msr_read\",\"msr\":\"0xc0011029\"}", strlen("{\"method\":\"msr_read\",\"msr\":\"0xc0011029\"}"), &rq, err, sizeof err) &&
          rq.has_msr && rq.msr == 0xC0011029u, "t_parse (task 10): lower-case hex digits (DE_CFG)");
    CHECK(!bd_parse("{\"method\":\"msr_read\",\"msr\":\"0x00000010\"}", strlen("{\"method\":\"msr_read\",\"msr\":\"0x00000010\"}"), &rq, err, sizeof err) &&
          rq.has_msr && rq.msr == 0x10u, "t_parse (task 10): 8 digits with leading zeros (TSC)");
    req("{\"method\":\"msr_read\",\"msr\":49173}", "the field msr must be", 0, "t_parse (task 10): msr as a number refused");
    req("{\"method\":\"msr_read\",\"msr\":\"C0010015\"}", "the field msr must be", 0, "t_parse (task 10): msr without 0x refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0x1C0010015\"}", "the field msr must be", 0, "t_parse (task 10): 9 hex digits refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0x\"}", "the field msr must be", 0, "t_parse (task 10): 0x alone refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0X10\"}", "the field msr must be", 0, "t_parse (task 10): 0X (capital X) refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC001001G\"}", "the field msr must be", 0, "t_parse (task 10): a non-hex digit refused");
    req("{\"method\":\"msr_read\",\"msr\":\" 0x10\"}", "the field msr must be", 0, "t_parse (task 10): a space refused");
    req("{\"method\":\"msr_read\",\"msr\":null}", "the field msr must be", 0, "t_parse (task 10): null refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC0000082\"}", "not an MSR SRS reads", 0, "t_parse (task 10): LSTAR (a kernel address) refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC001029B\"}", "not an MSR SRS reads", 0, "t_parse (task 10): PKG_ENERGY_STATUS (RAPL, AM-5) refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC0010299\"}", "not an MSR SRS reads", 0, "t_parse (task 10): RAPL_POWER_UNIT refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0x1B\"}", "not an MSR SRS reads", 0, "t_parse (task 10): APIC_BASE (a physical address) refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC0002002\"}", "not an MSR SRS reads", 0, "t_parse (task 10): MCA_ADDR of bank 0 refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC0011024\"}", "not an MSR SRS reads", 0, "t_parse (task 10): the unnamed 0xC0011024 refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0x0\"}", "not an MSR SRS reads", 0, "t_parse (task 10): 0x0 refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\",\"value\":\"0x1\"}", "unknown request field: value", 0, "t_parse (task 10): an extra value refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\",\"cpu\":0}", "unknown request field: cpu", 0, "t_parse (task 10): a cpu field refused");
    req("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\",\"msr\":\"0x10\"}", "appears twice", 0, "t_parse (task 10): msr twice refused");
    req("{\"method\":\"cpu_pm_read\",\"msr\":\"0xC0010015\"}", "unknown request field: msr", 0, "t_parse (task 10): another read takes no msr");
    req("{\"method\":\"umc_read\",\"channel\":0,\"msr\":\"0x10\"}", "unknown request field: msr", 0, "t_parse (task 10): umc_read takes no msr");
    req("{\"method\":\"ec_read\"}", NULL, BDM_EC_READ, "t_parse: ec_read (no fields)");
    req("{\"method\":\"ec_read\",\"off\":1}", "unknown request field: off", 0, "t_parse: ec_read takes no offset");
    req("{\"method\":\"smn_read\",\"addr\":\"0x50204\"}", "unknown method", 0, "t_parse: a raw SMN read is an unknown method");
    req("{\"method\":\"umc_write\",\"channel\":0}", "unknown method", 0, "t_parse: a UMC write is an unknown method");
    req("{\"method\":\"nope\"}", "cpu_co_read, cpu_pm_read, msr_read, umc_read, ec_read, nvme_ps_read, cpu_co_session_begin", 0, "t_parse: the unknown-method sentence lists the five reads (before chain A's four CPU session names, which end it)");
    CHECK(BDM_IS_HWREAD(BDM_CPU_PM_READ) && BDM_IS_HWREAD(BDM_MSR_READ) && BDM_IS_HWREAD(BDM_UMC_READ) && BDM_IS_HWREAD(BDM_EC_READ) &&
          !BDM_IS_HWREAD(BDM_CPU_CO_READ) && !BDM_IS_HWREAD(BDM_STATUS) && BDM_CPU_PM_READ == BDM_CPU_SESSION_END + 1 &&
          BDM_MSR_READ == BDM_CPU_PM_READ + 1 && BDM_UMC_READ == BDM_MSR_READ + 1 && BDM_EC_READ == BDM_UMC_READ + 1,
          "t_parse: BDM_IS_HWREAD is the four, in order, right after chain A's CPU session block (contract section 2: A, C, D)");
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

/* review I-2 / M-10: the per-user cache holds 16 users. A user's slot younger than the second is never evicted (that would reset
   the user's PLATYPUS throttle): with all 16 young, a 17th user is told "busy, try again" and nobody loses a cached answer */
static void t_pm_evict(void)
{
    char *a;
    float f = 0;
    int age = -1, u;
    table(61.0f);
    setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "0", 1);   /* cpu_pm.c's limiter off: this is the per-user cache alone */
    cpm_read_limit_reset();
    sleep_ms(1100);   /* every slot of the tests before this one is now older than the second */
    for (u = 5000; u < 5016; u++) {
        a = ask("{\"method\":\"cpu_pm_read\"}", (unsigned)u);
        if (strstr(a, "\"ok\":true") == NULL) { CHECK(0, "t_pm_evict: one of the 16 users was refused"); free(a); break; }
        free(a);
    }
    CHECK(u == 5016, "t_pm_evict: 16 users each got a fresh read (stale slots may be replaced)");
    table(62.0f);
    a = ask("{\"method\":\"cpu_pm_read\"}", 5016);
    CHECK(strstr(a, "\"code\":\"busy\"") != NULL, "t_pm_evict: a 17th user while all 16 are younger than a second: busy, try again (no eviction)");
    free(a);
    a = ask("{\"method\":\"cpu_pm_read\"}", 5000);
    CHECK(!first_float(a, &f, &age) && f == 61.0f && age > 0, "t_pm_evict: ... user 5000 still has its cached answer (its throttle was not reset)");
    free(a);
    sleep_ms(1100);
    a = ask("{\"method\":\"cpu_pm_read\"}", 5016);
    CHECK(!first_float(a, &f, &age) && f == 62.0f && age == 0, "t_pm_evict: a second later the 17th user is served (the oldest, now stale, slot goes)");
    free(a);
    unsetenv("SRS_TEST_CPUSEE_PM_MIN_MS");
    cpm_read_limit_reset();
}

static void t_refusals(void)
{
    char *a;
    a = ask("{\"method\":\"msr_read\"}", 1000);   /* (task 10) no descriptor was taken over in this process */
    CHECK(strstr(a, "\"ok\":false") && strstr(a, "\"code\":\"not-here\"") &&
          strstr(a, "MSR reads are not set up in SRS's GPU service (it needs systemd 253 or newer): load the msr driver (Run as root does it, "
                    "or sudo modprobe msr), then restart SRS's GPU service"), "t_refusals (task 10): msr_read with no descriptor: not-here, the cure");
    free(a);
    {   /* the status block: no MSR descriptor */
        bd_buf o = { 0 };
        bhr_status(&o);
        CHECK(o.b && !strcmp(o.b, ",\"hw_read\":{\"msr_cpus\":0}"), "t_refusals (task 10): bhr_status: \"hw_read\":{\"msr_cpus\":0}");
        bd_buf_free(&o);
    }
    a = ask("{\"method\":\"ec_read\"}", 1000);   /* (task 11) no ec_sys in the made-up root */
    CHECK(strstr(a, "\"code\":\"not-here\"") && strstr(a, "\"error\":\"the EC reader (ec_sys) is not loaded\""), "t_refusals (task 11): ec_read without ec_sys: not-here, the sentence");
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
        bd_answer(&ctx, "{\"method\":\"ec_read\"}", strlen("{\"method\":\"ec_read\"}"), &o);
        CHECK(o.b && strstr(o.b, "\"code\":\"not-asked\""), "t_refusals (task 11): ... ec_read too");
        bd_buf_free(&o);
        ctx.root = "/tmp/..";
        bd_answer(&ctx, "{\"method\":\"cpu_pm_read\"}", strlen("{\"method\":\"cpu_pm_read\"}"), &o);
        CHECK(o.b && strstr(o.b, "\"code\":\"not-asked\""), "t_refusals: a made-up root that is really / (\"/tmp/..\"): not-asked");
        bd_buf_free(&o);
    }
}

/* ------------------------------------------------------------------ task 11: ec_read */
static void t_ec(void)
{
    unsigned char io[256];
    char *a, want[600], p[600];
    int i;
    for (i = 0; i < 256; i++) { io[i] = (unsigned char)(i * 7 + 3); snprintf(want + 2 * i, 3, "%02X", io[i]); }
    snprintf(p, sizeof p, "%s/sys/kernel/debug", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/sys/kernel/debug/ec", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/sys/kernel/debug/ec/ec0", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/sys/module", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/sys/module/ec_sys", root); mkdir(p, 0755);
    put("sys/kernel/debug/ec/ec0/io", io, sizeof io);
    a = ask("{\"method\":\"ec_read\"}", 1000);   /* no parameters folder: write_support not known (never shown as false) */
    CHECK(strstr(a, "\"ok\":true") && strstr(a, want) && strstr(a, "\"write_support\":null") && strstr(a, "\"age_ms\":0"),
          "t_ec: the 256 bytes as 512 hex digits; write_support not readable: null, never false");
    free(a);
    a = ask("{\"method\":\"ec_read\"}", 1001);
    CHECK(strstr(a, "\"ok\":true") && strstr(a, want) && !strstr(a, "\"age_ms\":0"), "t_ec: another user within the second: the same reading (one fresh read a second for the whole PC)");
    free(a);
    snprintf(p, sizeof p, "%s/sys/module/ec_sys/parameters", root); mkdir(p, 0755);
    put("sys/module/ec_sys/parameters/write_support", "Y\n", 2);
    setenv("SRS_TEST_CPUSEE_EC_CACHE_MS", "0", 1);   /* (the test build's own hook, on a made-up root only) */
    a = ask("{\"method\":\"ec_read\"}", 1000);
    CHECK(strstr(a, "\"ok\":true") && strstr(a, "\"write_support\":true") &&
          strstr(a, "\"warning\":\"ec_sys was loaded with writing allowed by another program or setting; SRS still only reads\""),
          "t_ec: write_support Y: the bytes and the warning (not a refusal)");
    free(a);
    put("sys/module/ec_sys/parameters/write_support", "N\n", 2);
    a = ask("{\"method\":\"ec_read\"}", 1000);
    CHECK(strstr(a, "\"ok\":true") && strstr(a, "\"write_support\":false") && !strstr(a, "warning"), "t_ec: write_support N: false, no warning");
    free(a);
    put("sys/kernel/debug/ec/ec0/io", io, 255);
    a = ask("{\"method\":\"ec_read\"}", 1000);
    CHECK(strstr(a, "\"ok\":false") && strstr(a, "\"code\":\"read-failed\"") && !strstr(a, "bytes"), "t_ec: 255 bytes: read-failed, never padded");
    free(a);
    {   /* the cache hook is the TEST build's only: with test_build 0 the 1 s limit stays, hook or not */
        bd_ctx ctx;
        bd_buf o = { 0 };
        memset(&ctx, 0, sizeof ctx);
        ctx.root = root;
        ctx.uid = 1000;
        sleep_ms(1050);
        put("sys/kernel/debug/ec/ec0/io", io, sizeof io);
        bd_answer(&ctx, "{\"method\":\"ec_read\"}", strlen("{\"method\":\"ec_read\"}"), &o);
        CHECK(o.b && strstr(o.b, "\"ok\":true") && strstr(o.b, "\"age_ms\":0"), "t_ec: not the test build: a fresh read");
        bd_buf_free(&o);
        bd_answer(&ctx, "{\"method\":\"ec_read\"}", strlen("{\"method\":\"ec_read\"}"), &o);
        CHECK(o.b && strstr(o.b, "\"ok\":true") && !strstr(o.b, "\"age_ms\":0"),
              "t_ec: ... SRS_TEST_CPUSEE_EC_CACHE_MS=0 ignored without the test build: the second ask is cached");
        bd_buf_free(&o);
    }
    unsetenv("SRS_TEST_CPUSEE_EC_CACHE_MS");
    sleep_ms(1050);
    put("sys/kernel/debug/ec/ec0/io", io, sizeof io);
    a = ask("{\"method\":\"ec_read\",\"reg\":\"0xFF\"}", 1000);
    CHECK(strstr(a, "\"code\":\"bad-request\"") && strstr(a, "unknown request field: reg"), "t_ec: a register named in the request: bad-request");
    free(a);
}

/* ------------------------------------------------------------------ fix round 1 (review I1): nothing waits behind a wait */
static double now_s(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec / 1e9; }

typedef struct { const char *line; unsigned uid; char *ans; double took; } job;
static void *job_main(void *a)
{
    job *j = a;
    double t0 = now_s();
    j->ans = ask(j->line, j->uid);
    j->took = now_s() - t0;
    return NULL;
}
static void job_start(pthread_t *t, job *j, const char *line, unsigned uid)
{
    j->line = line; j->uid = uid; j->ans = NULL; j->took = -1;
    if (pthread_create(t, NULL, job_main, j)) { printf("  FAIL  no thread\n"); exit(1); }
}

/* a made-up Ryzen 7000 for umc_read: its "smn" is a plain file here (a select lands in it and is read back) */
static void umc_machine(void)
{
    static const char ci[] = "vendor_id\t: AuthenticAMD\ncpu family\t: 25\nmodel\t\t: 97\n";
    char p[600];
    snprintf(p, sizeof p, "%s/proc", root); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/run", root); mkdir(p, 0755);
    put("proc/cpuinfo", ci, sizeof ci - 1);
    put("sys/kernel/ryzen_smu_drv/smn", "", 0);
    put("run/srs-smn.lock", "", 0);
}

static void t_umc_no_queue(void)
{
    pthread_t t1, t2, t3, t4;
    job j1, j2, j3, j4;
    char p[600], *a;
    int lk;
    double t0;
    umc_machine();
    a = ask("{\"method\":\"umc_read\",\"channel\":0}", 1000);   /* channel 0 read now: cached for 1 s */
    CHECK(strstr(a, "\"ok\":true") && strstr(a, "\"age_ms\":0"), "t_umc_no_queue: channel 0 read (made-up SMN)");
    free(a);
    snprintf(p, sizeof p, "%s/run/srs-smn.lock", root);
    lk = open(p, O_RDONLY | O_CLOEXEC);
    CHECK(lk >= 0 && !flock(lk, LOCK_EX | LOCK_NB), "t_umc_no_queue: srs-root's lock held (by this test)");
    t0 = now_s();
    job_start(&t1, &j1, "{\"method\":\"umc_read\",\"channel\":1}", 1000);   /* fresh: waits for the lock */
    sleep_ms(100);
    job_start(&t2, &j2, "{\"method\":\"umc_read\",\"channel\":0}", 1001);   /* cached: must not wait behind it */
    job_start(&t3, &j3, "{\"method\":\"umc_read\",\"channel\":1}", 1002);   /* another user, fresh: waits in parallel */
    sleep_ms(100);
    job_start(&t4, &j4, "{\"method\":\"umc_read\",\"channel\":1}", 1000);   /* user 1000 already waits: busy at once */
    pthread_join(t2, NULL);
    pthread_join(t4, NULL);
    CHECK(j2.ans && strstr(j2.ans, "\"ok\":true") && !strstr(j2.ans, "\"age_ms\":0,") && j2.took < 0.5,
          "t_umc_no_queue: a cached channel answers at once while another request waits for srs-root");
    CHECK(j4.ans && strstr(j4.ans, "\"code\":\"busy\"") && j4.took < 0.5,
          "t_umc_no_queue: a second request of a user who already waits: busy at once (one waiting slot per user)");
    CHECK(j4.ans && strstr(j4.ans, "another memory-controller read of this user is already waiting") && !strstr(j4.ans, "srs-root is reading"),
          "t_umc_no_queue: ... and the answer says why (this user's own other request waits), not \"srs-root is reading\"");
    pthread_join(t1, NULL);
    pthread_join(t3, NULL);
    CHECK(j1.ans && strstr(j1.ans, "\"code\":\"busy\"") && strstr(j1.ans, "srs-root is reading the memory controller") && j1.took >= 1.9 && j1.took < 3.0,
          "t_umc_no_queue: the first waiter: busy after about 2 s (inside the client's 3.2 s)");
    CHECK(j3.ans && strstr(j3.ans, "\"code\":\"busy\"") && now_s() - t0 < 3.0,
          "t_umc_no_queue: another user's fresh request waits in parallel, not in turn: busy inside the client's 3.2 s");
    free(j1.ans); free(j2.ans); free(j3.ans); free(j4.ans);
    flock(lk, LOCK_UN);
    close(lk);
    a = ask("{\"method\":\"umc_read\",\"channel\":1}", 1000);
    CHECK(strstr(a, "\"ok\":true") && strstr(a, "\"age_ms\":0"), "t_umc_no_queue: once srs-root let go: read");
    free(a);
    {   /* two fresh asks of one channel at once (no lock held): one set of selects - the second finds the first's answer */
        pthread_t u1, u2;
        job k1, k2;
        sleep_ms(1050);
        job_start(&u1, &k1, "{\"method\":\"umc_read\",\"channel\":0}", 1003);
        job_start(&u2, &k2, "{\"method\":\"umc_read\",\"channel\":0}", 1004);
        pthread_join(u1, NULL);
        pthread_join(u2, NULL);
        CHECK(k1.ans && k2.ans && strstr(k1.ans, "\"ok\":true") && strstr(k2.ans, "\"ok\":true") &&
              (!strstr(k1.ans, "\"age_ms\":0}") || !strstr(k2.ans, "\"age_ms\":0}")), "t_umc_no_queue: two asks at once: one reads, the other gets its answer");
        free(k1.ans); free(k2.ans);
    }
}

/* fix round 2: umc.mu is not held across smu_mu either - a long CO read (smu_mu held) never holds up a cached umc_read */
static void t_umc_smu_held(void)
{
    pthread_t t1, t2;
    job j1, j2;
    char *a;
    sleep_ms(1050);
    a = ask("{\"method\":\"umc_read\",\"channel\":0}", 3000);   /* channel 0 read now: cached for 1 s */
    CHECK(strstr(a, "\"ok\":true") && strstr(a, "\"age_ms\":0"), "t_umc_smu_held: channel 0 read");
    free(a);
    cs_smu_lock();   /* a long CO read */
    job_start(&t1, &j1, "{\"method\":\"umc_read\",\"channel\":1}", 3001);   /* fresh: has srs-root's lock, waits for smu_mu */
    sleep_ms(150);
    job_start(&t2, &j2, "{\"method\":\"umc_read\",\"channel\":0}", 3002);   /* cached */
    sleep_ms(500);   /* (not a join: with umc.mu held across smu_mu this would never end) */
    CHECK(j2.took >= 0 && j2.took < 0.5 && j2.ans && strstr(j2.ans, "\"ok\":true") && strstr(j2.ans, "\"channel\":0"),
          "t_umc_smu_held: a cached channel answers at once while another channel's read waits for smu_mu");
    CHECK(!j1.ans, "t_umc_smu_held: the fresh read waits for smu_mu");
    cs_smu_unlock();
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);
    CHECK(j1.ans && strstr(j1.ans, "\"ok\":true") && strstr(j1.ans, "\"channel\":1") && strstr(j1.ans, "\"age_ms\":0}"),
          "t_umc_smu_held: ... and is read once smu_mu is free");
    free(j1.ans); free(j2.ans);
}

/* cpu_pm_read: a cached answer never waits for smu_mu (A's CO read holds it for its whole reading) */
static void t_pm_no_queue(void)
{
    pthread_t t1, t2;
    job j1, j2;
    char *a;
    sleep_ms(1050);
    cpm_read_limit_reset();
    a = ask("{\"method\":\"cpu_pm_read\"}", 2000);
    CHECK(strstr(a, "\"ok\":true") && strstr(a, "\"age_ms\":0"), "t_pm_no_queue: user 2000 read now");
    free(a);
    cs_smu_lock();   /* a long CO read */
    job_start(&t2, &j2, "{\"method\":\"cpu_pm_read\"}", 2001);   /* fresh: has to wait for smu_mu */
    sleep_ms(100);
    job_start(&t1, &j1, "{\"method\":\"cpu_pm_read\"}", 2000);
    sleep_ms(500);   /* (not a join: with the cache lock held across the read this would never end) */
    CHECK(j1.took >= 0 && j1.took < 0.5 && j1.ans && strstr(j1.ans, "\"ok\":true"), "t_pm_no_queue: user 2000's cached answer while smu_mu is held: at once");
    CHECK(!j2.ans, "t_pm_no_queue: user 2001's fresh read waits for smu_mu");
    cs_smu_unlock();
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);
    CHECK(j2.ans && strstr(j2.ans, "\"ok\":true"), "t_pm_no_queue: ... and is read once smu_mu is free");
    free(j1.ans); free(j2.ans);
    {   /* one user asking twice at once: one fresh read; the other waits for it and gets its answer (no second read) */
        pthread_t u1, u2;
        job k1, k2;
        sleep_ms(1050);
        setenv("SRS_TEST_CPUSEE_PM_MIN_MS", "0", 1);   /* cpu_pm.c's limiter off: only this file's cache can share the read */
        cs_smu_lock();
        job_start(&u1, &k1, "{\"method\":\"cpu_pm_read\"}", 2002);
        job_start(&u2, &k2, "{\"method\":\"cpu_pm_read\"}", 2002);
        sleep_ms(100);
        table(55.0f);
        cs_smu_unlock();
        pthread_join(u1, NULL);
        pthread_join(u2, NULL);
        {
            float f1 = 0, f2 = 0;
            int g1 = -1, g2 = -1;
            CHECK(k1.ans && k2.ans && !first_float(k1.ans, &f1, &g1) && !first_float(k2.ans, &f2, &g2) && f1 == 55.0f && f2 == 55.0f &&
                  ((g1 == 0) != (g2 == 0)), "t_pm_no_queue: one user's two asks at once: one fresh read, the other its cached answer");
        }
        unsetenv("SRS_TEST_CPUSEE_PM_MIN_MS");
        free(k1.ans); free(k2.ans);
    }
}


/* ------------------------------------------------------------------ task 10: the MSR allow-list */
static void t_chr_denied_msrs(void)
{
    unsigned m, bad = 0, n;
    static const unsigned one[] = { 0x1B, 0xC0010299, 0xC001029A, 0xC001029B, 0x174, 0x175, 0x176, 0x1D9, 0xC0000081, 0xC0000082, 0xC0000083,
                                    0xC0000084, 0xC0000100, 0xC0000101, 0xC0000102, 0xC0000103, 0x1DB, 0x1DC, 0x1DD, 0x1DE, 0x6A0, 0x6A2, 0x6A8,
                                    0xC001001A, 0xC001001D, 0xC0010058, 0xC0010112, 0xC0010113, 0xC0010117, 0xC0010130, 0xC0010132, 0xC0010133,
                                    0xC0010300, 0xC0010000, 0xC0010007, 0xC0010200, 0xC001020F };
    for (n = 0; n < sizeof one / sizeof one[0]; n++)
        if (chr_msr_allowed(one[n]) || !chr_msr_denied(one[n])) { printf("        allowed or not denied: 0x%X\n", one[n]); bad++; }
    CHECK(!bad, "t_chr_denied_msrs: APIC_BASE, RAPL 0xC0010299-B (AM-5), SYSENTER, DEBUGCTL, STAR..SF_MASK, FS/GS/KERNEL_GS base, TSC_AUX, LBR, CET, "
                "TOP_MEM, MMIO_CONF_BASE, TSEG, VM_HSAVE_PA, GHCB, RMP, LBRv2, the performance counters: denied, never allowed");
    for (bad = 0, n = 0; n < 32; n++)
        if (chr_msr_allowed(0xC0002002u + 0x10u * n) || chr_msr_allowed(0xC0002009u + 0x10u * n) ||
            !chr_msr_denied(0xC0002002u + 0x10u * n) || !chr_msr_denied(0xC0002009u + 0x10u * n)) bad++;
    CHECK(!bad, "t_chr_denied_msrs: MCA_ADDR (+2) and MCA_DEADDR (+9) of all 32 SMCA banks: denied (physical addresses)");
    for (bad = 0, m = 0xC0011030u; m <= 0xC001103Fu; m++) if (chr_msr_allowed(m) || !chr_msr_denied(m)) bad++;
    CHECK(!bad, "t_chr_denied_msrs: the whole IBS block 0xC0011030 .. 0xC001103F denied");
    for (bad = 0, m = 0xC0010000u; m <= 0xC0010007u; m++) if (chr_msr_allowed(m)) bad++;
    for (m = 0xC0010200u; m <= 0xC001020Fu; m++) if (chr_msr_allowed(m) || !chr_msr_denied(m)) bad++;
    CHECK(!bad, "t_chr_denied_msrs: the performance counters 0xC0010000-7 and 0xC0010200-F denied");
}

static void t_chr_named_only(void)
{
    static const unsigned unnamed[] = { 0xC0011024, 0xC0011025, 0xC0011026, 0xC001102B, 0xC001102D, 0xC001102F };
    unsigned n, bad = 0;
    for (n = 0; n < sizeof unnamed / sizeof unnamed[0]; n++) if (chr_msr_allowed(unnamed[n]) || chr_msr_name(unnamed[n])) bad++;
    CHECK(!bad, "t_chr_named_only (C1-3): the unnamed 0xC0011024-26, 2B, 2D, 2F refused, no name");
    for (bad = 0, n = 0; n < 32; n++) if (chr_msr_allowed(0xC0002007u + 0x10u * n) || chr_msr_name(0xC0002007u + 0x10u * n)) bad++;
    CHECK(!bad, "t_chr_named_only: SMCA +7 (no name) of every bank refused");
    CHECK(chr_msr_allowed(0xC0011029) && chr_msr_name(0xC0011029) && !strcmp(chr_msr_name(0xC0011029), "DE_CFG"), "t_chr_named_only: 0xC0011029 DE_CFG allowed");
    for (bad = 0, n = 0; n < 32; n++) if (!chr_msr_allowed(0xC0002001u + 0x10u * n) || !chr_msr_name(0xC0002001u + 0x10u * n)) bad++;
    CHECK(!bad, "t_chr_named_only: MCA_STATUS (+1) of every bank allowed, named");
    CHECK(chr_msr_name(0xC0002031) && !strcmp(chr_msr_name(0xC0002031), "MCA3_STATUS") && chr_msr_name(0xC00021FF) &&
          !strcmp(chr_msr_name(0xC00021FF), "MCA31_SYND2") && chr_msr_name(0xC0002000) && !strcmp(chr_msr_name(0xC0002000), "MCA0_CTL"),
          "t_chr_named_only: bank names MCA3_STATUS, MCA31_SYND2, MCA0_CTL");
    CHECK(!strcmp(chr_msr_name(0xC0010015), "HWCR") && !strcmp(chr_msr_name(0x10), "TSC") && !strcmp(chr_msr_name(0xC001006B), "PSTATE_DEF_7") &&
          !strcmp(chr_msr_name(0xC0011027), "DR0_ADDR_MASK"), "t_chr_named_only: HWCR, TSC, PSTATE_DEF_7, DR0_ADDR_MASK");
}

/* every allowed number in 0 .. 0xFFFF and 0xC0000000 .. 0xC001FFFF (where every row and range lies): exactly the list */
static void t_chr_sweep(void)
{
    int n = 0, i, named = 0, inlist, bad = 0, noname = 0, count = 0;
    const chr_msr_range *L = chr_msr_list(&n);
    unsigned m;
    for (i = 0; i < n; i++) if (L[i].lo == L[i].hi) named++;
    for (m = 0; ; m = m == 0xFFFFu ? 0xC0000000u : m + 1) {
        if (chr_msr_allowed(m)) {
            const char *nm = chr_msr_name(m);
            count++;
            if (!nm || !nm[0]) noname++;
            for (inlist = 0, i = 0; i < n; i++) if (m >= L[i].lo && m <= L[i].hi) inlist = 1;
            if (!inlist) { bad++; printf("        allowed, in no row or range: 0x%X\n", m); }
        }
        if (m == 0xC001FFFFu) break;
    }
    CHECK(named == CHR_MSR_NAMED && named == 35, "t_chr_sweep: 35 named rows (7 architectural, 18 AMD, 10 core configuration)");
    CHECK(count == 35 + 32 * 13, "t_chr_sweep: exactly 35 + 32 x 13 = 451 MSRs allowed in 0 .. 0xFFFF and 0xC0000000 .. 0xC001FFFF");
    CHECK(!bad && !noname, "t_chr_sweep: each allowed MSR is in a row or range of the list and has a name");
    CHECK(!chr_msr_allowed(0xFFFFFFFFu) && !chr_msr_allowed(0xC0020000u) && !chr_msr_allowed(0x40000000u), "t_chr_sweep: nothing outside");
}

static void t_chr_list_sane(void)
{
    int n = 0, i, sorted = 1, nodeny = 1, named = 1, ranges_after = 1, seen_range = 0;
    const chr_msr_range *L = chr_msr_list(&n);
    static const unsigned want[35] = { 0x10, 0x8B, 0xE7, 0xE8, 0x179, 0x17A, 0xC0000080, 0xC0010010, 0xC0010015, 0xC0010061, 0xC0010062,
                                       0xC0010063, 0xC0010064, 0xC0010065, 0xC0010066, 0xC0010067, 0xC0010068, 0xC0010069, 0xC001006A,
                                       0xC001006B, 0xC0010293, 0xC00102B0, 0xC00102B1, 0xC00102B2, 0xC00102B3, 0xC0011020, 0xC0011021,
                                       0xC0011022, 0xC0011023, 0xC0011027, 0xC0011028, 0xC0011029, 0xC001102A, 0xC001102C, 0xC001102E };
    int same = n >= 35;
    for (i = 0; i < n; i++) {
        if (L[i].lo == L[i].hi) {
            if (seen_range) ranges_after = 0;
            if (i && L[i - 1].lo == L[i - 1].hi && L[i].lo <= L[i - 1].lo) sorted = 0;
            if (chr_msr_denied(L[i].lo) || !chr_msr_allowed(L[i].lo)) nodeny = 0;
            if (!L[i].name || !L[i].name[0] || !L[i].what || !L[i].what[0] || strcmp(L[i].name, chr_msr_name(L[i].lo))) named = 0;
            if (i < 35 && L[i].lo != want[i]) same = 0;
        } else seen_range = 1;
    }
    CHECK(sorted && ranges_after, "t_chr_list_sane: the named rows are sorted and unique, the ranges come after them");
    CHECK(nodeny, "t_chr_list_sane: no named row is denied");
    CHECK(named, "t_chr_list_sane: every named row has its name and a plain description");
    CHECK(same, "t_chr_list_sane: the named rows are exactly the brief's list (Task 1 item 4)");
    CHECK(seen_range && n == 36 && L[35].lo == 0xC0002000u && L[35].hi == 0xC00021FFu, "t_chr_list_sane: one range after them: the 32 SMCA banks");
}

/* ------------------------------------------------------------------ task 10: taking over systemd's descriptors */
static int listening_socket(void)
{
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;   /* (an abstract name: no file) */
    snprintf(a.sun_path + 1, sizeof a.sun_path - 1, "srs-hwread-unit-%d-%d", (int)getpid(), s);
    if (s < 0 || bind(s, (struct sockaddr *)&a, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + strlen(a.sun_path + 1))) || listen(s, 4)) return -1;
    return s;
}

static int fd_open(int fd) { return fcntl(fd, F_GETFD) != -1; }

/* put fd on number at (closing whatever was there) */
static void place(int fd, int at) { if (fd != at) { dup2(fd, at); close(fd); } }

static void t_take_fds(void)
{
    char p[600];
    const char *r;
    int s, f, st_ok;
    struct stat st;
    snprintf(p, sizeof p, "%s/plain-msr0", root);
    put("plain-msr0", "x", 1);
    /* plain activation: one socket on 3, no names: nothing changes */
    s = listening_socket(); place(s, 3);
    r = bhr_take_open_files("1", NULL);
    CHECK(r && !strcmp(r, "1") && fd_open(3) && !fstat(3, &st) && S_ISSOCK(st.st_mode), "t_take_fds: one socket, no names: \"1\", the socket stays on 3");
    r = bhr_take_open_files("1", "srs-burnerd.socket");
    CHECK(r && !strcmp(r, "1") && fd_open(3), "t_take_fds: one socket named: \"1\"");
    /* a regular file named msr0 after the socket: closed, not kept; "1" */
    f = open(p, O_RDONLY | O_CLOEXEC); place(f, 4);
    r = bhr_take_open_files("2", "srs-burnerd.socket:msr0");
    CHECK(r && !strcmp(r, "1") && !fd_open(4) && fd_open(3), "t_take_fds: a regular file named msr0: closed, the socket kept on 3");
    /* the socket LAST, a regular file on 3: the socket goes to 3, its old number is closed */
    close(3);
    f = open(p, O_RDONLY | O_CLOEXEC); place(f, 3);
    s = listening_socket(); place(s, 4);
    r = bhr_take_open_files("2", "msr0:srs-burnerd.socket");
    st_ok = !fstat(3, &st) && S_ISSOCK(st.st_mode);
    CHECK(r && !strcmp(r, "1") && st_ok && !fd_open(4), "t_take_fds (F29): socket last: moved to 3, its old number closed");
    /* two sockets: the original text (the existing check refuses) */
    s = listening_socket(); place(s, 4);
    r = bhr_take_open_files("2", "a:b");
    CHECK(r && !strcmp(r, "2") && fd_open(3) && fd_open(4), "t_take_fds: two sockets: the original \"2\" (refused by the existing check)");
    close(4);
    /* garbage or a huge count: the original text, nothing touched */
    CHECK(!strcmp(bhr_take_open_files("x", NULL), "x") && !strcmp(bhr_take_open_files("99999999", NULL), "99999999") &&
          !strcmp(bhr_take_open_files("", NULL), "") && !strcmp(bhr_take_open_files("0", NULL), "0") && !strcmp(bhr_take_open_files("+1", NULL), "+1") && fd_open(3),
          "t_take_fds: \"x\", \"99999999\", \"\", \"0\", \"+1\": returned as they are, nothing closed");
    CHECK(bhr_take_open_files(NULL, NULL) == NULL, "t_take_fds: no LISTEN_FDS: NULL back");
    close(3);
    {   /* no descriptor kept in this process (no char 202 here): msr_cpus stays 0 */
        bd_buf o = { 0 };
        bhr_status(&o);
        CHECK(o.b && !strcmp(o.b, ",\"hw_read\":{\"msr_cpus\":0}"), "t_take_fds: nothing kept: msr_cpus 0");
        bd_buf_free(&o);
    }
}

/* fix round 1 (review I1), in the probe child (two made-up CPUs kept): msr_read keeps one fresh read of each MSR per second per
   user (peer uid), and one machine-check bank ask per second per user. Counts the fake's logged preads */
static int npread_log(void)
{
    const char *lf = getenv("FAKE_SYSFS_LOG");
    char l[400];
    int n = 0;
    FILE *f = lf ? fopen(lf, "r") : NULL;
    if (!f) return -1;
    while (fgets(l, sizeof l, f)) if (strstr(l, "/msr\tpread ")) n++;
    fclose(f);
    return n;
}

static int age_of(const char *a)
{
    const char *res = tj_key(a, "result");
    int age = -1;
    if (!res || !tj_num(tj_key(res, "age_ms"), &age)) return -1;
    return age;
}

static void *probe_thread(void *arg)
{
    char **out = arg;
    *out = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", 1002);
    return NULL;
}

#define PC(cond, what) do { if (cond) printf("probe-cache: ok %s\n", what); else printf("probe-cache: FAIL %s (%s)\n", what, a ? a : ""); } while (0)
static void probe_cache(void)
{
    char *a = NULL, *b = NULL;
    int n0, n;
    pthread_t t1, t2;
    n0 = npread_log();
    a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", 1000);
    n = npread_log();
    PC(strstr(a, "\"value\":\"0x0000000009000011\"") && age_of(a) == 0 && n - n0 == 2, "uid 1000 HWCR: read now (2 preads, age_ms 0)");
    free(a); n0 = n;
    a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", 1000);
    n = npread_log();
    PC(strstr(a, "0x0000000009000011") && age_of(a) >= 1 && n == n0, "uid 1000 HWCR again within the second: cached (0 preads, age_ms >= 1)");
    free(a); n0 = n;
    a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", 1001);
    n = npread_log();
    PC(strstr(a, "0x0000000009000011") && age_of(a) == 0 && n - n0 == 2, "uid 1001 HWCR in the same second: its own fresh read (2 preads)");
    free(a); n0 = n;
    a = ask("{\"method\":\"msr_read\"}", 1000);
    n = npread_log();
    PC(strstr(a, "\"msrs\":[") && age_of(a) >= 1 && n - n0 == 34 * 2, "uid 1000 the named list: only the 34 stale rows read (68 preads), age_ms = the oldest row's");
    free(a); n0 = n;
    a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0002031\"}", 1000);
    n = npread_log();
    PC(strstr(a, "\"ok\":true") && n - n0 == 2, "uid 1000 a bank register (MCA3_STATUS): read");
    free(a); n0 = n;
    a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0002021\"}", 1000);
    n = npread_log();
    PC(strstr(a, "\"code\":\"busy\"") && n == n0, "uid 1000 another bank register within the second: busy, 0 preads");
    free(a); n0 = n;
    setenv("FAKE_SYSFS_FAULT", "msr-slow", 1);   /* each pread takes 300 ms: the two asks overlap */
    a = b = NULL;
    pthread_create(&t1, NULL, probe_thread, &a);
    pthread_create(&t2, NULL, probe_thread, &b);
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);
    unsetenv("FAKE_SYSFS_FAULT");
    n = npread_log();
    PC(a && b && strstr(a, "0x0000000009000011") && strstr(b, "0x0000000009000011") && !strstr(a, "busy") && !strstr(b, "busy") && n - n0 == 2,
       "uid 1002 two asks at once: the second waits for the first (no busy), one read (2 preads)");
    free(a); free(b);
    a = NULL;
    {   /* review M-10: 16 users kept; a slot with a read younger than a second is never evicted (that would reset its throttle) */
        int u, bad = 0;
        usleep(1100000);   /* every earlier slot is stale now */
        for (u = 4000; u < 4016; u++) {
            a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", (unsigned)u);
            if (!strstr(a, "\"ok\":true")) bad++;
            free(a);
        }
        PC(bad == 0, "16 new users: each got a read (stale slots replaced)");
        n0 = npread_log();
        a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", 4016);
        n = npread_log();
        PC(strstr(a, "\"code\":\"busy\"") && n == n0, "a 17th user while all 16 slots are younger than a second: busy, 0 preads (no eviction)");
        free(a);
        a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", 4000);
        n = npread_log();
        PC(strstr(a, "\"ok\":true") && age_of(a) >= 1 && n == n0, "... user 4000 still has its cached read (its throttle was not reset)");
        free(a);
        usleep(1100000);
        a = ask("{\"method\":\"msr_read\",\"msr\":\"0xC0010015\"}", 4016);
        PC(strstr(a, "\"ok\":true") && age_of(a) == 0, "a second later the 17th user is served");
        free(a);
        a = NULL;
    }
}
#undef PC

/* the owner's rule: a descriptor the service keeps cannot write an MSR. In a child under fake-sysfs.so (which makes the made-up
   ROOT/dev/cpu/N/msr look like char 202:N), handed over as systemd does (read-only) and taken over by bhr_take_open_files:
   pwrite on every kept descriptor fails with EBADF (the kernel's answer, the fake only logs the attempt FORBIDDEN) */
static int probe_child(void)
{
    int fd, kept = 0, refused = 0;
    const char *r = bhr_take_open_files(getenv("LISTEN_FDS"), getenv("LISTEN_FDNAMES"));
    for (fd = 3; fd < 64; fd++) {
        struct stat st;
        unsigned long long v = 0x5A5A;
        if (fstat(fd, &st) || !S_ISCHR(st.st_mode) || major(st.st_rdev) != 202) continue;
        kept++;
        errno = 0;
        if (pwrite(fd, &v, 8, 0xC0010015) < 0 && errno == EBADF) refused++;
    }
    {
        struct stat s3;
        int sock3 = !fstat(3, &s3) && S_ISSOCK(s3.st_mode);
        printf("probe: r=%s kept=%d refused=%d sock3=%d\n", r ? r : "(null)", kept, refused, sock3);
    }
    probe_cache();
    return 0;
}

static void t_take_pwrite(const char *self, const char *shim)
{
    char dev[600], log[600], out[700], cmd[2000], line[200] = "";
    FILE *f;
    int i, forb = 0;
    if (!shim || !shim[0]) { printf("  skip  t_take_pwrite: no fake-sysfs.so given\n"); return; }
    for (i = 0; i < 2; i++) {
        snprintf(dev, sizeof dev, "dev/cpu/%d", i);
        { char q[700]; snprintf(q, sizeof q, "%s/dev", root); mkdir(q, 0755); snprintf(q, sizeof q, "%s/dev/cpu", root); mkdir(q, 0755);
          snprintf(q, sizeof q, "%s/%s", root, dev); mkdir(q, 0755); }
        snprintf(dev, sizeof dev, "dev/cpu/%d/msr", i);
        put(dev, "", 0);
        snprintf(dev, sizeof dev, "dev/cpu/%d/msr.fake", i);
        put(dev, "0xC0010015 0x0000000009000011\n0xC0002031 0x9C00000000010150\n0xC0002021 0x0000000000000001\n",
            strlen("0xC0010015 0x0000000009000011\n0xC0002031 0x9C00000000010150\n0xC0002021 0x0000000000000001\n"));
    }
    snprintf(log, sizeof log, "%s/probe.log", root);
    snprintf(out, sizeof out, "%s/probe.out", root);
    /* socket LAST (msr0 on 3, msr1 on 4, the socket on 5), as the shell would hand them over; the child is this program */
    snprintf(cmd, sizeof cmd,
             "python3 -I -c 'import os, socket, sys\n"
             "r = sys.argv[1]; s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.bind(\"\\0srs-hwread-probe-%d\"); s.listen(2)\n"
             "fds = [os.open(r + \"/dev/cpu/0/msr\", os.O_RDONLY), os.open(r + \"/dev/cpu/1/msr\", os.O_RDONLY), s.detach()]\n"
             "hi = [os.dup(x) for x in fds]\n"
             "[os.close(x) for x in fds]\n"
             "for i, x in enumerate(hi):\n    os.dup2(x, 3 + i); os.close(x)\n"
             "os.environ.pop(\"FAKE_SYSFS_ALERT_LOG\", None)   # this probe makes its own FORBIDDEN pwrite on purpose: not for the gate alert log\n"
             "env = dict(os.environ, LISTEN_FDS=\"3\", LISTEN_FDNAMES=\"msr0:msr1:srs-burnerd.socket\", LD_PRELOAD=sys.argv[2], FAKE_SYSFS_ROOT=r, FAKE_SYSFS_LOG=sys.argv[3],"
             " ASAN_OPTIONS=\"verify_asan_link_order=0:detect_leaks=0\")\n"
             "os.execve(sys.argv[4], [sys.argv[4], \"--probe\"], env)' '%s' '%s' '%s' '%s' >'%s' 2>&1",
             (int)getpid(), root, shim, log, self, out);
    if (system(cmd)) { /* the output says */ }
    if ((f = fopen(out, "r"))) { while (fgets(line, sizeof line, f)) if (!strncmp(line, "probe:", 6)) break; fclose(f); }
    if ((f = fopen(log, "r"))) { char l2[400]; while (fgets(l2, sizeof l2, f)) if (strstr(l2, "FORBIDDEN") && strstr(l2, "pwrite")) forb++; fclose(f); }
    CHECK(strstr(line, "r=1 kept=2 refused=2 sock3=1") != NULL, "t_take_pwrite: under the fake, msr0 and msr1 kept, the socket moved to 3; "
                                                                "pwrite on each kept descriptor fails with EBADF (read-only: no MSR write possible)");
    if (!strstr(line, "r=1 kept=2 refused=2 sock3=1")) printf("        got: %s\n", line);
    CHECK(forb == 2, "t_take_pwrite: ... the fake saw both attempts (logged FORBIDDEN), so the EBADF is the kernel's");
    {   /* fix round 1 (I1): the per-(user, MSR) limit, through bd_answer in the same child */
        int okn = 0, bad = 0;
        if ((f = fopen(out, "r"))) {
            while (fgets(line, sizeof line, f)) {
                if (!strncmp(line, "probe-cache: ok", 15)) okn++;
                else if (!strncmp(line, "probe-cache: FAIL", 17)) { bad++; printf("        %s", line); }
            }
            fclose(f);
        }
        CHECK(okn == 11 && !bad, "t_msr_cache (I1): one fresh read of each MSR per second per user; another user reads its own; the list "
                                "reads only stale rows; a second bank ask within the second is busy with no pread; a same-user second ask "
                                "waits for the first; 16 users kept, none evicted while young (11 sub-checks)");
    }
}

int main(int argc, char **argv)
{
    const char *t = getenv("TMPDIR");
    if (argc > 1 && !strcmp(argv[1], "--probe")) return probe_child();   /* t_take_pwrite's child (under fake-sysfs.so) */
    setenv("SRS_TESTING", "1", 1);
    printf("== cpu_hwread: the allow-lists\n");
    t_umc_family();
    t_umc_off();
    printf("== cpu_hwread: the MSR allow-list (task 10)\n");
    t_chr_denied_msrs();
    t_chr_named_only();
    t_chr_sweep();
    t_chr_list_sane();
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
    t_pm_evict();
    t_refusals();
    t_ec();
    printf("== burnerd_hwread: systemd's descriptors (task 10)\n");
    t_take_fds();
    t_take_pwrite(argv[0], argc > 1 ? argv[1] : NULL);
    printf("== fix round 1: nothing queues behind srs-root's lock or smu_mu\n");
    t_umc_no_queue();
    t_umc_smu_held();
    t_pm_no_queue();
    {
        char cmd[400];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
        if (strstr(root, "srs-hwread-unit.") && system(cmd)) { /* left behind: harmless */ }
    }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
