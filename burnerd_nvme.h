/* burnerd_nvme.h - srs-burnerd's NVMe power-state read (SRS 4.2.2, protocol 1.10): nvme_ps_read. READ ONLY.
 *
 * One request, no fields: for each NVMe controller (/sys/class/nvme/nvmeN) the drive's CURRENT power state (Admin Get Features,
 * FID 0x02, current value) and that state's RATED maximum power from the controller's power-state table (Admin Identify, CNS 1;
 * cached per controller for the life of the daemon). The watts are the drive's own rating for the state, never a measurement.
 *
 * Only two admin commands can ever be sent: opcode 0x06 (Identify, CNS 1) and 0x0A (Get Features, FID 0x02). They all pass one
 * function (burnerd_nvme.c's bn_admin), which refuses every other command, and every other field, before any ioctl. No Set
 * Features, format, sanitize, firmware or APST change exists anywhere in the service. The kernel refuses Get Features to a process
 * without CAP_SYS_ADMIN, so srs-burnerd.service holds that one capability (4.2.2, the author's decision); with it the kernel would
 * let the service send ANY admin command (opening the device read-only does not limit that), so this allow-list is the boundary.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNERD_NVME_H
#define BURNERD_NVME_H

#define BN_MAX_CTRL 32              /* controllers answered at most */
#define BN_WAIT_MS 700              /* bn_nvme_read waits at most this long for the drives: inside the report item's 1 s
                                       (CHR_NVME_ITEM_WAIT_MS), so one slow drive never costs the others their rows (follow-up M-c) */
#define BN_PSD_BASE 2048            /* Identify Controller: power state descriptor 0 starts at this byte ... */
#define BN_PSD_SIZE 32              /* ... each one is 32 bytes ... */
#define BN_PSD_MAX 32               /* ... and there are at most 32 of them (states 0 .. 31) */
#define BN_NPSS_BYTE 263            /* Identify Controller: NPSS, the number of states minus one */

typedef struct {
    char ctrl[16];                  /* "nvme0" */
    int ps;                         /* the current power state (Get Features dword 0, bits 4:0) */
    int npss;                       /* the highest state the controller lists (states 0 .. npss) */
    double max_w;                   /* the state's rated maximum power in watts; < 0 = unknown (MP 0, or the state is beyond npss) */
    int nonop;                      /* 1 = a non-operational state (no I/O in it), 0 = operational, -1 = unknown (the state is beyond npss) */
    int ok;                         /* 1 = this controller answered; 0 = skipped, why says why */
    char why[96];
} bn_ps;

/* 1 only for the two admin opcodes this service ever issues: 0x06 (Identify) and 0x0A (Get Features) */
int bn_opcode_allowed(unsigned char opcode);

/* power state ps of an Identify Controller block (4096 bytes): 0 = *max_w (watts; -1 = MP is 0, unknown), *nonop and *npss are
   set; -1 = ps is beyond NPSS (or beyond the 32 entries, or negative): *npss is set, *max_w -1, *nonop 0. An entry is 32 bytes at
   byte 2048: MP = bytes 0-1 little-endian, byte 3 bit 0 = MXPS (1: MP in 0.0001 W, 0: in 0.01 W), bit 1 = NOPS */
int bn_psd_parse(const unsigned char *idctrl4096, int ps, double *max_w, int *nonop, int *npss);

/* the controllers under root + "/sys/class/nvme" (root "" = the real system), in number order, at most max: the number written to
   out. Only a controller whose transport is "pcie" and whose state is "live" is asked. Each one is asked by a reader thread of its
   own (Identify once per drive, then Get Features), opening root + "/dev/nvmeN" O_RDONLY; the call waits at most BN_WAIT_MS for
   them. A controller that cannot be asked (not live, not PCIe, no device node, an error from the drive), that is backed off (a
   command took longer than 1 s or failed: no command for 10 minutes, or until another drive takes its name) or whose reader is
   still waiting for the drive is returned with ok 0 and a short reason; the others are still answered. A reader that is still
   waiting is left to finish on its own, no second command is sent to that controller meanwhile, and later calls do not wait
   for it again; its late answer is returned once by the next call */
int bn_nvme_read(const char *root, bn_ps *out, int max);

#endif
