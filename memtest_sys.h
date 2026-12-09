/* memtest_sys.h - Memory Test (SRS 4.0): system facts, memory sizing (spec 10.2), the desktop safety net (10.3), EDAC and
 * the other read-only readers the engine and the controller use. Pure decisions plus readers; nothing here writes to /sys,
 * /proc or any register, and nothing loads memory.
 *
 * Every path goes through the test root: SRS_TEST_SYSFS_ROOT, honoured only with SRS_TESTING=1 (as cpu_topo.c and
 * cycler.c). Two more test hooks, also only with SRS_TESTING=1: SRS_TEST_MEMTEST_MEMAVAIL=<file> (one number, kB, read
 * again at every sample) and SRS_TEST_MEMTEST_PSI=<file> (in /proc/pressure/memory format). SRS_TEST_MEMTEST_MB overrides
 * the tested total; granularity and minimum area then become 1 MiB.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MEMTEST_SYS_H
#define SRS_MEMTEST_SYS_H

#include <stddef.h>
#include "mce_watch.h"

#define MTEST_MAX_WORKERS 256                    /* = MTK_MAX_W (Task 6): the size of the engine's ALLOC CPU list */
#define MTEST_LLC_FALLBACK (1ULL << 30)          /* used when the last-level cache size cannot be read: 1 GiB, so the
                                                    engine flushes as much as it can (memtest_algo.c: an LLC of 0 = flush all) */

typedef struct {
    long avail_mib, total_mib, profile_headroom_mib, per_worker_max_mib, gran_mib, user_total_mib, user_per_worker_mib;
    int workers_asked, ncpu_allowed, leave_one;
} mtest_size_in;
/* avail_mib = MemAvailable, total_mib = MemTotal (installed RAM); per_worker_max_mib 0 = no cap; gran_mib 0 = 16;
   user_total_mib / user_per_worker_mib 0 = automatic (user_per_worker x workers when only that is set);
   workers_asked 0 = automatic (all allowed CPUs); leave_one = leave one thread for the desktop */
typedef struct {
    int workers; long per_mib, total_mib, headroom_mib;
    int refuse; char why[200];               /* refuse: memory out of range */
    int warn_n; char warn[8][200];           /* < 50 % of RAM, more than auto, workers clamped ... (plain sentences) */
} mtest_size_out;
void mtest_size(const mtest_size_in *in, mtest_size_out *out);

/* the safety net, one decision per one-second sample. mtest_guard_init sets start_mib = now_mib = the total tested at the
   start (a state never set up stops at its first trigger); a SHRINK gives back one worker area of per_mib, which the call
   subtracts from now_mib. STOP when that would leave less than 25 % of start_mib; the state is then left as it was.
   An unreadable MemAvailable (avail_mib < 0) is not a trigger by itself (the pressure still counts), but it is recorded:
   `unreadable` counts the misses in a row, `unreadable_seen` all of them (the record shows it), and the
   MTEST_GUARD_UNREADABLE_MAX-th miss in a row (5 samples = 5 s) is a STOP: the desktop cannot be protected blind.
   why holds the reason of the last STOP. */
#define MTEST_GUARD_UNREADABLE_MAX 5
enum { MTG_OK, MTG_SHRINK, MTG_STOP };
typedef struct { int shrinking; long start_mib, now_mib; int unreadable, unreadable_seen; char why[120]; } mtest_guard_st;
void mtest_guard_init(mtest_guard_st *g, long start_mib);
int  mtest_guard(mtest_guard_st *g, long avail_mib, double psi_full_avg10, long per_mib);

/* One kernel-log sample: mce_poll and, right after it, mce_memfail (its queue is replaced at every poll, so it is drained
   here, all 32 of it). log_lost = mce_lost, mf_lost = mce_memfail_lost (running totals: lines that never reached SRS).
   0 ok, -1 no watch. */
typedef struct {
    int nev; mce_event ev[32];
    int nmf; unsigned long long pfn[32]; long long t_us[32];
    int log_lost, mf_lost;
} mtest_mce_sample;
int  mtest_mce_poll(mce_watch *w, mtest_mce_sample *s);

#define MTEST_EDAC_MAX 64                     /* modules watched; more are counted in total (the verdict names them) */
typedef struct {
    int present, n, total;                    /* n watched (<= MTEST_EDAC_MAX), total found at the baseline */
    char label[MTEST_EDAC_MAX][64]; long ce0[MTEST_EDAC_MAX], ue0[MTEST_EDAC_MAX], ce[MTEST_EDAC_MAX], ue[MTEST_EDAC_MAX];
    int lost; char why[160];                  /* fail-closed: set by a non-baseline read that could not read the folder or a
                                                 counter, or saw a count below its baseline (why names it); kept until the
                                                 next baseline */
} mtest_edac;
/* mc<N>/dimm<M>/{dimm_label,dimm_ce_count,dimm_ue_count}. baseline 1: reads the list and sets ce0/ue0 = ce/ue; baseline 0:
   reads ce/ue again (the same DIMM order). present = 0 when no mc* directory exists at the baseline. Returns 1 when a
   count rose since the baseline. Fail-closed (fix round 1): an unreadable counter is never read as 0; a non-baseline read
   that cannot read the folder or a counter, finds fewer modules, or sees a count below its baseline sets lost + why.
   Modules past MTEST_EDAC_MAX are counted in total and not watched. */
int  mtest_edac_read(mtest_edac *e, int baseline);

long mtest_memavail_mib(void); long mtest_memtotal_mib(void);   /* -1 = not readable */
int  mtest_psi_full10(double *v);                          /* 0 ok, -1 not readable */
/* The last-level cache: the largest cache/index<N>/size of cpu0. NEVER 0: when it cannot be read, *fallback is set to 1
   and MTEST_LLC_FALLBACK is returned (the run record says so). */
unsigned long long mtest_llc_read(int *fallback);
unsigned long long mtest_llc_bytes(void);                  /* the same, without the flag; never 0 */
int  mtest_dimm_count(void);                               /* spd5118 sensors (one per DIMM), -1 = no sensor folder */
int  mtest_dimm_temp_c(void);                              /* the hottest spd5118 sensor, -1 = no sensor */
int  mtest_on_battery(void);
int  mtest_heavy_programs(char (*lines)[120], int max);    /* "qemu-system-x86 (6.2 GB)" ... the top 5, biggest first */
/* physical core first, then siblings, filtered by this process's affinity. A made-up topology (test root) is never
   filtered by the real affinity. Neither readable: CPUs 0..sysconf(_SC_NPROCESSORS_ONLN)-1; 0 = no CPU could be found
   (the caller refuses). Test hook: SRS_TEST_MEMTEST_NOAFFINITY=1 makes the affinity read fail. */
int  mtest_cpus_allowed(int *cpus, int max);
void mtest_cpu_line(char *b, size_t n);
void mtest_timings_line(char *b, size_t n);                /* "" when not read */
int  mtest_child_mem(int pid, long *swap_kb, long *lck_kb, int *huge_pct);   /* 0 ok, -1 not readable */
/* the newest "cachemem" row of bench-history.tsv that is not STOPPED and has "mem R W C lat" with C > 0: the copy
   figure in bytes/s (MB = 1e6). 0 = found, -1 = none (callers use 67e9) */
int  mtest_ref_bw(double *bytes_s);

#endif
