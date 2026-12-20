/* x3d_cache.h - the X3D V-Cache panel (SRS 4.3, stream F1): how many CCDs the CPU has, the cores and the L3 of each
 * (from the /sys cache topology), which CCD carries the stacked V-Cache (the one with the larger L3), and the kernel's
 * amd_x3d_mode setting ("cache" / "frequency") with what it means. Read only; nothing is written, no module is loaded.
 *
 * Facts taken from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the L3 rule of its
 * scripts/framework/ccd.sh and the amd_x3d_mode paths of its src/sysfs.c and src/daemon/modes.c. Facts only, no code.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_X3D_CACHE_H
#define SRS_X3D_CACHE_H

#include <stddef.h>

struct srs_out;
#define X3D_MAX_CCD 64                   /* x3d_info is about 6 KB (4.3 final review F6: was 16; two-socket EPYC X parts have 24) */
#define X3D_VCACHE_MIN_KB 65536          /* equal L3 of 64 MB or more on every CCD = V-Cache on all (x3d-toggle ccd.sh rule) */
typedef struct { int l3_id, ncores, nthreads, vcache; long long l3_kb; char cpus[64]; } x3d_ccd;
typedef struct {
    int nccd; x3d_ccd ccd[X3D_MAX_CCD];
    int more;                            /* 1 = the CPU has more L3 caches than X3D_MAX_CCD: nccd is "that many or more" */
    int sys_ok;                          /* <root>/sys/devices/system/cpu opened (nccd 0 then means "no L3", not "not readable") */
    int any_vcache, all_vcache;          /* any_vcache 0 = "no 3D V-Cache" */
    int mode_have;                       /* the amd_x3d_vcache driver's file exists */
    char mode[16];                       /* "cache" / "frequency" / "" */
    int driver_loaded;                   /* /sys/bus/platform/drivers/amd_x3d_vcache exists */
    int prefcore;                        /* amd-pstate preferred cores on: 1 / 0 / -1 not known */
} x3d_info;
int  x3d_read(x3d_info *x);              /* honours SRS_TEST_SYSFS_ROOT (SRS_TESTING=1) */
int  x3d_read_at(const char *root, x3d_info *x);
void x3d_render(struct srs_out *o, const x3d_info *x);   /* the [x3d] item body */
int  x3d_mode_value(char *out, size_t n);                /* for Boot Check: 0 = file missing */

/* "Run on" (SRS 4.3, stream F4): whole CPU / one CCD for the CPU and Cache & Memory benchmarks, on two-CCD chips only.
 * Only the benchmark's own threads are pinned, by the caller; these helpers read, they change nothing.
 * Offered only on a two-CCD AMD chip: exactly 2 L3 caches (x->nccd == 2) and /proc/cpuinfo, read under the same
 * SRS_TEST_SYSFS_ROOT rule as x3d_read, says AMD (vendor_id AuthenticAMD or "AMD" in the model name) and "cpu family" 25
 * or higher (Zen 3 = Ryzen 5000 and later: one L3 cache per CCD. Zen, Zen+ and Zen 2 are family 23 and have two L3 caches
 * in a CCD, so a one-CCD Ryzen 5 3600 shows 2 and a two-CCD Ryzen 9 3900X shows 4: no Run on there in 4.3 - final review
 * F1). Not on one-CCD chips, Intel / Arm CPUs with two L3s, Threadripper / EPYC (3 or more), or when cpuinfo cannot be
 * read. Known limit: a chip with two unlike L3 groups in one piece of silicon (Strix Point, family 26) is offered too.
 * x3d_run_choices: whole CPU first (ccd[0] = X3D_RUN_ALL, "whole CPU"), then CCD 0, CCD 1; returns how many it wrote
 *   (at most max), 0 when Run on is not offered (the choice is hidden). "(V-Cache)" follows ccd[i].vcache: only the
 *   CCD with the larger L3 of an X3D chip, both on a V-Cache-on-both chip, neither on a non-X3D chip.
 * x3d_run_parse: "all" -> *ccd = X3D_RUN_ALL (on any CPU); "ccd0" / "ccd1" -> 0 / 1 only where Run on is offered
 *   (no sign, no leading zero, nothing after); returns 0 = good, -1 = bad or not on this CPU (*ccd unchanged).
 *   X3D_RUN_ALL is also -1: test the return, never *ccd.
 * x3d_run_cpus: that CCD's online logical CPUs (X3D_RUN_ALL: every online CPU of every CCD), ascending, at most max;
 *   returns the count (0 = none / not a CCD of this CPU). Offline CPUs are left out (cpuN/online, read now, under the
 *   same SRS_TEST_SYSFS_ROOT rule as x3d_read). Whole CPU means "pin nothing": callers never gate a whole-CPU run on
 *   this count (it is 0 on a CPU whose L3 could not be read); a 0 for a chosen CCD means refuse the run.
 * x3d_run_label: "whole CPU", "CCD 0 (V-Cache)", "CCD 1". */
#define X3D_RUN_ALL (-1)
int  x3d_run_choices(const x3d_info *x, int *ccd, char label[][40], int max);  /* 0 when not a two-CCD AMD chip (choice hidden) */
int  x3d_run_parse(const char *arg, const x3d_info *x, int *ccd);  /* "all" / "ccd0" / "ccd1"; -1 = bad or not on this CPU */
int  x3d_run_cpus(const x3d_info *x, int ccd, int *cpus, int max);  /* that CCD's online logical CPUs; count */
void x3d_run_label(const x3d_info *x, int ccd, char *out, size_t n);  /* "whole CPU", "CCD 0 (V-Cache)", "CCD 1" */
/* why ccd0 / ccd1 is refused on this CPU, for the command line's sentence (0 = it is offered) */
enum { X3D_RUN_OFFERED, X3D_RUN_NO_L3, X3D_RUN_ONE_CCD, X3D_RUN_MANY_CCD, X3D_RUN_NOT_AMD, X3D_RUN_OLD_AMD };
int  x3d_run_why(const x3d_info *x);

#endif
