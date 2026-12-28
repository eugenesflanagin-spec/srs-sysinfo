/* tests/cycler_unit.c - the Core Cycler, on made-up sysfs trees:
 *   - cpu_topo: physical cores in package/die/core order, CPU -> core lookup, offline CPUs left out.
 *   - mce_watch: machine-check reports from the kernel log (fixtures in tests/fixtures/), tied to CPUs.
 *   - cpu_loads: the checked loads (a pass or two of ~0.25 s each), known answers for the Core Cycler.
 *   - cycler: whole runs of the engine on a made-up 2-core / 4-CPU tree (core 0 = CPUs 0,2, core 1 = CPUs 1,3), 1 s per
 *     load (SRS_TEST_CYCLER_SECS=1), a made-up kernel log, the run record in a scratch $XDG_STATE_HOME. One CPU loaded
 *     at a time (two for the "both threads" step), never more than ~5 s per test.
 *
 *   tests/cycler_unit      (make test-cycler builds and runs it)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_topo.h"
#include "mce_watch.h"
#include "cpu_loads.h"
#include "bench_compute.h"
#include "cycler.h"
#include "core_test.h"
#include "run_record.h"
#include "sec.h"

#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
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
/* M4 (final review): /dev/kmsg overran (EPIPE) - counted, never silent; the test hook stands in for the real overrun */
static void t_mce_overrun(void)
{
    char path[200], why[200];
    mce_event ev[4];
    mce_watch *w;
    FILE *f;
    puts("== t_mce_overrun");
    snprintf(path, sizeof path, "/tmp/srs-mce-overrun-%d.txt", (int)getpid());
    f = fopen(path, "w");
    if (f) fclose(f);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_KMSG", path, 1);
    w = mce_open(why, sizeof why);
    CHECK(w != NULL && mce_lost(w) == 0, "opens; nothing lost yet");
    mce_close(w);
    setenv("SRS_TEST_CYCLER_KMSG_OVERRUN", "1", 1);
    w = mce_open(why, sizeof why);
    CHECK(w != NULL && mce_poll(w, ev, 4) == 0 && mce_lost(w) == 1, "an overrun is counted (mce_lost = 1)");
    CHECK(mce_poll(w, ev, 4) == 0 && mce_lost(w) == 1, "  ... once");
    mce_close(w);
    CHECK(mce_lost(NULL) == 0, "no watch: 0");
    unsetenv("SRS_TEST_CYCLER_KMSG_OVERRUN");
    unsetenv("SRS_TEST_CYCLER_KMSG");
    unsetenv("SRS_TESTING");
    unlink(path);
}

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

/* R4: the Core Cycler's loads compare with answers known at build time, so a core that is wrong the same way every
   time fails too (cl_new takes its reference from that core's own first result) */
static long checked_pass(int load, int n)
{
    cl_state *s = cl_new_checked(load);
    volatile int run = 1;
    long bad = 0;
    int i;
    if (!s) return -1;
    for (i = 0; i < n; i++) cl_pass(s, &run, &bad);
    cl_free(s);
    return bad;
}

static void t_load_known_answers(void)
{
    cl_state *s;
    volatile int run = 1;
    long bad = 0;
    puts("== t_load_known_answers");
    CHECK(checked_pass(CL_INT, 1) == 0, "checked integer load: the first pass matches the known answer (seed 1)");
    CHECK(checked_pass(CL_SHA, 1) == 0, "checked SHA-256 load: sha256_hex of the block equals the recorded digest");
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_KAT", "wrong", 1);   /* a core that is always wrong the same way */
    CHECK(checked_pass(CL_INT, 1) > 0, "checked integer load: a consistently wrong first result is caught");
    CHECK(checked_pass(CL_SHA, 1) > 0, "checked SHA-256 load: a consistently wrong first digest is caught");
    s = cl_new(CL_INT, 1);   /* Stress & Burnin's load is unchanged: its own first result is the reference */
    cl_pass(s, &run, &bad);
    cl_free(s);
    CHECK(bad == 0, "cl_new (Stress & Burnin) is not affected by the known-answer hook");
    unsetenv("SRS_TEST_CYCLER_KAT");
    unsetenv("SRS_TESTING");
}

/* ---- the run engine (cycler.c) ---- */
/* cycler.c refuses to start while Stress & Burnin or a GPU test runs: stand-ins for burner.c / gpu_vk.c */
static int g_fake_burn;
int burn_active(void) { return g_fake_burn; }
int gpu_busy(void) { return 0; }
/* ... and while an SRS Burner search runs (gpu_tune_run.c: its run lock) */
static int g_fake_search;
int gtr_running(int *pid, char *run, size_t rn) { if (pid) *pid = 0; if (rn) run[0] = 0; return g_fake_search; }
/* 4.0 (Task 10): the Core Cycler's gate is load_gate.c's lg_blocked(LG_CYCLER); its bench.lock row (bench.c) is a stand-in here */
int bench_lock_other(char *who, size_t wn, int *pid) { if (wn) who[0] = 0; if (pid) *pid = 0; return 0; }
/* the report goes through sec_core.c's text output; its section registry is not part of this test (ASan keeps every
   global, so --gc-sections cannot drop the reference) */
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1],
               sec_bus[1], sec_siv[1];

static char kmsg[200];

static void nap(double s)
{
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    nanosleep(&ts, NULL);
}

/* 2 cores x 2 threads (core 0 = CPUs 0,2; core 1 = CPUs 1,3) with clocks, k10temp, check_interval 1, an empty kernel log
   and scratch HOME / XDG_STATE_HOME; extra_cpu > 0 adds that CPU as a third core (core_id 7) */
static void cc_tree(int extra_cpu)
{
    t_cpu c[4];
    char sib[4][16], b[32];
    int i;
    FILE *f;
    smt2(2, c, sib);
    tree(4, c);
    for (i = 0; i < 4; i++) {
        mk("/sys/devices/system/cpu/cpu%d/cpufreq", i);
        /* CPU 0 (core 0's first thread) 5250 MHz; its idle sibling CPU 2 reads more, which must not count */
        put(i == 0 ? "5250000" : i == 2 ? "5900000" : "4800000", "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i);
    }
    if (extra_cpu > 0) {
        snprintf(b, sizeof b, "%d", extra_cpu);
        mk("/sys/devices/system/cpu/cpu%d", extra_cpu);
        mk("/sys/devices/system/cpu/cpu%d/topology", extra_cpu);
        put("7", "/sys/devices/system/cpu/cpu%d/topology/core_id", extra_cpu);
        put(b, "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", extra_cpu);
    }
    mk("/sys/devices/system/machinecheck");
    mk("/sys/devices/system/machinecheck/machinecheck0");
    put("1", "/sys/devices/system/machinecheck/machinecheck0/check_interval");
    mk("/sys/class");
    mk("/sys/class/hwmon");
    mk("/sys/class/hwmon/hwmon0");
    put("nvme", "/sys/class/hwmon/hwmon0/name");
    put("99000", "/sys/class/hwmon/hwmon0/temp1_input");
    mk("/sys/class/hwmon/hwmon3");
    put("k10temp", "/sys/class/hwmon/hwmon3/name");
    put("65500", "/sys/class/hwmon/hwmon3/temp1_input");
    put("71250", "/sys/class/hwmon/hwmon3/temp3_input");
    mk("/home");
    mk("/state");
    snprintf(kmsg, sizeof kmsg, "%s/kmsg", root);
    f = fopen(kmsg, "w");
    if (f) fclose(f);
    {
        char h[200];
        snprintf(h, sizeof h, "%s/home", root);
        setenv("HOME", h, 1);
        snprintf(h, sizeof h, "%s/state", root);
        setenv("XDG_STATE_HOME", h, 1);
    }
    setenv("SRS_TEST_CYCLER_KMSG", kmsg, 1);
    setenv("SRS_TEST_CYCLER_SECS", "1", 1);
}

static void cc_untree(void)
{
    unsetenv("SRS_TEST_CYCLER_KMSG");
    unsetenv("SRS_TEST_CYCLER_SECS");
    unsetenv("XDG_STATE_HOME");
    untree();
    unsetenv("SRS_TESTING");
}

static void klog(const char *text)
{
    FILE *f = fopen(kmsg, "a");
    if (f) { fputs(text, f); fclose(f); }
}

static void cfg_of(cc_cfg *c, unsigned loads, int threads, int ncores, int c0, int c1)
{
    cc_cfg_default(c);
    c->loads = loads;
    c->threads = threads;
    c->ncores = ncores;
    c->cores[0] = c0;
    c->cores[1] = c1;
}

/* tick until the run ends (at most max_s); 1 = ended */
static int run_to_end(cc_status *st, double max_s)
{
    double t0 = mono();
    while (cc_tick(st)) {
        if (mono() - t0 > max_s) return 0;
        nap(0.1);
    }
    return 1;
}

#define L(x) (1u << (x))

/* the report as cc_render writes it (free it) */
static char *render(const cc_status *st, const cc_cfg *c)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    srs_out o;
    if (!f) return NULL;
    so_text_init(&o, f);
    cc_render(&o, st, c);
    fclose(f);
    return buf;
}
/* the verdict line of a report (static buffer) */
static const char *verdict_of(const char *rep)
{
    static char v[600];
    const char *p = rep ? strstr(rep, "Verdict") : NULL;
    v[0] = 0;
    if (p) { snprintf(v, sizeof v, "%s", p); v[strcspn(v, "\n")] = 0; }
    return v;
}

static int crash_child(const cc_cfg *c);
static int crash_child_at(const cc_cfg *c, int core, int round);
static void other_boot(void);
/* the report's row of core N (its line starts "N " followed by its CPUs) has these cells, in this order */
static int row_has(const char *rep, const char *row_start, const char *a, const char *b)
{
    const char *p = rep, *e, *x;
    size_t l = strlen(row_start);
    while (p && *p) {
        e = strchr(p, '\n');
        if (!e) e = p + strlen(p);
        if (!strncmp(p, row_start, l)) {
            char line[600];
            size_t n = (size_t)(e - p) < sizeof line - 1 ? (size_t)(e - p) : sizeof line - 1;
            memcpy(line, p, n);
            line[n] = 0;
            x = strstr(line, a);
            return x && (!b || strstr(x + strlen(a), b));
        }
        p = *e ? e + 1 : e;
    }
    return 0;
}

static void t_cc_timing(void)
{
    cc_cfg c;
    char why[200] = "";
    puts("== t_cc_timing");
    cc_tree(0);   /* a made-up tree even here: a refusal that failed must not start a run on the real CPU */
    unsetenv("SRS_TEST_CYCLER_SECS");   /* SRS_TESTING stays: the made-up tree is used */
    cc_cfg_default(&c);
    CHECK(c.preset == CC_QUICK && c.threads == CC_T_ONE && c.ncores == 0 && (c.loads & L(CL_INT)) && (c.loads & L(CL_SHA)),
          "default: Quick, one thread, every core, integer and SHA-256 among the loads");
    CHECK(cc_step_seconds(&c, 6) == 20, "Quick, 6 loads: 20 s each");
    c.preset = CC_STANDARD;
    CHECK(cc_step_seconds(&c, 6) == 60, "Standard, 6 loads: 60 s each");
    c.preset = CC_OVERNIGHT;
    CHECK(cc_step_seconds(&c, 6) == 60, "Overnight, 6 loads: 60 s each per round");
    c.preset = CC_CUSTOM;
    c.minutes = 1;
    CHECK(cc_step_seconds(&c, 4) == 15, "Custom 1 minute, 4 loads: 15 s each");
    c.minutes = 0;
    CHECK(cc_start(&c, why, sizeof why) == -1 && strstr(why, "1 to 120 minutes"), "Custom 0 minutes refused: 1 to 120 minutes");
    c.minutes = 121;
    why[0] = 0;
    CHECK(cc_start(&c, why, sizeof why) == -1 && strstr(why, "1 to 120 minutes"), "Custom 121 minutes refused");
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_CYCLER_SECS", "1", 1);
    CHECK(cc_step_seconds(&c, 4) == 1, "SRS_TEST_CYCLER_SECS=1 overrides");
    unsetenv("SRS_TEST_CYCLER_SECS");
    cc_cfg_default(&c);
    g_fake_burn = 1;
    why[0] = 0;
    CHECK(cc_start(&c, why, sizeof why) == -1 && strstr(why, "Stress & Burnin"), "refused while Stress & Burnin runs");
    g_fake_burn = 0;
    g_fake_search = 1;
    why[0] = 0;
    CHECK(cc_start(&c, why, sizeof why) == -1 && !strcmp(why, "An SRS Burner search is running - wait for it or press Stop on its page."),
          "refused while an SRS Burner search runs");
    why[0] = 0;
    CHECK(cc_resume(why, sizeof why) == -1 && strstr(why, "SRS Burner search"), "Resume refused too while an SRS Burner search runs");
    g_fake_search = 0;
    c.loads = 0;
    why[0] = 0;
    CHECK(cc_start(&c, why, sizeof why) == -1 && why[0], "no load ticked: refused");
    cc_stop();
    cc_untree();
}

/* 4.0 (Task 10, F6): a CO search (co-search.lock) or a Memory Test run (memtest.lock) held by another process makes cc_start
   and cc_resume refuse through lg_blocked(LG_CYCLER) - with no co_run.c linked into this unit */
static void t_cc_co_search_gate(void)
{
    static const char *const lk[2] = { "co-search.lock", "memtest.lock" }, *const word[2] = { "CO search", "Memory Test" };
    cc_cfg c;
    char why[200] = "";
    int k;
    puts("== t_cc_co_search_gate");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    for (k = 0; k < 2; k++) {
        int up[2], down[2], rc;
        char b = 0, msg[160];
        pid_t pid;
        if (pipe(up) || pipe(down)) { CHECK(0, "pipes"); break; }
        fflush(stdout);
        pid = fork();
        if (pid == 0) {
            int fd = rr_lock_take(lk[k]);
            char x = fd >= 0;
            if (write(up[1], &x, 1) != 1 || read(down[0], &x, 1) != 1) { /* parent gone */ }
            _exit(0);
        }
        snprintf(msg, sizeof msg, "%s held by another process", lk[k]);
        CHECK(read(up[0], &b, 1) == 1 && b == 1, msg);
        why[0] = 0;
        rc = cc_start(&c, why, sizeof why);
        if (!rc) cc_stop();   /* (a gate that let it start: stopped at once) */
        snprintf(msg, sizeof msg, "cc_start refuses, naming the %s (\"%s\")", word[k], why);
        CHECK(rc == -1 && strstr(why, word[k]), msg);
        why[0] = 0;
        snprintf(msg, sizeof msg, "cc_resume refuses too, naming the %s", word[k]);
        CHECK(cc_resume(why, sizeof why) == -1 && strstr(why, word[k]), msg);
        b = 1;
        if (write(down[1], &b, 1) != 1) { /* child gone */ }
        waitpid(pid, NULL, 0);
        close(up[0]); close(up[1]); close(down[0]); close(down[1]);
    }
    why[0] = 0;
    k = cc_start(&c, why, sizeof why);
    CHECK(k == 0, "with both let go, cc_start starts");
    if (!k) cc_stop();
    cc_record_clear();
    cc_untree();
}

static void t_cc_pass_one_core(void)
{
    cc_cfg c;
    cc_status st, rs;
    char why[200] = "";
    int crashed = -1, saw_run = 0;
    double t0;
    puts("== t_cc_pass_one_core");
    cc_tree(0);
    cfg_of(&c, L(CL_INT) | L(CL_FP), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    CHECK(cc_active(), "active while running");
    CHECK(cc_start(&c, why, sizeof why) == -1, "a second start is refused");
    CHECK(cc_running_anywhere(), "cc_running_anywhere: 1 for this process's own run");
    t0 = mono();
    while (cc_tick(&st) && mono() - t0 < 15) {
        if (st.phase == 0 && st.nrows == 1 && st.row[0].state == CC_RUN && st.cur_core == 0) saw_run = 1;
        if (st.phase == 1 && crashed == -1) {   /* C1: the record of this process's own run, read while it waits (every row Pass) */
            cc_cfg rc;
            char *rep;
            crashed = 0;
            CHECK(cc_record_get(&rs, &rc, NULL) == 1 && rs.rec_kind == CC_REC_LIVE && rs.rec_own == 1, "own run: the record is LIVE, rec_own 1");
            rep = render(&rs, &rc);
            CHECK(strstr(verdict_of(rep), "not yet - the run is still going") && !strstr(rep, "every tested core passed"),
                  "own run's record: verdict \"not yet - the run is still going\", never \"passed\"");
            free(rep);
        }
        nap(0.1);
    }
    CHECK(crashed == 0, "the own run's record was read while it waited for late errors (the check above ran)");
    crashed = -1;
    CHECK(!cc_tick(&st) && st.phase == 2 && !st.running && !cc_active(), "ends by itself");
    CHECK(!cc_running_anywhere(), "cc_running_anywhere: 0 once the run is over");
    CHECK(saw_run, "core 0 seen running");
    CHECK(st.nrows == 1 && st.row[0].core == 0 && st.row[0].state == CC_PASS, "row 0 PASS");
    CHECK(st.row[0].top_mhz == 5250, "top clock 5250 MHz (the loaded CPU 0, not its idle sibling)");
    CHECK(st.row[0].max_temp_c == 71, "max temp 71 C (k10temp Tccd 71.25, not the NVMe's 99)");
    CHECK(st.errors_checked == 1 && st.shared_mce == 0, "errors checked, none");
    CHECK(cc_record_get(&rs, NULL, &crashed) == 1 && crashed == 0 && rs.row[0].state == CC_PASS, "record says done, row PASS");
    {
        char *buf = NULL;
        size_t len = 0;
        FILE *f = open_memstream(&buf, &len);
        srs_out o;
        so_text_init(&o, f);
        cc_render(&o, &st, &c);
        fclose(f);
        CHECK(buf && strstr(buf, "Core") && strstr(buf, "Pass") && strstr(buf, "5250 MHz") && row_has(buf, "0      0,2", " not read ", "Pass") &&
              strstr(buf, "CO: not read\n") && !strstr(buf, "3.3"),
              "report: table with Pass, 5250 MHz; no CO reading handed over: \"CO: not read\", CO cell \"not read\" (no \"3.3\" text)");
        free(buf);
    }
    {
        char path[600];
        struct stat sb;
        CHECK(cc_save_summary(&st, &c, path, sizeof path) == 0 && strstr(path, "/.cache/srs/core-cycler-") && stat(path, &sb) == 0 && sb.st_size > 0,
              "summary saved to ~/.cache/srs/core-cycler-*.txt");
    }
    cc_record_clear();
    CHECK(cc_record_get(&rs, NULL, &crashed) == 0, "record cleared");
    cc_untree();
}

static void t_cc_fault(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    puts("== t_cc_fault");
    cc_tree(0);
    setenv("SRS_TEST_CYCLER_FAULT", "fp", 1);
    cfg_of(&c, L(CL_INT) | L(CL_FP) | L(CL_SHA), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    CHECK(run_to_end(&st, 15), "ends");
    unsetenv("SRS_TEST_CYCLER_FAULT");
    CHECK(st.row[0].state == CC_FAIL && st.row[0].failed_load == CL_FP && !strcmp(st.row[0].why, "wrong result"),
          "row 0 FAIL, Floating point, wrong result");
    CHECK(st.row[0].failed_after_s >= 0 && st.row[0].failed_after_s < 1.5, "failed within its first second");
    cc_untree();
}

/* 3.2 (design 13): the CO reading handed over at Start / Resume - the column, the line, the record, the FAIL wording, every
   "not available" text, a CO changed since the run began */
static cs_read co_of(int state, int c0, int c1)
{
    cs_read r;
    memset(&r, 0, sizeof r);
    r.state = state;
    r.codename = 20;
    r.layout_ok = 1;
    snprintf(r.family, sizeof r.family, "Raphael");
    if (state == COS_OK) { r.n = 2; r.core[0] = 0; r.co[0] = c0; r.core[1] = 1; r.co[1] = c1; r.tries = 1; }
    if (state == COS_UNRELIABLE) snprintf(r.busy, sizeof r.busy, "ZenTune");
    return r;
}

static void t_cc_co(void)
{
    cc_cfg c, rc;
    cc_status st, rs;
    cs_read r;
    char why[200] = "", *rep, *t, path[300];
    int crashed = -1;
    static const struct { int state; const char *line, *cell; } na[] = {
        { COS_NO_DRIVER, "CO: needs the ryzen_smu driver", "needs the ryzen_smu driver" },
        { COS_NO_SERVICE, "CO: needs the SRS GPU service (Setup on the SRS Burner page)", "needs the SRS GPU service" },
        { COS_NOT_YET, "CO: not read on this CPU yet", "not read on this CPU yet" },
        { COS_UNRELIABLE, "CO: could not be read reliably (another SMU program is busy: ZenTune)", "could not be read reliably" },
    };
    size_t k;
    puts("== t_cc_co");
    cc_tree(0);
    setenv("SRS_TEST_CYCLER_FAULT", "fp", 1);
    r = co_of(COS_OK, -25, -20);
    cc_co_reading(&r);
    cfg_of(&c, L(CL_FP), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0 && run_to_end(&st, 15), "core 0 alone, a wrong result: runs and ends");
    CHECK(st.row[0].state == CC_FAIL && st.row[0].co == -25 && st.co_state == COS_OK, "row 0: FAIL, its CO -25 kept with the row");
    rep = render(&st, &c);
    CHECK(rep && strstr(rep, "CO (read from the CPU): per core, -25 to -20\n"), "report: the CO line at the top");
    CHECK(rep && row_has(rep, "0      0,2", " -25 ", "FAIL"), "report: CO column -25");
    CHECK(strstr(verdict_of(rep), "core 0 failed at CO -25 under Floating point (wrong result)"), "verdict: \"core 0 failed at CO -25 under ...\"");
    free(rep);
    snprintf(path, sizeof path, "%s/state/srs/core-cycler-run.json", root);
    t = slurp(path);
    CHECK(t && strstr(t, "\"co\":-25") && strstr(t, "\"co_state\":1") && strstr(t, "\"co_line\":\"CO (read from the CPU): per core, -25 to -20\""),
          "the run record keeps the CO at run start (row co, co_state, co_line)");
    free(t);
    CHECK(cc_record_get(&rs, &rc, NULL) == 1 && rs.row[0].co == -25 && rs.co_state == COS_OK && strstr(rs.co_line, "-25 to -20"), "... and reads it back");
    r = co_of(COS_OK, -25, -25);
    cc_co_reading(&r);
    cfg_of(&c, L(CL_FP), CC_T_ONE, 2, 0, 1);
    CHECK(cc_start(&c, why, sizeof why) == 0 && run_to_end(&st, 20), "both cores, both fail");
    rep = render(&st, &c);
    CHECK(strstr(verdict_of(rep), "cores 0, 1 failed at CO -25 - raise their CO"), "verdict: \"cores 0, 1 failed at CO -25\"");
    CHECK(rep && strstr(rep, "CO (read from the CPU): all-core -25\n"), "report: all-core -25");
    free(rep);
    r = co_of(COS_OK, -25, -20);
    cc_co_reading(&r);
    CHECK(cc_start(&c, why, sizeof why) == 0 && run_to_end(&st, 20), "again, cores at -25 and -20");
    rep = render(&st, &c);
    CHECK(strstr(verdict_of(rep), "cores 0 (at CO -25), 1 (at CO -20) failed"), "verdict: each core with its own CO");
    free(rep);
    unsetenv("SRS_TEST_CYCLER_FAULT");
    for (k = 0; k < sizeof na / sizeof na[0]; k++) {
        char m[200];
        r = co_of(na[k].state, 0, 0);
        cc_co_reading(&r);
        cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
        CHECK(cc_start(&c, why, sizeof why) == 0 && run_to_end(&st, 15), "a run");
        rep = render(&st, &c);
        snprintf(m, sizeof m, " %s ", na[k].cell);
        CHECK(rep && st.row[0].co == CS_CO_NONE && strstr(rep, na[k].line) && row_has(rep, "0      0,2", m, "Pass"), na[k].line);
        free(rep);
    }
    /* Resume after a crash: the rows keep the CO of the run's start; a value that differs now is noted */
    r = co_of(COS_OK, -25, -25);
    cc_co_reading(&r);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child(&c), "the child started a run (CO -25) and went down");
    other_boot();
    r = co_of(COS_OK, -22, -25);
    cc_co_reading(&r);
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "resume, CO read again: core 0 now -22");
    CHECK(st.row[0].co == -25 && st.row[1].co == -25, "the rows keep the CO of the run's start");
    CHECK(!strcmp(st.co_changed, "CO changed since the run began: core 0 -25 -> -22."), "the change is noted");
    rep = render(&st, &c);
    CHECK(rep && strstr(rep, "CO changed since the run began: core 0 -25 -> -22.\n") && strstr(verdict_of(rep), "core 0 failed at CO -25 under Integer (crash)"),
          "report: the change, and \"core 0 failed at CO -25 under Integer (crash)\"");
    free(rep);
    CHECK(!strcmp(st.co_line, "CO (read from the CPU): all-core -25") && !strcmp(st.co_resume_line, "At Resume: CO (read from the CPU): per core, -25 to -22"),
          "co_line stays the run's start; the reading at Resume is its own line");

    /* (a) no CO recorded at the start, read at Resume: the crashed core keeps none, the core still to run takes it */
    puts("  -- (a) no CO at the start, read at Resume");
    cc_co_reading(NULL);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child(&c), "the child started a run without a CO reading and went down");
    other_boot();
    r = co_of(COS_OK, -22, -20);
    cc_co_reading(&r);
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "resume with a reading");
    CHECK(st.row[0].state == CC_FAIL && st.row[0].co == CS_CO_NONE, "the crashed core (finished) keeps no CO: it ran without one being read");
    CHECK(st.row[1].state == CC_PASS && st.row[1].co == -20, "the core still to run takes the CO read at Resume (-20)");
    CHECK(!strcmp(st.co_line, "CO: not read") && !strcmp(st.co_resume_line, "At Resume: CO (read from the CPU): per core, -22 to -20") &&
          !st.co_changed[0], "co_line stays \"CO: not read\" (the start); \"At Resume: ...\"; nothing recorded, so no change note");
    rep = render(&st, &c);
    CHECK(strstr(verdict_of(rep), "core 0 failed under Integer (crash)") && !strstr(verdict_of(rep), "at CO"), "verdict: no CO for the crashed core");
    CHECK(rep && strstr(rep, "At Resume: CO (read from the CPU): per core, -22 to -20\n") && row_has(rep, "1      1,3", " -20 ", "Pass"), "report: the Resume line, core 1 at -20");
    free(rep);

    /* (b) CO recorded at the start, the BIOS changed before Resume: finished rows keep theirs, the rest take the new one */
    puts("  -- (b) CO recorded, the BIOS changed before Resume");
    r = co_of(COS_OK, -25, -25);
    cc_co_reading(&r);
    CHECK(crash_child(&c), "the child started a run (all-core -25) and went down on core 0");
    other_boot();
    r = co_of(COS_OK, -22, -20);
    cc_co_reading(&r);
    setenv("SRS_TEST_CYCLER_FAULT", "int", 1);
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "resume, core 1 then fails");
    unsetenv("SRS_TEST_CYCLER_FAULT");
    CHECK(st.row[0].co == -25 && st.row[1].co == -20, "core 0 (crashed at -25) keeps -25; core 1 ran at -20");
    CHECK(!strcmp(st.co_changed, "CO changed since the run began: core 0 -25 -> -22, core 1 -25 -> -20."), "the change note names both");
    CHECK(!strcmp(st.co_line, "CO (read from the CPU): all-core -25"), "co_line stays the run's start");
    rep = render(&st, &c);
    CHECK(strstr(verdict_of(rep), "cores 0 (at CO -25), 1 (at CO -20) failed"), "verdict: each core at the CO it ran at");
    free(rep);
    t = slurp(path);
    CHECK(t && strstr(t, "\"co_resume_line\":\"At Resume: CO (read from the CPU): per core, -22 to -20\"") && strstr(t, "\"co\":-20"),
          "the record keeps the Resume line and core 1's -20");
    free(t);

    /* SRS ended without Stop (same boot): the core tested again takes the CO read at Resume */
    puts("  -- a core tested again after SRS ended without Stop being pressed");
    r = co_of(COS_OK, -25, -25);
    cc_co_reading(&r);
    CHECK(crash_child(&c), "the child (all-core -25) went down on core 0, same boot");
    r = co_of(COS_OK, -22, -22);
    cc_co_reading(&r);
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "resume");
    CHECK(st.row[0].state == CC_PASS && st.row[0].co == -22 && st.row[1].co == -22, "core 0, tested again, ran at -22 (its row says so)");
    CHECK(strstr(st.co_changed, "core 0 -25 -> -22") != NULL, "  ... and the change is noted");

    /* Overnight (re-review b): a Pass from before Resume runs its later rounds at the CO read at Resume; a FAIL then names it */
    puts("  -- Overnight: a later round after Resume runs at the CO read at Resume");
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    c.preset = CC_OVERNIGHT;
    r = co_of(COS_OK, -25, -25);
    cc_co_reading(&r);
    CHECK(crash_child_at(&c, 1, 1), "the child (Overnight, all-core -25) passed core 0, then went down on core 1 in round 1");
    other_boot();
    CHECK(cc_record_get(&rs, NULL, &crashed) == 1 && rs.row[0].state == CC_PASS && rs.row[0].co == -25, "the record: core 0 Pass at -25");
    r = co_of(COS_OK, -22, -22);
    cc_co_reading(&r);
    setenv("SRS_TEST_CYCLER_FAULT", "int", 1);
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 20), "resume (BIOS now -22); core 0 fails in round 2, the run ends by itself");
    unsetenv("SRS_TEST_CYCLER_FAULT");
    CHECK(st.row[1].state == CC_FAIL && st.row[1].co == -25, "core 1 (crashed in round 1) keeps -25, the CO it crashed at");
    CHECK(st.row[0].state == CC_FAIL && st.row[0].co == -22 && st.row[0].co_next == CS_CO_NONE, "core 0's round-2 FAIL names -22, the CO read at Resume");
    rep = render(&st, &c);
    CHECK(strstr(verdict_of(rep), "cores 0 (at CO -22), 1 (at CO -25) failed"), "verdict: each core at the CO its result was tested at");
    free(rep);

    /* review 6: a reading handed over for a start that did not happen is not kept for a later one */
    r = co_of(COS_OK, -30, -30);
    cc_co_reading(&r);
    g_fake_burn = 1;
    CHECK(cc_start(&c, why, sizeof why) == -1, "a start refused (Stress & Burnin runs)");
    g_fake_burn = 0;
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0 && run_to_end(&st, 15), "the next start, without a new reading");
    CHECK(st.row[0].co == CS_CO_NONE && !strcmp(st.co_line, "CO: not read"), "the refused start's reading was forgotten: \"CO: not read\", not -30");

    cc_co_reading(NULL);
    cc_record_clear();
    CHECK(cc_record_get(&rs, NULL, &crashed) == 0, "record cleared");
    cc_untree();
}

/* owner (3.1.99-2): a cut-short wait for late errors makes the all-pass verdict orange, not green; the grey note stays */
/* 4.0 chain D, Task 16: the made-up service status of a live CPU session (core 3 CO -28, PPT 120 W) is this stub - cycler-unit does not link
   cpu_tune.c, so the weak ctune_live_note of live_note.h is this one. Mode 0 = no session, 1 = live, 2 = live at the first question only (the session
   ended during the run), 3 = the service cannot be read ("unknown") */
static int stub_live, stub_calls;
#define STUB_NOTE "live CPU settings in effect: core 3 CO -28, PPT 120 W"
#define STUB_UNKNOWN "CPU settings: unknown (SRS could not read the service: no answer)"
const char *ctune_live_note(void)
{
    stub_calls++;
    if (stub_live == 1 || (stub_live == 2 && stub_calls == 1)) return STUB_NOTE;
    return stub_live == 3 ? STUB_UNKNOWN : "";
}

static void pass_status(cc_status *st, cc_cfg *c)
{
    cc_tree(0);
    cfg_of(c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    memset(st, 0, sizeof *st);
    st->phase = 2;
    st->nrows = 1;
    st->row[0].core = 0;
    st->row[0].state = CC_PASS;
    st->row[0].failed_load = -1;
    st->row[0].co = st->row[0].co_next = CS_CO_NONE;
    st->errors_checked = 1;
}

/* the report draws the run's OWN note (cc_status.live_note); it never asks the service */
static void t_cc_live_note(void)
{
    static cc_status st;
    cc_cfg c;
    char *plain, *live, *cut, *p;
    puts("== t_cc_live_note");
    pass_status(&st, &c);
    stub_live = 0;
    plain = render(&st, &c);
    CHECK(plain && !strstr(plain, "live CPU settings") && strstr(verdict_of(plain), "every tested core passed at its present CO."),
          "no session: no note, the green verdict as before");
    stub_live = 1; stub_calls = 0;   /* an older STOCK record viewed / copied while a session is live: its status has no note */
    cut = render(&st, &c);
    CHECK(stub_calls == 0, "drawing a report never asks the service");
    CHECK(cut && plain && !strcmp(cut, plain) && cc_verdict_color(&st, &c) == C_GREEN, "an old stock record drawn while a session is live: no note, no suffix, byte for byte as before");
    free(cut);
    stub_live = 0;                   /* a run that HAD a live session, drawn after the session ended */
    snprintf(st.live_note, sizeof st.live_note, "%s", STUB_NOTE);
    live = render(&st, &c);
    CHECK(live && strstr(live, STUB_NOTE), "a run made with a live session, drawn after it ended: the report keeps its note");
    CHECK(live && strstr(verdict_of(live), "every tested core passed at its present CO with the live CPU settings."), "... and a green verdict says \"with the live CPU settings\"");
    CHECK(live && cc_verdict_color(&st, &c) == C_GREEN, "(the verdict is still green)");
    cut = live ? strdup(live) : NULL;
    if (cut && (p = strstr(cut, " with the live CPU settings"))) memmove(p, p + strlen(" with the live CPU settings"), strlen(p + strlen(" with the live CPU settings")) + 1);
    if (cut && (p = strstr(cut, STUB_NOTE))) *p = 0;
    CHECK(cut && plain && !strcmp(cut, plain), "with both additions taken out the report is the one without a session, byte for byte");
    free(cut); free(live);
    snprintf(st.live_note, sizeof st.live_note, "%s", STUB_UNKNOWN);   /* the service could not be read */
    live = render(&st, &c);
    CHECK(live && strstr(live, STUB_UNKNOWN) && !strstr(live, "with the live CPU settings"), "an \"unknown\" note: the line is shown, never the green suffix");
    free(live);
    snprintf(st.live_note, sizeof st.live_note, "live CPU settings changed during the run: at the start core 3 CO -28; at the end none");
    live = render(&st, &c);
    CHECK(live && strstr(live, "changed during the run") && strstr(verdict_of(live), "with the live CPU settings."), "settings that changed during the run: the line says so, the verdict says \"with the live CPU settings\"");
    free(live);
    st.running = 1;
    live = render(&st, &c);
    CHECK(live && !strstr(live, "live CPU settings"), "a run still going: no note yet");
    free(live);
    free(plain);
}

/* the note is sampled on the run's own thread, at its start and end, and kept in the record */
static void t_cc_live_note_run(void)
{
    cc_cfg c;
    cc_status st, rs;
    char why[200] = "";
    int m;
    puts("== t_cc_live_note_run");
    for (m = 0; m < 3; m++) {   /* none / live / live at the start only */
        stub_live = m; stub_calls = 0;
        cc_tree(0);
        cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
        CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
        CHECK(run_to_end(&st, 30), "ends");
        stub_live = 0;
        CHECK(cc_record_get(&rs, NULL, NULL) == 1, "the record is read back");
        if (m == 0) CHECK(!st.live_note[0] && !rs.live_note[0], "no session: no note, in the status or the record");
        if (m == 1) CHECK(!strcmp(st.live_note, STUB_NOTE) && !strcmp(rs.live_note, STUB_NOTE), "a live session throughout: its note, in the status and kept in the record");
        if (m == 2) CHECK(strstr(rs.live_note, "changed during the run") && strstr(rs.live_note, "at the end none"), "a session that ended during the run: the record says the settings changed");
        {
            char *rep = render(&rs, &c);
            CHECK(rep && !!strstr(rep, "with the live CPU settings") == (m != 0) && !!strstr(rep, "live CPU settings") == (m != 0), "the kept record draws its own label");
            free(rep);
        }
    }
}

/* ---- 4.3 Task 29: the interrupt note under a core's result ---- */
extern int cc_test_irq_reads;   /* cycler.c: /proc/interrupts snapshots taken */

static int copy_file(const char *from, const char *to)
{
    char *t = slurp(from);
    FILE *f;
    int ok;
    if (!t) return -1;
    f = fopen(to, "w");
    ok = f && fputs(t, f) >= 0;
    if (f && fclose(f)) ok = 0;
    free(t);
    return ok ? 0 : -1;
}

/* the line under the table row of Core <core> ("" = none; static buffer) */
static const char *under_row(const char *rep, int core)
{
    static char line[600];
    char start[16];
    const char *p = rep, *e;
    size_t l = (size_t)snprintf(start, sizeof start, "%d ", core);
    line[0] = 0;
    while (p && *p) {
        e = strchr(p, '\n');
        if (!e) break;
        if (!strncmp(p, start, l) && strstr(p, "Pass") && strstr(p, "Pass") < e) {
            const char *n = e + 1, *ne = strchr(n, '\n');
            size_t k = ne ? (size_t)(ne - n) : strlen(n);
            if (k >= sizeof line) k = sizeof line - 1;
            memcpy(line, n, k);
            line[k] = 0;
            return line;
        }
        p = e + 1;
    }
    return line;
}

/* one run of one core, one load, one thread step: exactly one step. nosmt: a 4-core tree without SMT (Core N = CPU N),
   else cc_tree's 2 x 2 (core 1 = CPUs 1,3). Its made-up /proc/interrupts (SRS_TEST_PROC_ROOT) is F's note/before; the
   stand-in step: once the load runs (step_left_s under the step's 1 s, so the "before" snapshot is taken), the "after"
   file is renamed over it (atomic), so the step's snapshots are exactly that pair. *swapped: the swap happened during
   the step; *reads: snapshots taken */
static char *irq_run(const char *after, int nosmt, int core, int threads, cc_status *st, cc_cfg *c, int *swapped, int *reads)
{
    char d[300], p[400], q[400], why[200] = "";
    int i, r0;
    double t0;
    cc_tree(0);
    for (i = 0; nosmt && i < 4; i++) {   /* every CPU its own core */
        char b[8];
        snprintf(b, sizeof b, "%d", i);
        put(b, "/sys/devices/system/cpu/cpu%d/topology/core_id", i);
        put(b, "/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", i);
    }
    snprintf(d, sizeof d, "%s/irq", root);
    mkdir(d, 0755);
    snprintf(p, sizeof p, "%s/proc", d);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/proc/interrupts", d);
    snprintf(q, sizeof q, "%s/proc/interrupts.after", d);
    *swapped = 0;
    if (copy_file("tests/irq_fixtures/note/before", p) || copy_file(after, q)) { printf("  (fixtures missing: run from the source tree)\n"); return NULL; }
    setenv("SRS_TEST_PROC_ROOT", d, 1);
    cfg_of(c, L(CL_INT), threads, 1, core, 0);
    r0 = cc_test_irq_reads;
    if (cc_start(c, why, sizeof why)) { printf("  (not started: %s)\n", why); unsetenv("SRS_TEST_PROC_ROOT"); return NULL; }
    t0 = mono();
    while (cc_tick(st) && mono() - t0 < 20) {
        if (!*swapped && st->phase == 0 && st->cur_core == core && st->cur_load >= 0 && st->step_left_s < 0.9 && st->step_left_s > 0.2)
            *swapped = !rename(q, p);
        nap(0.01);
    }
    unsetenv("SRS_TEST_PROC_ROOT");
    *reads = cc_test_irq_reads - r0;
    return render(st, c);
}

static void rec_field(const char *key, const char *val);

static void t_cycler_irq_note(void)
{
    static cc_status st;
    char why_buf[200] = "";
    cc_cfg c;
    char *rep, *quiet;
    const char *u;
    int sw = 0, reads = 0;
    puts("== t_cycler_irq_note");
    /* the fixture pair: Core 3 (CPU 3) handled 41,000 of the drive's 41,700 interrupts during its step */
    rep = irq_run("tests/irq_fixtures/note/after-41000", 1, 3, CC_T_ONE, &st, &c, &sw, &reads);
    CHECK(sw, "the stand-in step swapped /proc/interrupts while the load ran");
    CHECK(reads == 2, "one /proc/interrupts read before the step and one after (no reads during it)");
    CHECK(st.nrows == 1 && st.row[0].core == 3 && st.row[0].state == CC_PASS, "the step's result: Core 3 Pass");
    u = under_row(rep, 3);
    CHECK(strstr(u, "core 3 also handled most of the NVMe interrupts during this test (41,000) - results on this core can be a little lower"),
          "the note is the line under Core 3's result");
    if (rep && !strstr(u, "core 3 also")) printf("%s\n", rep);
    CHECK(rep && strstr(verdict_of(rep), "every tested core passed") && !strstr(verdict_of(rep), "interrupt"), "the verdict is unchanged (never mentions it)");
    {   /* 4.3: the note travels with the row: the record on the disk carries it ("irq_note"), so another SRS window, the
           [core-cycler] item and Resume show it; a record from before 4.3 (no such key) has none */
        static cc_status rs;
        char *rrep, path[400], *t, *k;
        const char *want = "core 3 also handled most of the NVMe interrupts during this test (41,000) - results on this core can be a little lower";
        FILE *f;
        CHECK(!strcmp(st.row[0].irq_note, want), "the row's irq_note is the note (cc_tick's copy)");
        snprintf(path, sizeof path, "%s/state/srs/core-cycler-run.json", root);
        t = slurp(path);
        CHECK(t && strstr(t, "\"irq_note\":\"core 3 also handled most of the NVMe interrupts during this test (41,000)"), "the run record has the row's irq_note");
        CHECK(cc_record_get(&rs, NULL, NULL) == 1 && rs.row[0].state == CC_PASS && !strcmp(rs.row[0].irq_note, want),
              "the record read back: Core 3 Pass, the same note byte for byte");
        rrep = render(&rs, &c);
        CHECK(rrep && strstr(under_row(rrep, 3), want), "a record read from the disk draws the note under Core 3's row");
        free(rrep);
        /* Resume keeps it: the record made a run that ended without Stop (same boot), resumed with no interrupt snapshots */
        rec_field("state", "running");
        CHECK(cc_resume(why_buf, sizeof why_buf) == 0 && run_to_end(&rs, 20), "Resume of that record runs to the end");
        CHECK(!strcmp(rs.row[0].irq_note, want), "after Resume the row still has its note");
        CHECK(cc_record_get(&rs, NULL, NULL) == 1 && !strcmp(rs.row[0].irq_note, want), "  ... and so has the record Resume wrote");
        {   /* a redacted report (the [core-cycler] item with redaction on): a device named after its MAC keeps the maker's half */
            int was = srs_redact;
            snprintf(rs.row[0].irq_note, sizeof rs.row[0].irq_note, "core 3 also handled most of the enx001122334455 interrupts "
                     "during this test (41,000) - results on this core can be a little lower");
            srs_redact = 1;
            rrep = render(&rs, &c);
            CHECK(rrep && strstr(under_row(rrep, 3), "most of the enx001122XXXXXX interrupts") && !strstr(rrep, "334455"),
                  "redaction on: the note's enx<MAC> device shows only the maker's half");
            free(rrep);
            srs_redact = 0;
            rrep = render(&rs, &c);
            CHECK(rrep && strstr(under_row(rrep, 3), "most of the enx001122334455 interrupts"), "redaction off: the device's full name");
            free(rrep);
            srs_redact = was;
        }
        /* a record from before 4.3: the key renamed away */
        free(t);
        t = slurp(path);
        if (t && (k = strstr(t, "\"irq_note\":")) && (f = fopen(path, "w"))) {
            memcpy(k, "\"irq_n0te\":", 11);
            fputs(t, f);
            fclose(f);
        }
        CHECK(cc_record_get(&rs, NULL, NULL) == 1 && rs.row[0].state == CC_PASS && !rs.row[0].irq_note[0], "a record without irq_note: no note");
        rrep = render(&rs, &c);
        CHECK(rrep && !strstr(rrep, "interrupts during this test"), "  ... and none drawn");
        free(rrep);
        free(t);
    }
    /* the quiet pair: the same 41,000 spread evenly over 8 queues on 8 CPUs (Core 3 had an eighth): no note */
    quiet = irq_run("tests/irq_fixtures/note/after-spread8", 1, 3, CC_T_ONE, &st, &c, &sw, &reads);
    CHECK(sw && reads == 2, "quiet pair: swapped during the step, two reads");
    CHECK(st.nrows == 1 && st.row[0].state == CC_PASS, "quiet pair: Core 3 Pass");
    CHECK(quiet && !strstr(quiet, "interrupts during this test") && !under_row(quiet, 3)[0], "quiet pair: no note, nothing under Core 3's row");
    if (rep && quiet) {   /* the note is the only difference: the rest of the report is byte for byte the same */
        char *cut = strdup(rep), *n = cut ? strstr(cut, "interrupts during this test") : NULL;
        if (n) {
            char *b = n, *e = strchr(n, '\n');
            while (b > cut && b[-1] != '\n') b--;
            if (e) memmove(b, e + 1, strlen(e + 1) + 1);
        }
        CHECK(cut && n && !strcmp(cut, quiet), "with the note line taken out the report is the quiet one, byte for byte");
        free(cut);
    }
    free(rep);
    free(quiet);
    /* a core of two CPUs (cc_tree: core 1 = CPUs 1,3), both threads in one step: each loaded CPU is read before and after;
       CPU 3 took the drive's interrupts, the note names the row's core (and the CPU) */
    rep = irq_run("tests/irq_fixtures/note/after-41000", 0, 1, CC_T_BOTH, &st, &c, &sw, &reads);
    CHECK(sw && reads == 4, "both threads: swapped during the step; one read per loaded CPU before and after (4)");
    CHECK(st.nrows == 1 && st.row[0].core == 1 && st.row[0].state == CC_PASS, "both threads: Core 1 Pass");
    CHECK(strstr(under_row(rep, 1), "core 1 (CPU 3) also handled most of the NVMe interrupts during this test (41,000)"),
          "both threads: the note under Core 1 names the core and its CPU 3");
    free(rep);
    /* SRS_TESTING=1 without SRS_TEST_PROC_ROOT: no snapshot at all (the real /proc/interrupts is never read) */
    {
        char why[200] = "";
        int r0;
        cc_tree(0);
        cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
        r0 = cc_test_irq_reads;
        CHECK(cc_start(&c, why, sizeof why) == 0 && run_to_end(&st, 20) && st.row[0].state == CC_PASS, "no hook: the run passes");
        CHECK(cc_test_irq_reads == r0, "no hook under SRS_TESTING=1: no /proc/interrupts read");
    }
    cc_record_clear();
    cc_untree();
}

static void t_cc_verdict_color(void)
{
    static cc_status st;
    cc_cfg c;
    char *rep;
    puts("== t_cc_verdict_color");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    memset(&st, 0, sizeof st);
    st.phase = 2;
    st.nrows = 1;
    st.row[0].core = 0;
    st.row[0].state = CC_PASS;
    st.row[0].failed_load = -1;
    st.row[0].co = st.row[0].co_next = CS_CO_NONE;
    st.errors_checked = 1;
    CHECK(cc_verdict_color(&st, &c) == C_GREEN, "every core passed, the full wait, errors checked: green");
    st.late_skipped = 1;
    rep = render(&st, &c);
    CHECK(cc_verdict_color(&st, &c) == C_ORANGE && strstr(verdict_of(rep), "every tested core passed at its present CO.") &&
          strstr(verdict_of(rep), "The wait for late errors was cut short"), "the wait for late errors cut short: orange, with the grey note");
    free(rep);
    st.late_skipped = 0;
    st.errors_checked = 0;
    CHECK(cc_verdict_color(&st, &c) == C_ORANGE, "errors not checked: orange (as before)");
    st.errors_checked = 1;
    st.row[0].state = CC_FAIL;
    st.row[0].why[0] = 0;
    snprintf(st.row[0].why, sizeof st.row[0].why, "wrong result");
    CHECK(cc_verdict_color(&st, &c) == C_RED, "a failed core: red");
    cc_untree();
}

static void t_cc_mce_during(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    puts("== t_cc_mce_during");
    cc_tree(0);
    cfg_of(&c, L(CL_INT) | L(CL_FP) | L(CL_SHA), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    nap(0.3);
    klog(HDR BLK(0, "Decode Unit"));
    CHECK(run_to_end(&st, 15), "ends");
    CHECK(st.row[0].state == CC_FAIL && !strcmp(st.row[0].why, "machine-check error") && st.row[0].mce == 1 && !st.row[0].late,
          "row 0 FAIL, machine-check error, 1 error, not late");
    cc_untree();
}

static void t_cc_mce_late(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    double t0;
    int wrote = 0, on_disk = 0;
    puts("== t_cc_mce_late");
    cc_tree(0);
    cfg_of(&c, L(CL_INT) | L(CL_FP), CC_T_ONE, 2, 0, 1);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    t0 = mono();
    while (cc_tick(&st) && mono() - t0 < 15) {
        if (!wrote && st.cur_core == 1) {
            klog(HDR BLK(2, "Load Store Unit"));   /* CPU 2 = the second thread of core 0, which already passed */
            wrote = 1;
        }
        if (!on_disk && st.row[0].state == CC_FAIL) {   /* M7: the late FAIL is in the record while the run still goes */
            cc_status rs;
            if (cc_record_get(&rs, NULL, NULL) == 1 && rs.row[0].state == CC_FAIL && rs.row[0].late) on_disk = 1;
        }
        nap(0.1);
    }
    CHECK(wrote, "the error was written while core 1 ran");
    CHECK(on_disk, "the late FAIL was written to the run record before the run ended");
    CHECK(st.nrows == 2 && st.row[0].state == CC_FAIL && !strcmp(st.row[0].why, "error reported after its turn") && st.row[0].late == 1 &&
          st.row[0].mce == 1, "row 0 FAIL, error reported after its turn, late");
    CHECK(st.row[1].state == CC_PASS && st.row[1].mce == 0, "row 1 PASS");
    cc_untree();
}

static void t_cc_shared(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    puts("== t_cc_shared");
    cc_tree(0);
    cfg_of(&c, L(CL_INT) | L(CL_FP), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    nap(0.2);
    klog(HDR BLK(0, "Unified Memory Controller"));
    CHECK(run_to_end(&st, 15), "ends");
    CHECK(st.shared_mce == 1 && st.row[0].state == CC_PASS && st.row[0].mce == 0, "shared_mce 1, row 0 still PASS");
    {   /* M3: a pass with an error that could not be tied to a core is less certain - said on the verdict's line */
        char *rep = render(&st, &c);
        CHECK(strstr(verdict_of(rep), "every tested core passed") && strstr(verdict_of(rep), "1 machine-check error could not be tied to a core - a pass is less certain"),
              "verdict: passed, with \"1 machine-check error could not be tied to a core - a pass is less certain\"");
        free(rep);
        st.shared_mce = 0;
        st.other_mce = 2;
        rep = render(&st, &c);
        CHECK(strstr(verdict_of(rep), "2 machine-check errors came from cores not in this run - a pass is less certain") != NULL,
              "errors on cores not in this run: the same caveat");
        free(rep);
        st.other_mce = 0;
        rep = render(&st, &c);
        CHECK(!strstr(verdict_of(rep), "less certain"), "no such errors: no caveat");
        free(rep);
    }
    cc_untree();
}

/* a child process starts a run and goes down during core 0's integer load (no Stop, no final record) */
static int crash_child(const cc_cfg *c)
{
    int status = 0;
    pid_t pid;
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        cc_status cs;
        char w[200];
        if (cc_start(c, w, sizeof w)) _exit(3);
        cc_tick(&cs);
        nap(0.3);
        _exit(0);
    }
    waitpid(pid, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* set one string field of the run record on the disk ("key":"...") */
static void rec_field(const char *key, const char *val)
{
    char path[300], pat[64], *t, *p, *q, *out;
    FILE *f;
    snprintf(path, sizeof path, "%s/state/srs/core-cycler-run.json", root);
    snprintf(pat, sizeof pat, "\"%s\":\"", key);
    t = slurp(path);
    p = t ? strstr(t, pat) : NULL;
    q = p ? strchr(p + strlen(pat), '"') : NULL;
    if (q && (out = malloc(strlen(t) + strlen(val) + 1))) {
        size_t a = (size_t)(p - t) + strlen(pat);
        memcpy(out, t, a);
        strcpy(out + a, val);
        strcat(out, q);
        f = fopen(path, "w");
        if (f) { fputs(out, f); fclose(f); }
        free(out);
    }
    free(t);
}

/* the record's boot_id made another one: as after a restart of the PC */
static void other_boot(void)
{
    rec_field("boot_id", "00000000-0000-0000-0000-000000000000");
}

/* case 3: SRS ended without Stop, same boot, lock free -> abnormal end; Resume tests that core again */
static void t_cc_record_aborted(void)
{
    cc_cfg c, rc;
    cc_status st;
    char why[200] = "";
    int crashed = -1;
    puts("== t_cc_record_aborted");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child(&c), "the child started a run and went down");
    CHECK(cc_record_get(&st, &rc, &crashed) == 1 && crashed == 1 && st.rec_kind == CC_REC_ABORTED, "same boot, lock free: abnormal end");
    CHECK(st.cur_core == 0 && st.cur_load == CL_INT && rc.ncores == 2 && rc.loads == L(CL_INT), "on core 0, Integer; cfg kept");
    CHECK(strstr(st.status, "SRS ended while core") && strstr(st.status, "without Stop being pressed") && !strstr(st.status, "not stable"), "wording: SRS ended without Stop being pressed, not \"not stable\"");
    CHECK(cc_resume(why, sizeof why) == 0, "resume starts");
    CHECK(run_to_end(&st, 15), "ends");
    CHECK(st.nrows == 2 && st.row[0].state == CC_PASS && st.row[1].state == CC_PASS, "core 0 tested again (not failed \"crash\"), core 1 too");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && crashed == 0 && st.rec_kind == CC_REC_DONE, "record now done");
    CHECK(cc_resume(why, sizeof why) == -1, "nothing left to resume");
    cc_untree();
}

/* case 2: the record comes from another boot -> a crash of the PC; the running core FAILs "crash" */
static void t_cc_record_crash(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    int crashed = -1;
    puts("== t_cc_record_crash");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child(&c), "the child started a run and went down");
    other_boot();
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && crashed == 1 && st.rec_kind == CC_REC_CRASH, "another boot_id: a crash");
    CHECK(st.cur_core == 0 && strstr(st.status, "core 0") && strstr(st.status, "Integer") && strstr(st.status, "not stable at its CO"),
          "wording names core 0, Integer: not stable at its CO");
    CHECK(cc_resume(why, sizeof why) == 0, "resume starts");
    CHECK(run_to_end(&st, 15), "ends");
    CHECK(st.nrows == 2 && st.row[0].state == CC_FAIL && !strcmp(st.row[0].why, "crash") && st.row[0].failed_load == CL_INT,
          "row 0 FAIL crash, Integer");
    CHECK(st.row[1].state == CC_PASS, "core 1 ran and passed");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && crashed == 0, "record now done");
    cc_untree();
}

/* case 1: a run going in another process (it holds the lock) -> not a crash, and no second run */
static void t_cc_live_other(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "", b = 0;
    int crashed = -1, up[2], down[2], status = 0;
    pid_t pid;
    puts("== t_cc_live_other");
    cc_tree(0);
    put("300", "/sys/devices/system/machinecheck/machinecheck0/check_interval");   /* the child's run then waits, idle */
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    if (pipe(up) || pipe(down)) { CHECK(0, "pipes"); cc_untree(); return; }
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        char w[200], x = 1;
        int ok = cc_start(&c, w, sizeof w) == 0;
        if (write(up[1], &x, 1) != 1 || read(down[0], &x, 1) != 1) { /* parent gone */ }
        cc_stop();
        _exit(ok ? 0 : 3);
    }
    CHECK(read(up[0], &b, 1) == 1, "the other process started its run");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && crashed == 0 && st.rec_kind == CC_REC_LIVE &&
          strstr(st.status, "A Core Cycler run is in progress in another SRS window"), "record: going in another SRS window, not a crash");
    CHECK(cc_running_anywhere() && !cc_active(), "cc_running_anywhere: 1 for another process's run (cc_active: 0, not this process)");
    {   /* C1: wait until the other run's record has core 0 Pass (it then waits for late errors): still not "passed" */
        double t0 = mono();
        char *rep;
        while (mono() - t0 < 10 && !(cc_record_get(&st, NULL, NULL) == 1 && st.nrows == 1 && st.row[0].state == CC_PASS)) nap(0.1);
        CHECK(st.rec_kind == CC_REC_LIVE && st.rec_own == 0 && st.row[0].state == CC_PASS, "the other run's record: core 0 Pass, still LIVE");
        rep = render(&st, &c);
        CHECK(strstr(verdict_of(rep), "not yet - the run is in progress in another SRS window") && !strstr(rep, "every tested core passed"),
              "verdict: \"not yet - the run is in progress in another SRS window\", never \"passed\"");
        free(rep);
        st.row[0].state = CC_RUN;   /* as the record reads while its core runs */
        rep = render(&st, &c);
        CHECK(strstr(rep, "testing (another SRS window)") && !strstr(rep, "interrupted"), "a row of the other run: \"testing (another SRS window)\", not \"interrupted\"");
        free(rep);
    }
    why[0] = 0;
    CHECK(cc_start(&c, why, sizeof why) == -1 && strstr(why, "another SRS window"), "cc_start refuses a second run");
    why[0] = 0;
    CHECK(cc_resume(why, sizeof why) == -1 && strstr(why, "another SRS window"), "cc_resume refuses too");
    b = 1;
    if (write(down[1], &b, 1) != 1) { /* child gone */ }
    waitpid(pid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0, "the other run stopped");
    CHECK(!cc_running_anywhere(), "cc_running_anywhere: 0 after it stopped");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && crashed == 0 && st.rec_kind == CC_REC_STOPPED, "then the record says stopped");
    close(up[0]); close(up[1]); close(down[0]); close(down[1]);
    cc_untree();
}

/* I2: a record that cannot be written ends the run (stopped), the next load never starts, and what is left ON THE DISK
   never names a core that was not running. how: 1 = folder read-only (the old record is rewritten in place as
   "stopped"); 2 = folder and record read-only (cannot be cleared: end_why says so); 3 = the new-file name blocked and the
   record read-only, folder writable (the old record is removed); 4 = like 1 with one core: the late-wait record fails */
static void unwritable_case(int how)
{
    cc_cfg c;
    cc_status st, rs;
    char why[200] = "", dir[300], rec[340], blk[360], m[160];
    double t0;
    int done = 0, crashed = -1, got;
    cc_tree(0);
    snprintf(dir, sizeof dir, "%s/state/srs", root);
    snprintf(rec, sizeof rec, "%s/core-cycler-run.json", dir);
    snprintf(blk, sizeof blk, "%s.new", rec);
    cfg_of(&c, L(CL_INT), CC_T_ONE, how == 4 ? 1 : 2, 0, 1);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    t0 = mono();
    while (cc_tick(&st) && mono() - t0 < 15) {
        if (!done && st.cur_core == 0 && st.row[0].state == CC_RUN) {
            if (how == 3) mkdir(blk, 0700);   /* first: no step write can slip in before the record is read-only */
            if (how == 2 || how == 3) chmod(rec, 0400);
            if (how != 3) chmod(dir, 0500);
            if (how == 2) chmod(rec, 0400);   /* again: a rename just before the folder went read-only made a new 0600 file */
            done = 1;
        }
        nap(0.05);
    }
    snprintf(m, sizeof m, "case %d: the run ended by itself as stopped, with the plain reason", how);
    CHECK(done && !st.running && st.stopped && strstr(st.end_why, "the run record could not be written") &&
          (how == 2 || strstr(st.end_why, "so a crash could not be tied to the right core")), m);
    snprintf(m, sizeof m, "case %d: core 0 passed; nothing ran after it", how);
    CHECK(st.row[0].state == CC_PASS && (how == 4 || (st.row[1].state == CC_WAIT && st.row[1].top_mhz == 0)), m);
    got = cc_record_get(&rs, NULL, &crashed);   /* what is on the disk, still under the fault */
    if (how == 1 || how == 4) {
        snprintf(m, sizeof m, "case %d: on the disk: rewritten in place as stopped (not a crash), with the reason", how);
        CHECK(got == 1 && rs.rec_kind == CC_REC_STOPPED && crashed == 0 && strstr(rs.end_why, "could not be written"), m);
    } else if (how == 2) {
        CHECK(strstr(st.end_why, "the old one could not be cleared either") && strstr(st.end_why, "may wrongly read as a crash"),
              "case 2: end_why says the old record could not be cleared (a read-only file system)");
        CHECK(got == 1 && strstr(st.status, "could not be cleared"), "case 2: the status says so too (the old record is still there)");
    } else
        CHECK(got == 0, "case 3: on the disk: the old record was removed (no crash prompt naming core 0)");
    chmod(dir, 0700);
    chmod(rec, 0600);
    rmdir(blk);
    cc_untree();
}

static void t_cc_record_unwritable(void)
{
    int how;
    puts("== t_cc_record_unwritable");
    if (geteuid() == 0) { printf("  skip  (root can write a read-only folder)\n"); return; }
    for (how = 1; how <= 4; how++) unwritable_case(how);
}

/* (b) the boot cannot be identified: not a crash wording, Resume tests the core again; btime stands in for boot_id */
static void t_cc_boot_unknown(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "", path[300], *t;
    int crashed = -1;
    puts("== t_cc_boot_unknown");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    setenv("SRS_TEST_CYCLER_BOOT", "none", 1);
    CHECK(crash_child(&c), "the child (no boot identity) went down");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && crashed == 1 && st.rec_kind == CC_REC_UNSURE &&
          strstr(st.status, "cannot tell whether the PC restarted") && !strstr(st.status, "not stable"), "no boot identity: \"cannot tell\", not a crash");
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "resume runs to the end");
    CHECK(st.row[0].state == CC_PASS && st.row[1].state == CC_PASS, "core 0 tested again, not failed \"crash\"");
    setenv("SRS_TEST_CYCLER_BOOT", "btime", 1);
    CHECK(crash_child(&c), "the child (boot_id not readable) went down");
    snprintf(path, sizeof path, "%s/state/srs/core-cycler-run.json", root);
    t = slurp(path);
    CHECK(t && strstr(t, "\"boot_id\":\"\"") && strstr(t, "\"btime\":\"") && !strstr(t, "\"btime\":\"\""),
          "the record carries no boot_id, but the boot time from /proc/stat");
    free(t);
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_ABORTED, "same btime: an abnormal end on the same boot");
    unsetenv("SRS_TEST_CYCLER_BOOT");   /* a reader with a boot_id: no boot_id in common, btime equal -> still the same boot */
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_ABORTED, "btime-only record, reader with boot_id: same btime = same boot");
    rec_field("btime", "1");   /* the clock was stepped (or another boot): only a hint, so not a crash */
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_UNSURE && crashed == 1,
          "btime-only record whose btime differs, reader with boot_id: UNSURE, not CRASH");
    unsetenv("SRS_TEST_CYCLER_BOOT");
    CHECK(crash_child(&c), "a child with boot_id and btime went down");
    t = slurp(path);
    CHECK(t && !strstr(t, "\"boot_id\":\"\"") && !strstr(t, "\"btime\":\"\""), "a normal record carries both");
    free(t);
    setenv("SRS_TEST_CYCLER_BOOT", "btime", 1);
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_ABORTED, "read without boot_id: same btime = same boot");
    rec_field("btime", "");   /* a boot_id-only record read by a reader without boot_id: nothing in common */
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_UNSURE, "boot_id-only record, reader without boot_id: UNSURE, not CRASH");
    unsetenv("SRS_TEST_CYCLER_BOOT");
    other_boot();
    rec_field("btime", "1");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_CRASH, "boot_ids both known and different: CRASH");
    cc_record_clear();
    cc_untree();
}

/* (c) SRS itself going down twice on the same core fails that core; Resume then moves on */
static void t_cc_abort_twice(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    int crashed = -1, status = 0;
    pid_t pid;
    puts("== t_cc_abort_twice");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child(&c), "first: SRS went down during core 0");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_ABORTED &&
          strstr(st.status, "SRS ended while core 0 was running Integer, without Stop being pressed (the PC did not restart). If you did not close SRS, "
                            "that core may be unstable."), "wording names core 0 and Integer, \"may be unstable\"");
    fflush(stdout);
    pid = fork();
    if (pid == 0) {   /* Resume, and SRS goes down again on core 0 */
        cc_status cs;
        char w[200];
        if (cc_resume(w, sizeof w)) _exit(3);
        cc_tick(&cs);
        nap(0.3);
        _exit(0);
    }
    waitpid(pid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0, "second: the resumed run went down on core 0 too");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_ABORTED && st.row[0].aborts == 1, "the record counts 1 abort on core 0");
    CHECK(strstr(st.status, "SRS stopped on this core once before: if you Resume, that core is marked failed.") != NULL,
          "the wording says the next Resume marks core 0 failed");
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "resume runs to the end");
    CHECK(st.row[0].state == CC_FAIL && !strcmp(st.row[0].why, "SRS itself stopped twice while this core was tested") &&
          st.row[0].failed_load == CL_INT, "core 0 FAIL: SRS itself stopped twice while this core was tested");
    CHECK(st.row[1].state == CC_PASS, "the run moved on: core 1 PASS");
    cc_untree();
}

/* M3: a wrong result found just before Stop fails the core (also in an Overnight round after a Pass) */
static void t_cc_fault_at_stop(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    double t0;
    int round2 = 0;
    puts("== t_cc_fault_at_stop");
    cc_tree(0);
    setenv("SRS_TEST_CYCLER_FAULT_AT_STOP", "1", 1);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    nap(0.3);
    cc_stop();
    cc_tick(&st);
    CHECK(st.stopped && st.row[0].state == CC_FAIL && !strcmp(st.row[0].why, "wrong result"), "Stop: the cut-short pass's wrong result fails core 0");
    c.preset = CC_OVERNIGHT;
    CHECK(cc_start(&c, why, sizeof why) == 0, "Overnight starts");
    t0 = mono();
    while (cc_tick(&st) && mono() - t0 < 10) {
        if (st.round == 2 && st.row[0].state == CC_RUN) { round2 = 1; break; }
        nap(0.1);
    }
    nap(0.2);
    cc_stop();
    cc_tick(&st);
    CHECK(round2 && st.row[0].state == CC_FAIL && !strcmp(st.row[0].why, "wrong result"),
          "Overnight round 2: the fresh FAIL is kept, not round 1's Pass");
    unsetenv("SRS_TEST_CYCLER_FAULT_AT_STOP");
    cc_untree();
}

/* a child process starts a run and goes down while core `core` runs in round `round` (no Stop, no final record) */
static int crash_child_at(const cc_cfg *c, int core, int round)
{
    int status = 0;
    pid_t pid;
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        cc_status cs;
        char w[200];
        double t0 = mono();
        if (cc_start(c, w, sizeof w)) _exit(3);
        while (cc_tick(&cs) && mono() - t0 < 15) {
            if (cs.round == round && cs.cur_core == core && cs.phase == 0) { nap(0.2); _exit(0); }
            nap(0.05);
        }
        _exit(4);
    }
    waitpid(pid, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* replace the first text old by new in the run record on the disk */
static void rec_replace(const char *old, const char *new_)
{
    char path[300], *t, *p, *out;
    FILE *f;
    snprintf(path, sizeof path, "%s/state/srs/core-cycler-run.json", root);
    t = slurp(path);
    p = t ? strstr(t, old) : NULL;
    if (p && (out = malloc(strlen(t) + strlen(new_) + 1))) {
        size_t a = (size_t)(p - t);
        memcpy(out, t, a);
        strcpy(out + a, new_);
        strcat(out, p + strlen(old));
        f = fopen(path, "w");
        if (f) { fputs(out, f); fclose(f); }
        free(out);
    }
    free(t);
}

/* the child starts a run, waits until every core had its turn (the wait for late errors), and goes down */
static int crash_child_late(const cc_cfg *c)
{
    int status = 0;
    pid_t pid;
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        cc_status cs;
        char w[200];
        double t0 = mono();
        if (cc_start(c, w, sizeof w)) _exit(3);
        while (cc_tick(&cs) && mono() - t0 < 15) {
            if (cs.phase == 1) { nap(0.1); _exit(0); }
            nap(0.05);
        }
        _exit(4);
    }
    waitpid(pid, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* 3.2.1 D2: an "unsure" record (SRS cannot tell whether the PC restarted) with no core running is a cut-short run
   (stops_untied), as cycler.h says - not a crash. Still never a green pass */
static void t_cc_unsure_no_core(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "", *rep;
    int crashed = -1;
    puts("== t_cc_unsure_no_core");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    setenv("SRS_TEST_CYCLER_BOOT", "btime", 1);
    CHECK(crash_child_late(&c), "the child (boot_id not readable): both cores passed, then it went down in the wait for late errors");
    rec_field("btime", "1");
    unsetenv("SRS_TEST_CYCLER_BOOT");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_UNSURE && st.cur_core < 0,
          "a record running, late wait, no core, boot cannot be told: UNSURE");
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "Resume finishes the wait");
    CHECK(st.stops_untied == 1 && st.crashes_untied == 0, "counted as a cut-short run (stops_untied 1), not as a crash (crashes_untied 0)");
    rep = render(&st, &c);
    CHECK(cc_verdict_color(&st, &c) == C_ORANGE && strstr(verdict_of(rep), "The run was cut short once without Stop being pressed, and was continued with Resume - a pass is less certain."),
          "the verdict: orange, with the cut-short sentence (never a green pass)");
    free(rep);
    cc_record_clear();
}

/* 3.2.1 D3 (release check F17): the longest real CO line ("CO: not read - " + a 239-character why = 254) survives whole in
   co_line, and "At Resume: " + that in co_resume_line (265) */
static void t_cc_co_line_long(void)
{
    cc_cfg c;
    cc_status st;
    cs_read r;
    char why[200] = "", line[400], resume[400];
    int i;
    puts("== t_cc_co_line_long");
    cc_tree(0);
    memset(&r, 0, sizeof r);
    r.state = COS_FAILED;
    for (i = 0; i < 239; i++) r.why[i] = (char)('a' + i % 26);
    r.why[239] = 0;
    cs_line(&r, line, sizeof line);
    CHECK(strlen(line) == 254, "the longest line cs_line can make is 254 characters");
    snprintf(resume, sizeof resume, "At Resume: %s", line);
    cc_co_reading(&r);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child(&c), "the child started a run with that reading and went down");
    other_boot();
    cc_co_reading(&r);
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "Resume, the same long reading again");
    CHECK(!strcmp(st.co_line, line), "co_line holds all 254 characters");
    CHECK(!strcmp(st.co_resume_line, resume), "co_resume_line holds all 265 characters");
    CHECK(cc_record_get(&st, NULL, NULL) == 1 && !strcmp(st.co_line, line) && !strcmp(st.co_resume_line, resume), "... and the record reads both back whole");
    cc_record_clear();
}

/* Fable release check S1: a crash while no core was under test (in the wait for late errors, or before the first load),
   then Resume, never ends as a green pass; one "SRS ended without Stop being pressed" then a pass is orange too. N1: a Skipped core
   makes the pass orange */
static void t_cc_untied_crash(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "", *rep;
    int crashed = -1;
    puts("== t_cc_untied_crash");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child_late(&c), "the child: both cores passed, then it went down in the wait for late errors");
    other_boot();
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_CRASH && st.cur_core < 0, "another boot: a crash while no core was under test");
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "Resume finishes the wait");
    CHECK(st.row[0].state == CC_PASS && st.row[1].state == CC_PASS && st.crashes_untied == 1, "both rows Pass, one crash not tied to a core counted");
    rep = render(&st, &c);
    CHECK(cc_verdict_color(&st, &c) == C_ORANGE && strstr(verdict_of(rep), "every tested core passed at its present CO.") &&
          strstr(verdict_of(rep), "The PC went down once during this run while no core was under test - a pass is less certain (an idle "
                                   "crash can also come from a CO that is too low)."),
          "the verdict: orange, with the crash caveat (not a clean green pass)");
    free(rep);
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.crashes_untied == 1, "the record keeps the count");

    /* a crash before the first load (the record names no core, nothing ran yet) */
    CHECK(crash_child(&c), "the child went down while core 0 ran");
    rec_replace("\"cur_core\":0", "\"cur_core\":-1");
    rec_replace("{\"core\":0,\"state\":1,", "{\"core\":0,\"state\":0,");
    other_boot();
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && st.rec_kind == CC_REC_CRASH && st.cur_core < 0 && st.row[0].state == CC_WAIT,
          "made into a crash before the first load (no core running)");
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "Resume runs every core");
    CHECK(st.row[0].state == CC_PASS && st.row[1].state == CC_PASS && st.crashes_untied == 1 && cc_verdict_color(&st, &c) == C_ORANGE,
          "both Pass, the verdict orange (one crash not tied to a core)");

    /* SRS ended without Stop being pressed once (same boot), that core passes its retest: orange too */
    CHECK(crash_child(&c), "the child (same boot) went down while core 0 ran");
    CHECK(cc_resume(why, sizeof why) == 0 && run_to_end(&st, 15), "Resume tests core 0 again");
    rep = render(&st, &c);
    CHECK(st.row[0].state == CC_PASS && st.stops_untied == 1 && cc_verdict_color(&st, &c) == C_ORANGE &&
          strstr(verdict_of(rep), "The run was cut short once without Stop being pressed, and was continued with Resume - a pass is less certain."),
          "one SRS stop without Stop, then a pass: orange with its caveat");
    free(rep);

    /* N1: a Skipped core */
    {
        static cc_status sk;
        memset(&sk, 0, sizeof sk);
        sk.phase = 2;
        sk.nrows = 2;
        sk.errors_checked = 1;
        sk.row[0].core = 0; sk.row[0].state = CC_PASS; sk.row[0].failed_load = -1; sk.row[0].co = sk.row[0].co_next = CS_CO_NONE;
        sk.row[1].core = 1; sk.row[1].state = CC_SKIP; sk.row[1].failed_load = -1; sk.row[1].co = sk.row[1].co_next = CS_CO_NONE;
        snprintf(sk.row[1].why, sizeof sk.row[1].why, "CPU 1 is not available");
        rep = render(&sk, &c);
        CHECK(cc_verdict_color(&sk, &c) == C_ORANGE && strstr(verdict_of(rep), "every tested core passed at its present CO.") &&
              strstr(verdict_of(rep), "1 core was skipped."), "a Skipped core: the pass is orange, \"1 core was skipped.\"");
        free(rep);
    }
    cc_record_clear();
    cc_untree();
}

/* C1 (final review): a record cut short while the LAST core ran (core 0 already Pass): never "every tested core passed" */
static void t_cc_cut_verdict(void)
{
    cc_cfg c, rc;
    cc_status st;
    char *rep;
    int crashed = -1;
    puts("== t_cc_cut_verdict");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child_at(&c, 1, 1), "the child went down while core 1 (the last) ran, after core 0 passed");
    CHECK(cc_record_get(&st, &rc, &crashed) == 1 && st.rec_kind == CC_REC_ABORTED && st.row[0].state == CC_PASS && st.row[1].state == CC_RUN,
          "same boot: ABORTED, rows Pass + running");
    rep = render(&st, &rc);
    CHECK(strstr(verdict_of(rep), "core 1 was not finished; Resume tests it again") && !strstr(rep, "every tested core passed"),
          "ABORTED: verdict \"core 1 was not finished; Resume tests it again\", never \"passed\"");
    CHECK(strstr(rep, "interrupted") && strstr(rep, "the run ended while this core was tested"), "  ... row 1 interrupted");
    free(rep);
    st.row[1].aborts = 1;   /* SRS went down on that core once before */
    rep = render(&st, &rc);
    CHECK(strstr(verdict_of(rep), "core 1 was not finished, and SRS stopped on it once before: Resume marks it failed") != NULL,
          "the second abort on that core: Resume marks it failed");
    free(rep);
    other_boot();
    CHECK(cc_record_get(&st, &rc, &crashed) == 1 && st.rec_kind == CC_REC_CRASH, "another boot: CRASH");
    rep = render(&st, &rc);
    CHECK(strstr(verdict_of(rep), "core 1: the PC went down during its turn - probably not stable; Resume marks it failed") &&
          !strstr(rep, "every tested core passed"), "CRASH: verdict \"core 1: the PC went down during its turn - probably not stable; Resume marks it failed\"");
    free(rep);
    rec_field("boot_id", "");
    rec_field("btime", "1");
    CHECK(cc_record_get(&st, &rc, &crashed) == 1 && st.rec_kind == CC_REC_UNSURE, "no common boot identity: UNSURE");
    rep = render(&st, &rc);
    CHECK(strstr(verdict_of(rep), "core 1 was not finished; Resume tests it again") && !strstr(rep, "every tested core passed"),
          "UNSURE: \"core 1 was not finished; Resume tests it again\"");
    free(rep);
    cc_record_clear();
    cc_untree();
}

/* C1: a crash in Overnight round 2 (core 0 runs again; core 1 kept its round-1 Pass): never "every tested core passed" */
static void t_cc_overnight_crash(void)
{
    cc_cfg c, rc;
    cc_status st;
    char *rep;
    int crashed = -1;
    puts("== t_cc_overnight_crash");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    c.preset = CC_OVERNIGHT;
    CHECK(crash_child_at(&c, 0, 2), "the child went down while core 0 ran in round 2");
    other_boot();
    CHECK(cc_record_get(&st, &rc, &crashed) == 1 && st.rec_kind == CC_REC_CRASH && st.round == 2 && st.row[0].state == CC_RUN &&
          st.row[1].state == CC_PASS, "the record: round 2, core 0 running, core 1 Pass from round 1; another boot = CRASH");
    rep = render(&st, &rc);
    CHECK(strstr(verdict_of(rep), "core 0: the PC went down during its turn - probably not stable") && !strstr(rep, "every tested core passed"),
          "verdict names core 0, never \"passed\"");
    free(rep);
    cc_record_clear();
    cc_untree();
}

/* polish B2 / B4: the cut verdict follows the row cc_resume acts on, and the late-wait crash matches the banner (no run) */
static void t_cc_cut_verdict_rows(void)
{
    cc_cfg c;
    cc_status st;
    char *rep;
    puts("== t_cc_cut_verdict_rows");
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    memset(&st, 0, sizeof st);
    st.nrows = 2;
    st.errors_checked = 1;
    st.cur_load = CL_INT;
    st.row[0].core = 0; st.row[0].state = CC_PASS; st.row[0].failed_load = -1; st.row[0].max_temp_c = -1;
    st.row[1].core = 1; st.row[1].state = CC_FAIL; st.row[1].failed_load = CL_INT; st.row[1].failed_after_s = 0.5; st.row[1].max_temp_c = -1;
    snprintf(st.row[1].why, sizeof st.row[1].why, "machine-check error");
    st.cur_core = 1;   /* the record still names core 1, but a machine-check error had already failed it: no CC_RUN row */
    st.rec_kind = CC_REC_ABORTED;
    rep = render(&st, &c);
    printf("        %s\n", verdict_of(rep));
    CHECK(!strstr(rep, "Resume tests it again") && !strstr(rep, "every tested core passed") &&
          strstr(verdict_of(rep), "not finished - the run ended after core 1 had failed; Resume goes on with the cores not yet tested") &&
          strstr(verdict_of(rep), "Failed so far: core 1"), "ABORTED, core 1 already FAIL: not \"Resume tests it again\"; it had failed");
    free(rep);
    st.rec_kind = CC_REC_CRASH;
    rep = render(&st, &c);
    printf("        %s\n", verdict_of(rep));
    CHECK(!strstr(rep, "Resume marks it failed") && strstr(verdict_of(rep), "not finished - the PC went down after core 1 had failed"),
          "CRASH, core 1 already FAIL: not \"Resume marks it failed\"");
    free(rep);
    st.row[1].state = CC_PASS;   /* every core had its turn; the PC went down in the wait for late errors */
    st.row[1].failed_load = -1;
    st.row[1].why[0] = 0;
    st.cur_core = -1;
    st.cur_load = -1;
    rep = render(&st, &c);
    printf("        %s\n", verdict_of(rep));
    CHECK(strstr(verdict_of(rep), "every core had its turn, then the PC went down while it was idle (probably a crash)") &&
          !strstr(rep, "every tested core passed") && !strstr(rep, "between the cores"), "late-wait crash: the verdict says what the banner says (idle, after every core)");
    free(rep);
    st.row[0].state = st.row[1].state = CC_WAIT;   /* the first record: no load had begun */
    rep = render(&st, &c);
    printf("        %s\n", verdict_of(rep));
    CHECK(strstr(verdict_of(rep), "the PC went down before a load began") != NULL, "crash before the first load: \"before a load began\", as the banner");
    free(rep);
}

/* M4: the kernel log overran during the run: the report and the record say so, the pass is "less certain" */
static void t_cc_log_lost(void)
{
    cc_cfg c, rc;
    cc_status st, rs;
    char why[200] = "", *rep;
    puts("== t_cc_log_lost");
    cc_tree(0);
    setenv("SRS_TEST_CYCLER_KMSG_OVERRUN", "1", 1);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    CHECK(run_to_end(&st, 15), "ends");
    unsetenv("SRS_TEST_CYCLER_KMSG_OVERRUN");
    CHECK(st.row[0].state == CC_PASS && st.errors_checked == 1 && st.log_lost == 1, "PASS, errors checked, log_lost 1");
    rep = render(&st, &c);
    CHECK(rep && strstr(rep, "Some kernel log lines were lost") &&
          strstr(verdict_of(rep), "Some kernel log lines were lost - errors may have been missed, so a pass is less certain"),
          "the report and the verdict's line say lines were lost");
    free(rep);
    CHECK(cc_record_get(&rs, &rc, NULL) == 1 && rs.log_lost == 1, "the record keeps log_lost (a reopened tab says it too)");
    cc_untree();
}

/* M5: Resume after a part that could not read the kernel log stays "not checked" */
static void t_cc_resume_unchecked(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    puts("== t_cc_resume_unchecked");
    cc_tree(0);
    setenv("SRS_TEST_CYCLER_KMSG", "/nonexistent", 1);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 0, 1);
    CHECK(crash_child(&c), "the first part (log not readable) went down");
    setenv("SRS_TEST_CYCLER_KMSG", kmsg, 1);   /* readable again for the second part */
    CHECK(cc_resume(why, sizeof why) == 0, "resume starts");
    CHECK(run_to_end(&st, 15), "ends");
    CHECK(st.errors_checked == 0 && strstr(st.errors_why, "not checked"), "still not checked, with the first part's reason");
    cc_untree();
}

static void t_cc_stop_not_crash(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    int crashed = -1;
    puts("== t_cc_stop_not_crash");
    cc_tree(0);
    cfg_of(&c, L(CL_INT) | L(CL_FP), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    nap(0.3);
    cc_stop();
    CHECK(!cc_tick(&st) && st.stopped && st.row[0].state == CC_WAIT, "stopped: not running, row 0 not finished");
    CHECK(cc_record_get(&st, NULL, &crashed) == 1 && crashed == 0, "record says stopped, not a crash");
    cc_untree();
}

static void t_cc_errors_unchecked(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "", *buf = NULL;
    size_t len = 0;
    FILE *f;
    srs_out o;
    puts("== t_cc_errors_unchecked");
    cc_tree(0);
    setenv("SRS_TEST_CYCLER_KMSG", "/nonexistent", 1);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts without the kernel log");
    CHECK(run_to_end(&st, 10), "ends");
    CHECK(st.row[0].state == CC_PASS && st.errors_checked == 0 && strstr(st.errors_why, "not checked"), "PASS, errors not checked");
    f = open_memstream(&buf, &len);
    so_text_init(&o, f);
    cc_render(&o, &st, &c);
    fclose(f);
    CHECK(buf && strstr(buf, "not checked"), "the report says errors were not checked");
    free(buf);
    cc_untree();
}

static void t_cc_threads_cycle(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    int seen[3] = { 0, 0, 0 }, order_ok = 1, last = -1;
    double t0;
    puts("== t_cc_threads_cycle");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_CYCLE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    t0 = mono();
    while (cc_tick(&st) && mono() - t0 < 15) {
        if (st.phase == 0 && st.cur_thread_step >= 0 && st.cur_thread_step < 3) {
            if (st.cur_thread_step < last) order_ok = 0;
            last = st.cur_thread_step;
            seen[st.cur_thread_step] = 1;
        }
        nap(0.1);
    }
    CHECK(seen[0] && seen[1] && seen[2] && order_ok, "thread steps 0 (CPU 0), 1 (CPU 2), 2 (both) in order");
    CHECK(st.row[0].state == CC_PASS, "row 0 PASS");
    cc_untree();
}

static void t_cc_pin_skip(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    puts("== t_cc_pin_skip");
    cc_tree(1000);   /* core 2 = CPU 1000, which this PC does not have */
    cfg_of(&c, L(CL_INT), CC_T_ONE, 2, 2, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    CHECK(run_to_end(&st, 10), "ends");
    CHECK(st.row[0].core == 2 && st.row[0].state == CC_SKIP && !strcmp(st.row[0].why, "CPU 1000 is not available"),
          "core 2 SKIP: CPU 1000 is not available");
    CHECK(st.row[1].core == 0 && st.row[1].state == CC_PASS, "core 0 still runs and passes");
    cc_untree();
}

static void t_cc_overnight(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    double t0;
    int round2 = 0;
    puts("== t_cc_overnight");
    cc_tree(0);
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    c.preset = CC_OVERNIGHT;
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    t0 = mono();
    while (cc_tick(&st) && mono() - t0 < 10) {
        if (st.round == 2 && st.row[0].state == CC_RUN) { round2 = 1; break; }
        nap(0.1);
    }
    CHECK(round2 && strstr(st.status, "Round 2"), "core 0 passed round 1 and runs again in round 2");
    cc_stop();
    cc_tick(&st);
    CHECK(st.stopped && st.row[0].state == CC_PASS, "Stop in round 2 keeps round 1's Pass");
    CHECK(st.late_skipped, "the late-error caveat is set (no full wait after Overnight)");
    cc_untree();
}

static void t_cc_skip_late(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    double t0, t1 = 0;
    int skipped = 0;
    puts("== t_cc_skip_late");
    cc_tree(0);
    put("300", "/sys/devices/system/machinecheck/machinecheck0/check_interval");
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    t0 = mono();
    while (cc_tick(&st) && mono() - t0 < 10) {
        if (st.phase == 1 && !skipped) {
            CHECK(st.late_left_s > 290, "waits up to check_interval (300 s) for late errors");
            cc_skip_late_wait();
            skipped = 1;
            t1 = mono();
        }
        nap(0.1);
    }
    CHECK(skipped && !st.running && mono() - t1 < 2.0 && st.late_skipped && st.row[0].state == CC_PASS,
          "Skip ends the wait within about 1 s; the run is done, the wait marked as cut short");
    cc_untree();
}

/* ---- core_test.c's ctest_run on its own (4.0, Task 3a: the review's Minor items) ---- */
/* a CPU this process may run on (the test is pinned there for a few tenths of a second) */
static int allowed_cpu(void)
{
    cpu_set_t set;
    int i;
    if (sched_getaffinity(0, sizeof set, &set)) return 0;
    for (i = 0; i < CPU_SETSIZE; i++) if (CPU_ISSET(i, &set)) return i;
    return 0;
}

static int g_ct_stop;   /* static: only a fault_at_stop worker could outlive the call, and none is asked for here */
static void *ct_stop_later(void *a) { (void)a; nap(0.3); __atomic_store_n(&g_ct_stop, 1, __ATOMIC_RELEASE); return NULL; }
static int ct_fail_tick(void *a, double el, double left) { (void)left; ++*(int *)a; return el > 0.2; }

static void ct_req(ctest_req *rq, const int *cpu, double secs)
{
    memset(rq, 0, sizeof *rq);
    rq->cpus = cpu;
    rq->ncpu = 1;
    rq->load = CL_INT;
    rq->secs = secs;
    rq->watchdog_s = 10;
}

/* no Stop word and no tick (both NULL): the step runs its time and passes; a Stop word with no tick still stops it; a
   tick with no Stop word still fails it */
static void t_ctest_null_stop_tick(void)
{
    ctest_req rq;
    ctest_out out;
    int cpu = allowed_cpu(), ticks = 0;
    pthread_t th;
    double t0;
    puts("== t_ctest_null_stop_tick");
    ct_req(&rq, &cpu, 0.4);
    t0 = mono();
    memset(&out, 0x55, sizeof out);
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_PASS && out.cpu == -1 && out.after_s == 0, "stop NULL, tick NULL: PASS, no CPU named, after_s 0");
    CHECK(mono() - t0 >= 0.35 && mono() - t0 < 3.0, "... after its 0.4 s");
    ct_req(&rq, &cpu, 5.0);
    g_ct_stop = 0;
    rq.stop = &g_ct_stop;
    t0 = mono();
    if (pthread_create(&th, NULL, ct_stop_later, NULL)) { CHECK(0, "thread for Stop"); return; }
    ctest_run(&rq, &out);
    pthread_join(th, NULL);
    CHECK(out.verdict == CTEST_STOP && mono() - t0 < 2.0, "tick NULL, a Stop word set after 0.3 s: CTEST_STOP, well before its 5 s");
    ct_req(&rq, &cpu, 5.0);
    rq.tick = ct_fail_tick;
    rq.arg = &ticks;
    t0 = mono();
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_CALLER && ticks >= 1 && mono() - t0 < 2.0, "stop NULL, a tick that fails the step after 0.2 s: CTEST_CALLER");
}

/* a wrong request is the caller's error: CTEST_BADREQ at once, never "out of memory or threads" (CTEST_NOTHREAD) */
static void t_ctest_badreq(void)
{
    ctest_req rq;
    ctest_out out;
    int cpu = allowed_cpu(), ticks = 0;
    double t0 = mono();
    puts("== t_ctest_badreq");
    ct_req(&rq, &cpu, 5.0);
    rq.tick = ct_fail_tick;
    rq.arg = &ticks;
    rq.ncpu = 0;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ && out.cpu == -1 && out.after_s == 0, "ncpu 0: CTEST_BADREQ");
    rq.ncpu = -3;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "ncpu -3: CTEST_BADREQ");
    rq.ncpu = 1;
    rq.cpus = NULL;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "cpus NULL: CTEST_BADREQ");
    rq.cpus = &cpu;
    rq.watchdog_s = 0;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "watchdog_s 0: CTEST_BADREQ");
    rq.watchdog_s = -1;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "watchdog_s -1: CTEST_BADREQ");
    rq.watchdog_s = NAN;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "watchdog_s NaN: CTEST_BADREQ");
    rq.watchdog_s = 10;
    rq.secs = 0;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "secs 0: CTEST_BADREQ (never a PASS of a step that ran no time)");
    rq.secs = -2;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "secs -2: CTEST_BADREQ");
    rq.secs = NAN;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "secs NaN: CTEST_BADREQ");
    rq.secs = INFINITY;
    ctest_run(&rq, &out);
    CHECK(out.verdict == CTEST_BADREQ, "secs +inf: CTEST_BADREQ (a step that would never end)");
    CHECK(ticks == 0 && mono() - t0 < 0.5, "no step ran: the tick was never called, no time spent");
    CHECK(CTEST_BADREQ != CTEST_NOTHREAD, "kept apart from \"out of memory or threads\"");
}

/* more workers than the old fixed cap of 64 (the arrays are now allocated per call): 70 workers on the one CPU this test
   uses. Only that the cap is gone is asserted (not BADREQ, not NOTHREAD): how fast 70 workers on one busy CPU get through
   a pass is not this test's business */
static void t_ctest_many(void)
{
    ctest_req rq;
    ctest_out out;
    int cpus[70], i, c = allowed_cpu();
    puts("== t_ctest_many");
    for (i = 0; i < 70; i++) cpus[i] = c;
    ct_req(&rq, cpus, 0.3);
    rq.ncpu = 70;
    rq.watchdog_s = 60;
    ctest_run(&rq, &out);
    CHECK(out.verdict != CTEST_BADREQ && out.verdict != CTEST_NOTHREAD,
          "70 workers on one CPU (above the old fixed cap of 64): started, neither refused nor out of threads");
}

/* the watchdog: a load that stops responding fails its core; the abandoned thread later frees its own memory (ASan) */
static void t_cc_watchdog(void)
{
    cc_cfg c;
    cc_status st;
    char why[200] = "";
    puts("== t_cc_watchdog");
    cc_tree(0);
    setenv("SRS_TEST_CYCLER_HANG", "int", 1);       /* the integer worker sleeps 2 s without a pass, deaf to Stop */
    setenv("SRS_TEST_CYCLER_WATCHDOG", "0.5", 1);   /* instead of 10 s */
    cfg_of(&c, L(CL_INT), CC_T_ONE, 1, 0, 0);
    CHECK(cc_start(&c, why, sizeof why) == 0, "starts");
    CHECK(run_to_end(&st, 10), "ends");
    CHECK(st.row[0].state == CC_FAIL && !strcmp(st.row[0].why, "load stopped responding") && st.row[0].failed_load == CL_INT,
          "row 0 FAIL, load stopped responding, Integer");
    CHECK(st.row[0].failed_after_s >= 0.4 && st.row[0].failed_after_s < 1.2,
          "failed by the watchdog at ~0.5 s (not by the 2 s stop-wait after the step's end)");
    nap(2.5);   /* the abandoned worker wakes up, finds itself abandoned and frees its own state */
    unsetenv("SRS_TEST_CYCLER_HANG");
    unsetenv("SRS_TEST_CYCLER_WATCHDOG");
    cc_untree();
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
    t_mce_overrun();
    t_load_int_known();
    t_load_each_clean();
    t_load_fault();
    t_load_isa_force();
    t_load_steps_time();
    t_load_known_answers();
    t_cc_timing();
    t_cc_pass_one_core();
    t_cc_fault();
    t_cc_mce_during();
    t_cc_mce_late();
    t_cc_shared();
    t_cc_record_aborted();
    t_cc_record_crash();
    t_cc_live_other();
    t_cc_co_search_gate();
    t_cc_record_unwritable();
    t_cc_boot_unknown();
    t_cc_abort_twice();
    t_cc_fault_at_stop();
    t_cc_co();
    t_cc_verdict_color();
    t_cc_live_note();
    t_cc_live_note_run();
    t_cycler_irq_note();
    t_cc_untied_crash();
    t_cc_unsure_no_core();
    t_cc_co_line_long();
    t_cc_resume_unchecked();
    t_cc_stop_not_crash();
    t_cc_cut_verdict();
    t_cc_cut_verdict_rows();
    t_cc_overnight_crash();
    t_cc_log_lost();
    t_cc_errors_unchecked();
    t_cc_threads_cycle();
    t_cc_pin_skip();
    t_cc_overnight();
    t_cc_skip_late();
    t_ctest_null_stop_tick();
    t_ctest_badreq();
    t_ctest_many();
    t_cc_watchdog();   /* last: its abandoned thread is gone before the leak check */
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
