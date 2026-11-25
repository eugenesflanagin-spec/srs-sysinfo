/* burner_card.h - SRS Burner (GPU Tuning): read a graphics card's tuning state from the kernel's files, READ ONLY.
 * (srs-burnerd's writer, burnerd_write.c, uses this reader for its identity check and its read-back.)
 *
 * Shared by the window and command line (gpu_tune.c) and by SRS's GPU service srs-burnerd (srs_burnerd.c), so both
 * read the amdgpu OverDrive table and the power limit in exactly the same way. Nothing here writes anything, starts
 * a program, or links GLib / GTK: srs-burnerd is a small program of its own.
 *
 * Every path is given a "root" in front ("" = the real system). The window passes its test folder
 * (SRS_TEST_SYSFS_ROOT); srs-burnerd passes one only in its test build (see srs_burnerd.c).
 *
 * A card the kernel has powered down (runtime_status "suspended") is NOT read unless wake is set: reading its
 * OverDrive table or its sensors would wake it.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_CARD_H
#define BURNER_CARD_H

#include <limits.h>
#include <stddef.h>

#define BC_NONE INT_MIN             /* a number the card does not give */
#define BC_MAXGPU 8

enum { BC_OD_NONE = 0,              /* no OverDrive table (or the card was not read) */
       BC_OD_OFFSETS = 1,           /* a table SRS reads: a voltage offset; RDNA 4 a core clock offset, RDNA 3 the highest clock */
       BC_OD_OLDER = 2,             /* the older layout (clock and voltage points): recognised, not handled yet */
       BC_OD_UNREADABLE = -1 };     /* there, but this user may not read it */

typedef struct {
    char card[16], pci[16], driver[24];
    char hwmon[24];                 /* the card's hwmon folder name (hwmon4), "" = none */
    unsigned vendor_id, device_id, sub_vendor, sub_device, revision;
    const char *vendor;             /* "amd", "nvidia", "intel", "other" */
    int asleep;                     /* powered down by the kernel and wake not set: nothing below was read */
    int od;                         /* BC_OD_* */
    int vo_mv, sclk_off_mhz, mclk_max_mhz;   /* now on the card */
    int sclk_max_mhz;               /* RDNA 3: the highest core clock (it has no offset) */
    int r_vo[2], r_sclk[2], r_mclk[2];       /* the driver's own range (OD_RANGE) */
    int r_sclk_abs[2];              /* RDNA 3: the range of the highest core clock */
    int cap_w, cap_min_w, cap_max_w, cap_default_w;   /* power limit (hwmon), whole watts */
    long long cap_uw;               /* the power limit exactly as the driver gives it (microwatts); -1 = none */
    double edge_c, junction_c, power_w, clock_mhz, vddgfx_mv, fan_rpm;   /* live; -1 = not available */
} bc_card;

/* the cards under ROOT/sys/class/drm that have a PCI device, in card-number order; returns how many (at most max) */
int bc_cards(const char *root, bc_card *out, int max, int wake);
/* only the live readings of one card again (its sensors); nothing if it is asleep and wake is not set */
void bc_live(const char *root, bc_card *c, int wake);
/* LACT's service: its socket file is there and a process named lact / lactd* is alive */
int bc_lact_running(const char *root);
/* the OverDrive table text -> the fields of c (exposed for the parser tests) */
void bc_od_parse(bc_card *c, const char *text);
/* is s a PCI address in the kernel's form, such as 0000:03:00.0 (hex digits, lower or upper case) */
int bc_pci_ok(const char *s);

#endif
