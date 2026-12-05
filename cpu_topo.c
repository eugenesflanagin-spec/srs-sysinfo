/* cpu_topo.c - CPU topology from sysfs (see cpu_topo.h).
 * Reads $SRS_TEST_SYSFS_ROOT/sys/devices/system/cpu when SRS_TESTING=1 and the root is a made-up one, else the real one.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "cpu_topo.h"

#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* same rule as gpu_tune.c t_root(): honoured only when SRS_TESTING=1, and "/" is the real root, not a made-up one */
static const char *ct_root(void)
{
    const char *t = getenv("SRS_TESTING");
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    if (!t || strcmp(t, "1") != 0)
        return "";
    if (!r || r[0] != '/' || !r[1] || strlen(r) >= 200)
        return "";
    if (realpath(r, rp) && !strcmp(rp, "/"))   /* "//", "/tmp/..": the real root, not a made-up one (3.2 review) */
        return "";
    return r;
}

/* one integer from a sysfs file; 0 = read, -1 = missing or not a number */
static int ct_int(const char *dir, int cpu, const char *rel, int *v)
{
    char p[512], b[64];
    FILE *f;
    char *e;
    long n;
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu/cpu%d/%s", dir, cpu, rel);
    f = fopen(p, "r");
    if (!f)
        return -1;
    if (!fgets(b, sizeof b, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    n = strtol(b, &e, 10);
    if (e == b)
        return -1;
    *v = (int)n;
    return 0;
}

static int cmp_cpu(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

static int cmp_core(const void *a, const void *b)
{
    const ct_core *x = a, *y = b;
    if (x->package != y->package)
        return x->package < y->package ? -1 : 1;
    if (x->die != y->die)
        return x->die < y->die ? -1 : 1;
    return x->core_id < y->core_id ? -1 : x->core_id > y->core_id;
}

int ct_cores(ct_core *out, int max) { return ct_cores_at(ct_root(), out, max); }

int ct_cores_at(const char *root, ct_core *out, int max)
{
    char p[512];
    DIR *d;
    struct dirent *e;
    int *cpus = NULL, ncpus = 0, cap = 0, i, n = 0;

    if (!out || max <= 0 || !root)
        return -1;
    snprintf(p, sizeof p, "%s/sys/devices/system/cpu", root);
    d = opendir(p);
    if (!d)
        return -1;
    while ((e = readdir(d))) {
        char *end;
        long c;
        if (strncmp(e->d_name, "cpu", 3) || !isdigit((unsigned char)e->d_name[3]))
            continue;
        c = strtol(e->d_name + 3, &end, 10);
        if (*end || c < 0 || c > 100000)
            continue;
        if (ncpus == cap) {
            int *t = realloc(cpus, (size_t)(cap ? cap * 2 : 64) * sizeof *cpus);
            if (!t) {
                free(cpus);
                closedir(d);
                return -1;
            }
            cpus = t;
            cap = cap ? cap * 2 : 64;
        }
        cpus[ncpus++] = (int)c;
    }
    closedir(d);
    qsort(cpus, (size_t)ncpus, sizeof *cpus, cmp_cpu);

    for (i = 0; i < ncpus; i++) {
        int cpu = cpus[i], on = 1, pkg = 0, die = 0, core = cpu, l3 = -1, j;
        ct_core *c = NULL;
        /* no "online" file (cpu0 often has none) = online */
        if (ct_int(root, cpu, "online", &on) == 0 && !on)
            continue;
        if (ct_int(root, cpu, "topology/physical_package_id", &pkg) || pkg < 0)
            pkg = 0;
        if (ct_int(root, cpu, "topology/die_id", &die) || die < 0)
            die = 0;
        if (ct_int(root, cpu, "topology/core_id", &core))
            core = cpu;   /* no topology (some VMs): each CPU is its own core */
        if (ct_int(root, cpu, "cache/index3/id", &l3) || l3 < 0)
            l3 = -1;
        for (j = 0; j < n; j++)
            if (out[j].package == pkg && out[j].die == die && out[j].core_id == core) {
                c = &out[j];
                break;
            }
        if (!c) {
            if (n >= max)
                continue;
            c = &out[n++];
            memset(c, 0, sizeof *c);
            c->package = pkg;
            c->die = die;
            c->core_id = core;
            c->l3 = l3;
        }
        if (c->ncpu < CT_MAX_SMT)
            c->cpu[c->ncpu++] = cpu;   /* cpus[] is ascending, so cpu[] stays ascending */
    }
    free(cpus);
    qsort(out, (size_t)n, sizeof *out, cmp_core);
    for (i = 0; i < n; i++)
        out[i].index = i;
    return n;
}

int ct_core_of_cpu(const ct_core *c, int n, int cpu)
{
    int i, j;
    for (i = 0; i < n; i++)
        for (j = 0; j < c[i].ncpu; j++)
            if (c[i].cpu[j] == cpu)
                return i;
    return -1;
}
