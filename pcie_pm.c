/* pcie_pm.c - the PCIe power-saving summary (SRS 4.3, stream G2). See pcie_pm.h.
 *
 * Reads, never writes: /sys/bus/pci/devices/<dev>/power/control (runtime power management: "auto" = the kernel may power
 * the device down when idle, "on" = kept on), /sys/module/pcie_aspm/parameters/policy (the ASPM policy, the one in use in
 * brackets) and <dev>/link/ (the kernel's per-link ASPM files: l0s_aspm, l1_aspm, l1_1_aspm, l1_2_aspm, l1_1_pcipm,
 * l1_2_pcipm, clkpm; it hides them when the BIOS kept ASPM control, so the folder is then empty). Runtime PM (the device
 * sleeps) and ASPM (the link naps) are different savers and are worded apart.
 *
 * Idea from archmode (MIT, https://github.com/theofficalnoodles/ArchMode, by the ArchMode Contributors (theofficalnoodles)):
 * its get_aspm_status() counts "auto" against "on". Idea only, no code adapted.
 *
 * libc only: no so_*, plat_* or bench.c function (it is in $(T43LIB); A's Task 38 calls it from sec_os.c, the Power Usage
 * page from perf_view.c). The test root follows plat_test_root's rule with its own copy.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "pcie_pm.h"

#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* what to put in front of /sys: "" = this PC (not a test), the made-up root of a test (SRS_TESTING=1 and an absolute
   SRS_TEST_SYSFS_ROOT under 200 characters that is not "/" itself, plat_test_root), NULL = read nothing (SRS_TESTING=1
   without a usable root: a test never reads this PC, as bootcheck_collect.c's sys_root) */
static const char *pp_test_root(void)
{
    const char *t = getenv("SRS_TESTING"), *r = getenv("SRS_TEST_SYSFS_ROOT");
    char rp[PATH_MAX];
    if (!t || strcmp(t, "1")) return "";
    if (!r || r[0] != '/' || !r[1] || strlen(r) >= 200) return NULL;
    if (realpath(r, rp) && !strcmp(rp, "/")) return NULL;   /* "//", "/tmp/..": the real root, not a made-up one */
    return r;
}

/* first line of a small file, blanks at both ends cut off; 0 = read */
static int pp_line(const char *path, char *out, size_t n)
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

/* "[default] performance powersave" -> "default"; a value without brackets: its first word */
static void pp_bracketed(const char *v, char *out, size_t n)
{
    const char *a = strchr(v, '['), *b = a ? strchr(a, ']') : NULL;
    size_t l;
    if (!n) return;
    if (a && b) { a++; l = (size_t)(b - a); }
    else { a = v; l = strcspn(v, " \t"); }
    if (l >= n) l = n - 1;
    memcpy(out, a, l);
    out[l] = 0;
}

int pcie_pm_read(pcie_pm *p)
{
    static const char *const aspm[] = { "l0s_aspm", "l1_aspm", "l1_1_aspm", "l1_2_aspm", "l1_1_pcipm", "l1_2_pcipm", "clkpm", NULL };
    const char *root = pp_test_root();
    char dir[300], path[600], v[128];
    DIR *d;
    struct dirent *e;
    struct stat sb;
    memset(p, 0, sizeof *p);
    if (!root) return -1;   /* a test without a made-up root: nothing read, as a tree with no devices */
    snprintf(path, sizeof path, "%s/sys/module/pcie_aspm/parameters/policy", root);
    if (!pp_line(path, v, sizeof v) && v[0]) pp_bracketed(v, p->aspm_policy, sizeof p->aspm_policy);
    snprintf(dir, sizeof dir, "%s/sys/bus/pci/devices", root);
    if (!(d = opendir(dir))) return -1;
    while ((e = readdir(d))) {
        int k, any = 0;
        if (e->d_name[0] == '.') continue;
        if (strlen(dir) + strlen(e->d_name) + 32 > sizeof path) continue;
        p->ndev++;
        snprintf(path, sizeof path, "%s/%s/power/control", dir, e->d_name);
        if (!pp_line(path, v, sizeof v)) {
            if (!strcmp(v, "auto")) p->auto_pm++;
            else if (!strcmp(v, "on")) p->always_on++;
        }
        snprintf(path, sizeof path, "%s/%s/link", dir, e->d_name);
        if (stat(path, &sb) || !S_ISDIR(sb.st_mode)) continue;
        p->links++;
        for (k = 0; aspm[k]; k++) {
            snprintf(path, sizeof path, "%s/%s/link/%s", dir, e->d_name, aspm[k]);
            if (!stat(path, &sb) && S_ISREG(sb.st_mode)) { any = 1; break; }
        }
        if (!any) continue;
        p->link_files++;
        snprintf(path, sizeof path, "%s/%s/link/l1_aspm", dir, e->d_name);
        if (!pp_line(path, v, sizeof v) && !strcmp(v, "1")) p->l1_links++;
    }
    closedir(d);
    return p->ndev;
}

void pcie_pm_line(const pcie_pm *p, char *out, size_t n)
{
    size_t l;
    if (!n) return;
    out[0] = 0;
    if (!p || p->ndev <= 0) return;
    snprintf(out, n, "PCIe devices allowed to power down when idle: %d of %d (runtime power management)", p->auto_pm, p->ndev);
    l = strlen(out);
    if (p->aspm_policy[0] && l < n) l += (size_t)snprintf(out + l, n - l, "; kernel ASPM policy: %s", p->aspm_policy);
    if (l < n) l += (size_t)snprintf(out + l, n - l, ".");
    if (l >= n) return;
    if (p->links > 0 && p->link_files == 0)
        snprintf(out + l, n - l, " The links show no ASPM files, which usually means the BIOS kept ASPM control.");
    else if (p->link_files > 0)
        snprintf(out + l, n - l, " Links using ASPM L1 power saving: %d of the %d that show their ASPM state.", p->l1_links, p->link_files);
}
