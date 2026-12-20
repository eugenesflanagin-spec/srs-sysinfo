/* aod.h - AMD's overclocking interface (AOD) detection (SRS 4.3, stream F3): whether the board's WMI device with GUID
 * 95F20B61-3D44-41F8-87E1-03CBF94C4E8F is present, whether a Linux driver is bound to it, and (once a driver shows
 * settings) their names. Read only: attributes are listed by name, never opened; no module is loaded, nothing is bound.
 * Shaped so a later "apply at the next start-up" option can be added once a driver is merged (not in 4.3).
 *
 * Pattern taken from x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the guard pattern of
 * its src/aod.c (check that the interface and its driver are there before anything else). Pattern only, no code.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_AOD_H
#define SRS_AOD_H

#include <stddef.h>

struct srs_out;
#define AOD_WMI_GUID "95F20B61-3D44-41F8-87E1-03CBF94C4E8F"
typedef struct { int present, driver_bound; char driver[32]; int nattr; char attr[32][48];
                 int more; } aod_info;   /* more: the driver shows more than the 32 settings kept ("32 or more") */
int  aod_read(aod_info *a);              /* /sys/bus/wmi/devices/<GUID>[-N], its driver link, attributes listed by name only */
void aod_line(const aod_info *a, char *out, size_t n);   /* "" when absent */

#endif
