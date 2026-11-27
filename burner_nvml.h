/* burner_nvml.h - srs-burnerd's door to an NVIDIA card (SRS 3.0): NVIDIA's management library NVML (libnvidia-ml.so.1)
 * for the values and the changes, and the driver's NVAPI (libnvidia-api.so.1) to READ the voltage / clock curve.
 *
 * UNTESTED ON REAL HARDWARE: no NVIDIA card was ever used; every test runs against tests/nvml_stub.c. Please report
 * what you see on a real card.
 *
 * Both libraries are loaded at run time with dlopen, by their sonames only - never linked, never required to build or
 * to run SRS. They are opened ONLY for a card the service itself found under /sys/class/drm with vendor 0x10de and the
 * driver "nvidia", awake (bc_cards calls bn_fill through its hook): on a PC with no NVIDIA card nothing NVIDIA is ever
 * loaded (on AMD PCs libnvidia-ml.so.1 can be another program's stand-in - ZLUDA's, for example - which must never be
 * loaded). Absent NVML = the NVIDIA card says so plainly ("nv" -1 and why) and nothing else changes.
 *
 * Own prototypes and struct layouts for the few calls used (no NVIDIA header is needed to build); the layouts are
 * NVML's own (nvml.h: nvmlPciInfo_t v3, nvmlClockOffset_v1_t with NVML_STRUCT_VERSION(ClockOffset, 1)), checked with
 * _Static_assert. The curve's NVAPI calls are undocumented: their interface ids and struct sizes are taken, as facts,
 * from Tux Burner's service (gpu/nvapi.rs, GPL-3.0-or-later), and SRS resolves ONLY the read calls - the curve WRITE
 * interface is never asked for, so no code in SRS can change the curve.
 *
 * Checked before NVML is used (3.0 phase 11 triple check): the library file and its folder belong to root and only root
 * may change them, and the driver version NVML reports is the loaded nvidia kernel module's (/sys/module/nvidia/version);
 * otherwise it is closed again and the card says why ("nvml-unavailable"). These checks run AFTER dlopen: the library's
 * own start-up code has run by then. A failure to load or start NVML is kept for 5 s (not tried again for every question);
 * a library that failed a trust check is not loaded again until the service starts again.
 *
 * Never called: nvmlDeviceGetSerial (SRS keeps no serial numbers). The card's UUID is read only to tell, inside one
 * change, that NVML still answers for the same card; it is never written to a log, an answer or a file.
 *
 * Test build only (-DSRS_BURNERD_TEST, with SRS_TESTING=1): bn_configure names an absolute stand-in library instead
 * (SRS_BURNERD_TEST_NVML_LIB / SRS_BURNERD_TEST_NVAPI_LIB); with none named NOTHING is loaded - never the system's.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_NVML_H
#define BURNER_NVML_H

#include "burner_card.h"
#include "burner_nvplan.h"

#include <stddef.h>

/* once, at the service's start. test_build: only the given absolute paths are loaded (NULL = never load anything) */
void bn_configure(int test_build, const char *nvml_lib, const char *nvapi_lib);
/* (3.0 phase 11 triple check) root: in front of /sys/module/nvidia/version, whose driver version the loaded NVML must
   report ("" = the real system); owner_uid: who must own the library files and their folders (root; a test its own user) */
void bn_set_env(const char *root, long owner_uid);
/* the service's hook for bc_cards / bc_read_dirs: c's nv fields from NVML (c is an awake NVIDIA card). lost: called
   when NVML says the card was lost or needs a reset (the reset watch's quiet wait), may be NULL */
void bn_fill(bc_card *c);
extern void (*bn_lost)(const char *pci, const char *what);

/* one change: the card opened by its PCI address; NVML's PCI ids must be the kernel's (the request named those). 0 = open;
   -1 = not (*code, why) */
typedef struct bn_dev bn_dev;
int  bn_open(const bc_card *c, bn_dev **d, const char **code, char *why, size_t n);
/* right before every write: does NVML still answer for the same card (address, ids and UUID as at bn_open)? 1 = yes */
int  bn_same(bn_dev *d, int *lost, char *why, size_t n);
/* one step of a plan. 0 = NVML took it; else NVML's error number, err in words; *lost = the card was lost or needs a reset */
int  bn_do(bn_dev *d, const bn_op *op, int *lost, char *err, size_t n);
/* c's nv fields (and power limit) read again through the open card. 0 = read */
int  bn_reread(bn_dev *d, bc_card *c);
/* the card's default (factory) power limit as NVML reports it now, exactly (milliwatts). 0 = read */
int  bn_default_mw(bn_dev *d, long long *mw);
void bn_close(bn_dev *d);

/* the voltage / clock curve, READ only (NVAPI). shaped: 1 = its points carry offsets of their own that differ (another
   program shaped the curve), 0 = not, -1 = not known. Returns the number of points (at most max), -1 = not readable (why) */
typedef struct { int index, type, voltage_based; double clock_mhz, voltage_mv, base_clock_mhz, offset_mhz; } bn_vfpt;
#define BN_VF_MAX 255
int  bn_curve(const char *pci, bn_vfpt *pts, int max, int *shaped, char *why, size_t n);

#endif
