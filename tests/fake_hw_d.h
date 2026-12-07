/* tests/fake_hw_d.h - the made-up cpufreq tree of chain D's fake hardware (Task 4). Test code only.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_FAKE_HW_D_H
#define SRS_FAKE_HW_D_H

typedef struct {
    int ncore;                                  /* cores; CPUs i and i + ncore are core i's two threads */
    const char *driver, *mode, *governor, *epp, *epp_avail;   /* NULL epp = no EPP file (passive); NULL epp_avail = the kernel's text */
    long nominal_khz;                           /* fake_nominal_khz: the top with boost off (acpi_cppc/nominal_freq, in MHz) */
    long max_khz;                               /* amd_pstate_max_freq: the top with boost on */
    long floor_khz, lowest_nl_khz;              /* cpuinfo_min_freq, amd_pstate_lowest_nonlinear_freq */
    long req_max_khz, req_min_khz;              /* what user space asked for last (scaling_max_freq / scaling_min_freq start); min 0 = no request */
    int boost;
} fake_cpufreq_cfg;

void fake_cpufreq_defaults(fake_cpufreq_cfg *c);   /* this PC's values: 8 cores, amd-pstate-epp, active, performance, ... */
int  fake_cpufreq_build(const char *root, const fake_cpufreq_cfg *c);   /* 0 = built */
int  fake_cpufreq_put(const char *root, const char *rel, const char *text);   /* rel = under sys/devices/system/cpu/; creates it */
int  fake_cpufreq_symlink(const char *root, const char *rel, const char *target);   /* rel = the link; remove the file first */
int  fake_cpufreq_rename(const char *root, const char *from, const char *to);
int  fake_cpufreq_rm(const char *root, const char *rel);
#endif
