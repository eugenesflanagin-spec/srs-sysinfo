/* gpu_energy.h - SRS 4.2.1: the energy counter of an AMD graphics card (amdgpu gpu_metrics, field energy_accumulator).
 *
 * gpu_metrics is a binary file the amdgpu driver fills from the card's firmware (/sys/class/drm/cardN/device/gpu_metrics).
 * Its first 4 bytes say which struct follows: structure size (16 bits), format_revision, content_revision. The struct
 * layouts are the kernel's (drivers/gpu/drm/amd/include/kgd_pp_interface.h, gpu_metrics_vX_Y), the same generated table
 * GPU Top uses (gpu_top_metrics.inc). energy_accumulator is in the v1.x structs of graphics cards (v1.0: 32 bits, v1.1 -
 * v1.5: 64 bits); the APU structs (v2.x, v3.0) have none. A field the firmware does not fill is all ones (the driver sets
 * the whole struct to 0xFF first): 0xFFFFFFFF / 0xFFFFFFFFFFFFFFFF = not reported.
 *
 * RDNA4 (SMU 14.0.2 / 14.0.3) uses v1.3. Linux 7.4 copies the firmware's 32-bit EnergyAccumulator into the 64-bit field on
 * SMU 14.0.3 only, and only when the power firmware (PMFW) is 0x00685000 (104.80) or newer (smu_v14_0_2_ppt.c); otherwise
 * the field stays all ones. Validity is therefore judged on the value read, never on a version number. A
 * 32-bit firmware counter wraps around at 2^32 units even in the 64-bit field, so a value that went down by less than that
 * is a wrap (see GE_WRAP_UNITS); a counter seen above 2^32 is a true 64-bit one and never wraps in practice.
 *
 * Unit (a Ruling of 4.2.1, see docs/USER-GUIDE.md "Power & Cost"): 2^-16 J = 15.259 microjoules per count, the unit the
 * kernel states for energy_accumulator in the later layouts (v1.4 on: "Energy (15.259uJ (2^-16) units)") and AMD's PMFW
 * header for the same counter on Aldebaran. power_src.c checks it against the driver's own power reading and stops using
 * the counter when the two disagree.
 *
 * Plain file reads only: no ioctl, no SMU message, no write. A card that is runtime-suspended is never read (the caller
 * checks power/runtime_status first, as for every other GPU sensor).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_GPU_ENERGY_H
#define SRS_GPU_ENERGY_H

#include <stddef.h>

#define GE_UNIT_UJ    15.2587890625            /* microjoules per count (2^-16 J) */
#define GE_WRAP_UNITS 4294967296.0             /* a 32-bit firmware counter wraps here (2^32 counts = 65536 J) */

/* what a read gave */
enum {
    GE_OK,            /* raw holds the counter */
    GE_NO_FILE,       /* no gpu_metrics file, or it could not be read */
    GE_UNKNOWN,       /* a format / content revision SRS has no layout for (or a file shorter than its layout) */
    GE_NO_FIELD,      /* a layout without energy_accumulator (APU tables) */
    GE_NOT_REPORTED   /* all ones: the firmware does not report it (RDNA4 before PMFW 104.80) */
};

typedef struct {
    int st;                    /* GE_* */
    int fmt, cnt;              /* format_revision, content_revision (0 / 0 when the header could not be read) */
    int bits;                  /* 32 or 64: the size of the field in this layout */
    unsigned long long raw;    /* the counter in counts (GE_OK only) */
} ge_read_t;

/* decode a gpu_metrics blob; returns r->st */
int ge_decode(const unsigned char *buf, size_t len, ge_read_t *r);
/* read and decode the file at path (through plat_test_path, so a test's made-up /sys/class/drm works); returns r->st */
int ge_read(const char *path, ge_read_t *r);
/* the state in plain words: "used", "not reported by the card's firmware", ... */
const char *ge_state_text(int st);

#endif
