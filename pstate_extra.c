/* pstate_extra.c - two amd-pstate extras for the CPU section (SRS 4.3, stream F5). See pstate_extra.h.
 *
 * Reads, never writes: amd-pstate's dynamic EPP switch and the per-core floor frequency, only when the kernel offers them.
 * Neither is in a released kernel (both come from public, unmerged patch series; the author's 7.4-rc7 kernel has neither),
 * so the shapes follow those patches and the tests use made-up /sys trees only:
 *   - "[PATCH v6 1/5] cpufreq/amd-pstate: Add dynamic energy performance preference" (M. Limonciello, March 2026): a global
 *     amd_pstate/dynamic_epp file, "enabled" / "disabled"; its documentation names cpufreq/policyX/dynamic_epp instead, so
 *     both are read ("1" / "0" are taken too).
 *   - "[PATCH v3 5/9] cpufreq/amd-pstate: Remove amd_dynamic_epp cmdline and dynamic_epp sysfs" (K Prateek Nayak, July
 *     2026): dynamic EPP becomes the value "dynamic" of energy_performance_preference (policy0's is read).
 *   - "[PATCH v4 06/12] amd-pstate: Add sysfs support for floor_freq and floor_count" (G. Shenoy, March 2026):
 *     cpufreq/policyN/amd_pstate_floor_freq, kHz as "%u\n" (cpuN/cpufreq/ is read when policyN/ has none).
 *
 * dyn_on: 1 on, 0 off, -1 the file is there but its value was not readable or not known. floor_cpu[] are logical CPU
 * numbers (a policy's affected_cpus, or N when that file is missing), ascending, one entry per CPU.
 *
 * Idea from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main), which reads both files in its
 * src/daemon/config.c, src/gtk4/pages/gui_cpu.c and src/gtk4/popups/popup_topology.c. Idea and file names only: the code
 * below is SRS's own, nothing was copied.
 *
 * Writes through the srs_out callbacks only and calls no so_*, plat_* or bench.c function, so the test links that use
 * only $(T43LIB) (tests/x3d_probe.c) still resolve. The test root follows plat_test_root's rule with its own copy.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "pstate_extra.h"
#include "sec.h"

#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PSE_MAX_POLICY 8192
#define PSE_MAX_KHZ 100000000L              /* 100 GHz: anything above is not a clock */

/* what to put in front of /sys: "" = this PC (not a test), the made-up root of a test (SRS_TESTING=1 and an absolute
   SRS_TEST_SYSFS_ROOT under 200 characters that is not "/" itself, plat_test_root), NULL = read nothing (SRS_TESTING=1
   without a usable root: a test never reads this PC, as bootcheck_collect.c's sys_root) */
static const char *pse_test_root(void)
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

/* a floor file's kHz; -1 = missing or not a clock */
static long read_khz(const char *path)
{
    char v[32], *e;
    unsigned long k;
    if (read_line(path, v, sizeof v) || !isdigit((unsigned char)v[0])) return -1;
    k = strtoul(v, &e, 10);
    if (*e || !k || k > (unsigned long)PSE_MAX_KHZ) return -1;
    return (long)k;
}

static int int_cmp(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

static void add_floor(pse_info *p, int cpu, long khz)
{
    int i;
    if (p->nfloor >= PSE_MAX_CPU) return;
    for (i = 0; i < p->nfloor; i++) if (p->floor_cpu[i] == cpu) return;   /* a CPU once */
    p->floor_cpu[p->nfloor] = cpu;
    p->floor_khz[p->nfloor] = khz;
    p->nfloor++;
}

/* the CPUs of one policy (affected_cpus: "0 1"), or n when the file is missing or empty */
static void add_policy(pse_info *p, const char *root, int n, long khz)
{
    char path[512];
    FILE *f;
    int c, got = 0;
    snprintf(path, sizeof path, "%s/sys/devices/system/cpu/cpufreq/policy%d/affected_cpus", root, n);
    if ((f = fopen(path, "r"))) {
        while (fscanf(f, "%d", &c) == 1)
            if (c >= 0 && c < PSE_MAX_POLICY * 16) { add_floor(p, c, khz); got = 1; }
        fclose(f);
    }
    if (!got) add_floor(p, n, khz);
}

int pse_read(pse_info *p)
{
    const char *root = pse_test_root();
    char path[512], v[64];
    DIR *d;
    struct dirent *e;
    int *pol = NULL, npol = 0, cap = 0, i;

    if (!p) return -1;
    memset(p, 0, sizeof *p);
    if (!root) return -1;   /* a test without a made-up root: nothing read, neither extra known */

    /* dynamic EPP: the global file, the documented per-policy file, then the rework's EPP value */
    {
        static const char *const where[] = { "amd_pstate/dynamic_epp", "cpufreq/policy0/dynamic_epp" };
        for (i = 0; i < 2 && !p->dyn_have; i++) {
            snprintf(path, sizeof path, "%s/sys/devices/system/cpu/%s", root, where[i]);
            if (access(path, F_OK)) continue;
            p->dyn_have = 1;
            if (read_line(path, v, sizeof v)) p->dyn_on = -1;
            else p->dyn_on = !strcmp(v, "enabled") || !strcmp(v, "1") ? 1 : !strcmp(v, "disabled") || !strcmp(v, "0") ? 0 : -1;
        }
        snprintf(path, sizeof path, "%s/sys/devices/system/cpu/cpufreq/policy0/energy_performance_preference", root);
        if (!read_line(path, v, sizeof v) && !strcmp(v, "dynamic")) { p->dyn_have = 1; p->dyn_on = 1; }
    }

    /* the floor frequency of every policy, in policy order */
    snprintf(path, sizeof path, "%s/sys/devices/system/cpu/cpufreq", root);
    if ((d = opendir(path))) {
        while ((e = readdir(d)) && npol < PSE_MAX_POLICY) {
            char *end;
            long n;
            if (strncmp(e->d_name, "policy", 6) || !isdigit((unsigned char)e->d_name[6])) continue;
            n = strtol(e->d_name + 6, &end, 10);
            if (*end || n < 0 || n >= PSE_MAX_POLICY * 16) continue;
            if (npol == cap) {
                int *q;
                cap = cap ? cap * 2 : 64;
                if (!(q = realloc(pol, (size_t)cap * sizeof *pol))) break;
                pol = q;
            }
            pol[npol++] = (int)n;
        }
        closedir(d);
    }
    if (npol) qsort(pol, (size_t)npol, sizeof *pol, int_cmp);
    for (i = 0; i < npol && p->nfloor < PSE_MAX_CPU; i++) {
        long khz;
        snprintf(path, sizeof path, "%s/sys/devices/system/cpu/cpufreq/policy%d/amd_pstate_floor_freq", root, pol[i]);
        if ((khz = read_khz(path)) < 0) {
            snprintf(path, sizeof path, "%s/sys/devices/system/cpu/cpu%d/cpufreq/amd_pstate_floor_freq", root, pol[i]);
            khz = read_khz(path);
        }
        if (khz > 0) add_policy(p, root, pol[i], khz);
    }
    free(pol);

    for (i = 1; i < p->nfloor; i++) {                  /* ascending CPU number (insertion sort, both arrays) */
        int c = p->floor_cpu[i], j;
        long k = p->floor_khz[i];
        for (j = i; j > 0 && p->floor_cpu[j - 1] > c; j--) { p->floor_cpu[j] = p->floor_cpu[j - 1]; p->floor_khz[j] = p->floor_khz[j - 1]; }
        p->floor_cpu[j] = c;
        p->floor_khz[j] = k;
    }
    return p->dyn_have || p->nfloor ? 0 : -1;
}

/* ---- the CPU section's lines ---- */

static long mhz_of(long khz) { return (khz + 500) / 1000; }

/* append s to b (size n) when it fits with room for " ..." after it; once it does not, " ..." ends the text: 0 = added */
static int put(char *b, size_t n, int *full, const char *s)
{
    size_t l = strlen(b), m = strlen(s);
    if (*full) return -1;
    if (l + m + sizeof " ..." > n) {
        if (l + sizeof " ..." <= n) memcpy(b + l, " ...", sizeof " ...");
        *full = 1;
        return -1;
    }
    memcpy(b + l, s, m + 1);
    return 0;
}

void pse_render(struct srs_out *o, const pse_info *p)
{
    char b[2048], piece[64];
    int i, j, n, full = 0, groups = 0;

    if (!o || !p || (!p->dyn_have && p->nfloor <= 0)) return;   /* neither offered by the kernel: nothing at all */
    if (p->dyn_have) {
        o->text(o, C_VALUE, 0, 0, p->dyn_on == 1 ? "Dynamic EPP (amd-pstate): on." : p->dyn_on == 0 ? "Dynamic EPP (amd-pstate): off."
                : "Dynamic EPP (amd-pstate): not readable.");
        o->par(o);
    }
    n = p->nfloor > PSE_MAX_CPU ? PSE_MAX_CPU : p->nfloor;
    if (n <= 0) return;

    for (i = 1; i < n && mhz_of(p->floor_khz[i]) == mhz_of(p->floor_khz[0]); i++) {}
    if (i == n) {
        snprintf(b, sizeof b, "Floor frequency (amd-pstate): %ld MHz on every core.", mhz_of(p->floor_khz[0]));
        o->text(o, C_VALUE, 0, 0, b);
        o->par(o);
        return;
    }

    /* mixed: each clock once, in the order of its first CPU, with that clock's CPUs as ranges ("0-1,3") */
    snprintf(b, sizeof b, "Floor frequency (amd-pstate), per core: ");
    for (i = 0; i < n && !full; i++) {
        long m = mhz_of(p->floor_khz[i]);
        int cnt = 0, first = 1;
        for (j = 0; j < i && mhz_of(p->floor_khz[j]) != m; j++) {}
        if (j < i) continue;                                    /* this clock was listed already */
        for (j = i; j < n; j++) if (mhz_of(p->floor_khz[j]) == m) cnt++;
        snprintf(piece, sizeof piece, "%s%ld MHz on %s ", groups++ ? "; " : "", m, cnt == 1 ? "CPU" : "CPUs");
        if (put(b, sizeof b, &full, piece)) break;
        for (j = i; j < n && !full; j++) {
            int k = j;
            if (mhz_of(p->floor_khz[j]) != m) continue;
            /* a range: the next CPUs of the same clock whose numbers follow on */
            while (k + 1 < n && p->floor_cpu[k + 1] == p->floor_cpu[k] + 1 && mhz_of(p->floor_khz[k + 1]) == m) k++;
            if (k > j) snprintf(piece, sizeof piece, "%s%d-%d", first ? "" : ",", p->floor_cpu[j], p->floor_cpu[k]);
            else snprintf(piece, sizeof piece, "%s%d", first ? "" : ",", p->floor_cpu[j]);
            first = 0;
            if (put(b, sizeof b, &full, piece)) break;
            j = k;
        }
    }
    if (!full) put(b, sizeof b, &full, ".");
    o->text(o, C_VALUE, 0, 0, b);
    o->par(o);
}
