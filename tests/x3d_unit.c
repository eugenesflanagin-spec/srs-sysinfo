/* tests/x3d_unit.c - SRS 4.3 stream F: unit tests of the X3D V-Cache panel, the interrupt map and AOD detection
 * (x3d_cache.h, irq_map.h, aod.h) on made-up /sys and /proc trees. Task 25: the X3D V-Cache panel, one test per fixture
 * under tests/x3d_fixtures/ (made by tests/x3d_fixtures/make-fixtures.sh, committed). Task 26: where interrupts land, on
 * the made-up /proc trees and samples under tests/irq_fixtures/ (made by its make-fixtures.sh) with the stand-in
 * tests/irq_fixtures/fake-systemctl. Task 27 adds its own. Task 30: the "Run on" CCD helpers (on the two-CCD trees above)
 * and the amd-pstate extras (the pstate-* trees under tests/x3d_fixtures/). Task 37 (stream G): the PCIe power-saving
 * summary (pcie_pm.h) on the trees under tests/pcie_fixtures/, and the battery list's charge limits: the [battery] item
 * rendered through the report engine (srs_section_find + srs_section_render) on the trees under tests/battery_fixtures/.
 * Nothing of this PC is read: every reader gets a made-up root. Build and run: make test-x3d
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* nftw (the scratch trees) */
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "sec.h"
#include "x3d_cache.h"
#include "irq_map.h"
#include "aod.h"
#include "pstate_extra.h"
#include "pcie_pm.h"
#include "tjson.h"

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

/* ---- scratch trees (4.3 final review): made under $TMPDIR, never inside the source folder ---- */
static int rm_one(const char *p, const struct stat *st, int flag, struct FTW *f) { (void)st; (void)flag; (void)f; return remove(p); }
static void rm_tree(const char *root) { if (root && root[0] == '/' && root[1]) nftw(root, rm_one, 16, FTW_DEPTH | FTW_PHYS); }
static void mkdirs(const char *path)   /* mkdir -p */
{
    char p[PATH_MAX + 400];
    snprintf(p, sizeof p, "%s", path);
    for (char *c = p + 1; *c; c++) if (*c == '/') { *c = 0; mkdir(p, 0755); *c = '/'; }
    if (mkdir(p, 0755) && errno != EEXIST) { nfail++; printf("FAIL mkdirs: %s: %s\n", p, strerror(errno)); }
}
static void put_file(const char *dir, const char *name, const char *text)
{
    char p[PATH_MAX + 500];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if (!(f = fopen(p, "w"))) { nfail++; printf("FAIL put_file: %s: %s\n", p, strerror(errno)); return; }
    fputs(text, f);
    fclose(f);
}
/* a new scratch folder; out holds PATH_MAX. Exits when it cannot be made (nothing else could be tested) */
static const char *scratch_new(char *out, const char *tag)
{
    const char *t = getenv("TMPDIR");
    snprintf(out, PATH_MAX, "%s/srs-x3d-%s-XXXXXX", t && t[0] == '/' && strlen(t) < 100 ? t : "/tmp", tag);
    if (!mkdtemp(out)) { printf("x3d-unit: mkdtemp %s failed\n", out); exit(1); }
    return out;
}
/* a copy of one fixture tree in a scratch folder (files, folders and links as they are): for a test that must add an empty
   folder or change a file's mode - the source folder is never written (final review M7) */
static char cp_from[PATH_MAX], cp_to[PATH_MAX];
static int cp_one(const char *p, const struct stat *st, int flag, struct FTW *f)
{
    char d[PATH_MAX + 600], buf[8192];
    (void)f;
    snprintf(d, sizeof d, "%s%s", cp_to, p + strlen(cp_from));
    if (flag == FTW_D) return mkdir(d, 0755) && errno != EEXIST;
    if (flag == FTW_SL) {
        ssize_t r = readlink(p, buf, sizeof buf - 1);
        if (r < 0) return 1;
        buf[r] = 0;
        return symlink(buf, d) != 0;
    }
    if (flag == FTW_F) {
        int in = open(p, O_RDONLY | O_CLOEXEC), out = open(d, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, st->st_mode & 0777);
        ssize_t r = -1;
        if (in >= 0 && out >= 0) while ((r = read(in, buf, sizeof buf)) > 0) if (write(out, buf, (size_t)r) != r) { r = -1; break; }
        if (in >= 0) close(in);
        if (out >= 0) close(out);
        return r != 0;
    }
    return 1;
}
static const char *scratch_copy(const char *src, char *out, const char *tag)
{
    scratch_new(out, tag);
    snprintf(cp_from, sizeof cp_from, "%s", src);
    snprintf(cp_to, sizeof cp_to, "%s", out);
    if (nftw(src, cp_one, 16, FTW_PHYS)) { nfail++; printf("FAIL scratch_copy: %s -> %s\n", src, out); }
    return out;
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

/* ---- Task 30: "Run on" (F4) ---- */

/* x3d_read against one fixture, with SRS_TEST_SYSFS_ROOT pointing at the same tree (x3d_run_cpus reads cpuN/online there) */
static int read_run(const char *name, x3d_info *x)
{
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", fix(name), 1);
    memset(x, 0x5a, sizeof *x);
    return x3d_read(x);
}

static void t_run_choices_1ccd(void)   /* one CCD (the author's 7800X3D): the choice is hidden */
{
    x3d_info x;
    int ccd[8];
    char label[8][40];
    CHECK_INT(read_run("1ccd-7800x3d", &x), 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 8), 0);
    CHECK_INT(read_run("intel", &x), 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 8), 0);
    CHECK_INT(x3d_run_choices(NULL, ccd, label, 8), 0);
}

static void t_run_choices_2ccd_x3d(void)   /* V-Cache on CCD 0 */
{
    x3d_info x;
    int ccd[8];
    char label[8][40], l[40];
    CHECK_INT(read_run("2ccd-9950x3d", &x), 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 8), 3);
    CHECK_INT(ccd[0], X3D_RUN_ALL);
    CHECK_STR(label[0], "whole CPU");
    CHECK_INT(ccd[1], 0);
    CHECK_STR(label[1], "CCD 0 (V-Cache)");
    CHECK_INT(ccd[2], 1);
    CHECK_STR(label[2], "CCD 1");
    CHECK_INT(x3d_run_choices(&x, ccd, label, 2), 2);   /* max honoured */
    CHECK_STR(label[1], "CCD 0 (V-Cache)");
    x3d_run_label(&x, X3D_RUN_ALL, l, sizeof l);
    CHECK_STR(l, "whole CPU");
    x3d_run_label(&x, 0, l, sizeof l);
    CHECK_STR(l, "CCD 0 (V-Cache)");
    x3d_run_label(&x, 1, l, sizeof l);
    CHECK_STR(l, "CCD 1");
    x3d_run_label(&x, 1, l, 4);                          /* cut safely */
    CHECK_STR(l, "CCD");
}

static void t_run_choices_vcache_second(void)   /* the V-Cache CCD is listed second; and V-Cache on both */
{
    x3d_info x;
    int ccd[8];
    char label[8][40];
    CHECK_INT(read_run("2ccd-vcache-second", &x), 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 8), 3);
    CHECK_STR(label[0], "whole CPU");
    CHECK_STR(label[1], "CCD 0");
    CHECK_STR(label[2], "CCD 1 (V-Cache)");
    CHECK_INT(read_run("2ccd-9950x3d2", &x), 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 8), 3);
    CHECK_STR(label[1], "CCD 0 (V-Cache)");
    CHECK_STR(label[2], "CCD 1 (V-Cache)");
}

static void t_run_choices_9950(void)   /* a two-CCD chip without V-Cache: the choice is offered, no "(V-Cache)" */
{
    x3d_info x;
    int ccd[8], i, n;
    char label[8][40];
    CHECK_INT(read_run("2ccd-9950", &x), 0);
    CHECK_INT(n = x3d_run_choices(&x, ccd, label, 8), 3);
    CHECK_STR(label[0], "whole CPU");
    CHECK_STR(label[1], "CCD 0");
    CHECK_STR(label[2], "CCD 1");
    for (i = 0; i < n && i < 8; i++) CHECK_LACKS(label[i], "V-Cache");
}

static void t_run_only_two_ccd_amd(void)   /* fix round 1: offered only with exactly 2 L3s on an AMD CPU */
{
    x3d_info x;
    int ccd[20], c;
    char label[20][40];
    /* Intel two-socket server: two L3 caches, not CCDs */
    CHECK_INT(read_run("xeon-2socket", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 0);
    c = 7; CHECK_INT(x3d_run_parse("ccd0", &x, &c), -1); CHECK_INT(c, 7);
    c = 7; CHECK_INT(x3d_run_parse("all", &x, &c), 0); CHECK_INT(c, X3D_RUN_ALL);
    /* arm64 with two L3 caches, cpuinfo without vendor or model name */
    CHECK_INT(read_run("arm-2l3-no-model-name", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 0);
    c = 7; CHECK_INT(x3d_run_parse("ccd0", &x, &c), -1); CHECK_INT(c, 7);
    /* an AMD CPU with 4 L3s (Threadripper / EPYC-like; built by hand on the AMD tree 2ccd-9950) */
    CHECK_INT(read_run("2ccd-9950", &x), 0);
    x.ccd[2] = x.ccd[0]; x.ccd[3] = x.ccd[1]; x.nccd = 4;
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 0);
    c = 7; CHECK_INT(x3d_run_parse("ccd2", &x, &c), -1); CHECK_INT(c, 7);
    c = 7; CHECK_INT(x3d_run_parse("ccd0", &x, &c), -1); CHECK_INT(c, 7);
    c = 7; CHECK_INT(x3d_run_parse("all", &x, &c), 0); CHECK_INT(c, X3D_RUN_ALL);
    /* two L3s but /proc/cpuinfo not readable (the no-cpuinfo tree as the test root): not offered */
    CHECK_INT(read_run("2ccd-9950", &x), 0);
    setenv("SRS_TEST_SYSFS_ROOT", fix("no-cpuinfo"), 1);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 0);
    c = 7; CHECK_INT(x3d_run_parse("ccd1", &x, &c), -1); CHECK_INT(c, 7);
    /* the same info with the AMD tree as the root again: offered */
    setenv("SRS_TEST_SYSFS_ROOT", fix("2ccd-9950"), 1);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 3);
    c = 7; CHECK_INT(x3d_run_parse("ccd1", &x, &c), 0); CHECK_INT(c, 1);
}

/* 4.3 final review F1: the L3 caches are the CCDs only from Zen 3 on (cpu family 25). Zen, Zen+ and Zen 2 (family 23) have
   two L3 caches per CCD: no Run on there, whatever the L3 count */
static void t_run_needs_zen3(void)
{
    x3d_info x;
    int ccd[20], c;
    char label[20][40];
    /* a Ryzen 5 3600 shape: ONE CCD, two L3 caches - was offered "CCD 0 / CCD 1" for the two halves of its only CCD */
    CHECK_INT(read_run("zen2-1ccd-2l3", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.ccd[0].ncores, 3);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 0);
    c = 7; CHECK_INT(x3d_run_parse("ccd0", &x, &c), -1); CHECK_INT(c, 7);
    c = 7; CHECK_INT(x3d_run_parse("ccd1", &x, &c), -1); CHECK_INT(c, 7);
    c = 7; CHECK_INT(x3d_run_parse("all", &x, &c), 0); CHECK_INT(c, X3D_RUN_ALL);
    /* a Ryzen 9 3900X shape: two CCDs, four L3 caches - not offered either */
    CHECK_INT(read_run("zen2-2ccd-4l3", &x), 0);
    CHECK_INT(x.nccd, 4);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 0);
    c = 7; CHECK_INT(x3d_run_parse("ccd0", &x, &c), -1); CHECK_INT(c, 7);
    /* Strix Point shape (family 26, two L3 groups in one piece of silicon): still offered - a known limit of 4.3 */
    CHECK_INT(read_run("strix-2l3", &x), 0);
    CHECK_INT(x.nccd, 2);
    CHECK_INT(x.any_vcache, 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 3);
    CHECK_STR(label[1], "CCD 0");
    CHECK_STR(label[2], "CCD 1");
    /* the family-25 one-CCD chip and the family-26 two-CCD trees: as before */
    CHECK_INT(read_run("1ccd-7800x3d", &x), 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 0);
    CHECK_INT(read_run("2ccd-9950x3d", &x), 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 3);
    CHECK_INT(read_run("2ccd-9950", &x), 0);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 20), 3);
    /* why not, for the command line's sentence */
    CHECK_INT(x3d_run_why(&x), X3D_RUN_OFFERED);
    CHECK_INT(read_run("zen2-1ccd-2l3", &x), 0); CHECK_INT(x3d_run_why(&x), X3D_RUN_OLD_AMD);
    CHECK_INT(read_run("zen2-2ccd-4l3", &x), 0); CHECK_INT(x3d_run_why(&x), X3D_RUN_OLD_AMD);
    CHECK_INT(read_run("strix-2l3", &x), 0); CHECK_INT(x3d_run_why(&x), X3D_RUN_OFFERED);
    CHECK_INT(read_run("1ccd-7800x3d", &x), 0); CHECK_INT(x3d_run_why(&x), X3D_RUN_ONE_CCD);
    CHECK_INT(read_run("intel", &x), 0); CHECK_INT(x3d_run_why(&x), X3D_RUN_ONE_CCD);
    CHECK_INT(read_run("xeon-2socket", &x), 0); CHECK_INT(x3d_run_why(&x), X3D_RUN_NOT_AMD);
    CHECK_INT(read_run("arm-2l3-no-model-name", &x), 0); CHECK_INT(x3d_run_why(&x), X3D_RUN_NOT_AMD);
    CHECK_INT(read_run("no-l3", &x), -1); CHECK_INT(x3d_run_why(&x), X3D_RUN_NO_L3);
    CHECK_INT(read_run("2ccd-9950", &x), 0);
    x.ccd[2] = x.ccd[0]; x.nccd = 3;
    CHECK_INT(x3d_run_why(&x), X3D_RUN_MANY_CCD);
    CHECK_INT(x3d_run_why(NULL), X3D_RUN_NO_L3);
}

/* a made-up /sys with nl3 L3 caches of two CPU threads each (one core), and an AMD /proc/cpuinfo */
static void many_l3_tree(const char *root, int nl3, const char *size, const char *model)
{
    char d[PATH_MAX + 200], v[64], info[400];
    for (int i = 0; i < nl3 * 2; i++) {
        int id = i / 2;
        snprintf(d, sizeof d, "%s/sys/devices/system/cpu/cpu%d/cache/index3", root, i);
        mkdirs(d);
        snprintf(v, sizeof v, "%d\n", id); put_file(d, "id", v);
        snprintf(v, sizeof v, "%s\n", size); put_file(d, "size", v);
        snprintf(v, sizeof v, "%d-%d\n", id * 2, id * 2 + 1); put_file(d, "shared_cpu_list", v);
        snprintf(d, sizeof d, "%s/sys/devices/system/cpu/cpu%d/topology", root, i);
        mkdirs(d);
        snprintf(v, sizeof v, "%d\n", id); put_file(d, "core_id", v);
    }
    snprintf(d, sizeof d, "%s/proc", root);
    mkdirs(d);
    snprintf(info, sizeof info, "processor\t: 0\nvendor_id\t: AuthenticAMD\ncpu family\t: 25\nmodel name\t: %s\n\n", model);
    put_file(d, "cpuinfo", info);
}

/* 4.3 final review F6: more than 16 L3 caches. 24 (two EPYC 9684X: 2 x 12 CCDs, all with V-Cache) are all read and
   listed; 70 are more than SRS keeps (X3D_MAX_CCD 64): "64 or more", never "all 64" */
static void t_x3d_many_l3(void)
{
    char root[PATH_MAX];
    x3d_info x;
    char *t;
    int ccd[8], c;
    char label[8][40];
    scratch_new(root, "l3x24");
    many_l3_tree(root, 24, "98304K", "AMD EPYC 9684X 96-Core Processor");
    memset(&x, 0x5a, sizeof x);
    CHECK_INT(x3d_read_at(root, &x), 0);
    CHECK_INT(x.nccd, 24);
    CHECK_INT(x.more, 0);
    CHECK_INT(x.all_vcache, 1);
    CHECK_INT(x.ccd[23].l3_id, 23);
    CHECK_INT(x.ccd[23].nthreads, 2);
    t = render(&x);
    CHECK_HAS(t, "3D V-Cache: yes, all 24 CCDs have V-Cache. CCDs: 24.\n");
    CHECK_HAS(t, "; CCD 23: 96 MB, V-Cache.\n");                     /* neither list is cut */
    CHECK_HAS(t, "; CCD 23: 1 core, threads 46-47.\n");
    CHECK_LACKS(t, "or more");
    free(t);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 8), 0);                /* 24 CCDs: no Run on */
    rm_tree(root);

    scratch_new(root, "l3x70");
    many_l3_tree(root, 70, "98304K", "AMD EPYC 9684X 96-Core Processor");
    memset(&x, 0x5a, sizeof x);
    CHECK_INT(x3d_read_at(root, &x), 0);
    CHECK_INT(x.nccd, X3D_MAX_CCD);
    CHECK_INT(x.more, 1);
    t = render(&x);
    CHECK_HAS(t, "3D V-Cache: yes, on each of the first 64 CCDs. CCDs: 64 or more (SRS lists the first 64).\n");
    CHECK_LACKS(t, "all 64 CCDs");
    CHECK_LACKS(t, "CCDs: 64.");
    CHECK_HAS(t, "; CCD 63: 1 core, threads 126-127.\n");
    CHECK_LACKS(t, "CCD 64:");
    free(t);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    CHECK_INT(x3d_run_choices(&x, ccd, label, 8), 0);
    c = 7; CHECK_INT(x3d_run_parse("ccd0", &x, &c), -1); CHECK_INT(c, 7);
    rm_tree(root);
    setenv("SRS_TEST_SYSFS_ROOT", fix("no-such-root"), 1);
}

/* the [x3d] item through the report engine (sec_cpu.c's s_x3d) with <tree> as the made-up /sys */
static char *x3d_item(const char *root)
{
    const srs_item *it = srs_section_find("x3d");
    cap_buf b = { 0 };
    srs_out o;
    memset(&o, 0, sizeof o);
    o.text = cap_text; o.tab = cap_tab; o.par = cap_par; o.tabs = cap_tabs; o.ctx = &b;
    cap_add(&o, "");
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    if (it) srs_section_render(it, &o);
    else { nfail++; puts("FAIL x3d_item: no [x3d] item"); }
    return b.s;
}

/* 4.3 final review F7: a CPU without any L3 cache (Core 2, many Atoms, most Arm boards) has no V-Cache - that is not
   "could not be read", which stays for a /sys that is not there */
static void t_x3d_no_l3(void)
{
    x3d_info x;
    char *t;
    CHECK_INT(read_fix("no-l3", &x), -1);            /* no CCD found: the return is unchanged */
    CHECK_INT(x.nccd, 0);
    CHECK_INT(x.sys_ok, 1);
    CHECK_INT(x.any_vcache, 0);
    t = render(&x);
    CHECK_STR(t, "This CPU has no 3D V-Cache.\n");
    free(t);
    t = x3d_item(fix("no-l3"));
    CHECK_HAS(t, "This CPU has no 3D V-Cache.");
    CHECK_LACKS(t, "could not be read");
    free(t);
    CHECK_INT(read_fix("no-such-root", &x), -1);     /* no /sys at all: still "could not be read" */
    CHECK_INT(x.sys_ok, 0);
    t = x3d_item(fix("no-such-root"));
    CHECK_HAS(t, "The CPU's cache layout could not be read from /sys.");
    CHECK_LACKS(t, "no 3D V-Cache");
    free(t);
    CHECK_INT(read_fix("intel", &x), 0);
    CHECK_INT(x.sys_ok, 1);
    t = x3d_item(fix("intel"));
    CHECK_HAS(t, "This CPU has no 3D V-Cache.");
    free(t);
    t = x3d_item(fix("2ccd-9950x3d"));
    CHECK_HAS(t, "CCD 0: 96 MB, V-Cache; CCD 1: 32 MB");
    free(t);
    setenv("SRS_TEST_SYSFS_ROOT", fix("no-such-root"), 1);
}

static void t_run_parse(void)
{
    x3d_info one, two;
    int c;
    CHECK_INT(read_run("1ccd-7800x3d", &one), 0);
    CHECK_INT(read_run("2ccd-9950x3d", &two), 0);
    c = 7; CHECK_INT(x3d_run_parse("all", &two, &c), 0); CHECK_INT(c, X3D_RUN_ALL);
    c = 7; CHECK_INT(x3d_run_parse("all", &one, &c), 0); CHECK_INT(c, X3D_RUN_ALL);   /* "all" is good everywhere */
    c = 7; CHECK_INT(x3d_run_parse("ccd0", &two, &c), 0); CHECK_INT(c, 0);
    c = 7; CHECK_INT(x3d_run_parse("ccd1", &two, &c), 0); CHECK_INT(c, 1);
    c = 7; CHECK_INT(x3d_run_parse("ccd1", &one, &c), -1); CHECK_INT(c, 7);   /* settings copied from a two-CCD PC */
    c = 7; CHECK_INT(x3d_run_parse("ccd0", &one, &c), -1); CHECK_INT(c, 7);   /* one CCD: only "all" (Run on is hidden) */
    c = 7; CHECK_INT(x3d_run_parse("ccd2", &two, &c), -1); CHECK_INT(c, 7);
    CHECK_INT(x3d_run_parse("ccd", &two, &c), -1);
    CHECK_INT(x3d_run_parse("ccd-1", &two, &c), -1);
    CHECK_INT(x3d_run_parse("ccd+1", &two, &c), -1);
    CHECK_INT(x3d_run_parse("ccd1x", &two, &c), -1);
    CHECK_INT(x3d_run_parse("ccd01", &two, &c), -1);
    CHECK_INT(x3d_run_parse("ccd00", &two, &c), -1);
    CHECK_INT(x3d_run_parse("ccd 1", &two, &c), -1);
    CHECK_INT(x3d_run_parse("ccd99999999999999999999", &two, &c), -1);
    CHECK_INT(x3d_run_parse("all ", &two, &c), -1);
    CHECK_INT(x3d_run_parse("", &two, &c), -1);
    CHECK_INT(x3d_run_parse("whole", &two, &c), -1);
    CHECK_INT(x3d_run_parse(NULL, &two, &c), -1);
    CHECK_INT(x3d_run_parse("ccd1", NULL, &c), -1);
    CHECK_INT(x3d_run_parse("all", &two, NULL), -1);
    CHECK_INT(c, 7);
}

static void t_run_cpus(void)
{
    x3d_info x;
    int cpus[64], i, n;
    /* 2ccd-9950: CCD 1 = 16 CPUs; CCD 0's list "0-7,16-23" names CPU 7, whose online file says 0: left out */
    CHECK_INT(read_run("2ccd-9950", &x), 0);
    CHECK_STR(x.ccd[0].cpus, "0-7,16-23");
    CHECK_INT(n = x3d_run_cpus(&x, 1, cpus, 64), 16);
    for (i = 0; i < 8 && i < n; i++) CHECK_INT(cpus[i], 8 + i);
    for (i = 8; i < 16 && i < n; i++) CHECK_INT(cpus[i], 16 + i);
    CHECK_INT(n = x3d_run_cpus(&x, 0, cpus, 64), 15);
    for (i = 0; i < n; i++) CHECK(cpus[i] != 7);
    CHECK_INT(cpus[6], 6);
    CHECK_INT(cpus[7], 16);
    CHECK_INT(n = x3d_run_cpus(&x, X3D_RUN_ALL, cpus, 64), 31);   /* every online CPU, ascending, no CPU twice */
    for (i = 1; i < n; i++) CHECK(cpus[i] > cpus[i - 1]);
    CHECK_INT(cpus[0], 0);
    CHECK_INT(cpus[30], 31);
    CHECK_INT(x3d_run_cpus(&x, 1, cpus, 5), 5);               /* max honoured */
    CHECK_INT(cpus[4], 12);
    CHECK_INT(x3d_run_cpus(&x, 2, cpus, 64), 0);              /* not a CCD of this CPU */
    CHECK_INT(x3d_run_cpus(&x, -5, cpus, 64), 0);
    CHECK_INT(x3d_run_cpus(&x, 1, cpus, 0), 0);
    CHECK_INT(x3d_run_cpus(NULL, 1, cpus, 64), 0);
    /* 2ccd-9950x3d: CPU 31 is offline and already missing from CCD 1's list */
    CHECK_INT(read_run("2ccd-9950x3d", &x), 0);
    CHECK_INT(x3d_run_cpus(&x, 1, cpus, 64), 15);
    CHECK_INT(x3d_run_cpus(&x, 0, cpus, 64), 16);
    /* bounded parsing of made-up lists (the info is filled by hand; cpuN/online of 2ccd-9950x3d still applies) */
    memset(&x, 0, sizeof x);
    x.nccd = 2;
    snprintf(x.ccd[0].cpus, sizeof x.ccd[0].cpus, "3,1,1-2");          /* unsorted, a CPU twice */
    snprintf(x.ccd[1].cpus, sizeof x.ccd[1].cpus, "5-2");              /* backwards: nothing */
    CHECK_INT(n = x3d_run_cpus(&x, 0, cpus, 64), 3);
    CHECK_INT(cpus[0], 1); CHECK_INT(cpus[1], 2); CHECK_INT(cpus[2], 3);
    CHECK_INT(x3d_run_cpus(&x, 1, cpus, 64), 0);
    snprintf(x.ccd[1].cpus, sizeof x.ccd[1].cpus, "0-99999999");       /* far past any CPU number: nothing */
    CHECK_INT(x3d_run_cpus(&x, 1, cpus, 64), 0);
    snprintf(x.ccd[1].cpus, sizeof x.ccd[1].cpus, "2,x,4");            /* junk: stops there */
    CHECK_INT(n = x3d_run_cpus(&x, 1, cpus, 64), 1);
    CHECK_INT(cpus[0], 2);
    /* a list cut at 63 characters: the cut last entry is dropped, never read as a smaller CPU number */
    memcpy(x.ccd[1].cpus, "0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50", 63);
    x.ccd[1].cpus[63] = 0;                                                /* "...,42,44": the "44" may be cut from "445" */
    CHECK_INT(strlen(x.ccd[1].cpus), 63);
    CHECK_INT(n = x3d_run_cpus(&x, 1, cpus, 64), 22);
    CHECK_INT(cpus[n > 0 ? n - 1 : 0], 42);
}

/* ---- Task 30: the amd-pstate extras (F5) ---- */

static int pse_at(const char *name, pse_info *p)
{
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", fix(name), 1);
    memset(p, 0x5a, sizeof *p);          /* pse_read must set every field */
    return pse_read(p);
}

static char *pse_text(const pse_info *p)   /* malloc'd text of pse_render */
{
    cap_buf b = { 0 };
    srs_out o;
    memset(&o, 0, sizeof o);
    o.text = cap_text; o.tab = cap_tab; o.par = cap_par; o.tabs = cap_tabs; o.ctx = &b;
    cap_add(&o, "");
    pse_render(&o, p);
    return b.s;
}

static void t_pse_both(void)   /* dynamic EPP on (global file); 3000 MHz on every core: one line */
{
    pse_info *p = malloc(sizeof *p);
    char *t;
    int i;
    if (!p) { nfail++; return; }
    pse_at("pstate-extras", p);
    CHECK_INT(p->dyn_have, 1);
    CHECK_INT(p->dyn_on, 1);
    CHECK_INT(p->nfloor, 16);
    for (i = 0; i < 16 && i < p->nfloor; i++) { CHECK_INT(p->floor_cpu[i], i); CHECK_INT(p->floor_khz[i], 3000000); }
    t = pse_text(p);
    CHECK_STR(t, "Dynamic EPP (amd-pstate): on.\nFloor frequency (amd-pstate): 3000 MHz on every core.\n");
    free(t);
    free(p);
}

static void t_pse_floor_mixed(void)   /* per-core list; policy0/dynamic_epp "0"; no affected_cpus; the cpuN/cpufreq fallback */
{
    pse_info *p = malloc(sizeof *p);
    char *t;
    static const int want_cpu[] = { 0, 1, 2, 3, 4, 5, 6 };
    static const long want_khz[] = { 3000000, 3000000, 3500000, 3000000, 3500000, 3500000, 3500000 };
    int i;
    if (!p) { nfail++; return; }
    pse_at("pstate-floor-mixed", p);
    CHECK_INT(p->dyn_have, 1);
    CHECK_INT(p->dyn_on, 0);
    CHECK_INT(p->nfloor, 7);
    for (i = 0; i < 7 && i < p->nfloor; i++) { CHECK_INT(p->floor_cpu[i], want_cpu[i]); CHECK_INT(p->floor_khz[i], want_khz[i]); }
    t = pse_text(p);
    CHECK_STR(t, "Dynamic EPP (amd-pstate): off.\n"
                 "Floor frequency (amd-pstate), per core: 3000 MHz on CPUs 0-1,3; 3500 MHz on CPUs 2,4-6.\n");
    free(t);
    free(p);
}

static void t_pse_none(void)   /* amd-pstate without either extra: nothing written (no "not available" noise) */
{
    pse_info *p = malloc(sizeof *p);
    char *t;
    if (!p) { nfail++; return; }
    pse_at("pstate-none", p);
    CHECK_INT(p->dyn_have, 0);
    CHECK_INT(p->nfloor, 0);
    t = pse_text(p);
    CHECK_STR(t, "");
    free(t);
    pse_at("no-such-tree", p);          /* nothing readable at all */
    CHECK_INT(p->dyn_have, 0);
    CHECK_INT(p->nfloor, 0);
    t = pse_text(p);
    CHECK_STR(t, "");
    free(t);
    pse_render(NULL, p);                /* no crash */
    t = pse_text(NULL);
    CHECK_STR(t, "");
    free(t);
    free(p);
}

static void t_pse_other_forms(void)   /* EPP "dynamic" (the rework's form); "1"; one policy for two CPUs; an unknown value */
{
    pse_info *p = malloc(sizeof *p);
    char *t;
    if (!p) { nfail++; return; }
    pse_at("pstate-epp-dynamic", p);
    CHECK_INT(p->dyn_have, 1);
    CHECK_INT(p->dyn_on, 1);
    CHECK_INT(p->nfloor, 0);
    t = pse_text(p);
    CHECK_STR(t, "Dynamic EPP (amd-pstate): on.\n");
    free(t);
    pse_at("pstate-shared-policy", p);
    CHECK_INT(p->dyn_have, 1);
    CHECK_INT(p->dyn_on, 1);
    CHECK_INT(p->nfloor, 2);
    CHECK_INT(p->floor_cpu[0], 0);
    CHECK_INT(p->floor_cpu[1], 1);
    CHECK_INT(p->floor_khz[1], 2000000);
    t = pse_text(p);
    CHECK_STR(t, "Dynamic EPP (amd-pstate): on.\nFloor frequency (amd-pstate): 2000 MHz on every core.\n");
    free(t);
    pse_at("pstate-dyn-unknown", p);    /* a value SRS does not know: shown, never as "on" */
    CHECK_INT(p->dyn_have, 1);
    CHECK_INT(p->dyn_on, -1);
    CHECK_INT(p->nfloor, 0);
    t = pse_text(p);
    CHECK_STR(t, "Dynamic EPP (amd-pstate): not readable.\n");
    free(t);
    /* a mixed list of 1024 CPUs stays bounded (filled by hand: 0, 1, 0, 1 ... kHz values) */
    memset(p, 0, sizeof *p);
    for (int i = 0; i < PSE_MAX_CPU; i++) { p->floor_cpu[i] = i; p->floor_khz[i] = i % 2 ? 3500000 : 3000000; }
    p->nfloor = PSE_MAX_CPU;
    t = pse_text(p);
    CHECK_HAS(t, "Floor frequency (amd-pstate), per core: 3000 MHz on CPUs 0,2,4,");
    CHECK(strlen(t) < 2100);
    CHECK_HAS(t, "...");
    free(t);
    free(p);
}

/* ---- Task 26: where interrupts land (irq_map.h) on made-up /proc trees under tests/irq_fixtures/ ---- */

static char irqdir[PATH_MAX];
static const char *irqfix(const char *name)
{
    static char p[PATH_MAX + 64];
    snprintf(p, sizeof p, "%s/%s", irqdir, name);
    return p;
}

static char *slurp(const char *name)   /* malloc'd text of a fixture file */
{
    FILE *f = fopen(irqfix(name), "r");
    char *s;
    long l;
    if (!f) { printf("x3d-unit: fixture %s missing\n", name); exit(1); }
    fseek(f, 0, SEEK_END);
    l = ftell(f);
    rewind(f);
    s = calloc(1, (size_t)l + 1);
    if (!s || fread(s, 1, (size_t)l, f) != (size_t)l) { puts("x3d-unit: cannot read a fixture"); exit(1); }
    fclose(f);
    return s;
}

static void irq_root(const char *name, const char *systemctl_state)   /* NULL state = no stand-in */
{
    static char sc[PATH_MAX + 64];
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_PROC_ROOT", irqfix(name), 1);
    if (systemctl_state) {
        snprintf(sc, sizeof sc, "%s/fake-systemctl", irqdir);
        setenv("SRS_TEST_SYSTEMCTL", sc, 1);
        setenv("SRS_FAKE_IRQBALANCE", systemctl_state, 1);
    } else unsetenv("SRS_TEST_SYSTEMCTL");
}

static irq_map *irq_new(void)
{
    irq_map *m = malloc(sizeof *m);   /* about 256 KB: never on the stack */
    if (!m) { puts("x3d-unit: out of memory"); exit(1); }
    memset(m, 0x5a, sizeof *m);       /* irq_read / irq_parse must set every field they report */
    return m;
}

static const irq_row *row_of(const irq_map *m, const char *dev)
{
    int i;
    for (i = 0; i < m->n; i++) if (!strcmp(m->r[i].dev, dev)) return &m->r[i];
    return NULL;
}

static int rows_named(const irq_map *m, const char *dev)
{
    int i, k = 0;
    for (i = 0; i < m->n; i++) if (!strcmp(m->r[i].dev, dev)) k++;
    return k;
}

static char *render_irq(const irq_map *m, int all)
{
    cap_buf b = { 0 };
    srs_out o;
    memset(&o, 0, sizeof o);
    o.text = cap_text; o.tab = cap_tab; o.par = cap_par; o.tabs = cap_tabs; o.ctx = &b;
    cap_add(&o, "");
    irq_render(&o, m, all);
    return b.s;
}

static int count_lines(const char *t)
{
    int k = 0;
    for (; *t; t++) if (*t == '\n') k++;
    return k;
}

static void t_irq_parse_16cpu(void)
{
    irq_map *m = irq_new(), *p = irq_new();
    const irq_row *r;
    char *text = slurp("16cpu/proc/interrupts");
    irq_root("16cpu", "inactive");
    CHECK_INT(irq_read(m), 32);                       /* numbered lines only: NMI LOC CAL TLB ERR MIS never */
    CHECK_INT(m->n, 32);
    CHECK_INT(m->ncpu, 16);
    CHECK(row_of(m, "Local timer interrupts") == NULL);
    CHECK(row_of(m, "Non-maskable interrupts") == NULL);
    CHECK((r = row_of(m, "amdgpu")) != NULL);
    if (r) {
        CHECK_INT(r->irq, 28);
        CHECK_STR(r->kind, "GPU");
        CHECK_STR(r->chip, "PCI-MSI-0000:03:00.0");   /* the "IR-" (interrupt remapping) prefix is left out */
        CHECK_STR(r->allowed, "0-15");
        CHECK_STR(r->effective, "5");
        CHECK_INT((long long)r->total, 1000000);
        CHECK_INT(r->top_cpu, 5);
        CHECK(r->top_share > 0.989 && r->top_share < 0.991);
    }
    CHECK((r = row_of(m, "nvme0q4")) != NULL);
    if (r) {
        CHECK_INT(r->irq, 34);
        CHECK_STR(r->kind, "NVMe");
        CHECK_STR(r->chip, "PCI-MSIX-0000:01:00.0");   /* 21 characters: fits chip[24] */
        CHECK_STR(r->allowed, "3");
        CHECK_STR(r->effective, "3");
        CHECK_INT((long long)r->total, 400000);
        CHECK_INT(r->top_cpu, 3);
        CHECK(r->top_share == 1.0);
    }
    CHECK((r = row_of(m, "PCIe PME")) != NULL);       /* a name with a space */
    if (r) { CHECK_STR(r->kind, "other"); CHECK_STR(r->chip, "PCI-MSI-0000:00:01.1"); }
    CHECK((r = row_of(m, "timer")) != NULL);
    if (r) { CHECK_INT(r->irq, 0); CHECK_STR(r->chip, "IO-APIC"); CHECK_STR(r->kind, "other"); }
    CHECK((r = row_of(m, "rtc0")) != NULL);           /* no interrupts at all: no busiest core */
    if (r) { CHECK_INT((long long)r->total, 0); CHECK_INT(r->top_cpu, -1); CHECK(r->top_share == 0.0); }
    CHECK((r = row_of(m, "snd_hda_intel:card0")) != NULL);
    if (r) CHECK_STR(r->kind, "audio");

    /* irq_parse is pure: the same rows, no affinity files read, irqbalance unknown */
    CHECK_INT(irq_parse(text, p), 32);
    CHECK_INT(p->ncpu, 16);
    CHECK((r = row_of(p, "amdgpu")) != NULL);
    if (r) { CHECK_STR(r->allowed, ""); CHECK_STR(r->effective, ""); CHECK_INT((long long)r->total, 1000000); }
    CHECK_INT(p->irqbalance_running, 0);
    CHECK_STR(p->irqbalance_unit, "");
    CHECK_INT(irq_parse(NULL, p), 0);
    CHECK_INT(p->n, 0);
    CHECK_INT(irq_parse("", p), 0);
    CHECK_INT(irq_parse("no header here\n 5: 1 2\n", p), 0);
    free(text); free(m); free(p);
}

static void t_irq_parse_offline_cpus(void)   /* 4 of 8 CPUs online: the columns follow the header line */
{
    irq_map *m = irq_new();
    irq_snap *s = calloc(1, sizeof *s);
    const irq_row *r;
    char *text = slurp("4cpu-offline/proc/interrupts");
    if (!s) { puts("x3d-unit: out of memory"); exit(1); }
    irq_root("4cpu-offline", "inactive");
    CHECK_INT(irq_read(m), 5);
    CHECK_INT(m->ncpu, 4);
    CHECK((r = row_of(m, "nvme0q1")) != NULL);
    if (r) { CHECK_INT(r->top_cpu, 4); CHECK_STR(r->effective, "4"); CHECK_INT((long long)r->total, 7000); }   /* column 2 = CPU 4 */
    CHECK((r = row_of(m, "nvme0q2")) != NULL);
    if (r) CHECK_INT(r->top_cpu, 5);
    CHECK((r = row_of(m, "amdgpu")) != NULL);
    if (r) { CHECK_INT(r->top_cpu, 1); CHECK_STR(r->allowed, "0-1,4-5"); }

    CHECK_INT(irq_snap_parse(text, 4, 500, s), 4);   /* 5 numbered lines minus the timer line */
    CHECK_INT(s->ok, 1);
    CHECK_INT(s->cpu, 4);
    CHECK_INT(s->t_ms, 500);
    {
        int i, found = 0;
        for (i = 0; i < s->n; i++)
            if (s->irq[i] == 31) { found = 1; CHECK_INT((long long)s->on_cpu[i], 7000); CHECK_STR(s->dev[i], "nvme0q1"); }
            else if (s->irq[i] == 32) { CHECK_INT((long long)s->on_cpu[i], 0); CHECK_INT((long long)s->total[i], 3000); }
        CHECK(found);
    }
    CHECK_INT(irq_snap_parse(text, 2, 500, s), 0);   /* CPU 2 is offline: no column, no snapshot */
    CHECK_INT(s->ok, 0);
    CHECK_INT(irq_snap_parse(text, 6, 500, s), 0);
    CHECK_INT(s->ok, 0);
    CHECK_INT(irq_snap_parse(text, -1, 500, s), 0);
    CHECK_INT(s->ok, 0);
    free(text); free(m); free(s);
}

static void t_irq_group_nvme_queues(void)
{
    irq_map *m = irq_new();
    const irq_row *r;
    int i;
    irq_root("16cpu", "inactive");
    CHECK_INT(irq_read(m), 32);
    CHECK_INT(irq_group(m), 12);
    CHECK_INT(m->n, 12);
    CHECK_INT(rows_named(m, "nvme0"), 1);
    for (i = 0; i < m->n; i++) CHECK(strncmp(m->r[i].dev, "nvme0q", 6));   /* every queue folded */
    CHECK((r = row_of(m, "nvme0")) != NULL);
    if (r) {
        CHECK_INT(r->irq, 30);
        CHECK_STR(r->kind, "NVMe");
        CHECK_STR(r->chip, "PCI-MSIX-0000:01:00.0");
        CHECK_STR(r->allowed, "0-15");                 /* nvme0q0 0-15 + one core per queue: joined */
        CHECK_STR(r->effective, "0-15");
        CHECK_INT((long long)r->total, 430060);
        CHECK_INT(r->top_cpu, 3);
        CHECK(r->top_share > 0.9300 && r->top_share < 0.9302);   /* 400,000 / 430,060 */
    }
    CHECK_INT(rows_named(m, "enp5s0"), 1);             /* 4 TxRx queues and the card's own vector */
    CHECK((r = row_of(m, "enp5s0")) != NULL);
    if (r) {
        CHECK_INT(r->irq, 47);
        CHECK_STR(r->kind, "network");
        CHECK_STR(r->effective, "8-11");
        CHECK_INT((long long)r->total, 65012);
        CHECK_INT(r->top_cpu, 8);
    }
    CHECK_INT(rows_named(m, "xhci_hcd"), 2);           /* two USB controllers: never folded together */
    CHECK_INT(irq_group(m), 12);                       /* a second pass changes nothing */
    CHECK_INT(irq_group(NULL), 0);
    free(m);
}

static void t_irq_kinds(void)
{
    static const char text[] =
        "           CPU0       CPU1\n"
        "  10:          1          0  IR-PCI-MSI-0000:03:00.0    0-edge      amdgpu\n"
        "  11:          1          0  PCI-MSI 1-edge      nouveau\n"
        "  12:          1          0  PCI-MSI 2-edge      nvidia\n"
        "  13:          1          0  PCI-MSIX-0000:02:00.0    0-edge      nvme1q1\n"
        "  14:          1          0  IR-PCI-MSI-0000:0e:00.3    0-edge      xhci_hcd\n"
        "  15:          1          0  PCI-MSIX-0000:04:00.0    0-edge      enp4s0-TxRx-0\n"
        "  16:          1          0  PCI-MSI 3-edge      eth0\n"
        "  17:          1          0  PCI-MSI 4-edge      wlp6s0\n"
        "  18:          1          0  PCI-MSIX-0000:06:00.0    1-edge      iwlwifi:queue_1\n"
        "  19:          1          0  PCI-MSI 5-edge      mt7921e\n"
        "  20:          1          0  PCI-MSI 6-edge      r8169-0-500\n"
        "  21:          1          0  PCI-MSIX-0000:07:00.0    0-edge      igc\n"
        "  22:          1          0  PCI-MSI 7-edge      snd_hda_intel:card1\n"
        "  23:          1          0  IR-IO-APIC    1-edge      i8042\n"
        "  24:          1          0  IR-IO-APIC   16-fasteoi   i801_smbus, snd_hda_intel:card0\n"
        "  25:          1          0  IR-IO-APIC   17-fasteoi   xhci_hcd, i801_smbus\n"
        "  26:          0          0  IR-PCI-MSI-0000:00:01.1    0-edge\n"
        "  27:          3          5  GICv3  27 Level     arch_timer\n"            /* arm64: hwirq and type apart */
        " IPI0:        9          9  Rescheduling interrupts\n";
    static const struct { const char *dev, *kind; } want[] = {
        { "amdgpu", "GPU" }, { "nouveau", "GPU" }, { "nvidia", "GPU" }, { "nvme1q1", "NVMe" }, { "xhci_hcd", "USB" },
        { "enp4s0-TxRx-0", "network" }, { "eth0", "network" }, { "wlp6s0", "network" }, { "iwlwifi:queue_1", "network" },
        { "mt7921e", "network" }, { "r8169-0-500", "network" }, { "igc", "network" }, { "snd_hda_intel:card1", "audio" },
        { "i8042", "other" }, { "i801_smbus, snd_hda_intel:card0", "audio" }, { "xhci_hcd, i801_smbus", "USB" },
    };
    irq_map *m = irq_new();
    const irq_row *r;
    size_t i;
    CHECK_INT(irq_parse(text, m), 18);
    for (i = 0; i < sizeof want / sizeof *want; i++) {
        r = row_of(m, want[i].dev);
        if (!r) { nfail++; printf("FAIL %s: no row \"%s\"\n", __func__, want[i].dev); continue; }
        CHECK_STR(r->kind, want[i].kind);
    }
    CHECK((r = row_of(m, "")) != NULL);                /* a vector without a driver */
    if (r) { CHECK_INT(r->irq, 26); CHECK_STR(r->kind, "other"); }
    CHECK((r = row_of(m, "arch_timer")) != NULL);
    if (r) { CHECK_STR(r->chip, "GICv3"); CHECK_INT((long long)r->total, 8); CHECK_INT(r->top_cpu, 1); }
    CHECK((r = row_of(m, "amdgpu")) != NULL);
    if (r) CHECK_STR(r->chip, "PCI-MSI-0000:03:00.0");
    free(m);
}

static void t_irq_top10_then_all(void)
{
    irq_map *m = irq_new();
    char *t, *a, *g, *x;
    irq_root("16cpu", "active");
    irq_read(m);
    irq_group(m);
    t = render_irq(m, 0);
    CHECK_HAS(t, "IRQ\tDevice\tType\tAllowed cores\tCurrent cores\tCount\tBusiest core\n");
    CHECK_HAS(t, "28\tamdgpu\tGPU\t0-15\t5\t1,000,000\tcore 5 (99%)\n");
    CHECK_HAS(t, "30\tnvme0\tNVMe\t0-15\t0-15\t430,060\tcore 3 (93%)\n");
    CHECK_HAS(t, "47\tenp5s0\tnetwork\t0-15\t8-11\t65,012\tcore 8 (46%)\n");
    CHECK_HAS(t, "0\ttimer\tother\t0-15\t0\t44\tcore 0 (100%)\n");   /* 10th busiest */
    CHECK_LACKS(t, "PCIe PME");                        /* 11th and 12th: only with all */
    CHECK_LACKS(t, "rtc0");
    CHECK_HAS(t, "Showing the 10 busiest of 12 device interrupts.");
    g = strstr(t, "amdgpu"); x = strstr(t, "nvme0");   /* busiest first */
    CHECK(g && x && g < x);
    CHECK_INT(count_lines(t), 1 + 1 + 10 + 1 + 1);     /* irqbalance, header, 10 rows, "Showing ...", read only */
    a = render_irq(m, 1);
    CHECK_HAS(a, "24\tPCIe PME\tother\t0-15\t0\t2\tcore 0 (100%)\n");
    CHECK_HAS(a, "8\trtc0\tother\t0-15\t0\t0\t-\n");
    CHECK_LACKS(a, "Showing the");
    CHECK_INT(count_lines(a), 1 + 1 + 12 + 1);
    CHECK_HAS(a, "Read only: SRS never moves an interrupt or changes irqbalance.");
    free(t); free(a);
    t = render_irq(NULL, 0);
    CHECK_HAS(t, "No device interrupts could be read from /proc/interrupts.");
    free(t);
    free(m);
}

static void t_irq_no_effective_file(void)   /* an old kernel without effective_affinity_list */
{
    irq_map *m = irq_new();
    const irq_row *r;
    char *t;
    irq_root("no-effective", "inactive");
    CHECK_INT(irq_read(m), 4);
    CHECK((r = row_of(m, "ehci_hcd:usb1")) != NULL);
    if (r) {
        CHECK_STR(r->allowed, "0-7");
        CHECK_STR(r->effective, "not shown by this kernel");
        CHECK_STR(r->chip, "IO-APIC");
        CHECK_STR(r->kind, "other");
    }
    CHECK((r = row_of(m, "nvme0q0")) != NULL);
    if (r) { CHECK_STR(r->chip, "PCI-MSI"); CHECK_STR(r->effective, "not shown by this kernel"); }
    CHECK((r = row_of(m, "nvme0q1")) != NULL);         /* no /proc/irq/41 at all: nothing to show, nothing claimed */
    if (r) { CHECK_STR(r->allowed, ""); CHECK_STR(r->effective, ""); }
    CHECK_INT(irq_group(m), 3);
    CHECK((r = row_of(m, "nvme0")) != NULL);
    if (r) { CHECK_STR(r->allowed, "0-7"); CHECK_STR(r->effective, "not shown by this kernel"); CHECK_INT((long long)r->total, 905); }
    t = render_irq(m, 1);
    CHECK_HAS(t, "16\tehci_hcd:usb1\tother\t0-7\tnot shown by this kernel\t300\tcore 1 (100%)\n");
    free(t);
    free(m);
}

static void t_irqbalance_running(void)
{
    irq_map *m = irq_new();
    char *t;
    irq_root("16cpu", "active");
    irq_read(m);
    CHECK_INT(m->irqbalance_running, 1);
    CHECK_STR(m->irqbalance_unit, "active");
    t = render_irq(m, 0);
    CHECK_HAS(t, "irqbalance is running (process found; service active).\n");
    free(t);

    irq_root("16cpu", "inactive");                     /* started by hand, not by systemd */
    irq_read(m);
    CHECK_INT(m->irqbalance_running, 1);
    CHECK_STR(m->irqbalance_unit, "inactive");
    t = render_irq(m, 0);
    CHECK_HAS(t, "irqbalance is running (process found; service inactive).\n");
    free(t);

    irq_root("4cpu-offline", "active");                /* the process hidden (hidepid): the service still says so */
    irq_read(m);
    CHECK_INT(m->irqbalance_running, 0);
    t = render_irq(m, 0);
    CHECK_HAS(t, "irqbalance is running (service active).\n");
    free(t);
    free(m);
}

static void t_irqbalance_absent(void)
{
    irq_map *m = irq_new();
    char *t;
    struct timespec t0, t1;
    long long ms;
    irq_root("4cpu-offline", "inactive");              /* "irqbalancer" is not irqbalance */
    irq_read(m);
    CHECK_INT(m->irqbalance_running, 0);
    CHECK_STR(m->irqbalance_unit, "inactive");
    t = render_irq(m, 0);
    CHECK_HAS(t, "irqbalance is not running (service inactive).\n");
    free(t);

    irq_root("4cpu-offline", "failed");
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "failed");
    t = render_irq(m, 0);
    CHECK_HAS(t, "irqbalance is not running (service failed).\n");
    free(t);

    irq_root("4cpu-offline", NULL);                    /* a test root and no stand-in: this PC's systemctl never runs */
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "");
    t = render_irq(m, 0);
    CHECK_HAS(t, "irqbalance is not running.\n");
    free(t);

    irq_root("4cpu-offline", "active");
    setenv("SRS_TEST_SYSTEMCTL", "tests/irq_fixtures/fake-systemctl", 1);   /* relative: ignored */
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "");

    irq_root("4cpu-offline", "hang");                  /* the 2-second limit, then killed */
    clock_gettime(CLOCK_MONOTONIC, &t0);
    irq_read(m);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    ms = (t1.tv_sec - t0.tv_sec) * 1000LL + (t1.tv_nsec - t0.tv_nsec) / 1000000;
    CHECK_STR(m->irqbalance_unit, "");
    CHECK(ms >= 1500 && ms < 4000);
    if (!(ms >= 1500 && ms < 4000)) printf("  (took %lld ms)\n", ms);

    irq_root("no-such-root", "active");                /* nothing readable: no rows, the service still asked */
    CHECK_INT(irq_read(m), 0);
    CHECK_INT(m->n, 0);
    CHECK_INT(m->irqbalance_running, 0);
    CHECK_STR(m->irqbalance_unit, "active");
    free(m);
}

/* under SRS_TESTING=1 the real systemctl never runs: only an absolute SRS_TEST_SYSTEMCTL under 200 characters, and only
   with a usable proc root (none, relative or too long all count as none: then nothing is read or run at all, 4.3 Task 23).
   A stand-in that leaves a mark proves an ignored path is never executed */
static void t_irq_never_real_systemctl(void)
{
    irq_map *m = irq_new();
    char tmpl[] = "/tmp/srs-x3d-unit-XXXXXX", marker[64], longp[PATH_MAX + 300];
    const char *tmp = mkdtemp(tmpl);
    size_t l;
    if (!tmp) { puts("x3d-unit: mkdtemp failed"); exit(1); }
    snprintf(marker, sizeof marker, "%s/ran", tmp);
    setenv("SRS_IRQ_MARKER", marker, 1);
    setenv("SRS_TESTING", "1", 1);

    unsetenv("SRS_TEST_PROC_ROOT");                    /* no proc root, no stand-in */
    unsetenv("SRS_TEST_SYSTEMCTL");
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "");

    setenv("SRS_TEST_PROC_ROOT", "tests/irq_fixtures/16cpu", 1);   /* relative root, relative stand-in */
    setenv("SRS_TEST_SYSTEMCTL", "tests/irq_fixtures/marker-systemctl", 1);
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "");
    CHECK(access(marker, F_OK) != 0);
    setenv("SRS_TEST_PROC_ROOT", irqfix("16cpu"), 1);                /* a usable root, still a relative stand-in */
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "");
    CHECK(access(marker, F_OK) != 0);

    snprintf(longp, sizeof longp, "%s", irqdir);       /* absolute but 200 characters or more: ignored */
    while ((l = strlen(longp)) < 210) snprintf(longp + l, sizeof longp - l, "/.");
    snprintf(longp + strlen(longp), sizeof longp - strlen(longp), "/marker-systemctl");
    CHECK(access(longp, X_OK) == 0);                   /* the path itself works */
    setenv("SRS_TEST_SYSTEMCTL", longp, 1);
    unsetenv("SRS_TEST_PROC_ROOT");
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "");
    CHECK(access(marker, F_OK) != 0);
    setenv("SRS_TEST_PROC_ROOT", irqfix("16cpu"), 1);                /* a usable root, still the too-long stand-in */
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "");
    CHECK(access(marker, F_OK) != 0);

    snprintf(longp, sizeof longp, "%s/marker-systemctl", irqdir);   /* the control: a valid stand-in runs */
    setenv("SRS_TEST_SYSTEMCTL", longp, 1);
    setenv("SRS_TEST_PROC_ROOT", irqfix("4cpu-offline"), 1);
    irq_read(m);
    CHECK_STR(m->irqbalance_unit, "active");
    CHECK(access(marker, F_OK) == 0);

    unlink(marker);
    rmdir(tmp);
    unsetenv("SRS_IRQ_MARKER");
    unsetenv("SRS_TEST_SYSTEMCTL");
    setenv("SRS_TEST_PROC_ROOT", irqfix("no-such-root"), 1);
    free(m);
}

/* the note for <cpu> between note/before (t = 0) and note/<after> (t = 10 s); 1 = a note */
static int note_for(const char *after, int cpu, char *out, size_t n)
{
    irq_snap *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b);
    char *ta = slurp("note/before"), *tb = slurp(after);
    int r;
    if (!a || !b) { puts("x3d-unit: out of memory"); exit(1); }
    irq_snap_parse(ta, cpu, 0, a);
    irq_snap_parse(tb, cpu, 10000, b);
    strcpy(out, "junk");
    r = irq_core_note(a, b, cpu, out, n);
    free(a); free(b); free(ta); free(tb);
    return r;
}

/* 4.3 Task 23: irq_core_note_at names the caller's core - "core 1 (CPU 3) ..." when they differ; core == CPU or core < 0
   gives irq_core_note's text byte for byte; no note: "" and 0 */
static void t_core_note_at(void)
{
    irq_snap *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b);
    char *ta = slurp("note/before"), *tb = slurp("note/after-41000"), plain[240], at[240];
    if (!a || !b) { puts("x3d-unit: out of memory"); exit(1); }
    irq_snap_parse(ta, 3, 0, a);
    irq_snap_parse(tb, 3, 10000, b);
    CHECK_INT(irq_core_note(a, b, 3, plain, sizeof plain), 1);
    strcpy(at, "junk");
    CHECK_INT(irq_core_note_at(a, b, 3, 3, at, sizeof at), 1);
    CHECK_STR(at, plain);
    strcpy(at, "junk");
    CHECK_INT(irq_core_note_at(a, b, 3, -1, at, sizeof at), 1);
    CHECK_STR(at, plain);
    CHECK_INT(irq_core_note_at(a, b, 3, 1, at, sizeof at), 1);
    CHECK_STR(at, "core 1 (CPU 3) also handled most of the NVMe interrupts during this test (41,000) - results on this core "
                  "can be a little lower");
    CHECK_INT(irq_core_note_at(a, b, 3, 1, at, 20), 1);   /* cut safely */
    CHECK_STR(at, "core 1 (CPU 3) also");
    irq_snap_parse(ta, 4, 0, a);                           /* another CPU: no note, "" */
    irq_snap_parse(tb, 4, 10000, b);
    strcpy(at, "junk");
    CHECK_INT(irq_core_note_at(a, b, 4, 1, at, sizeof at), 0);
    CHECK_STR(at, "");
    free(a); free(b); free(ta); free(tb);
}

static void t_core_note_rate_and_share(void)
{
    char note[200];
    irq_snap *a, *b;
    char *ta, *tb;
    CHECK_INT(note_for("note/after-41000", 3, note, sizeof note), 1);
    CHECK_STR(note, "core 3 also handled most of the NVMe interrupts during this test (41,000) - results on this core can "
                    "be a little lower");
    CHECK_INT(note_for("note/after-5000", 3, note, sizeof note), 0);       /* 500 per second: too few */
    CHECK_STR(note, "");
    CHECK_INT(note_for("note/after-spread8", 3, note, sizeof note), 0);    /* 41,000 over 8 cores */
    CHECK_STR(note, "");
    CHECK_INT(note_for("note/after-share45", 3, note, sizeof note), 0);    /* 4,100 per second, but 45 % of the drive's */
    CHECK_STR(note, "");
    /* exactly 1,000 per second and exactly half of the drive's: no note. Expectation reversed by the final review's F9
       (was: a note) - "most" is more than half; t_core_note_names_the_device has exactly 1,000 per second with one more
       than half, which is a note */
    CHECK_INT(note_for("note/after-half", 3, note, sizeof note), 0);
    CHECK_STR(note, "");
    CHECK_INT(note_for("note/after-below-half", 3, note, sizeof note), 0); /* 10,000 of 20,001 */
    CHECK_INT(note_for("note/after-rate9999", 3, note, sizeof note), 0);   /* 999.9 per second */
    CHECK_INT(note_for("note/after-41000", 4, note, sizeof note), 0);      /* another core: 100 */
    CHECK_INT(note_for("note/after-gpu", 5, note, sizeof note), 1);
    CHECK_STR(note, "core 5 also handled most of the GPU interrupts during this test (30,000) - results on this core can "
                    "be a little lower");
    CHECK_INT(note_for("note/after-gpu", 3, note, sizeof note), 0);
    CHECK_INT(note_for("note/after-41000", 3, note, 12), 1);               /* cut to the buffer */
    CHECK_STR(note, "core 3 also");

    /* not comparable: other core, no time between, a snapshot that failed */
    a = calloc(1, sizeof *a); b = calloc(1, sizeof *b);
    ta = slurp("note/before"); tb = slurp("note/after-41000");
    if (!a || !b) { puts("x3d-unit: out of memory"); exit(1); }
    irq_snap_parse(ta, 3, 0, a);
    irq_snap_parse(tb, 3, 10000, b);
    CHECK_INT(irq_core_note(a, b, 4, note, sizeof note), 0);
    CHECK_INT(irq_core_note(b, a, 3, note, sizeof note), 0);               /* backwards in time */
    irq_snap_parse(tb, 3, 0, b);
    CHECK_INT(irq_core_note(a, b, 3, note, sizeof note), 0);               /* no time between */
    irq_snap_parse(tb, 3, 10000, b);
    irq_snap_parse(ta, 99, 0, a);                                         /* CPU 99 has no column */
    CHECK_INT(irq_core_note(a, b, 3, note, sizeof note), 0);
    CHECK_INT(irq_core_note(NULL, b, 3, note, sizeof note), 0);
    CHECK_STR(note, "");
    irq_snap_parse(ta, 3, 0, a);
    CHECK_INT(irq_core_note(a, b, 3, NULL, 0), 0);                         /* nowhere to write */

    /* irq_snap_take reads <root>/proc/interrupts and stamps the time */
    irq_root("16cpu", NULL);
    CHECK_INT(irq_snap_take(3, a), 31);               /* 32 numbered lines minus the timer line */
    CHECK_INT(a->ok, 1);
    CHECK_INT(a->cpu, 3);
    CHECK(a->t_ms > 0);
    irq_root("no-such-root", NULL);
    CHECK_INT(irq_snap_take(3, a), 0);
    CHECK_INT(a->ok, 0);
    free(a); free(b); free(ta); free(tb);
}

static void t_core_note_ignores_LOC(void)   /* the timer and per-CPU lines never count */
{
    char note[200];
    irq_snap *s = calloc(1, sizeof *s);
    char *t = slurp("note/after-loc");
    int i;
    if (!s) { puts("x3d-unit: out of memory"); exit(1); }
    CHECK_INT(note_for("note/after-loc", 3, note, sizeof note), 0);
    CHECK_STR(note, "");
    irq_snap_parse(t, 3, 0, s);
    for (i = 0; i < s->n; i++) {
        CHECK(strcmp(s->dev[i], "timer"));
        CHECK(!strstr(s->dev[i], "Local timer"));
    }
    free(s); free(t);
}

/* ---- 4.3 final review: F2 (the list was cut), F4 (kinds), F9 (the note names the device), F10 (chip names) ---- */

/* a /proc/interrupts text of 4 CPUs with n numbered lines (IRQ 100 ...), each with count 1 on CPU 0; the LAST line is the
   busiest by far (900,000): the kernel lists by number, so a cut list loses it. malloc'd */
static char *irq_text_n(int n)
{
    size_t cap = (size_t)n * 96 + 256, l;
    char *t = malloc(cap);
    if (!t) { puts("x3d-unit: out of memory"); exit(1); }
    l = (size_t)snprintf(t, cap, "           CPU0       CPU1       CPU2       CPU3\n");
    for (int i = 0; i < n; i++)
        l += (size_t)snprintf(t + l, cap - l, "%4d: %10d          0          0          0  PCI-MSI %d-edge      madeup%d\n",
                              100 + i, i == n - 1 ? 900000 : 1, i, i);
    snprintf(t + l, cap - l, " LOC:          5          5          5          5   Local timer interrupts\n");
    return t;
}

#define IRQ_CUT_LINE "This PC has more device interrupts than SRS lists (the first 1024 by number); the busiest may not be shown."
static void t_irq_more_than_max(void)
{
    irq_map *m = irq_new();
    char *text, *t;
    /* exactly IRQ_MAX numbered lines: all read, nothing cut, the last (busiest) one is shown first */
    text = irq_text_n(IRQ_MAX);
    CHECK_INT(irq_parse(text, m), IRQ_MAX);
    CHECK_INT(m->cut, 0);
    irq_group(m);
    t = render_irq(m, 0);
    CHECK_HAS(t, "Showing the 10 busiest of 1024 device interrupts.");
    CHECK_HAS(t, "1123\tmadeup1023\tother\t-\t-\t900,000\t");
    CHECK_LACKS(t, "more device interrupts than SRS lists");
    free(t); free(text);
    /* one more: the 1025th (the busiest) is not in the list - SRS says the list was cut, and N is not "all of them" */
    text = irq_text_n(IRQ_MAX + 1);
    CHECK_INT(irq_parse(text, m), IRQ_MAX);
    CHECK_INT(m->cut, IRQ_MAX);
    CHECK(row_of(m, "madeup1024") == NULL);
    irq_group(m);
    CHECK_INT(m->cut, IRQ_MAX);                        /* grouping keeps the mark */
    t = render_irq(m, 0);
    CHECK_HAS(t, IRQ_CUT_LINE "\n");
    CHECK_HAS(t, "Showing the 10 busiest of the 1024 device interrupts SRS read.\n");
    CHECK_LACKS(t, "of 1024 device interrupts.");
    CHECK_LACKS(t, "900,000");
    CHECK_INT(count_lines(t), 1 + 1 + 10 + 1 + 1 + 1);  /* irqbalance, header, 10 rows, "Showing ...", the cut line, read only */
    free(t);
    t = render_irq(m, 1);                              /* Show all: no "Showing" line, the cut line stays */
    CHECK_HAS(t, IRQ_CUT_LINE "\n");
    CHECK_LACKS(t, "Showing the");
    free(t); free(text);
    text = irq_text_n(3);                              /* a later read of a short list clears the mark */
    CHECK_INT(irq_parse(text, m), 3);
    CHECK_INT(m->cut, 0);
    free(text);
    free(m);
}

/* a /proc/interrupts longer than SRS reads (16 MB; a test sets a small limit): the text ends after its last whole line, so
   no row is made from a line cut in the middle, and the list is marked as cut */
static void t_irq_file_cut_mid_line(void)
{
    static const char text[] =
        "           CPU0       CPU1\n"                                                   /* 33 bytes */
        "  40:        500        100  PCI-MSI 1-edge      madeupa\n"
        "  41:        300        200  PCI-MSI 2-edge      madeupb\n"
        "  42:   90000000         70  PCI-MSI 3-edge      madeupc\n"
        "  43:          9          9  PCI-MSI 4-edge      madeupd\n";
    char root[PATH_MAX], d[PATH_MAX + 16], lim[16];
    irq_map *m = irq_new();
    irq_snap *sn = calloc(1, sizeof *sn);
    const char *l42 = strstr(text, "  42:");
    char *t;
    if (!sn) { puts("x3d-unit: out of memory"); exit(1); }
    scratch_new(root, "irqcut");
    snprintf(d, sizeof d, "%s/proc", root);
    mkdirs(d);
    put_file(d, "interrupts", text);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_PROC_ROOT", root, 1);
    unsetenv("SRS_TEST_SYSTEMCTL");
    /* the limit falls inside line 42's count column ("  42:   900" read): without the fix a row "42" with total 900 and no
       name would enter the table */
    snprintf(lim, sizeof lim, "%d", (int)(l42 - text) + 11);
    setenv("SRS_TEST_IRQ_MAX_FILE", lim, 1);
    CHECK_INT(irq_read(m), 2);
    CHECK_INT(m->n, 2);
    CHECK_INT(m->cut, 2);
    CHECK(row_of(m, "") == NULL);                      /* no nameless row */
    CHECK(row_of(m, "madeupb") != NULL);
    irq_group(m);
    t = render_irq(m, 0);
    CHECK_HAS(t, "This PC has more device interrupts than SRS lists (the first 2 by number); the busiest may not be shown.\n");
    CHECK_LACKS(t, "\n42\t");
    free(t);
    CHECK_INT(irq_snap_take(1, sn), 2);                /* Core Cycler's sample: the same whole lines only */
    CHECK_INT(sn->ok, 1);
    CHECK_INT(sn->irq[1], 41);
    /* the limit exactly at the end of a line: both whole lines, still marked (two more lines follow) */
    snprintf(lim, sizeof lim, "%d", (int)(l42 - text));
    setenv("SRS_TEST_IRQ_MAX_FILE", lim, 1);
    CHECK_INT(irq_read(m), 2);
    CHECK_INT(m->cut, 2);
    /* a limit larger than the file, and no limit: all four, nothing cut */
    setenv("SRS_TEST_IRQ_MAX_FILE", "100000", 1);
    CHECK_INT(irq_read(m), 4);
    CHECK_INT(m->cut, 0);
    unsetenv("SRS_TEST_IRQ_MAX_FILE");
    CHECK_INT(irq_read(m), 4);
    CHECK_INT(m->cut, 0);
    t = render_irq(m, 0);
    CHECK_LACKS(t, "more device interrupts than SRS lists");
    free(t);
    rm_tree(root);
    setenv("SRS_TEST_PROC_ROOT", irqfix("no-such-root"), 1);
    free(m); free(sn);
}

/* F4: the commonest onboard names (eno1, ens3, wlo1, wlan0, the MAC names) and Intel graphics are typed */
static void t_irq_kinds_more_names(void)
{
    static const char text[] =
        "           CPU0       CPU1\n"
        "  10:          1          0  PCI-MSI 1-edge      eno1\n"
        "  11:          1          0  PCI-MSIX-0000:03:00.0 0-edge      ens3-TxRx-0\n"
        "  12:          1          0  PCI-MSI 2-edge      enx02005e123456\n"
        "  13:          1          0  PCI-MSI 3-edge      wlo1\n"
        "  14:          1          0  PCI-MSI 4-edge      wlan0\n"
        "  15:          1          0  PCI-MSI 5-edge      wlx02005e654321\n"
        "  16:          1          0  PCI-MSI 6-edge      e1000e\n"
        "  17:          1          0  PCI-MSIX-0000:04:00.0 0-edge      igb-eth1-TxRx-0\n"
        "  18:          1          0  PCI-MSI 7-edge      ath11k_pci:base\n"
        "  19:          1          0  PCI-MSI 8-edge      rtw88_pci\n"
        "  20:          1          0  PCI-MSI 9-edge      i915\n"
        "  21:          1          0  PCI-MSI 10-edge      xe\n"
        "  22:          1          0  PCI-MSI 11-edge      xen-foo\n"                    /* "xe" and "i915" as whole names only */
        "  23:          1          0  PCI-MSI 12-edge      i9150\n"
        "  24:          1          0  IO-APIC 16-fasteoi   i801_smbus, i915\n"
        "  25:          1          0  PCI-MSI 13-edge      wwx02005e111111\n";           /* not in the list: by its name */
    static const struct { const char *dev, *kind; } want[] = {
        { "eno1", "network" }, { "ens3-TxRx-0", "network" }, { "enx02005e123456", "network" }, { "wlo1", "network" },
        { "wlan0", "network" }, { "wlx02005e654321", "network" }, { "e1000e", "network" }, { "igb-eth1-TxRx-0", "network" },
        { "ath11k_pci:base", "network" }, { "rtw88_pci", "network" }, { "i915", "GPU" }, { "xe", "GPU" },
        { "xen-foo", "other" }, { "i9150", "other" }, { "i801_smbus, i915", "GPU" }, { "wwx02005e111111", "other" },
    };
    irq_map *m = irq_new();
    const irq_row *r;
    CHECK_INT(irq_parse(text, m), 16);
    for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
        r = row_of(m, want[i].dev);
        if (!r) { nfail++; printf("FAIL %s: no row \"%s\"\n", __func__, want[i].dev); continue; }
        if (!strcmp(r->kind, want[i].kind)) npass++;
        else { nfail++; printf("FAIL %s: \"%s\" is \"%s\", want \"%s\"\n", __func__, want[i].dev, r->kind, want[i].kind); }
    }
    free(m);
}

/* F10: chip names of more than one word (Hyper-V guests), lines without a hardware-IRQ number (Xen), and the shapes
   that must stay as they were */
static void t_irq_chip_names(void)
{
    static const char text[] =
        "           CPU0       CPU1\n"
        "  24:        900          0  Hyper-V PCIe MSI 1073741824-edge      mana_q0@pci:7870:00:00.0\n"
        "  25:          7          0  Hyper-V PCIe MSI 1073741825-edge      nvme0q0\n"
        "  26:          5          0  xen-percpu    -virq      timer0\n"
        "  27:          4          0  xen-dyn    -event     eth0-q0-tx\n"
        "  28:          3          0  xen-pirq    -msi-x     nvme1q1\n"
        "  29:          3          5  GICv3  27 Level     arch_timer\n"
        "  30:          2          0  GICv3  23 arm-pmu\n"                 /* a number without Level / Edge: today's rule */
        "  31:          2          0  IR-IO-APIC    2-edge      timer\n"
        "  32:          1          0  dummy   some device\n"               /* no hardware-IRQ word at all: the first word */
        "  33:          1          0  IR-PCI-MSI-0000:00:01.1    0-edge\n"
        "  34:          1          0  PCI-MSI 7-edge      card 2-wire, other\n";   /* "2-wire" in the names is left alone */
    static const struct { int irq; const char *chip, *dev, *kind; } want[] = {
        { 24, "Hyper-V PCIe MSI", "mana_q0@pci:7870:00:00.0", "other" }, { 25, "Hyper-V PCIe MSI", "nvme0q0", "NVMe" },
        { 26, "xen-percpu", "timer0", "other" }, { 27, "xen-dyn", "eth0-q0-tx", "network" }, { 28, "xen-pirq", "nvme1q1", "NVMe" },
        { 29, "GICv3", "arch_timer", "other" }, { 30, "GICv3", "arm-pmu", "other" }, { 31, "IO-APIC", "timer", "other" },
        { 32, "dummy", "some device", "other" }, { 33, "PCI-MSI-0000:00:01.1", "", "other" },
        { 34, "PCI-MSI", "card 2-wire, other", "other" },
    };
    irq_map *m = irq_new();
    CHECK_INT(irq_parse(text, m), 11);
    for (size_t i = 0; i < sizeof want / sizeof *want && (int)i < m->n; i++) {
        const irq_row *r = &m->r[i];
        CHECK_INT(r->irq, want[i].irq);
        if (!strcmp(r->chip, want[i].chip) && !strcmp(r->dev, want[i].dev) && !strcmp(r->kind, want[i].kind)) npass++;
        else { nfail++; printf("FAIL %s: IRQ %d is chip \"%s\" device \"%s\" kind \"%s\", want \"%s\" / \"%s\" / \"%s\"\n", __func__,
                               r->irq, r->chip, r->dev, r->kind, want[i].chip, want[i].dev, want[i].kind); }
    }
    free(m);
}

/* the note for CPU 1 between two inline texts 10 s apart; 1 = a note */
static int note_text(const char *ta, const char *tb, char *out, size_t n)
{
    irq_snap *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b);
    int r;
    if (!a || !b) { puts("x3d-unit: out of memory"); exit(1); }
    irq_snap_parse(ta, 1, 0, a);
    irq_snap_parse(tb, 1, 10000, b);
    strcpy(out, "junk");
    r = irq_core_note(a, b, 1, out, n);
    free(a); free(b);
    return r;
}

/* F9: the rule is per device, so the note names the device when the PC has another of its kind (two NVMe drives: "nvme0's
   interrupts", not "the NVMe interrupts"); two devices of one name are told apart by the IRQ number; the kind alone only
   for the one device of its kind. And "most" is more than half: exactly half gives no note */
#define NOTE_TAIL " during this test (41,000) - results on this core can be a little lower"
static void t_core_note_names_the_device(void)
{
    static const char before[] =
        "           CPU0       CPU1\n"
        "  30:          0          0  PCI-MSIX-0000:02:00.0 1-edge      nvme0q1\n"
        "  31:          0          0  PCI-MSIX-0000:02:00.0 2-edge      nvme0q2\n"
        "  32:          0          0  PCI-MSIX-0000:03:00.0 1-edge      nvme1q1\n"
        "  40:          0          0  PCI-MSI 1-edge      xhci_hcd\n"
        "  41:          0          0  PCI-MSI 2-edge      xhci_hcd\n"
        "  50:          0          0  PCI-MSI 3-edge      enx02005e123456\n"
        "  51:          0          0  PCI-MSI 4-edge      wlx02005e654321\n"
        "  60:          0          0  PCI-MSI 5-edge      amdgpu\n";
    /* CPU 1 took 41,000 of nvme0's 50,000; nvme1 was busy on CPU 0 only: "most of the NVMe interrupts" would be false */
    static const char nvme[] =
        "           CPU0       CPU1\n"
        "  30:       5000      20000  PCI-MSIX-0000:02:00.0 1-edge      nvme0q1\n"
        "  31:       4000      21000  PCI-MSIX-0000:02:00.0 2-edge      nvme0q2\n"
        "  32:     900000          0  PCI-MSIX-0000:03:00.0 1-edge      nvme1q1\n"
        "  40:          0          0  PCI-MSI 1-edge      xhci_hcd\n"
        "  41:          0          0  PCI-MSI 2-edge      xhci_hcd\n"
        "  50:          0          0  PCI-MSI 3-edge      enx02005e123456\n"
        "  51:          0          0  PCI-MSI 4-edge      wlx02005e654321\n"
        "  60:          0          0  PCI-MSI 5-edge      amdgpu\n";
    static const char usb[] =       /* the second of two controllers with one name */
        "           CPU0       CPU1\n"
        "  30:          0          0  PCI-MSIX-0000:02:00.0 1-edge      nvme0q1\n"
        "  31:          0          0  PCI-MSIX-0000:02:00.0 2-edge      nvme0q2\n"
        "  32:          0          0  PCI-MSIX-0000:03:00.0 1-edge      nvme1q1\n"
        "  40:      70000          0  PCI-MSI 1-edge      xhci_hcd\n"
        "  41:       1000      41000  PCI-MSI 2-edge      xhci_hcd\n"
        "  50:          0          0  PCI-MSI 3-edge      enx02005e123456\n"
        "  51:          0          0  PCI-MSI 4-edge      wlx02005e654321\n"
        "  60:          0          0  PCI-MSI 5-edge      amdgpu\n";
    static const char net[] =       /* one of two network devices, named after its MAC */
        "           CPU0       CPU1\n"
        "  30:          0          0  PCI-MSIX-0000:02:00.0 1-edge      nvme0q1\n"
        "  31:          0          0  PCI-MSIX-0000:02:00.0 2-edge      nvme0q2\n"
        "  32:          0          0  PCI-MSIX-0000:03:00.0 1-edge      nvme1q1\n"
        "  40:          0          0  PCI-MSI 1-edge      xhci_hcd\n"
        "  41:          0          0  PCI-MSI 2-edge      xhci_hcd\n"
        "  50:        100      41000  PCI-MSI 3-edge      enx02005e123456\n"
        "  51:          0          0  PCI-MSI 4-edge      wlx02005e654321\n"
        "  60:          0          0  PCI-MSI 5-edge      amdgpu\n";
    static const char gpu[] =       /* the one device of its kind: the kind, as before */
        "           CPU0       CPU1\n"
        "  30:          0          0  PCI-MSIX-0000:02:00.0 1-edge      nvme0q1\n"
        "  31:          0          0  PCI-MSIX-0000:02:00.0 2-edge      nvme0q2\n"
        "  32:          0          0  PCI-MSIX-0000:03:00.0 1-edge      nvme1q1\n"
        "  40:          0          0  PCI-MSI 1-edge      xhci_hcd\n"
        "  41:          0          0  PCI-MSI 2-edge      xhci_hcd\n"
        "  50:          0          0  PCI-MSI 3-edge      enx02005e123456\n"
        "  51:          0          0  PCI-MSI 4-edge      wlx02005e654321\n"
        "  60:          5      41000  PCI-MSI 5-edge      amdgpu\n";
    static const char one_b[] = "           CPU0       CPU1\n  50:          0          0  PCI-MSI 3-edge      enx02005e123456\n";
    static const char one_a[] = "           CPU0       CPU1\n  50:        100      41000  PCI-MSI 3-edge      enx02005e123456\n";
    static const char half[] =  "           CPU0       CPU1\n  50:      41000      41000  PCI-MSI 3-edge      enx02005e123456\n";
    static const char over[] =  "           CPU0       CPU1\n  50:      40999      41000  PCI-MSI 3-edge      enx02005e123456\n";
    char note[240];
    CHECK_INT(note_text(before, nvme, note, sizeof note), 1);
    CHECK_STR(note, "core 1 also handled most of nvme0's interrupts" NOTE_TAIL);
    CHECK_INT(note_text(before, usb, note, sizeof note), 1);
    CHECK_STR(note, "core 1 also handled most of the interrupts of xhci_hcd (IRQ 41)" NOTE_TAIL);
    CHECK_INT(note_text(before, net, note, sizeof note), 1);
    CHECK_STR(note, "core 1 also handled most of enx02005e123456's interrupts" NOTE_TAIL);
    irq_mask_mac_names(note);                          /* what Core Cycler and the CPU checks do when Redact is on */
    CHECK_STR(note, "core 1 also handled most of enx02005eXXXXXX's interrupts" NOTE_TAIL);
    {   /* and the redaction's own rule (every other path: Copy, the saved report) masks that form too */
        int keep = srs_redact;
        char *r;
        CHECK_INT(note_text(before, net, note, sizeof note), 1);
        srs_redact = 1;
        r = srs_redact_text(note);
        CHECK(r && !strcmp(r, "core 1 also handled most of enx02005eXXXXXX's interrupts" NOTE_TAIL));
        free(r);
        srs_redact = keep;
    }
    CHECK_INT(note_text(before, gpu, note, sizeof note), 1);
    CHECK_STR(note, "core 1 also handled most of the GPU interrupts" NOTE_TAIL);
    CHECK_INT(note_text(one_b, one_a, note, sizeof note), 1);          /* the only network device: its kind (F4), no name */
    CHECK_STR(note, "core 1 also handled most of the network interrupts" NOTE_TAIL);
    CHECK_INT(note_text(one_b, half, note, sizeof note), 0);           /* exactly half is not "most" */
    CHECK_STR(note, "");
    CHECK_INT(note_text(one_b, over, note, sizeof note), 1);           /* one more than half is */
    {   /* exactly 1,000 per second on this core (10,000 in 10 s) and one more than half (the other core: 9,999): a note */
        static const char rate[] = "           CPU0       CPU1\n  50:       9999      10000  PCI-MSI 3-edge      enx02005e123456\n";
        CHECK_INT(note_text(one_b, rate, note, sizeof note), 1);
        CHECK_STR(note, "core 1 also handled most of the network interrupts during this test (10,000) - results on this core can be a little lower");
    }
}
#undef NOTE_TAIL

/* ---- AMD's overclocking interface (AOD, Task 27) ---- */
static char aoddir[PATH_MAX];
static const char *aodfix(const char *name)
{
    static char p[PATH_MAX + 64];
    snprintf(p, sizeof p, "%s/%s", aoddir, name);
    return p;
}
static int aod_at(const char *name, aod_info *a)   /* aod_read against one made-up tree */
{
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", aodfix(name), 1);
    memset(a, 0x5a, sizeof *a);          /* aod_read must set every field */
    return aod_read(a);
}
#define AOD_WORDS_NO_DRIVER "AMD's overclocking interface is present on this board; Linux has no driver for it yet (one was " \
    "proposed upstream in October 2026). When it arrives, SRS can show settings that apply at the next start-up."

static void t_aod_absent(void)   /* only another WMI device (not AMD's) in the folder: nothing shown */
{
    aod_info a;
    char l[400];
    CHECK_INT(aod_at("absent", &a), 0);
    CHECK_INT(a.present, 0);
    CHECK_INT(a.driver_bound, 0);
    CHECK_INT(a.nattr, 0);
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, "");
    CHECK_INT(aod_at("no-such-root", &a), 0);   /* no tree at all */
    CHECK_INT(a.present, 0);
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, "");
}

static void t_aod_present_no_driver(void)
{
    aod_info a;
    char l[400];
    CHECK_INT(aod_at("present-no-driver", &a), 1);
    CHECK_INT(a.present, 1);
    CHECK_INT(a.driver_bound, 0);
    CHECK_STR(a.driver, "");
    CHECK_INT(a.nattr, 0);               /* the WMI core's own files are not settings (driver_override too: final review F3) */
    CHECK_INT(a.more, 0);
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, AOD_WORDS_NO_DRIVER);
}

/* F3: the wording of the count - one setting, several, and "32 or more" when the driver shows more than SRS keeps; a
   driver that shows no setting at all says 0, not 1 for the WMI bus's own driver_override file */
static void t_aod_count_words(void)
{
    aod_info a;
    char l[400];
    memset(&a, 0, sizeof a);
    a.present = a.driver_bound = 1;
    snprintf(a.driver, sizeof a.driver, "amd-wmi-aod");
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, "AMD's overclocking interface: driver amd-wmi-aod loaded: 0 settings readable");
    a.nattr = 1;
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, "AMD's overclocking interface: driver amd-wmi-aod loaded: 1 setting readable");
    a.nattr = 2;
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, "AMD's overclocking interface: driver amd-wmi-aod loaded: 2 settings readable");
    a.nattr = 32;
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, "AMD's overclocking interface: driver amd-wmi-aod loaded: 32 settings readable");
    a.more = 1;
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, "AMD's overclocking interface: driver amd-wmi-aod loaded: 32 or more settings readable");
}

static void t_aod_guid_case(void)   /* lower-case GUID, no -N suffix; and the -N suffix in the upper-case trees */
{
    aod_info a;
    char l[400];
    CHECK_INT(aod_at("guid-case", &a), 1);
    CHECK_INT(a.present, 1);
    CHECK_INT(a.driver_bound, 0);
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, AOD_WORDS_NO_DRIVER);
    CHECK_INT(aod_at("present-no-driver", &a), 1);   /* ...-4E8F-3 */
    CHECK_INT(a.present, 1);
}

static void aod_chmod_attrs(const char *dev, mode_t m)
{
    static const char *const n[] = { "ppt_limit", "tdc_limit", "edc_limit" };
    char p[PATH_MAX + 128];
    for (size_t i = 0; i < sizeof n / sizeof *n; i++) {
        snprintf(p, sizeof p, "%s/%s", dev, n[i]);
        if (chmod(p, m)) { nfail++; printf("FAIL %s: chmod %s: %s\n", __func__, p, strerror(errno)); }
    }
}

/* attributes are listed by name only: the three fixture files are mode 0200 (write-only) and an inotify watch on the device
   folder must see no open of any of them (a failed fopen would be silent, and root ignores the mode). The modes are set
   in a scratch copy of the tree: the source folder is never written (final review M7) */
static void t_aod_driver_attrs(void)
{
    char dev[PATH_MAX + 128], buf[4096] __attribute__((aligned(8))), root[PATH_MAX];
    aod_info a;
    char l[400];
    int ino, opened = 0;
    ssize_t r;
    scratch_copy(aodfix("driver-attrs"), root, "aod");
    snprintf(dev, sizeof dev, "%s/sys/bus/wmi/devices/95F20B61-3D44-41F8-87E1-03CBF94C4E8F-3", root);
    aod_chmod_attrs(dev, 0200);
    ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    CHECK(ino >= 0);
    CHECK(ino < 0 || inotify_add_watch(ino, dev, IN_OPEN) >= 0);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    memset(&a, 0x5a, sizeof a);
    CHECK_INT(aod_read(&a), 1);
    while (ino >= 0 && (r = read(ino, buf, sizeof buf)) > 0) {
        for (char *p = buf; p < buf + r; ) {
            const struct inotify_event *e = (const struct inotify_event *)p;
            if (e->len && !(e->mask & IN_ISDIR)) { opened++; printf("  opened: %s\n", e->name); }
            p += sizeof *e + e->len;
        }
    }
    if (ino >= 0) close(ino);
    rm_tree(root);
    CHECK_INT(opened, 0);
    CHECK_INT(a.present, 1);
    CHECK_INT(a.driver_bound, 1);
    CHECK_STR(a.driver, "amd-wmi-aod");
    CHECK_INT(a.nattr, 3);               /* not guid, uevent, driver_override ..., the driver and subsystem links or power/ */
    CHECK_INT(a.more, 0);
    CHECK_STR(a.attr[0], "edc_limit");   /* sorted */
    CHECK_STR(a.attr[1], "ppt_limit");
    CHECK_STR(a.attr[2], "tdc_limit");
    aod_line(&a, l, sizeof l);
    CHECK_STR(l, "AMD's overclocking interface: driver amd-wmi-aod loaded: 3 settings readable");
}

static void t_aod_caps_and_truncation(void)   /* made-up folder in a scratch tree: 40 attributes, one very long name */
{
    char root[PATH_MAX + 64], dir[PATH_MAX + 200], f[PATH_MAX + 300];
    aod_info a;
    snprintf(root, sizeof root, "%s/aod-caps-XXXXXX", getenv("TMPDIR") && getenv("TMPDIR")[0] == '/' ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(root)) { nfail++; puts("FAIL t_aod_caps_and_truncation: mkdtemp"); return; }
    snprintf(dir, sizeof dir, "%s/sys", root); mkdir(dir, 0700);
    snprintf(dir, sizeof dir, "%s/sys/bus", root); mkdir(dir, 0700);
    snprintf(dir, sizeof dir, "%s/sys/bus/wmi", root); mkdir(dir, 0700);
    snprintf(dir, sizeof dir, "%s/sys/bus/wmi/devices", root); mkdir(dir, 0700);
    snprintf(dir, sizeof dir, "%s/sys/bus/wmi/devices/95F20B61-3D44-41F8-87E1-03CBF94C4E8F", root); mkdir(dir, 0700);
    for (int i = 0; i < 40; i++) {
        snprintf(f, sizeof f, "%s/knob_%02d", dir, i);
        int fd = open(f, O_WRONLY | O_CREAT, 0200);
        if (fd >= 0) close(fd);
    }
    snprintf(f, sizeof f, "%s/%s", dir, "a_very_long_attribute_name_that_goes_well_past_the_forty_seven_character_limit");
    { int fd = open(f, O_WRONLY | O_CREAT, 0200); if (fd >= 0) close(fd); }
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    memset(&a, 0x5a, sizeof a);
    CHECK_INT(aod_read(&a), 1);
    CHECK_INT(a.nattr, 32);
    CHECK_INT(a.more, 1);                /* 41 files: more than the 32 kept, and said so ("32 or more", final review F3) */
    CHECK_INT(strlen(a.attr[0]), 47);    /* sorted first, cut safely */
    CHECK(!strncmp(a.attr[0], "a_very_long", 11));
    CHECK_STR(a.attr[1], "knob_00");
    {   /* the line a bound driver would give for this reading */
        char l[400];
        a.driver_bound = 1;
        snprintf(a.driver, sizeof a.driver, "amd-wmi-aod");
        aod_line(&a, l, sizeof l);
        CHECK_STR(l, "AMD's overclocking interface: driver amd-wmi-aod loaded: 32 or more settings readable");
    }
    for (int i = 31; i < 40; i++) { snprintf(f, sizeof f, "%s/knob_%02d", dir, i); unlink(f); }   /* exactly 32 left */
    memset(&a, 0x5a, sizeof a);
    CHECK_INT(aod_read(&a), 1);
    CHECK_INT(a.nattr, 32);
    CHECK_INT(a.more, 0);
    CHECK_STR(a.attr[31], "knob_30");
    for (int i = 0; i < 40; i++) { snprintf(f, sizeof f, "%s/knob_%02d", dir, i); unlink(f); }
    snprintf(f, sizeof f, "%s/%s", dir, "a_very_long_attribute_name_that_goes_well_past_the_forty_seven_character_limit"); unlink(f);
    rmdir(dir);
    snprintf(dir, sizeof dir, "%s/sys/bus/wmi/devices", root); rmdir(dir);
    snprintf(dir, sizeof dir, "%s/sys/bus/wmi", root); rmdir(dir);
    snprintf(dir, sizeof dir, "%s/sys/bus", root); rmdir(dir);
    snprintf(dir, sizeof dir, "%s/sys", root); rmdir(dir);
    rmdir(root);
}

/* ---- Task 37: the PCIe power-saving summary (tests/pcie_fixtures/) ---- */
static char pciedir[PATH_MAX];
static const char *pciefix(const char *name)
{
    static char p[PATH_MAX + 64];
    snprintf(p, sizeof p, "%s/%s", pciedir, name);
    return p;
}

/* git keeps no empty folder: make the empty link/ folders the kernel shows when the BIOS kept ASPM control - in a scratch
   copy of the tree (root, from scratch_copy), never in the source folder (4.3 final review M7: a read-only checkout, or a
   run killed half-way, must leave tests/pcie_fixtures as git has it) */
static void pcie_empty_link(const char *root, const char *dev)
{
    char d[PATH_MAX + 200];
    snprintf(d, sizeof d, "%s/sys/bus/pci/devices/%s/link", root, dev);
    if (mkdir(d, 0755) && errno != EEXIST) { nfail++; printf("FAIL pcie_empty_link: mkdir %s\n", d); }
}

static int pcie_at_root(const char *root, pcie_pm *p)
{
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    memset(p, 0x5a, sizeof *p);
    return pcie_pm_read(p);
}
static int pcie_at(const char *name, pcie_pm *p) { return pcie_at_root(pciefix(name), p); }

static void t_pcie_counts(void)   /* 56 devices, 29 "auto"; policy default; every link/ folder empty (the author's PC) */
{
    pcie_pm p;
    char l[400], dev[32], root[PATH_MAX];
    scratch_copy(pciefix("desktop"), root, "pcie");
    for (int i = 0; i < 56; i++) { snprintf(dev, sizeof dev, "0000:%02x:%02x.0", i / 8, i % 8); pcie_empty_link(root, dev); }
    CHECK_INT(pcie_at_root(root, &p), 56);
    CHECK_INT(p.ndev, 56);
    CHECK_INT(p.auto_pm, 29);
    CHECK_INT(p.always_on, 27);
    CHECK_STR(p.aspm_policy, "default");
    CHECK_INT(p.links, 56);
    CHECK_INT(p.link_files, 0);
    CHECK_INT(p.l1_links, 0);
    pcie_pm_line(&p, l, sizeof l);
    CHECK_STR(l, "PCIe devices allowed to power down when idle: 29 of 56 (runtime power management); kernel ASPM policy: "
                 "default. The links show no ASPM files, which usually means the BIOS kept ASPM control.");
    rm_tree(root);
}

static void t_pcie_link_files(void)   /* per-link L1 counted; an empty link/ folder and a clkpm-only one */
{
    pcie_pm p;
    char l[400], root[PATH_MAX];
    scratch_copy(pciefix("links"), root, "pcie");
    pcie_empty_link(root, "0000:00:01.3");
    CHECK_INT(pcie_at_root(root, &p), 6);
    CHECK_INT(p.ndev, 6);
    CHECK_INT(p.auto_pm, 4);
    CHECK_INT(p.always_on, 2);
    CHECK_STR(p.aspm_policy, "powersupersave");
    CHECK_INT(p.links, 5);
    CHECK_INT(p.link_files, 4);
    CHECK_INT(p.l1_links, 2);
    pcie_pm_line(&p, l, sizeof l);
    CHECK_STR(l, "PCIe devices allowed to power down when idle: 4 of 6 (runtime power management); kernel ASPM policy: "
                 "powersupersave. Links using ASPM L1 power saving: 2 of the 4 that show their ASPM state.");
    rm_tree(root);
}

static void t_pcie_no_policy(void)   /* no pcie_aspm folder, no link/ folders, one device without power/control */
{
    pcie_pm p;
    char l[400], d[PATH_MAX + 200], root[PATH_MAX];
    /* git keeps no empty folder: the third device is a folder with nothing in it, made in a scratch copy of the tree (the
       source folder is never written - final review M7) */
    scratch_copy(pciefix("no-policy"), root, "pcie");
    snprintf(d, sizeof d, "%s/sys/bus/pci/devices/0000:00:02.0", root);
    if (mkdir(d, 0755)) { nfail++; printf("FAIL t_pcie_no_policy: mkdir %s\n", d); }
    CHECK_INT(pcie_at_root(root, &p), 3);
    CHECK_INT(p.ndev, 3);
    CHECK_INT(p.auto_pm, 1);
    CHECK_INT(p.always_on, 1);
    CHECK_STR(p.aspm_policy, "");
    CHECK_INT(p.links, 0);
    CHECK_INT(p.link_files, 0);
    pcie_pm_line(&p, l, sizeof l);
    CHECK_STR(l, "PCIe devices allowed to power down when idle: 1 of 3 (runtime power management).");
    CHECK_LACKS(l, "ASPM");
    rm_tree(root);
    {   /* the tree as git has it: two devices (the empty folder was only ever in the copy) */
        struct stat st;
        snprintf(d, sizeof d, "%s/sys/bus/pci/devices/0000:00:02.0", pciefix("no-policy"));
        CHECK(stat(d, &st) != 0);
        CHECK_INT(pcie_at("no-policy", &p), 2);
    }
}

static void t_pcie_no_root(void)   /* nothing readable under the test root: -1, nothing shown (this PC is never read) */
{
    pcie_pm p;
    char l[400];
    CHECK_INT(pcie_at("no-such-root", &p), -1);
    CHECK_INT(p.ndev, 0);
    strcpy(l, "x");
    pcie_pm_line(&p, l, sizeof l);
    CHECK_STR(l, "");
}

/* ---- 4.3 Task 23: a test without a usable root reads NOTHING of this PC ---- */

/* this process's read() calls so far (/proc/self/io "syscr", the test's own counter, not the PC); -1 = not offered */
static long long syscr_now(void)
{
    char b[1024], *p;
    ssize_t r;
    size_t n = 0;
    int fd = open("/proc/self/io", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    while (n + 1 < sizeof b && (r = read(fd, b + n, sizeof b - 1 - n)) > 0) n += (size_t)r;
    close(fd);
    b[n] = 0;
    p = strstr(b, "syscr:");
    return p ? atoll(p + 6) : -1;
}

/* under SRS_TESTING=1 without a usable SRS_TEST_SYSFS_ROOT / SRS_TEST_PROC_ROOT (unset, empty, relative - even one that
   names a real fixture -, "/" itself, "//", "/tmp/..", 200 characters or more) every reader of irq_map.c, x3d_cache.c,
   aod.c, pstate_extra.c and pcie_pm.c gives its "not known / nothing" result (on any Linux the real /proc/interrupts and
   /sys CPU folders are not empty, so a real read would show). Where the kernel offers /proc/self/io, its read() count
   must not move either; that counter sees read() only (not opendir, readdir, access, stat or readlink), so the result
   checks carry those */
static void t_no_root_reads_nothing(void)
{
    char longr[260], rel[64], v[16], label[8][40];
    const char *bad[8];
    int nb = 0, i, cpus[64], ccd[8];
    x3d_info two;
    memset(longr, 0, sizeof longr);
    snprintf(longr, sizeof longr, "/tmp/");
    while (strlen(longr) < 210) strcat(longr, "a");
    snprintf(rel, sizeof rel, "tests/x3d_fixtures/2ccd-9950");
    bad[nb++] = NULL; bad[nb++] = ""; bad[nb++] = rel; bad[nb++] = "/"; bad[nb++] = "//"; bad[nb++] = "/tmp/..";
    bad[nb++] = longr;
    CHECK_INT(read_fix("2ccd-9950", &two), 0);   /* a made-up two-CCD topology, read through an explicit root */
    for (i = 0; i < nb; i++) {
        irq_map *m = irq_new();
        irq_snap *sn = calloc(1, sizeof *sn);
        x3d_info x;
        aod_info a;
        pse_info ps;
        pcie_pm pp;
        long long c0, c1, c2;
        if (!m || !sn) { puts("x3d-unit: out of memory"); exit(1); }
        setenv("SRS_TESTING", "1", 1);
        if (bad[i]) { setenv("SRS_TEST_SYSFS_ROOT", bad[i], 1); setenv("SRS_TEST_PROC_ROOT", bad[i], 1); }
        else { unsetenv("SRS_TEST_SYSFS_ROOT"); unsetenv("SRS_TEST_PROC_ROOT"); }
        unsetenv("SRS_TEST_SYSTEMCTL");
        c0 = syscr_now();
        c1 = syscr_now();                               /* c1 - c0 = what one look at the counter costs */
        CHECK_INT(irq_read(m), 0);
        CHECK_INT(m->n, 0);
        CHECK_INT(m->irqbalance_running, 0);
        CHECK_STR(m->irqbalance_unit, "");
        CHECK_INT(irq_snap_take(0, sn), 0);
        CHECK_INT(sn->ok, 0);
        CHECK_INT(x3d_read(&x), -1);
        CHECK_INT(x.nccd, 0);
        CHECK_INT(x.prefcore, -1);
        strcpy(v, "junk");
        CHECK_INT(x3d_mode_value(v, sizeof v), 0);
        CHECK_STR(v, "");
        CHECK_INT(x3d_run_choices(&two, ccd, label, 8), 0);   /* cpuinfo not read: the choice is hidden */
        CHECK_INT(x3d_run_cpus(&two, 0, cpus, 64), 16);      /* CPU 7's online file not read: listed CPUs count as online */
        CHECK_INT(aod_read(&a), 0);
        CHECK_INT(a.present, 0);
        CHECK_INT(pse_read(&ps), -1);
        CHECK_INT(ps.dyn_have, 0);
        CHECK_INT(ps.nfloor, 0);
        CHECK_INT(pcie_pm_read(&pp), -1);
        CHECK_INT(pp.ndev, 0);
        c2 = syscr_now();
        if (c0 >= 0 && c1 >= 0 && c2 >= 0) {
            if (c2 - c1 != c1 - c0) printf("FAIL t_no_root_reads_nothing: root #%d made %lld read() calls\n", i, (c2 - c1) - (c1 - c0));
            CHECK_INT(c2 - c1, c1 - c0);
        }
        free(m);
        free(sn);
    }
    unsetenv("SRS_TEST_PROC_ROOT");
    unsetenv("SRS_TEST_SYSFS_ROOT");
}

/* ---- Task 37: the battery list's charge limits, through the report engine (tests/battery_fixtures/) ---- */
static char battdir[PATH_MAX];
static char *render_item_at(const char *item, const char *tree)   /* malloc'd text of one report item on a made-up root */
{
    char root[PATH_MAX + 64];
    const srs_item *it = srs_section_find(item);
    cap_buf b = { 0 };
    srs_out o;
    snprintf(root, sizeof root, "%s/%s", battdir, tree);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", root, 1);
    memset(&o, 0, sizeof o);
    o.text = cap_text; o.tab = cap_tab; o.par = cap_par; o.tabs = cap_tabs; o.ctx = &b;
    cap_add(&o, "");
    if (!it) { nfail++; printf("FAIL render_item_at: no [%s] item\n", item); return b.s; }
    srs_section_render(it, &o);
    return b.s;
}

static void t_battery_charge_limits(void)   /* a laptop's BAT0 with the kernel's standard charge-limit files */
{
    char *t = render_item_at("battery", "laptop");
    CHECK_HAS(t, "BAT0");
    CHECK_HAS(t, "Charging starts below\t75 %\n");
    CHECK_HAS(t, "Charging stops at\t80 %\n");
    CHECK_HAS(t, "Charging behaviour\tauto\n");
    CHECK_LACKS(t, "inhibit-charge");        /* only the word in use */
    CHECK_LACKS(t, "charge_control");        /* labelled in plain English */
    CHECK_LACKS(t, "charge_behaviour");
    CHECK_LACKS(t, "12345");                 /* the serial number stays hidden */
    CHECK_HAS(t, "cycle_count\t112\n");      /* the list as before */
    free(t);
}

static void t_battery_desktop(void)   /* a mouse battery only: no charge-limit lines */
{
    char *t = render_item_at("battery", "desktop");
    CHECK_HAS(t, "hidpp_battery_0");         /* the made-up root is read, not this PC's /sys */
    CHECK_LACKS(t, "Charging starts below");
    CHECK_LACKS(t, "Charging stops at");
    CHECK_LACKS(t, "Charging behaviour");
    free(t);
    t = render_item_at("battery", "no-such-root");
    CHECK_HAS(t, "No batteries or UPS reported");
    free(t);
}

/* ---- 4.3 Task 23: the [irqmap] item is redacted like every report item ---- */

/* the item rendered through the report engine on a made-up /proc whose interrupts carry network devices named after their
   MAC (enx<MAC> with queue lines, wlx<MAC> shared with another device, and colon MAC text): with srs_redact the maker's half
   stays and the rest is X; without it every name shows whole. A name that only looks alike (enxbad, 11 digits) is kept */
static void t_irqmap_redacted(void)
{
    static const char *const text =
        "           CPU0       CPU1\n"
        "  40:        500        100  IR-PCI-MSIX-0000:05:00.0 1-edge      enx001122334455-TxRx-0\n"
        "  41:        300        200  IR-PCI-MSIX-0000:05:00.0 2-edge      enx001122334455-TxRx-1\n"
        "  42:         70         10  IR-PCI-MSI 524288-edge      wlx0a1b2c3d4e5f, snd_hda_intel:card1\n"
        "  43:         20          0  IR-PCI-MSI 524289-edge      enx00112233445\n"
        "  44:         10          0  IR-PCI-MSI 524290-edge      dev-00:11:22:33:44:55\n";
    char tmpl[] = "/tmp/srs-x3d-irqmap-XXXXXX", d[PATH_MAX], f[PATH_MAX + 32];
    const char *tmp = mkdtemp(tmpl);
    const srs_item *it = srs_section_find("irqmap");
    int keep = srs_redact, pass;
    FILE *fp;
    if (!tmp) { puts("x3d-unit: mkdtemp failed"); exit(1); }
    snprintf(d, sizeof d, "%s/proc", tmp);
    mkdir(d, 0700);
    snprintf(f, sizeof f, "%s/interrupts", d);
    if (!(fp = fopen(f, "w"))) { puts("x3d-unit: cannot write the made-up /proc/interrupts"); exit(1); }
    fputs(text, fp);
    fclose(fp);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_PROC_ROOT", tmp, 1);
    unsetenv("SRS_TEST_SYSTEMCTL");
    CHECK(it != NULL);
    for (pass = 0; it && pass < 2; pass++) {
        cap_buf b = { 0 };
        srs_out o;
        memset(&o, 0, sizeof o);
        o.text = cap_text; o.tab = cap_tab; o.par = cap_par; o.tabs = cap_tabs; o.ctx = &b;
        o.arg = "all";
        cap_add(&o, "");
        srs_redact = pass == 0;
        srs_section_render(it, &o);
        if (pass == 0) {
            CHECK_LACKS(b.s, "enx001122334455");
            CHECK_HAS(b.s, "\tenx001122XXXXXX\t");          /* the queues grouped under one name, masked */
            CHECK_LACKS(b.s, "wlx0a1b2c3d4e5f");
            CHECK_HAS(b.s, "wlx0a1b2cXXXXXX, snd_hda_intel");
            CHECK_LACKS(b.s, "33:44:55");                       /* the colon form: the redaction's own MAC rule */
            CHECK_HAS(b.s, "enx00112233445");                   /* 11 digits: not a MAC name, kept */
        } else {
            CHECK_HAS(b.s, "\tenx001122334455\t");
            CHECK_HAS(b.s, "wlx0a1b2c3d4e5f, snd_hda_intel");
            CHECK_HAS(b.s, "00:11:22:33:44:55");
        }
        free(b.s);
    }
    srs_redact = keep;
    unlink(f);
    rmdir(d);
    rmdir(tmp);
    unsetenv("SRS_TEST_PROC_ROOT");
}

/* 4.3 final review (X2, X8): the redaction's own rules, on text that is masked after it was drawn (the window's Copy, a
   sentence built from journal text). srs_redact_text gives NULL when nothing was masked.
   X2: a network device named after its MAC (enx / wlx / wwx and 12 hex digits, a whole word) keeps the maker's half.
   X8: a UUID or a MAC whose '-' systemd wrote as the four characters \x2d (an escaped unit name) is masked like the plain
   form, the separators kept; a published GUID stays, escaped or not */
#define MU "1a2b3c4d\\x2d5e6f\\x2d4a1b\\x2d8c9d\\x2d0123456789ab"   /* a made-up UUID, escaped */
#define MX "XXXXXXXX\\x2dXXXX\\x2dXXXX\\x2dXXXX\\x2dXXXXXXXXXXXX"
static void t_redact_rules(void)
{
    static const struct { const char *in, *out; } c[] = {
        { "most of the enx02005e123456 interrupts", "most of the enx02005eXXXXXX interrupts" },
        { "wlx02005e123456", "wlx02005eXXXXXX" },
        { "wwx02005E12AB56-q0, enx02005e123456-TxRx-1", "wwx02005EXXXXXX-q0, enx02005eXXXXXX-TxRx-1" },
        { "sys-subsystem-net-devices-enx02005e123456.device", "sys-subsystem-net-devices-enx02005eXXXXXX.device" },
        { "net\\x2denx02005e123456", "net\\x2denx02005eXXXXXX" },      /* an escaped '-' in front is a word start */
        { "enx02005e12345 is 11 digits", NULL },
        { "enx02005e1234567 is 13 digits", NULL },
        { "penx02005e123456 is not a word start", NULL },
        { "enx02005e12345g and ethx02005e123456", NULL },
        { "systemd-cryptsetup@luks\\x2d" MU ".service", "systemd-cryptsetup@luks\\x2d" MX ".service" },
        { "dev-disk-by\\x2duuid-" MU ".swap", "dev-disk-by\\x2duuid-" MX ".swap" },
        { "waiting for dev-disk-by\\x2duuid-" MU ".device (90 s)", "waiting for dev-disk-by\\x2duuid-" MX ".device (90 s)" },
        { "resume=UUID=1a2b3c4d-5e6f-4a1b-8c9d-0123456789ab rw", "resume=UUID=XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX rw" },
        { "mixed 1a2b3c4d-5e6f\\x2d4a1b-8c9d\\x2d0123456789ab.", "mixed XXXXXXXX-XXXX\\x2dXXXX-XXXX\\x2dXXXXXXXXXXXX." },
        { "luks\\x2d" MU "c is 13 digits at the end", NULL },
        { "luks\\x2d1a2b3c4d\\x2e5e6f\\x2d4a1b\\x2d8c9d\\x2d0123456789ab has another escape", NULL },
        { "the EFI system partition type C12A7328\\x2dF81F\\x2d11D2\\x2dBA4B\\x2d00A0C93EC93B", NULL },
        { "the EFI system partition type C12A7328-F81F-11D2-BA4B-00A0C93EC93B", NULL },
        { "wol@02\\x2d00\\x2d5e\\x2d12\\x2d34\\x2d56.service", "wol@02\\x2d00\\x2d5e\\x2dXX\\x2dXX\\x2dXX.service" },
        { "ifup@eth\\x2d02:00:5e:12:34:56.service", "ifup@eth\\x2d02:00:5e:XX:XX:XX.service" },
        { "link down on 02:00:5e:12:34:56 and 02-00-5e-12-34-56", "link down on 02:00:5e:XX:XX:XX and 02-00-5e-XX-XX-XX" },
        { "02\\x2d00\\x2d5e\\x2d12\\x2d34\\x2d56\\x2d78 is seven pairs", NULL },
        { "02\\x2d00:5e\\x2d12:34\\x2d56 mixes the separators", NULL },
        /* 4.3.1: an identifier that is also a word of one of SRS's own terms ("Toggle" is on main()'s made-up list of
           identifiers): the term stays readable, the identifier is masked everywhere else */
        { "see github.com/x/X3D-Toggle for the daemon", NULL },
        { "the X3D-Toggle daemon on \\\\Toggle", "the X3D-Toggle daemon on \\\\XXXXXX" },
        { "Hostname Toggle", "Hostname XXXXXX" },
        { "Dec 22 08:40:44 Toggle kernel: X3D-Toggle: ready", "Dec 22 08:40:44 XXXXXX kernel: X3D-Toggle: ready" },
        { "Toggle-X3D is not a term of SRS", "XXXXXX-X3D is not a term of SRS" },
        { "X3D-Toggles is another word", NULL },                     /* not a whole word: never a match at all */
        { "65636F72     Toggle 8-Core Proce", NULL },                /* the brand string in register-sized pieces */
        { "Toggle 8 cores, Toggle -Core", "XXXXXX 8 cores, XXXXXX -Core" },
        { "node Toggle 16-Core server", "node XXXXXX 16-Core server" },   /* only before "-Core Proc", the brand string */
        /* the first word of a term ("Curve" is on the list too) */
        { "Curve Optimizer -20 on core 1", NULL },
        { "(Curve Optimizer)", NULL },
        { "host Curve, Curve.", "host XXXXX, XXXXX." },
        /* the term must stand as words of its own: a longer word after or before it is other text */
        { "the Curve Optimizers", "the XXXXX Optimizers" },
        { "Dec 22 08:40:44 Curve Optimizerd[900]: started", "Dec 22 08:40:44 XXXXX Optimizerd[900]: started" },
        { "preCurve Optimizer", NULL },                              /* not a whole word: never a match at all */
        /* right after a clock time it is a log line's host column, whatever follows */
        { "Dec 22 08:40:44 Curve Optimizer[900]: started", "Dec 22 08:40:44 XXXXX Optimizer[900]: started" },
        { "2026-12-22T08:40:44+0100 Curve Optimizer[900]: started", "2026-12-22T08:40:44+0100 XXXXX Optimizer[900]: started" },
        { "2026-12-22T08:40:44-05:00 Curve Optimizer[900]: started", "2026-12-22T08:40:44-05:00 XXXXX Optimizer[900]: started" },
        { "at 08:40:44 the Curve Optimizer changed", NULL },
        { "core 6 Curve Optimizer -15", NULL },
        /* an identifier that is a whole term by itself ("non-X3D" is on the list) is masked everywhere */
        { "a non-X3D CPU", "a XXX-XXX CPU" },
        { "\\\\non-X3D", "\\\\XXX-XXX" },
    };
    int keep = srs_redact;
    char one[64];
    setenv("SRS_TESTING", "1", 1);
    /* the journal's JSON carries the unit name's backslash doubled; tj_text gives the four characters \x2d */
    CHECK(tj_text("\"luks\\\\x2d1a2b.service\"", one, sizeof one) && !strcmp(one, "luks\\x2d1a2b.service"));
    srs_redact = 1;
    for (size_t i = 0; i < sizeof c / sizeof *c; i++) {
        char *r = srs_redact_text(c[i].in);
        if (!c[i].out) {
            if (!r) npass++; else { nfail++; printf("FAIL %s: \"%s\" should stay, got \"%s\"\n", __func__, c[i].in, r); }
        } else if (r && !strcmp(r, c[i].out)) npass++;
        else { nfail++; printf("FAIL %s: \"%s\" gave \"%s\", want \"%s\"\n", __func__, c[i].in, r ? r : "(not masked)", c[i].out); }
        free(r);
    }
    srs_redact = 0;
    CHECK(srs_redact_text("enx02005e123456 luks\\x2d" MU) == NULL);   /* redaction off: nothing is masked */
    srs_redact = keep;
}
#undef MU
#undef MX

int main(void)
{
    /* the redaction list is built once, at the first masked text: a made-up one (one identifier, nothing of this PC), so
       no result depends on the PC the test runs on (t_redact_rules) */
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_REDACT_IDS", "Toggle,Curve,non-X3D", 1);
    setenv("SRS_TEST_REDACT_ROOT", "/nonexistent-srs-test-root", 1);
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
    t_run_choices_1ccd();
    t_run_choices_2ccd_x3d();
    t_run_choices_vcache_second();
    t_run_choices_9950();
    t_run_only_two_ccd_amd();
    t_run_needs_zen3();
    t_x3d_many_l3();
    t_x3d_no_l3();
    t_run_parse();
    t_run_cpus();
    t_pse_both();
    t_pse_floor_mixed();
    t_pse_none();
    t_pse_other_forms();

    if (!realpath("tests/irq_fixtures", irqdir)) { puts("x3d-unit: run from the source folder (tests/irq_fixtures not found)"); return 1; }
    if (strlen(irqdir) + sizeof "/4cpu-offline" > 200) {   /* the test-root rule ignores longer roots: this PC would be read */
        printf("x3d-unit: the source folder's path is too long for SRS_TEST_PROC_ROOT (under 200 characters): %s\n", irqdir);
        return 1;
    }
    t_irq_parse_16cpu();
    t_irq_parse_offline_cpus();
    t_irq_group_nvme_queues();
    t_irq_kinds();
    t_irq_top10_then_all();
    t_irq_no_effective_file();
    t_irqbalance_running();
    t_irqbalance_absent();
    t_irq_never_real_systemctl();
    t_core_note_rate_and_share();
    t_core_note_at();
    t_core_note_ignores_LOC();
    t_irq_more_than_max();
    t_irq_file_cut_mid_line();
    t_irq_kinds_more_names();
    t_irq_chip_names();
    t_core_note_names_the_device();

    if (!realpath("tests/aod_fixtures", aoddir)) { puts("x3d-unit: run from the source folder (tests/aod_fixtures not found)"); return 1; }
    if (strlen(aoddir) + sizeof "/present-no-driver" > 200) {   /* the test-root rule ignores longer roots: this PC would be read */
        printf("x3d-unit: the source folder's path is too long for SRS_TEST_SYSFS_ROOT (under 200 characters): %s\n", aoddir);
        return 1;
    }
    t_aod_absent();
    t_aod_present_no_driver();
    t_aod_count_words();
    t_aod_guid_case();
    t_aod_driver_attrs();
    t_aod_caps_and_truncation();

    if (!realpath("tests/pcie_fixtures", pciedir)) { puts("x3d-unit: run from the source folder (tests/pcie_fixtures not found)"); return 1; }
    if (strlen(pciedir) + sizeof "/no-such-root" > 200) {   /* the test-root rule ignores longer roots: this PC would be read */
        printf("x3d-unit: the source folder's path is too long for SRS_TEST_SYSFS_ROOT (under 200 characters): %s\n", pciedir);
        return 1;
    }
    t_pcie_counts();
    t_pcie_link_files();
    t_pcie_no_policy();
    t_pcie_no_root();
    t_no_root_reads_nothing();

    if (!realpath("tests/battery_fixtures", battdir)) { puts("x3d-unit: run from the source folder (tests/battery_fixtures not found)"); return 1; }
    if (strlen(battdir) + sizeof "/no-such-root" > 200) {   /* the test-root rule ignores longer roots: this PC would be read */
        printf("x3d-unit: the source folder's path is too long for SRS_TEST_SYSFS_ROOT (under 200 characters): %s\n", battdir);
        return 1;
    }
    srs_redact = 1;   /* redaction on, with main()'s made-up list (this PC's own name is not on it) */
    t_battery_charge_limits();
    t_battery_desktop();
    t_irqmap_redacted();
    t_redact_rules();
    printf("x3d-unit: %d passed, %d failed\n", npass, nfail);
    return nfail ? 1 : 0;
}
