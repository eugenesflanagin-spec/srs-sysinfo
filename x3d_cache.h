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
#define X3D_MAX_CCD 16
#define X3D_VCACHE_MIN_KB 65536          /* equal L3 of 64 MB or more on every CCD = V-Cache on all (x3d-toggle ccd.sh rule) */
typedef struct { int l3_id, ncores, nthreads, vcache; long long l3_kb; char cpus[64]; } x3d_ccd;
typedef struct {
    int nccd; x3d_ccd ccd[X3D_MAX_CCD];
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

#endif
