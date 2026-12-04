/* tests/cycler_unit.c - the Core Cycler's pure parts, on made-up sysfs trees (no CPU load):
 *   - cpu_topo: physical cores in package/die/core order, CPU -> core lookup, offline CPUs left out.
 *
 *   tests/cycler_unit      (make test-cycler builds and runs it)
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_topo.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

int main(void)
{
    t_topo_7800x3d();
    t_topo_gaps();
    t_topo_offline();
    t_topo_two_die();
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
