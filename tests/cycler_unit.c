/* tests/cycler_unit.c - the Core Cycler's pure parts, on made-up sysfs trees (no CPU load):
 *   - cpu_topo: physical cores in package/die/core order, CPU -> core lookup, offline CPUs left out.
 *   - mce_watch: machine-check reports from the kernel log (fixtures in tests/fixtures/), tied to CPUs.
 *
 *   tests/cycler_unit      (make test-cycler builds and runs it)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_topo.h"
#include "mce_watch.h"
#include "cpu_loads.h"
#include "bench_compute.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)

/* ---- a made-up sysfs tree (reusable: later Core Cycler parts build theirs the same way) ---- */
typedef struct {
    int core_id, die_id;
    const char *siblings;   /* thread_siblings_list text, e.g. "3,11" */
    int online;             /* 0 / 1; -1 = no "online" file */
} t_cpu;

static char root[128];

static void mk(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mk(const char *fmt, ...)
{
    char p[512];
    size_t l = (size_t)snprintf(p, sizeof p, "%s", root);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p + l, sizeof p - l, fmt, ap);
    va_end(ap);
    mkdir(p, 0755);
}

static void put(const char *val, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(const char *val, const char *fmt, ...)
{
    char p[512];
    size_t l = (size_t)snprintf(p, sizeof p, "%s", root);
    va_list ap;
    FILE *f;
    va_start(ap, fmt);
    vsnprintf(p + l, sizeof p - l, fmt, ap);
    va_end(ap);
    f = fopen(p, "w");
    if (f) {
        fprintf(f, "%s\n", val);
        fclose(f);
    }
}

/* build the tree under a fresh mkdtemp folder and point the code at it */
static void tree(int ncpu, const t_cpu *c)
{
    int i;
    char tmpl[] = "/tmp/srs-cycler-XXXXXX";
    if (!mkdtemp(tmpl)) {
        perror("mkdtemp");
        exit(2);
    }
    snprintf(root, sizeof root, "%s", tmpl);
    mk("/sys");
    mk("/sys/devices");
    mk("/sys/devices/system");
    mk("/sys/devices/system/cpu");
    for (i = 0; i < ncpu; i++) {
        char b[16];
        mk("/sys/devices/system/cpu/cpu%d", i);
        mk("/sys/devices/system/cpu/cpu%d/topology", i);
        snprintf(b, sizeof b, "%d", c[i].core_id);
        put(b, "/sys/devices/system/cpu/cpu%d/topology/core_id", i);
        put("0", "/sys/devices/system/cpu/cpu%d/topology/physical_package_id", i);
        snprintf(b, sizeof b, "%d", c[i].die_id);
        put(b, "/sys/devices/system/cpu/cpu%d/topology/die_id", i);
        put(c[i].siblings, "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", i);
        if (c[i].online >= 0)
            put(c[i].online ? "1" : "0", "/sys/devices/system/cpu/cpu%d/online", i);
    }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
}

static void untree(void)
{
    char cmd[200];
    if (strncmp(root, "/tmp/srs-cycler-", 16) == 0) {
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
        if (system(cmd)) { /* best effort */ }
    }
    unsetenv("SRS_TEST_SYSFS_ROOT");
}

/* 'half' cores with 2 threads each, the 7800X3D way: cpuN is core N%half, siblings N%half and N%half+half */
static void smt2(int half, t_cpu *c, char sib[][16])
{
    int i;
    for (i = 0; i < half * 2; i++) {
        snprintf(sib[i], 16, "%d,%d", i % half, i % half + half);
        c[i] = (t_cpu){ i % half, 0, sib[i], i ? 1 : -1 };
    }
}

static void t_topo_7800x3d(void)
{
    t_cpu c[16];
    char sib[16][16];
    ct_core k[CT_MAX_CORES];
    int n;
    puts("== t_topo_7800x3d");
    smt2(8, c, sib);
    tree(16, c);
    n = ct_cores(k, CT_MAX_CORES);
    CHECK(n == 8, "8 physical cores");
    CHECK(k[3].ncpu == 2 && k[3].cpu[0] == 3 && k[3].cpu[1] == 11, "core 3 = CPUs 3 and 11");
    CHECK(k[3].index == 3, "index 3");
    CHECK(ct_core_of_cpu(k, 8, 11) == 3, "CPU 11 is in core 3");
    CHECK(ct_core_of_cpu(k, 8, 99) == -1, "unknown CPU = -1");
    untree();
}

static void t_topo_gaps(void)
{
    static const int ids[6] = { 0, 1, 2, 4, 5, 6 };
    t_cpu c[12];
    ct_core k[CT_MAX_CORES];
    int i, n;
    puts("== t_topo_gaps");
    for (i = 0; i < 12; i++)
        c[i] = (t_cpu){ ids[i % 6], 0, "", i ? 1 : -1 };
    tree(12, c);
    n = ct_cores(k, CT_MAX_CORES);
    CHECK(n == 6, "6 cores (core 3 disabled)");
    CHECK(k[3].core_id == 4 && k[3].index == 3, "4th core has core_id 4, index 3");
    untree();
}

static void t_topo_offline(void)
{
    t_cpu c[16];
    char sib[16][16];
    ct_core k[CT_MAX_CORES];
    int n, i, j, seen = 0;
    puts("== t_topo_offline");
    smt2(8, c, sib);
    c[5].online = 0;
    tree(16, c);
    n = ct_cores(k, CT_MAX_CORES);
    for (i = 0; i < n; i++)
        for (j = 0; j < k[i].ncpu; j++)
            if (k[i].cpu[j] == 5)
                seen = 1;
    CHECK(n == 8 && !seen, "cpu5 is in no core");
    CHECK(k[5].ncpu == 1 && k[5].cpu[0] == 13, "core 5 keeps only CPU 13");
    CHECK(ct_core_of_cpu(k, n, 5) == -1, "CPU 5 has no core");
    untree();
}

static void t_topo_two_die(void)
{
    t_cpu c[12];
    ct_core k[CT_MAX_CORES];
    int i, n;
    puts("== t_topo_two_die");
    for (i = 0; i < 12; i++)   /* CPUs 0..5 on die 1, 6..11 on die 0: die 0 must still come first */
        c[i] = (t_cpu){ i % 6, i < 6, "", i ? 1 : -1 };
    tree(12, c);
    n = ct_cores(k, CT_MAX_CORES);
    CHECK(n == 12, "2 dies x 6 cores = 12");
    CHECK(k[0].die == 0 && k[0].cpu[0] == 6 && k[5].die == 0 && k[6].die == 1 && k[6].cpu[0] == 0,
          "die 0 first, then die 1, core_id restarting at 0");
    untree();
}

/* ---- mce_watch ---- */
static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *b;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    if (b) b[n] = 0;
    fclose(f);
    return b;
}

/* every line of text with a kmsg record prefix */
static char *as_records(const char *text)
{
    size_t n = strlen(text), o = 0;
    char *out = malloc(n * 12 + 16);
    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t)(nl - p) : strlen(p);
        o += (size_t)sprintf(out + o, "6,%zu,%zu,-;", o / 40 + 1, o + 1000);
        memcpy(out + o, p, l);
        o += l;
        out[o++] = '\n';
        p += l + (nl ? 1 : 0);
    }
    out[o] = 0;
    return out;
}

static void t_mce_zen4(void)
{
    t_cpu c[16];
    char sib[16][16];
    ct_core k[CT_MAX_CORES];
    mce_event ev[8];
    char *t = slurp("tests/fixtures/mce-amd-zen4-decode.txt");
    int n;
    puts("== t_mce_zen4");
    CHECK(t != NULL, "fixture read");
    n = t ? mce_parse_text(t, ev, 8) : 0;
    CHECK(n == 3, "3 events (a comment and an unrelated line in between are skipped)");
    CHECK(ev[0].cpu == 3 && ev[0].bank == 3 && ev[0].corrected == 1 && ev[0].shared == 0 && !strcmp(ev[0].what, "Decode Unit"),
          "event 0 = CPU 3, bank 3, corrected, not shared, Decode Unit");
    CHECK(ev[1].cpu == 2 && ev[1].bank == 3, "event 1 = CPU 2");
    CHECK(ev[2].cpu == 11 && ev[2].corrected == 1, "event 2 = CPU 11 (the Over block still counts once)");
    smt2(8, c, sib);
    tree(16, c);
    CHECK(ct_cores(k, CT_MAX_CORES) == 8 && ct_core_of_cpu(k, 8, 11) == 3, "CPU 11 is in core 3 of the 7800X3D tree");
    untree();
    CHECK(mce_parse_text("", ev, 8) == 0 && mce_parse_text(NULL, ev, 8) == 0, "empty text = no events");
    CHECK(mce_parse_text(t ? t : "", ev, 2) == 2, "max is honoured");
    free(t);
}

static void t_mce_shared(void)
{
    mce_event ev[8];
    char *t = slurp("tests/fixtures/mce-amd-shared.txt");
    int n;
    puts("== t_mce_shared");
    n = t ? mce_parse_text(t, ev, 8) : 0;
    CHECK(n == 5, "5 events");
    CHECK(ev[0].cpu == 5 && ev[0].bank == 16 && ev[0].shared == 1 && ev[0].corrected == 1 && !strcmp(ev[0].what, "Unified Memory Controller"),
          "UMC block is shared");
    CHECK(ev[1].shared == 1 && !strcmp(ev[1].what, "L3 Cache"), "L3 block is shared");
    CHECK(ev[2].corrected == 0 && ev[2].shared == 0 && ev[2].cpu == 4, "uncorrected block: not corrected, CPU 4");
    CHECK(ev[3].shared == 1 && !strcmp(ev[3].what, "Coherent Station") && ev[3].cpu == 7, "Coherent Station block is shared");
    CHECK(ev[4].shared == 1 && !strcmp(ev[4].what, "Power, Interrupts, etc."), "PIE block is shared");
    free(t);
}

#define HDR "mce: [Hardware Error]: Machine check events logged\n"
#define BLK(cpu, unit) \
    "[Hardware Error]: Corrected error, no action required.\n" \
    "[Hardware Error]: CPU:" #cpu " (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|SyndV|-|-|-]: 0x9820000000010150\n" \
    "[Hardware Error]: IPID: 0x000300b020069600\n" \
    "[Hardware Error]: " unit " Ext. Error Code: 1\n"

static void t_mce_allowlist(void)
{
    mce_event ev[8];
    puts("== t_mce_allowlist");
    CHECK(mce_parse_text(HDR BLK(1, "Load Store Unit"), ev, 8) == 1 && ev[0].shared == 0, "Load Store Unit = per core");
    CHECK(mce_parse_text(HDR BLK(1, "Floating Point Unit"), ev, 8) == 1 && ev[0].shared == 0, "Floating Point Unit = per core");
    CHECK(mce_parse_text(HDR BLK(1, "Parameter Block"), ev, 8) == 1 && ev[0].shared == 1, "unknown unit = shared");
    CHECK(mce_parse_text(HDR "[Hardware Error]: Corrected error, no action required.\n"
                         "[Hardware Error]: CPU:4 (19:61:2) MC9_STATUS[-|CE|-|-|-|-|-|-|-|-]: 0x9820000000000000\n"
                         "[Hardware Error]: Bank 9 is reserved.\n", ev, 8) == 1 && ev[0].shared == 1 && ev[0].what[0] == 0,
          "no unit line (reserved bank) = shared");
}

static void t_mce_burst(void)
{
    mce_event ev[8];
    int n;
    puts("== t_mce_burst");
    /* headers come early; one lands inside block A's decode lines: A must keep its Ext line */
    n = mce_parse_text(HDR HDR
        "[Hardware Error]: Corrected error, no action required.\n"
        "[Hardware Error]: CPU:1 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|SyndV|-|-|-]: 0x9820000000010150\n"
        HDR
        "[Hardware Error]: Unified Memory Controller Ext. Error Code: 0\n"
        BLK(2, "Decode Unit")
        BLK(5, "L2 Cache"), ev, 8);
    CHECK(n == 3, "3 headers, 3 blocks = 3 events (no spare)");
    CHECK(n == 3 && ev[0].cpu == 1 && !strcmp(ev[0].what, "Unified Memory Controller") && ev[0].shared == 1,
          "block A keeps the Ext line that came after a header");
    CHECK(n == 3 && ev[1].cpu == 2 && ev[1].shared == 0 && ev[2].cpu == 5 && !strcmp(ev[2].what, "L2 Cache"), "B and C intact");
}

static void t_mce_undecoded(void)
{
    mce_event ev[8];
    int n;
    puts("== t_mce_undecoded");
    n = mce_parse_text(HDR "[Hardware Error]: CPU 4: Machine Check: 0 Bank 3: 9820000000010150\n", ev, 8);
    CHECK(n == 1 && ev[0].cpu == 4 && ev[0].bank == 3 && ev[0].corrected == 1 && ev[0].shared == 1,
          "default format: CPU 4, bank 3, corrected (UC bit clear), shared (unit unknown)");
    n = mce_parse_text(HDR "[Hardware Error]: CPU 6: Machine Check Exception: 4 Bank 5: be00000000800400\n", ev, 8);
    CHECK(n == 1 && ev[0].cpu == 6 && ev[0].corrected == 0, "exception with UC bit = not corrected");
    n = mce_parse_text(HDR, ev, 8);
    CHECK(n == 1 && ev[0].cpu == -1 && ev[0].shared == 1, "header with nothing after it = cpu -1, shared");
    n = mce_parse_text(HDR HDR BLK(3, "Decode Unit"), ev, 8);
    CHECK(n == 2 && ev[0].cpu == 3 && ev[1].cpu == -1, "2 headers, 1 decoded block: the other is cpu -1");
}

static void t_mce_busy_log(void)
{
    char path[160], why[200];
    mce_event ev[4];
    mce_watch *w;
    FILE *f;
    struct timespec ts = { 0, 600000000 };
    int i;
    puts("== t_mce_busy_log");
    snprintf(path, sizeof path, "/tmp/srs-cycler-busy-%d.log", (int)getpid());
    f = fopen(path, "w");
    fclose(f);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_KMSG", path, 1);
    w = mce_open(why, sizeof why);
    CHECK(w != NULL, "opens");
    if (w) {
        f = fopen(path, "a");
        fputs(HDR BLK(3, "Decode Unit"), f);
        fclose(f);
        mce_poll(w, ev, 4);
        for (i = 0; i < 3; i++) {   /* unrelated lines keep coming for 1.8 s */
            nanosleep(&ts, NULL);
            f = fopen(path, "a");
            fputs("usb 1-1: noise\n", f);
            fclose(f);
        }
        CHECK(mce_poll(w, ev, 4) == 1 && ev[0].cpu == 3, "completes 1 s after its own last line, noise or not");
        f = fopen(path, "a");
        fputs(HDR BLK(2, "Decode Unit"), f);
        fclose(f);
        CHECK(mce_poll(w, ev, 4) == 0, "fresh block pending");
        CHECK(mce_flush(w, ev, 4) == 1 && ev[0].cpu == 2, "flush returns the open block");
        CHECK(mce_flush(w, ev, 4) == 0, "and only once");
        mce_close(w);
    }
    unsetenv("SRS_TEST_CYCLER_KMSG");
    unsetenv("SRS_TESTING");
    unlink(path);
}

static void t_mce_kmsg_records(void)
{
    mce_event a[8], b[8];
    char *t = slurp("tests/fixtures/mce-amd-zen4-decode.txt");
    char *r = t ? as_records(t) : NULL;
    int n;
    puts("== t_mce_kmsg_records");
    n = r ? mce_parse_text(r, b, 8) : 0;
    CHECK(n == 3 && b[0].cpu == 3 && b[2].cpu == 11 && !strcmp(b[0].what, "Decode Unit"), "records give the same 3 events");
    CHECK(n == 3 && b[0].t_us > 0, "records carry the kernel time");
    CHECK(t && mce_parse_text(t, a, 8) == 3 && a[1].cpu == b[1].cpu, "plain lines agree");
    free(t);
    free(r);
}

static void t_mce_eperm(void)
{
    char why[200];
    mce_watch *w;
    puts("== t_mce_eperm");
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_KMSG", "/nonexistent/x", 1);
    w = mce_open(why, sizeof why);
    CHECK(w == NULL, "unreadable log = NULL");
    CHECK(strstr(why, "not checked") != NULL, "a plain sentence says errors are not checked");
    unsetenv("SRS_TEST_CYCLER_KMSG");
    unsetenv("SRS_TESTING");
}

static void t_mce_follow(void)
{
    char path[160], why[200], *t = slurp("tests/fixtures/mce-amd-zen4-decode.txt");
    char one[600];
    mce_event ev[4];
    mce_watch *w;
    FILE *f;
    struct timespec ts = { 1, 100000000 };
    puts("== t_mce_follow");
    snprintf(path, sizeof path, "/tmp/srs-cycler-follow-%d.log", (int)getpid());
    f = fopen(path, "w");
    fputs("# start\nusb 1-1: something unrelated\n", f);
    fclose(f);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_KMSG", path, 1);
    w = mce_open(why, sizeof why);
    CHECK(w != NULL, "opens the test file");
    if (w && t) {
        const char *p = strstr(t, "mce: [Hardware Error]");
        const char *q = p ? strstr(p + 10, "usb 1-1") : NULL;   /* the first block only */
        snprintf(one, sizeof one, "%.*s", (int)(q ? q - p : 0), p ? p : "");
        f = fopen(path, "a");
        fputs(one, f);
        fclose(f);
        CHECK(mce_poll(w, ev, 4) == 0, "a block just written is not complete yet");
        nanosleep(&ts, NULL);
        CHECK(mce_poll(w, ev, 4) == 1 && ev[0].cpu == 3, "after 1 s of quiet: 1 event, CPU 3");
        CHECK(mce_poll(w, ev, 4) == 0, "and not again");
        mce_close(w);
    }
    unsetenv("SRS_TEST_CYCLER_KMSG");
    unsetenv("SRS_TESTING");
    unlink(path);
    free(t);
}


/* ---- checked loads (cpu_loads): the only real CPU work in this file, a pass or two of ~0.25 s each ---- */
static double mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void t_load_int_known(void)
{
    /* reference: an independent Python version of the same chain (splitmix64 fill of 8192 words from the seed,
       then x = seed ^ 0x243F6A8885A308D3; per word: x ^= w; x ^= x << 13; x ^= x >> 7; x ^= x << 17; x *= 0x2545F4914F6CDD1D) */
    printf("checked loads\n");
    CHECK(cl_int_checksum(1) == 0xac9fcfeacb97bf03ULL, "integer load: seed 1 checksum matches the reference value");
    CHECK(cl_int_checksum(1) != cl_int_checksum(2), "integer load: another seed gives another checksum");
}

static void t_load_each_clean(void)
{
    int l;
    for (l = 0; l < CL_N; l++) {
        cl_state *s;
        volatile int run = 1;
        long bad = 0;
        double t;
        char m[96];
        if (l == CL_STEPS) continue;   /* its own timing test below */
        snprintf(m, sizeof m, "%s load: 2 passes, no wrong results", cl_id[l]);
        if (!cl_available(l)) { printf("  skip  %s load (not on this CPU)\n", cl_id[l]); continue; }
        s = cl_new(l, 1);
        CHECK(s != NULL, "load state allocated");
        if (!s) continue;
        t = cl_pass(s, &run, &bad);
        t += cl_pass(s, &run, &bad);
        CHECK(bad == 0 && t > 0.3 && t < 1.5, m);
        cl_free(s);
    }
}

static void t_load_fault(void)
{
    cl_state *s;
    volatile int run = 1;
    long bad = 0;
    if (!cl_available(CL_AVX2)) { printf("  skip  fault hook (no AVX2)\n"); return; }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_FAULT", "avx2", 1);
    s = cl_new(CL_AVX2, 1);
    cl_pass(s, &run, &bad);
    CHECK(bad == 1, "fault hook: the next AVX2 pass reports exactly 1 bad result");
    cl_free(s);
    {   /* another load is untouched */
        cl_state *t = cl_new(CL_SHA, 1);
        long b2 = 0;
        cl_pass(t, &run, &b2);
        CHECK(b2 == 0, "fault hook: other loads are not affected");
        cl_free(t);
    }
    unsetenv("SRS_TEST_CYCLER_FAULT");
    unsetenv("SRS_TESTING");
}

static void t_load_isa_force(void)
{
    void *w = cp_burn_new_isa(CP_ISA_SSE2);
    CHECK(w != NULL && !strcmp(cp_burn_isa(w), "SSE2"), "cp_burn_new_isa(SSE2) gives a burner");
    cp_burn_free(w);
    w = cp_burn_new_isa(CP_NISA + 5);
    CHECK(w == NULL, "an unsupported ISA gives NULL");
    w = cp_burn_new();
    CHECK(w != NULL, "cp_burn_new() still works (best path)");
    cp_burn_free(w);
}

static void t_load_steps_time(void)
{
    cl_state *s = cl_new(CL_STEPS, 1);
    volatile int run = 1;
    long bad = 0;
    double t0 = mono(), r, el;
    r = cl_pass(s, &run, &bad);
    el = mono() - t0;
    CHECK(r > 0.65 && r < 0.85 && el > 0.65 && el < 0.85 && bad == 0, "Idle-to-load steps: one pass is a 0.25 s burst and 0.5 s idle");
    cl_free(s);
}

int main(void)
{
    t_topo_7800x3d();
    t_topo_gaps();
    t_topo_offline();
    t_topo_two_die();
    t_mce_zen4();
    t_mce_shared();
    t_mce_kmsg_records();
    t_mce_allowlist();
    t_mce_burst();
    t_mce_undecoded();
    t_mce_eperm();
    t_mce_follow();
    t_mce_busy_log();
    t_load_int_known();
    t_load_each_clean();
    t_load_fault();
    t_load_isa_force();
    t_load_steps_time();
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
