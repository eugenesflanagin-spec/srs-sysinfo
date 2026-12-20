/* pstate_extra.h - two amd-pstate extras for the CPU section (SRS 4.3, stream F5): whether the driver's dynamic EPP is on,
 * and the per-core floor frequency (amd_pstate_floor_freq). Read only, and only when the kernel offers them: neither is in
 * a released kernel yet (both are public patch series), so on most PCs nothing is shown at all.
 *
 * Where the files are (public sources, checked 2026-12-19):
 *   dynamic_epp: /sys/devices/system/cpu/amd_pstate/dynamic_epp ("enabled" / "disabled"), or the patch's documented
 *     cpufreq/policy0/dynamic_epp; a later rework drops the file and makes "dynamic" a value of
 *     energy_performance_preference - all three forms are read.
 *   amd_pstate_floor_freq: cpufreq/policyN/amd_pstate_floor_freq (kHz, "%u\n"), or cpuN/cpufreq/ (the same folder on real
 *     kernels); policyN/affected_cpus names the CPUs of a policy.
 * dyn_on: 1 on, 0 off, -1 the file is there but its value is not readable or not known (shown as "not readable") - test
 * dyn_on == 1, not dyn_on. floor_cpu[] are logical CPU numbers, ascending, one entry each.
 *
 * Idea from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main), which reads both files in its
 * src/daemon/config.c, src/gtk4/pages/gui_cpu.c and src/gtk4/popups/popup_topology.c. Idea and file names only, no code.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_PSTATE_EXTRA_H
#define SRS_PSTATE_EXTRA_H

struct srs_out;
#define PSE_MAX_CPU 1024
typedef struct { int dyn_have, dyn_on; int nfloor; int floor_cpu[PSE_MAX_CPU]; long floor_khz[PSE_MAX_CPU]; } pse_info;
int  pse_read(pse_info *p);              /* honours SRS_TEST_SYSFS_ROOT (SRS_TESTING=1) */
void pse_render(struct srs_out *o, const pse_info *p);   /* writes nothing when neither file exists */

#endif
