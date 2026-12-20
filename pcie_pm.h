/* pcie_pm.h - the PCIe power-saving summary (SRS 4.3, stream G2): how many PCI devices the kernel may power down when they
 * are idle (runtime power management, <dev>/power/control = "auto") against those kept on ("on"), the kernel's ASPM policy,
 * and, where the kernel shows it, which links use ASPM L1. Runtime PM (the device sleeps) and ASPM (the link naps) are two
 * different savers; the wording keeps them apart. Read only: nothing under /sys is written.
 *
 * Idea from archmode (MIT, https://github.com/theofficalnoodles/ArchMode, by the ArchMode Contributors (theofficalnoodles)):
 * its get_aspm_status() counts "auto" against "on". Idea only, no code adapted.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_PCIE_PM_H
#define SRS_PCIE_PM_H

#include <stddef.h>

struct srs_out;
/* ndev        devices under /sys/bus/pci/devices
   auto_pm     of those, power/control reads "auto" (may be powered down when idle)
   always_on   of those, power/control reads "on"
   aspm_policy the bracketed word of /sys/module/pcie_aspm/parameters/policy ("default"); "" when the file is missing
   links       devices with a link/ folder (the kernel's per-link ASPM group)
   link_files  of those, folders that show at least one ASPM file (l0s_aspm, l1_aspm, l1_1_aspm, l1_2_aspm, l1_1_pcipm,
               l1_2_pcipm, clkpm). The kernel hides them when the BIOS kept ASPM control, so the folders are then empty
   l1_links    of those, link/l1_aspm reads "1" */
typedef struct { int ndev, auto_pm, always_on; char aspm_policy[32]; int link_files, l1_links, links; } pcie_pm;
int  pcie_pm_read(pcie_pm *p);           /* /sys/bus/pci/devices/<dev>/power/control, /sys/module/pcie_aspm/parameters/
                                            policy, <dev>/link/l1_aspm etc.; SRS_TEST_SYSFS_ROOT aware.
                                            Returns ndev (0 or more), -1 when /sys/bus/pci/devices cannot be opened */
void pcie_pm_line(const pcie_pm *p, char *out, size_t n);   /* "PCIe devices allowed to power down when idle: 29 of 56
                                            (runtime power management); kernel ASPM policy: default. The links show no ASPM
                                            files, which usually means the BIOS kept ASPM control." "" when ndev is 0 */

#endif
