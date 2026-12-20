/* x3d_cache.c - the X3D V-Cache panel (SRS 4.3, stream F1). See x3d_cache.h.
 *
 * Reads, never writes: the L3 of every online CPU (/sys/devices/system/cpu/cpuN/cache/index3: id, size,
 * shared_cpu_list; topology/core_id), the CPU's model name (/proc/cpuinfo), the amd_x3d_vcache driver's
 * amd_x3d_mode file and amd-pstate's prefcore. No module is loaded, no driver bound, nothing is changed.
 *
 * Facts from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the L3 rule of
 * scripts/framework/ccd.sh (the CCDs are the distinct L3 caches, the V-Cache CCD is the one with the larger L3, equal L3
 * of 64 MB or more on every CCD means V-Cache on all, the V-Cache CCD may be listed second) and the amd_x3d_mode paths of
 * src/sysfs.c and src/daemon/modes.c. Facts only: the code below is SRS's own, nothing was copied.
 *
 * "Run on" (stream F4, Task 30): x3d_run_choices / x3d_run_parse / x3d_run_cpus / x3d_run_label at the end. They read the
 * CCDs found by x3d_read and cpuN/online, nothing else. Idea from x3d-toggle (its src/stress.c moves a load from one CCD
 * to the other, its scripts/framework/ccd.sh builds a CPU mask per CCD); idea only, no code adapted.
 *
 * Writes through the srs_out callbacks only and calls no so_*, plat_* or bench.c function, so the test links that use
 * only $(T43LIB) (tests/x3d_probe.c) still resolve. The test root follows plat_test_root's rule with its own copy.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "x3d_cache.h"
#include "sec.h"

#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define X3D_MAX_CPUS 8192

/* what to put in front of /sys: "" = this PC (not a test), the made-up root of a test (SRS_TESTING=1 and an absolute
   SRS_TEST_SYSFS_ROOT under 200 characters that is not "/" itself, plat_test_root), NULL = read nothing (SRS_TESTING=1
   without a usable root: a test never reads this PC, as bootcheck_collect.c's sys_root) */
static const char *x3d_test_root(void)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    if (!t || strcmp(t, "1")) return "";
    if (!r || r[0] != '/' || !r[1] || strlen(r) >= 200) return NULL;
    if (realpath(r, rp) && !strcmp(rp, "/")) return NULL;   /* "//", "/tmp/..": the real root, not a made-up one */
    return r;
}

/* first line of a small file, blanks at both ends cut off; 0 = read */
static int read_line(const char *path, char *out, size_t n)
{
    FILE *f;
    size_t l;
    char *s;
    if (!n) return -1;
    out[0] = 0;
    if (!(f = fopen(path, "r"))) return -1;
    if (!fgets(out, (int)n, f)) { fclose(f); out[0] = 0; return -1; }
    fclose(f);
    for (s = out; *s && isspace((unsigned char)*s); s++) {}
    if (s != out) memmove(out, s, strlen(s) + 1);
    l = strlen(out);
    while (l && isspace((unsigned char)out[l - 1])) out[--l] = 0;
    return 0;
}

static int is_dir(const char *path)
{
    DIR *d = opendir(path);
    if (!d) return 0;
    closedir(d);
    return 1;
}

/* "98304K" -> 98304; "96M" -> 98304; a number without a unit is bytes; -1 = not a size */
static long long size_kb(const char *s)
{
    char *e;
    long long v = strtoll(s, &e, 10);
    if (e == s || v < 0) return -1;
    switch (*e) {
    case 'K': case 'k': return v;
    case 'M': case 'm': return v * 1024;
    case 'G': case 'g': return v * 1024 * 1024;
    case 0: return v / 1024;
    default: return -1;
    }
}

/* the first "model name", "vendor_id" and "cpu family" values of <root>/proc/cpuinfo ("" / -1 when a line is not there;
   arm64 kernels print none of them), in whatever order the lines come. family may be NULL. Returns 1 when the file
   opened, 0 when not (then the L3 rule alone decides) */
static int read_model(const char *root, char *model, size_t mn, char *vendor, size_t vn, int *family)
{
    char path[512], line[512], fam[16] = "";
    FILE *f;
    model[0] = vendor[0] = 0;
    if (family) *family = -1;
    snprintf(path, sizeof path, "%s/proc/cpuinfo", root);
    if (!(f = fopen(path, "r"))) return 0;
    while ((!model[0] || !vendor[0] || (family && !fam[0])) && fgets(line, sizeof line, f)) {
        char *c, *v, *out;
        size_t l, n;
        if (!strncmp(line, "model name", 10)) { out = model; n = mn; }
        else if (!strncmp(line, "vendor_id", 9)) { out = vendor; n = vn; }
        else if (!strncmp(line, "cpu family", 10)) { out = fam; n = sizeof fam; }
        else continue;
        if (out[0] || !(c = strchr(line, ':'))) continue;
        for (v = c + 1; *v == ' ' || *v == '\t'; v++) {}
        l = strlen(v);
        while (l && isspace((unsigned char)v[l - 1])) v[--l] = 0;
        snprintf(out, n, "%s", v);
    }
    fclose(f);
    if (family && isdigit((unsigned char)fam[0]) && strlen(fam) <= 4) *family = atoi(fam);
    return 1;
}

static int name_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* the first "<dir>/<entry>/amd_x3d_mode" in name order whose entry starts with prefix ("" = any); 0 = found */
static int find_mode_in(const char *dir, const char *prefix, char *out, size_t n)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char **names = NULL;
    size_t cnt = 0, cap = 0, i;
    int found = -1;
    if (!d) return -1;
    while ((e = readdir(d))) {
        char **p;
        if (e->d_name[0] == '.' || strncmp(e->d_name, prefix, strlen(prefix))) continue;
        if (cnt == cap) {
            cap = cap ? cap * 2 : 16;
            if (!(p = realloc(names, cap * sizeof *names))) break;
            names = p;
        }
        if (!(names[cnt] = strdup(e->d_name))) break;
        cnt++;
    }
    closedir(d);
    if (cnt) qsort(names, cnt, sizeof *names, name_cmp);
    for (i = 0; i < cnt; i++) {
        if (found) {
            snprintf(out, n, "%s/%s/amd_x3d_mode", dir, names[i]);
            if (!access(out, F_OK)) found = 0;
        }
        free(names[i]);
    }
    free(names);
    if (found && n) out[0] = 0;
    return found;
}

/* path of the amd_x3d_mode file: the driver's devices first, then /sys/devices/platform/AMDI*; 0 = found */
static int find_mode(const char *root, char *out, size_t n)
{
    char dir[512];
    snprintf(dir, sizeof dir, "%s/sys/bus/platform/drivers/amd_x3d_vcache", root);
    if (!find_mode_in(dir, "", out, n)) return 0;
    snprintf(dir, sizeof dir, "%s/sys/devices/platform", root);
    return find_mode_in(dir, "AMDI", out, n);
}

typedef struct { int cpu, l3id, core; long long kb; char list[64]; } x3d_cpu;

static int cpu_cmp(const void *a, const void *b)
{
    const x3d_cpu *x = a, *y = b;
    return (x->cpu > y->cpu) - (x->cpu < y->cpu);
}

/* the same L3: the same id, or (no id file) the same shared_cpu_list */
static int same_l3(const x3d_cpu *c, const x3d_ccd *d)
{
    if (c->l3id >= 0 || d->l3_id >= 0) return c->l3id == d->l3_id;
    return !strcmp(c->list, d->cpus);
}

/* every online CPU with an L3, sorted by CPU number; returns the count (0 = none), *out malloc'd. *sys_ok = the CPU
   folder itself opened (then 0 means "no CPU has an L3": Core 2, many Atoms, most Arm boards - not a failed read) */
static int read_cpus(const char *root, x3d_cpu **out, int *sys_ok)
{
    char dir[512], path[1024], v[128];
    DIR *d;
    struct dirent *e;
    x3d_cpu *a = NULL;
    int n = 0, cap = 0;
    *out = NULL;
    *sys_ok = 0;
    snprintf(dir, sizeof dir, "%s/sys/devices/system/cpu", root);
    if (!(d = opendir(dir))) return 0;
    *sys_ok = 1;
    while ((e = readdir(d)) && n < X3D_MAX_CPUS) {
        const char *s = e->d_name;
        x3d_cpu c;
        char *end;
        long num;
        if (strncmp(s, "cpu", 3) || !isdigit((unsigned char)s[3])) continue;
        num = strtol(s + 3, &end, 10);
        if (*end || num < 0 || num > 1000000) continue;
        memset(&c, 0, sizeof c);
        c.cpu = (int)num;
        snprintf(path, sizeof path, "%s/%s/online", dir, s);
        if (!read_line(path, v, sizeof v) && !strcmp(v, "0")) continue;              /* offline: left out */
        snprintf(path, sizeof path, "%s/%s/cache/index3/size", dir, s);
        if (read_line(path, v, sizeof v) || (c.kb = size_kb(v)) <= 0) continue;      /* no L3: left out */
        snprintf(path, sizeof path, "%s/%s/cache/index3/id", dir, s);
        c.l3id = read_line(path, v, sizeof v) || !isdigit((unsigned char)v[0]) ? -1 : atoi(v);
        snprintf(path, sizeof path, "%s/%s/cache/index3/shared_cpu_list", dir, s);
        if (read_line(path, c.list, sizeof c.list)) c.list[0] = 0;                   /* cut safely to 63 characters */
        snprintf(path, sizeof path, "%s/%s/topology/core_id", dir, s);
        c.core = read_line(path, v, sizeof v) || !isdigit((unsigned char)v[0]) ? -2 - c.cpu : atoi(v);
        if (n == cap) {
            x3d_cpu *p;
            cap = cap ? cap * 2 : 64;
            if (!(p = realloc(a, (size_t)cap * sizeof *a))) break;
            a = p;
        }
        a[n++] = c;
    }
    closedir(d);
    if (n) qsort(a, (size_t)n, sizeof *a, cpu_cmp);
    else { free(a); a = NULL; }
    *out = a;
    return n;
}

int x3d_read_at(const char *root, x3d_info *x)
{
    x3d_cpu *c = NULL;
    int nc, i, j, k, nv = 0, model_ok, have_cpuinfo;
    long long maxkb = 0;
    char model[256], vendor[64], path[640], v[64];

    if (!x) return -1;
    memset(x, 0, sizeof *x);
    x->prefcore = -1;
    if (!root) root = "";

    /* the CCDs: the distinct L3 caches of the online CPUs, in the order of their ids */
    nc = read_cpus(root, &c, &x->sys_ok);
    for (i = 0; i < nc; i++) {
        x3d_ccd *d = NULL;
        for (j = 0; j < x->nccd; j++) if (same_l3(&c[i], &x->ccd[j])) { d = &x->ccd[j]; break; }
        if (!d) {
            if (x->nccd >= X3D_MAX_CCD) { x->more = 1; continue; }   /* said by x3d_render: "64 or more" */
            d = &x->ccd[x->nccd++];
            d->l3_id = c[i].l3id;
            d->l3_kb = c[i].kb;
            snprintf(d->cpus, sizeof d->cpus, "%s", c[i].list);
        }
        d->nthreads++;
        for (k = 0; k < i; k++) if (c[k].core == c[i].core && same_l3(&c[k], d)) break;   /* a core counted once */
        if (k == i) d->ncores++;
    }
    free(c);
    for (i = 1; i < x->nccd; i++) {                       /* ascending L3 id (insertion sort: stable, few CCDs) */
        x3d_ccd t = x->ccd[i];
        for (j = i; j > 0 && x->ccd[j - 1].l3_id > t.l3_id; j--) x->ccd[j] = x->ccd[j - 1];
        x->ccd[j] = t;
    }

    /* which CCDs carry V-Cache (x3d-toggle's ccd.sh rule, with the model name as a second check) */
    have_cpuinfo = read_model(root, model, sizeof model, vendor, sizeof vendor, NULL);
    for (i = 0; i < x->nccd; i++) if (x->ccd[i].l3_kb > maxkb) maxkb = x->ccd[i].l3_kb;
    /* when /proc/cpuinfo opens, the model name must say "X3D" - or, on more than one CCD, the CPU must be AMD's (model name
       "AMD ..." or vendor_id AuthenticAMD: EPYC "X" parts carry no "X3D"). A missing model name line (arm64 kernels: NVIDIA
       Grace's single 114 MB L3) counts as "not X3D", so a big Intel or Arm L3 is never called V-Cache. Only when the file
       does not open does the L3 rule decide alone */
    model_ok = !have_cpuinfo || strstr(model, "X3D")
               || (x->nccd > 1 && (strstr(model, "AMD") || !strcmp(vendor, "AuthenticAMD")));
    if (x->nccd && model_ok && maxkb >= X3D_VCACHE_MIN_KB)
        for (i = 0; i < x->nccd; i++)
            if (x->ccd[i].l3_kb == maxkb) { x->ccd[i].vcache = 1; nv++; }   /* all equal: every CCD */
    x->any_vcache = nv > 0;
    x->all_vcache = nv > 0 && nv == x->nccd;

    /* the cache preference switch, the driver, amd-pstate's preferred cores */
    if (!find_mode(root, path, sizeof path)) {
        x->mode_have = 1;
        if (read_line(path, x->mode, sizeof x->mode)) x->mode[0] = 0;
    }
    snprintf(path, sizeof path, "%s/sys/bus/platform/drivers/amd_x3d_vcache", root);
    x->driver_loaded = is_dir(path);
    snprintf(path, sizeof path, "%s/sys/devices/system/cpu/amd_pstate/prefcore", root);
    if (!read_line(path, v, sizeof v)) x->prefcore = !strcmp(v, "enabled") ? 1 : !strcmp(v, "disabled") ? 0 : -1;

    return x->nccd ? 0 : -1;
}

int x3d_read(x3d_info *x)
{
    const char *root = x3d_test_root();
    if (!root) {   /* a test without a made-up root: nothing read, the "could not be read" result */
        if (!x) return -1;
        memset(x, 0, sizeof *x);
        x->prefcore = -1;
        return -1;
    }
    return x3d_read_at(root, x);
}

int x3d_mode_value(char *out, size_t n)
{
    char path[640], v[64];
    const char *root = x3d_test_root();
    if (out && n) out[0] = 0;
    if (!root || find_mode(root, path, sizeof path) || read_line(path, v, sizeof v)) return 0;
    if (out && n) snprintf(out, n, "%s", v);
    return 1;
}

/* ---- the [x3d] item body ---- */

static void line(srs_out *o, int color, const char *s)
{
    o->text(o, color, 0, 0, s);
    o->par(o);
}

static void mb(char *out, size_t n, long long kb)
{
    if (kb % 1024) snprintf(out, n, "%lld KB", kb);
    else snprintf(out, n, "%lld MB", kb / 1024);
}

/* append to b (size n), cut at the end */
static void addf(char *b, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void addf(char *b, size_t n, const char *fmt, ...)
{
    size_t l = strlen(b);
    va_list ap;
    if (l + 1 >= n) return;
    va_start(ap, fmt);
    vsnprintf(b + l, n - l, fmt, ap);
    va_end(ap);
}

static const char *mode_text(const x3d_info *x) { return x->mode[0] ? x->mode : "not readable"; }

void x3d_render(struct srs_out *o, const x3d_info *x)
{
    char b[8192], sz[32], cnt[64];   /* b: X3D_MAX_CCD entries of "CCD 63: 8 cores, threads <63 characters>; " */
    int i, n;

    if (!o) return;
    /* no CPU has an L3 cache and the CPU folder of /sys opened: a CPU without an L3 (so without V-Cache), not a failed read */
    if (x && x->nccd <= 0 && x->sys_ok) { line(o, C_VALUE, "This CPU has no 3D V-Cache."); return; }
    if (!x || x->nccd <= 0) { line(o, C_GRAY, "The CPU's cache layout could not be read from /sys."); return; }
    if (!x->any_vcache) { line(o, C_VALUE, "This CPU has no 3D V-Cache."); return; }
    n = x->nccd;

    if (n == 1) {   /* one CCD (7800X3D, 9800X3D ...): the switch is shown, and that it does nothing here */
        const x3d_ccd *d = &x->ccd[0];
        mb(sz, sizeof sz, d->l3_kb);
        snprintf(b, sizeof b, "3D V-Cache: yes. CCDs: 1. L3: %s on CCD 0 (%d %s, threads %s). ", sz, d->ncores,
                 d->ncores == 1 ? "core" : "cores", d->cpus[0] ? d->cpus : "?");
        if (x->mode_have)
            addf(b, sizeof b, "Cache preference switch (amd_x3d_mode): %s. On a one-CCD CPU this switch has no effect.", mode_text(x));
        else addf(b, sizeof b, "With one CCD there is nothing for a cache preference switch to choose between.");
        line(o, C_VALUE, b);
        return;
    }

    /* two or more CCDs: which has V-Cache, L3 and cores per CCD, the switch and what it means */
    b[0] = 0;
    /* more L3 caches than SRS keeps (X3D_MAX_CCD): the count is "that many or more", never stated as the full number */
    if (x->more) snprintf(cnt, sizeof cnt, "%d or more (SRS lists the first %d)", n, n);
    else snprintf(cnt, sizeof cnt, "%d", n);
    if (x->all_vcache) {
        if (x->more) addf(b, sizeof b, "3D V-Cache: yes, on each of the first %d CCDs. CCDs: %s.", n, cnt);
        else if (n == 2) addf(b, sizeof b, "3D V-Cache: yes, both CCDs have V-Cache. CCDs: 2.");
        else addf(b, sizeof b, "3D V-Cache: yes, all %d CCDs have V-Cache. CCDs: %d.", n, n);
    } else {
        int first = 1;
        addf(b, sizeof b, "3D V-Cache: yes, on ");
        for (i = 0; i < n; i++) if (x->ccd[i].vcache) { addf(b, sizeof b, "%sCCD %d", first ? "" : " and ", i); first = 0; }
        addf(b, sizeof b, ". CCDs: %s.", cnt);
    }
    line(o, C_VALUE, b);

    b[0] = 0;
    for (i = 0; i < n; i++) {
        mb(sz, sizeof sz, x->ccd[i].l3_kb);
        addf(b, sizeof b, "%sCCD %d: %s%s", i ? "; " : "L3 per CCD: ", i, sz, x->ccd[i].vcache ? ", V-Cache" : "");
    }
    addf(b, sizeof b, ".");
    line(o, C_VALUE, b);

    b[0] = 0;
    for (i = 0; i < n; i++)
        addf(b, sizeof b, "%sCCD %d: %d %s, threads %s", i ? "; " : "Cores per CCD: ", i, x->ccd[i].ncores,
             x->ccd[i].ncores == 1 ? "core" : "cores", x->ccd[i].cpus[0] ? x->ccd[i].cpus : "?");
    addf(b, sizeof b, ".");
    line(o, C_VALUE, b);

    if (x->all_vcache) {   /* 9950X3D2-style: nothing to prefer, so no "prefers the V-Cache CCD" */
        const char *every = n == 2 ? "both CCDs" : x->more ? "every CCD listed" : "every CCD";
        if (x->mode_have)
            snprintf(b, sizeof b, "Cache preference switch (amd_x3d_mode): %s. With V-Cache on %s this switch has nothing to "
                     "choose between.", mode_text(x), every);
        else snprintf(b, sizeof b, "With V-Cache on %s there is nothing for a cache preference switch to choose between.", every);
        line(o, C_VALUE, b);
        return;
    }
    if (!x->mode_have) {
        if (!x->driver_loaded)
            line(o, C_ORANGE, "Cache preference switch: the amd_x3d_vcache driver is not loaded (needed only on two-CCD X3D chips).");
        else line(o, C_ORANGE, "Cache preference switch: the amd_x3d_vcache driver is loaded but shows no amd_x3d_mode setting.");
        return;
    }
    snprintf(b, sizeof b, "Cache preference switch (amd_x3d_mode): %s.", mode_text(x));
    line(o, C_VALUE, b);
    line(o, C_VALUE, "What it means - cache: the scheduler prefers the V-Cache CCD; frequency: it prefers the faster CCD.");
    if (x->prefcore == 1) line(o, C_VALUE, "Preferred cores (amd-pstate): on.");
    else if (x->prefcore == 0)
        line(o, C_ORANGE, "Preferred cores (amd-pstate): off - set CPPC Dynamic Preferred Cores to Driver in the BIOS for the "
             "switch to work.");
}

/* ---- "Run on" (F4): whole CPU / one CCD ---- */

static int nccd_of(const x3d_info *x) { return !x || x->nccd < 0 ? 0 : x->nccd > X3D_MAX_CCD ? X3D_MAX_CCD : x->nccd; }

/* "Run on" is offered only on a two-CCD AMD chip: exactly 2 L3 caches, and /proc/cpuinfo (under the test root) says AMD
   (vendor_id AuthenticAMD, or "AMD" in the model name) and cpu family 25 or higher. Not on Intel / Arm servers with two
   L3s (not CCDs), not on Threadripper / EPYC with more (Task 33's CLI takes only ccd0 / ccd1), not when cpuinfo cannot be
   read. 4.3 final review F1: the L3 caches are the CCDs only from Zen 3 on (family 25 = 19h; Ryzen 5000). Zen, Zen+ and
   Zen 2 (family 23; Hygon's Dhyana is 24 and not "AMD") have two L3 caches per CCD: a one-CCD Ryzen 5 3600 has 2 and
   would be offered "CCD 0 / CCD 1" for the two halves of its only CCD, so those chips get no Run on */
#define X3D_RUN_MIN_FAMILY 25
int x3d_run_why(const x3d_info *x)
{
    char model[256], vendor[64];
    const char *root = x3d_test_root();
    int family = -1, nc = nccd_of(x), amd;
    amd = root && read_model(root, model, sizeof model, vendor, sizeof vendor, &family)
          && (strstr(model, "AMD") || !strcmp(vendor, "AuthenticAMD"));
    if (nc < 1) return X3D_RUN_NO_L3;
    if (amd && family >= 0 && family < X3D_RUN_MIN_FAMILY) return X3D_RUN_OLD_AMD;   /* before the L3 count: it is no CCD count there */
    if (nc == 1) return X3D_RUN_ONE_CCD;
    if (nc > 2 || x->more) return X3D_RUN_MANY_CCD;
    if (!amd || family < X3D_RUN_MIN_FAMILY) return X3D_RUN_NOT_AMD;   /* (an AMD cpuinfo without a "cpu family" line: not known to be Zen 3 or later) */
    return X3D_RUN_OFFERED;
}
static int run_offered(const x3d_info *x) { return x3d_run_why(x) == X3D_RUN_OFFERED; }

void x3d_run_label(const x3d_info *x, int ccd, char *out, size_t n)
{
    if (!out || !n) return;
    if (ccd == X3D_RUN_ALL) { snprintf(out, n, "whole CPU"); return; }
    snprintf(out, n, "CCD %d%s", ccd, ccd >= 0 && ccd < nccd_of(x) && x->ccd[ccd].vcache ? " (V-Cache)" : "");
}

int x3d_run_choices(const x3d_info *x, int *ccd, char label[][40], int max)
{
    int n = 0, i, nc = nccd_of(x);
    if (!ccd || !label || max <= 0 || !run_offered(x)) return 0;   /* not a two-CCD AMD chip: the choice is hidden */
    ccd[n] = X3D_RUN_ALL;
    x3d_run_label(x, X3D_RUN_ALL, label[n], sizeof label[n]);
    n++;
    for (i = 0; i < nc && n < max; i++, n++) {
        ccd[n] = i;
        x3d_run_label(x, i, label[n], sizeof label[n]);
    }
    return n;
}

int x3d_run_parse(const char *arg, const x3d_info *x, int *ccd)
{
    const char *d;
    int v = 0;
    if (!arg || !x || !ccd) return -1;
    if (!strcmp(arg, "all")) { *ccd = X3D_RUN_ALL; return 0; }
    if (strncmp(arg, "ccd", 3) || !arg[3] || (arg[3] == '0' && arg[4])) return -1;   /* "ccd01": refused */
    for (d = arg + 3; *d; d++) {                              /* digits only, nothing after; stops before any overflow */
        if (!isdigit((unsigned char)*d)) return -1;
        v = v * 10 + (*d - '0');
        if (v >= X3D_MAX_CCD) return -1;
    }
    if (v >= 2 || !run_offered(x)) return -1;                 /* only "all" unless a two-CCD AMD chip; ccd0 / ccd1 */
    *ccd = v;
    return 0;
}

/* set the CPUs of a shared_cpu_list text ("0-7,16-23") in a bitmap of X3D_MAX_CPUS bits. Stops at the first entry that is
   not a number or a range low-high below X3D_MAX_CPUS. A text that fills x3d_ccd.cpus may have been cut while reading:
   then its last entry is left out, so a cut "44" (of "445") is never taken for CPU 44 */
static void list_bits(const char *s, unsigned char *bits)
{
    char t[sizeof ((x3d_ccd *)0)->cpus];
    char *p, *e;
    size_t l;
    snprintf(t, sizeof t, "%s", s);
    l = strlen(t);
    if (l >= sizeof t - 1) {
        char *c = strrchr(t, ',');
        if (!c) return;
        *c = 0;
    }
    for (p = t; *p; ) {
        long lo, hi;
        if (!isdigit((unsigned char)*p)) return;
        lo = strtol(p, &e, 10);
        hi = lo;
        if (*e == '-') {
            p = e + 1;
            if (!isdigit((unsigned char)*p)) return;
            hi = strtol(p, &e, 10);
        }
        if (lo < 0 || hi < lo || hi >= X3D_MAX_CPUS) return;
        for (long c = lo; c <= hi; c++) bits[c / 8] |= (unsigned char)(1u << (c % 8));
        if (*e == ',') e++;
        else if (*e) return;
        p = e;
    }
}

int x3d_run_cpus(const x3d_info *x, int ccd, int *cpus, int max)
{
    unsigned char bits[X3D_MAX_CPUS / 8];
    const char *root = x3d_test_root();
    char path[512], v[16];
    int i, n = 0, nc = nccd_of(x);
    if (!cpus || max <= 0 || (ccd != X3D_RUN_ALL && (ccd < 0 || ccd >= nc))) return 0;
    memset(bits, 0, sizeof bits);
    for (i = 0; i < nc; i++) if (ccd == X3D_RUN_ALL || ccd == i) list_bits(x->ccd[i].cpus, bits);
    for (i = 0; i < X3D_MAX_CPUS && n < max; i++) {
        if (!(bits[i / 8] & (1u << (i % 8)))) continue;
        /* offline now: left out (no file = online; a test without a made-up root reads nothing: all count as online) */
        snprintf(path, sizeof path, "%s/sys/devices/system/cpu/cpu%d/online", root ? root : "", i);
        if (root && !read_line(path, v, sizeof v) && !strcmp(v, "0")) continue;
        cpus[n++] = i;
    }
    return n;
}
