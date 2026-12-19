/* tests/x3d_unit.c - SRS 4.3 stream F: unit tests of the X3D V-Cache panel, the interrupt map and AOD detection
 * (x3d_cache.h, irq_map.h, aod.h) on made-up /sys and /proc trees. Task 25: the X3D V-Cache panel, one test per fixture
 * under tests/x3d_fixtures/ (made by tests/x3d_fixtures/make-fixtures.sh, committed). Tasks 26 - 27 add theirs.
 * Nothing of this PC is read: every reader gets a made-up root. Build and run: make test-x3d
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sec.h"
#include "x3d_cache.h"

static int npass, nfail;

#define CHECK(cond) do { if (cond) npass++; else { nfail++; printf("FAIL %s:%d: %s\n", __func__, __LINE__, #cond); } } while (0)
#define CHECK_INT(got, want) do { long long g_ = (got), w_ = (want); if (g_ == w_) npass++; else { nfail++; \
    printf("FAIL %s:%d: %s = %lld, want %lld\n", __func__, __LINE__, #got, g_, w_); } } while (0)
#define CHECK_STR(got, want) do { const char *g_ = (got), *w_ = (want); if (!strcmp(g_, w_)) npass++; else { nfail++; \
    printf("FAIL %s:%d: %s = \"%s\", want \"%s\"\n", __func__, __LINE__, #got, g_, w_); } } while (0)
#define CHECK_HAS(text, want) do { const char *t_ = (text), *w_ = (want); if (strstr(t_, w_)) npass++; else { nfail++; \
    printf("FAIL %s:%d: text lacks \"%s\"; text was:\n%s\n", __func__, __LINE__, w_, t_); } } while (0)
#define CHECK_LACKS(text, want) do { const char *t_ = (text), *w_ = (want); if (!strstr(t_, w_)) npass++; else { nfail++; \
    printf("FAIL %s:%d: text has \"%s\"; text was:\n%s\n", __func__, __LINE__, w_, t_); } } while (0)

/* ---- a srs_out that collects the text (tab = "\t", paragraph = "\n") ---- */
typedef struct { char *s; size_t n, cap; } cap_buf;
static void cap_add(srs_out *o, const char *s)
{
    cap_buf *b = o->ctx;
    size_t l = strlen(s);
    if (b->n + l + 1 > b->cap) {
        size_t c = (b->cap ? b->cap * 2 : 256) + l;
        char *p = realloc(b->s, c);
        if (!p) { puts("x3d-unit: out of memory"); exit(1); }
        b->s = p; b->cap = c;
    }
    memcpy(b->s + b->n, s, l + 1);
    b->n += l;
}
static void cap_text(srs_out *o, int c, int bold, int mono, const char *s) { (void)c; (void)bold; (void)mono; cap_add(o, s); }
static void cap_tab(srs_out *o) { cap_add(o, "\t"); }
static void cap_par(srs_out *o) { cap_add(o, "\n"); }
static void cap_tabs(srs_out *o, const int *px, int n) { (void)o; (void)px; (void)n; }

static char *render(const x3d_info *x)   /* malloc'd text of the [x3d] body */
{
    cap_buf b = { 0 };
    srs_out o;
    memset(&o, 0, sizeof o);
    o.text = cap_text; o.tab = cap_tab; o.par = cap_par; o.tabs = cap_tabs; o.ctx = &b;
    cap_add(&o, "");
    x3d_render(&o, x);
    return b.s;
}

/* absolute path of a fixture (the test root must be absolute: the same rule as plat_test_root) */
static char fixdir[PATH_MAX];
static const char *fix(const char *name)
{
    static char p[PATH_MAX + 64];
    snprintf(p, sizeof p, "%s/%s", fixdir, name);
    return p;
}

static int read_fix(const char *name, x3d_info *x)
{
    memset(x, 0x5a, sizeof *x);          /* x3d_read_at must set every field */
    return x3d_read_at(fix(name), x);
}

static void t_x3d_1ccd_7800x3d(void)
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("1ccd-7800x3d", &x), 0);
    CHECK_INT(x.nccd, 1);
    CHECK_INT(x.ccd[0].l3_id, 0);
    CHECK_INT(x.ccd[0].l3_kb, 98304);
    CHECK_INT(x.ccd[0].ncores, 8);
    CHECK_INT(x.ccd[0].nthreads, 16);
    CHECK_INT(x.ccd[0].vcache, 1);
    CHECK_STR(x.ccd[0].cpus, "0-15");
    CHECK_INT(x.any_vcache, 1);
    CHECK_INT(x.all_vcache, 1);
    CHECK_INT(x.mode_have, 1);
    CHECK_STR(x.mode, "cache");
    CHECK_INT(x.driver_loaded, 1);
    CHECK_INT(x.prefcore, 1);
    t = render(&x);
    CHECK_HAS(t, "3D V-Cache: yes. CCDs: 1. L3: 96 MB on CCD 0 (8 cores, threads 0-15). Cache preference switch (amd_x3d_mode): "
                 "cache. On a one-CCD CPU this switch has no effect.");
    CHECK_LACKS(t, "prefers");
    CHECK_LACKS(t, "CPPC");
    CHECK_LACKS(t, "not loaded");
    free(t);
}

static void t_x3d_2ccd_9950x3d(void)   /* V-Cache on CCD 0; preferred cores off; CPU 31 offline (no cache folder) */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("2ccd-9950x3d", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.ccd[0].l3_id, 0);
    CHECK_INT(x.ccd[0].l3_kb, 98304);
    CHECK_INT(x.ccd[0].ncores, 8);
    CHECK_INT(x.ccd[0].nthreads, 16);
    CHECK_INT(x.ccd[0].vcache, 1);
    CHECK_STR(x.ccd[0].cpus, "0-7,16-23");
    CHECK_INT(x.ccd[1].l3_id, 1);
    CHECK_INT(x.ccd[1].l3_kb, 32768);
    CHECK_INT(x.ccd[1].ncores, 8);
    CHECK_INT(x.ccd[1].nthreads, 15);
    CHECK_INT(x.ccd[1].vcache, 0);
    CHECK_STR(x.ccd[1].cpus, "8-15,24-30");
    CHECK_INT(x.any_vcache, 1);
    CHECK_INT(x.all_vcache, 0);
    CHECK_INT(x.mode_have, 1);
    CHECK_STR(x.mode, "cache");
    CHECK_INT(x.driver_loaded, 1);
    CHECK_INT(x.prefcore, 0);
    t = render(&x);
    CHECK_HAS(t, "3D V-Cache: yes, on CCD 0. CCDs: 2.");
    CHECK_HAS(t, "CCD 0: 96 MB, V-Cache; CCD 1: 32 MB");
    CHECK_HAS(t, "CCD 0: 8 cores, threads 0-7,16-23; CCD 1: 8 cores, threads 8-15,24-30");
    CHECK_HAS(t, "Cache preference switch (amd_x3d_mode): cache.");
    CHECK_HAS(t, "cache: the scheduler prefers the V-Cache CCD");
    CHECK_HAS(t, "frequency: it prefers the faster CCD");
    CHECK_HAS(t, "set CPPC Dynamic Preferred Cores to Driver in the BIOS for the switch to work");
    CHECK_LACKS(t, "no effect");
    CHECK_LACKS(t, "not loaded");
    free(t);
}

static void t_x3d_2ccd_vcache_second(void)   /* V-Cache CCD listed second; switch under /sys/devices/platform/AMDI* */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("2ccd-vcache-second", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.ccd[0].l3_kb, 32768);
    CHECK_INT(x.ccd[0].vcache, 0);
    CHECK_INT(x.ccd[1].l3_kb, 98304);
    CHECK_INT(x.ccd[1].vcache, 1);
    CHECK_INT(x.ccd[1].ncores, 8);
    CHECK_INT(x.ccd[1].nthreads, 16);
    CHECK_INT(x.any_vcache, 1);
    CHECK_INT(x.all_vcache, 0);
    CHECK_INT(x.mode_have, 1);
    CHECK_STR(x.mode, "frequency");
    CHECK_INT(x.driver_loaded, 1);
    CHECK_INT(x.prefcore, 1);
    t = render(&x);
    CHECK_HAS(t, "3D V-Cache: yes, on CCD 1. CCDs: 2.");
    CHECK_HAS(t, "CCD 0: 32 MB; CCD 1: 96 MB, V-Cache");
    CHECK_HAS(t, "Cache preference switch (amd_x3d_mode): frequency.");
    CHECK_HAS(t, "frequency: it prefers the faster CCD");
    CHECK_HAS(t, "Preferred cores (amd-pstate): on.");
    CHECK_LACKS(t, "CPPC");
    free(t);
}

static void t_x3d_2ccd_9950x3d2(void)   /* V-Cache on both CCDs */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("2ccd-9950x3d2", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.ccd[0].l3_kb, 98304);
    CHECK_INT(x.ccd[1].l3_kb, 98304);
    CHECK_INT(x.ccd[0].vcache, 1);
    CHECK_INT(x.ccd[1].vcache, 1);
    CHECK_INT(x.any_vcache, 1);
    CHECK_INT(x.all_vcache, 1);
    CHECK_STR(x.mode, "cache");
    t = render(&x);
    CHECK_HAS(t, "both CCDs have V-Cache");
    CHECK_HAS(t, "CCD 0: 96 MB, V-Cache; CCD 1: 96 MB, V-Cache");
    CHECK_HAS(t, "With V-Cache on both CCDs this switch has nothing to choose between.");
    CHECK_LACKS(t, "prefers the V-Cache CCD");
    CHECK_LACKS(t, "CPPC");
    free(t);
}

static void t_x3d_2ccd_9950(void)   /* not an X3D chip: 32 MB on each CCD; CPU 7 offline (online = 0, cache folder left) */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("2ccd-9950", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.ccd[0].l3_kb, 32768);
    CHECK_INT(x.ccd[1].l3_kb, 32768);
    CHECK_INT(x.ccd[0].nthreads, 15);
    CHECK_INT(x.ccd[0].ncores, 8);
    CHECK_INT(x.ccd[1].nthreads, 16);
    CHECK_INT(x.ccd[0].vcache, 0);
    CHECK_INT(x.ccd[1].vcache, 0);
    CHECK_INT(x.any_vcache, 0);
    CHECK_INT(x.all_vcache, 0);
    CHECK_INT(x.mode_have, 0);
    CHECK_STR(x.mode, "");
    CHECK_INT(x.driver_loaded, 0);
    t = render(&x);
    CHECK_HAS(t, "This CPU has no 3D V-Cache.");
    CHECK_LACKS(t, "amd_x3d");
    CHECK_LACKS(t, "switch");
    free(t);
}

static void t_x3d_intel(void)
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("intel", &x), 0);
    CHECK_INT(x.nccd, 1);
    CHECK_INT(x.ccd[0].l3_kb, 36864);
    CHECK_INT(x.ccd[0].nthreads, 32);
    CHECK_INT(x.ccd[0].ncores, 24);
    CHECK_INT(x.any_vcache, 0);
    CHECK_INT(x.all_vcache, 0);
    CHECK_INT(x.mode_have, 0);
    CHECK_INT(x.driver_loaded, 0);
    CHECK_INT(x.prefcore, -1);
    t = render(&x);
    CHECK_HAS(t, "This CPU has no 3D V-Cache.");
    CHECK_LACKS(t, "CCD");
    CHECK_LACKS(t, "switch");
    free(t);
}

static void t_x3d_no_driver(void)   /* a two-CCD X3D chip without the amd_x3d_vcache driver */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("no-driver", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.ccd[0].vcache, 1);
    CHECK_INT(x.any_vcache, 1);
    CHECK_INT(x.mode_have, 0);
    CHECK_STR(x.mode, "");
    CHECK_INT(x.driver_loaded, 0);
    t = render(&x);
    CHECK_HAS(t, "CCD 0: 96 MB, V-Cache; CCD 1: 32 MB");
    CHECK_HAS(t, "the amd_x3d_vcache driver is not loaded (needed only on two-CCD X3D chips)");
    CHECK_LACKS(t, "prefers");
    CHECK_LACKS(t, "CPPC");
    free(t);
}

static void t_x3d_xeon_big_l3(void)   /* the model-name check: a lone L3 of 64 MB or more on a CPU without "X3D" */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("xeon-big-l3", &x), 0);
    CHECK_INT(x.nccd, 1);
    CHECK_INT(x.ccd[0].l3_kb, 107520);
    CHECK_INT(x.ccd[0].ncores, 4);
    CHECK_INT(x.ccd[0].nthreads, 8);
    CHECK_INT(x.ccd[0].vcache, 0);
    CHECK_INT(x.any_vcache, 0);
    t = render(&x);
    CHECK_HAS(t, "This CPU has no 3D V-Cache.");
    free(t);
}

static void t_x3d_xeon_2socket(void)   /* two big equal L3 caches, Intel model: not "V-Cache on all" */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("xeon-2socket", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.ccd[0].l3_kb, 107520);
    CHECK_INT(x.ccd[1].l3_kb, 107520);
    CHECK_INT(x.any_vcache, 0);
    CHECK_INT(x.all_vcache, 0);
    t = render(&x);
    CHECK_HAS(t, "This CPU has no 3D V-Cache.");
    CHECK_LACKS(t, "both CCDs");
    free(t);
}

static void t_x3d_no_cpuinfo(void)   /* model name not readable: the L3 rule alone */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("no-cpuinfo", &x), 0);
    CHECK_INT(x.nccd, 1);
    CHECK_INT(x.ccd[0].l3_kb, 98304);
    CHECK_INT(x.ccd[0].ncores, 4);
    CHECK_INT(x.ccd[0].vcache, 1);
    CHECK_INT(x.any_vcache, 1);
    CHECK_INT(x.mode_have, 0);
    CHECK_INT(x.prefcore, -1);
    t = render(&x);
    CHECK_HAS(t, "3D V-Cache: yes. CCDs: 1. L3: 96 MB on CCD 0 (4 cores, threads 0-7). With one CCD there is nothing for a "
                 "cache preference switch to choose between.");
    CHECK_LACKS(t, "not loaded");
    free(t);
}

static void t_x3d_arm_no_model_name(void)   /* arm64: cpuinfo opens but has no "model name" line - never V-Cache */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("arm-no-model-name", &x), 0);
    CHECK_INT(x.nccd, 1);
    CHECK_INT(x.ccd[0].l3_kb, 116736);
    CHECK_INT(x.ccd[0].nthreads, 8);
    CHECK_INT(x.ccd[0].vcache, 0);
    CHECK_INT(x.any_vcache, 0);
    t = render(&x);
    CHECK_HAS(t, "This CPU has no 3D V-Cache.");
    CHECK_LACKS(t, "CCD");
    free(t);

    CHECK_INT(read_fix("arm-2l3-no-model-name", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.ccd[0].l3_kb, 116736);
    CHECK_INT(x.ccd[1].l3_kb, 116736);
    CHECK_INT(x.any_vcache, 0);
    CHECK_INT(x.all_vcache, 0);
    t = render(&x);
    CHECK_HAS(t, "This CPU has no 3D V-Cache.");
    CHECK_LACKS(t, "both CCDs");
    free(t);
}

static void t_x3d_no_root(void)   /* nothing readable: says so, no crash */
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("no-such-root", &x), -1);
    CHECK_INT(x.nccd, 0);
    CHECK_INT(x.any_vcache, 0);
    CHECK_INT(x.mode_have, 0);
    CHECK_INT(x.prefcore, -1);
    t = render(&x);
    CHECK_HAS(t, "could not be read");
    free(t);
    t = render(NULL);
    CHECK(t != NULL);
    free(t);
}

static void t_x3d_mode_value(void)   /* Boot Check's reader: honours SRS_TEST_SYSFS_ROOT; file missing -> 0 */
{
    char v[16];
    x3d_info a, b;
    setenv("SRS_TESTING", "1", 1);

    setenv("SRS_TEST_SYSFS_ROOT", fix("1ccd-7800x3d"), 1);
    strcpy(v, "junk");
    CHECK_INT(x3d_mode_value(v, sizeof v), 1);
    CHECK_STR(v, "cache");
    CHECK_INT(x3d_read(&a), 0);
    CHECK_INT(x3d_read_at(fix("1ccd-7800x3d"), &b), 0);
    CHECK(!memcmp(&a, &b, sizeof a));

    setenv("SRS_TEST_SYSFS_ROOT", fix("2ccd-vcache-second"), 1);
    CHECK_INT(x3d_mode_value(v, sizeof v), 1);
    CHECK_STR(v, "frequency");
    CHECK_INT(x3d_mode_value(v, 4), 1);   /* cut to the buffer */
    CHECK_STR(v, "fre");

    setenv("SRS_TEST_SYSFS_ROOT", fix("2ccd-9950"), 1);
    strcpy(v, "junk");
    CHECK_INT(x3d_mode_value(v, sizeof v), 0);
    CHECK_STR(v, "");

    setenv("SRS_TEST_SYSFS_ROOT", fix("no-driver"), 1);
    strcpy(v, "junk");
    CHECK_INT(x3d_mode_value(v, sizeof v), 0);
    CHECK_STR(v, "");

    setenv("SRS_TEST_SYSFS_ROOT", fix("no-such-root"), 1);
    CHECK_INT(x3d_mode_value(v, sizeof v), 0);
    CHECK_INT(x3d_read(&a), -1);
    CHECK_INT(x3d_mode_value(NULL, 0), 0);
}

int main(void)
{
    if (!realpath("tests/x3d_fixtures", fixdir)) { puts("x3d-unit: run from the source folder (tests/x3d_fixtures not found)"); return 1; }
    if (strlen(fixdir) + sizeof "/2ccd-vcache-second" > 200) {   /* the test-root rule ignores longer roots: this PC would be read */
        printf("x3d-unit: the source folder's path is too long for SRS_TEST_SYSFS_ROOT (under 200 characters): %s\n", fixdir);
        return 1;
    }
    t_x3d_1ccd_7800x3d();
    t_x3d_2ccd_9950x3d();
    t_x3d_2ccd_vcache_second();
    t_x3d_2ccd_9950x3d2();
    t_x3d_2ccd_9950();
    t_x3d_intel();
    t_x3d_no_driver();
    t_x3d_xeon_big_l3();
    t_x3d_xeon_2socket();
    t_x3d_no_cpuinfo();
    t_x3d_arm_no_model_name();
    t_x3d_no_root();
    t_x3d_mode_value();
    printf("x3d-unit: %d passed, %d failed\n", npass, nfail);
    return nfail ? 1 : 0;
}
