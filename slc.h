/* slc.h - the SLC cache test's pure logic (SRS 4.2 A): the safety plan, the online knee / drop detector, the HMPRE and
   HMB-log parsers, the "Drive memory (DRAM)" text and the btrfs member scan. No I/O except the member scan's directory read.

   SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SLC_H
#define SLC_H
#include <stddef.h>

#define SLC_MARGIN_FRAC 0.05      /* keep 5 % of the file system free at all times, */
#define SLC_MARGIN_MIN_B 20e9     /* but at least 20 GB */
#define SLC_MARGIN_MAX_B 50e9     /* and at most 50 GB (owner, 2026-12-14: was max(10 %, 20 GB)) */
#define SLC_CAP_B 512e9           /* never write more than 512 GB */
#define SLC_MIN_B 4e9             /* less than 4 GB to write: not started (test hook SRS_TEST_SLC_MAX_MB lifts it) */
#define SLC_DROP_FRAC 0.60        /* the drop: below 60 % of the cache speed ... */
#define SLC_DROP_SECS 15          /* ... for 15 s in a row */
#define SLC_REF_WIN 5             /* cache speed reference = best 5-second average so far */
#define SLC_SMOOTH 3              /* "below" is judged on the trailing 3-second average */
#define SLC_MAXS 7200             /* samples kept (2 h at 1 per second) */

typedef struct { double fs_b, free_b, used_b, margin_b, write_b, used_pct; } slc_plan;
/* 1 = may run, 0 = refused (why: plain reason with the numbers). user_max_b 0 = no own limit; min_b = SLC_MIN_B normally */
int slc_plan_make(double fs_b, double free_b, double used_b, double user_max_b, double min_b, slc_plan *p, char *why, size_t wn);

typedef struct {
    int n, found, knee, below;      /* knee = index of the first sample of the drop */
    double ref;                     /* best SLC_REF_WIN-sample average so far, MB/s */
    double mbs[SLC_MAXS], gb[SLC_MAXS];   /* per second: speed MB/s, total GB written at the END of that second */
} slc_knee;
void slc_knee_init(slc_knee *k);
int  slc_knee_add(slc_knee *k, double mbs, double gb_total);   /* 0 go on, 1 the drop is found now (stop), 2 SLC_MAXS reached (stop; sample not kept) */
/* found: cache_gb = gb[knee-1] (0 when knee == 0), cache_mbs = mean(mbs[0..knee)), after_mbs = mean(mbs[knee..n));
   not found: cache_gb = -1, cache_mbs = mean of all, after_mbs = -1 */
void slc_knee_result(const slc_knee *k, double *cache_gb, double *cache_mbs, double *after_mbs);

/* the real run's free-space rule, once per second (fix round 1). done_b = bytes on the drive, next_b = the writer's next
   offset (done + in flight), held_now = the writer has nothing in flight and waits on its limit, held_seen = it waited at
   some point in this second, free_b = free space now. *limit = the writer's new limit, min(write_b, done + free - margin),
   raised as well as lowered and never below done. *use_sample = 0 when held_seen: an idle writer's second says nothing
   about the drive's speed and must never reach the drop detector. Returns SLC_SP_GO, SLC_SP_LIMIT (held and it cannot
   write another SLC_IO_B while free space is still >= the margin: it wrote the most it may), SLC_SP_LOW (free < margin,
   or not a number). */
#define SLC_IO_B 1048576.0         /* one write request (1 MiB) */
enum { SLC_SP_GO, SLC_SP_LIMIT, SLC_SP_LOW };
int slc_space_step(double done_b, double next_b, int held_now, int held_seen, double free_b, double margin_b, double write_b,
                   double *limit, int *use_sample);

long slc_parse_hmpre(const char *idctrl_text);                     /* "hmpre     : 16384" -> 16384; -1 = no such line */
long slc_parse_hmb_log(const char *dmesg_text, const char *ctrl);  /* "nvme nvme1: allocated 40 MiB host memory buffer" -> 40 (last match); -1 */
/* the "Drive memory (DRAM)" value; nvme = 1 for an NVMe drive */
void slc_dram_line(int nvme, long hmpre, long hmb_log_mib, char *out, size_t n);
/* btrfs: the devices of the file system that has DEVNAME ("nvme0n1p2") under <btrfs_sysfs>/<fsid>/devices/; returns the
   count (0 = not found), names sorted */
int  slc_btrfs_members(const char *btrfs_sysfs, const char *devname, char (*out)[64], int max);
#endif
