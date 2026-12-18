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
 * Unit: 2^-16 J = 15.259 microjoules per count is the unit AMD documents for data-centre cards (the kernel's comment for
 * energy_accumulator on MI-series SMU 13.0.6 / 13.0.12 / 15.0.8, and AMD's PMFW header on Aldebaran). For consumer cards
 * (RDNA4, SMU 14.0.2 / 14.0.3) Linux 7.4 copies the firmware's 32-bit EnergyAccumulator with NO documented unit, and on the
 * author's RX 9070 XT the counter did not follow the card's reported power at 2^-16 J (nor at any one constant unit at
 * idle). So the counter is used only after the plausibility check below (ge_check_*): Power & Cost (power_src.c) and the
 * sensor log (sensor_log_src.c) both run it and never show watts from a counter that has not passed it.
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

/* the plausibility check (4.2.1): the counter's joules must be GE_CHECK_LO - GE_CHECK_HI times the sampled power's
   (power1_average) over the last GE_CHECK_S seconds in which the card's sampled power was GE_CHECK_W or more. A wrong unit
   is off by 1000 or more; the counter may include more of the card than the sampled power does, hence the width.
   (Fable review of 4.2.1, finding 3) A sliding window: time below GE_CHECK_W is left out (it would let an idle stretch
   decide for a later load), only the last GE_CHECK_S seconds count, and the comparison goes on after a pass - a counter
   that leaves the band is not used again until a later window agrees. A counter is never used before its first full
   window has agreed */
#define GE_CHECK_S  20.0
#define GE_CHECK_W  5.0
#define GE_CHECK_LO 0.5
#define GE_CHECK_HI 2.0
/* intervals kept: at 1 s reads 20 fill the window, at 0.25 s 80. When the ring is full the two oldest become one, and
   with spans shorter than about 0.16 s (128 of them under 20 s) the merged oldest interval keeps growing, so the window
   stops sliding and the check no longer follows the last 20 s. Today's callers never go below 0.25 s (the Performance
   view's fastest refresh; the sensor log's shortest interval is 0.5 s, Power & Cost's 1 s), so the ring always holds 20 s.
   A caller with shorter spans must add them up to 0.25 s or more first (or GE_CHECK_N must grow) - R2 review N3 */
#define GE_CHECK_N  128
typedef struct {
    int st;                    /* 0 = no full window yet (not used), 1 = the last window agreed (used), -1 = it did not */
    int passes, fails;         /* how many times the verdict became 1, and -1 (a counter that agreed, then left the band: both) */
    double cj, sj, t;          /* the window's sums: the counter's joules, the sampled power's joules, its seconds */
    double ratio;              /* counter / sampled over the last full window (NAN before the first) */
    int head, n;               /* the window's intervals (a ring) */
    double wc[GE_CHECK_N], ws[GE_CHECK_N], wt[GE_CHECK_N];
} ge_check_t;
void ge_check_init(ge_check_t *k);
/* one interval of span seconds in which the counter gave counter_w watts and the sampled power was sampled_w (NAN = no
   reading: the interval is not counted; below GE_CHECK_W: not counted either). Returns k->st. span is expected to be
   0.25 s or more (see GE_CHECK_N: shorter spans make the window stop sliding; nothing clamps or asserts it) */
int ge_check_add(ge_check_t *k, double counter_w, double sampled_w, double span);
/* (finding 9) an interval in which a 32-bit counter seems to have wrapped around: a counter that restarted (a GPU reset, a
   resume) just below 2^32 looks the same. Plausible only when its watts are GE_CHECK_LO - GE_CHECK_HI times the sampled
   power (NAN: no sampled power, not plausible). Such an interval never feeds the check, and is used only when plausible */
int ge_wrap_plausible(double counter_w, double sampled_w);

/* decode a gpu_metrics blob; returns r->st */
int ge_decode(const unsigned char *buf, size_t len, ge_read_t *r);
/* read and decode the file at path (through plat_test_path, so a test's made-up /sys/class/drm works); returns r->st */
int ge_read(const char *path, ge_read_t *r);
/* the state in plain words: "used", "not reported by the card's firmware", ... */
const char *ge_state_text(int st);

#endif
