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

#include <fcntl.h>
#include <pthread.h>
#include <sys/file.h>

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
