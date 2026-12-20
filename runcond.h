/* runcond.h - SRS 4.3 stream G (design §14 G1): the run conditions of a benchmark - the software settings it ran under
 * (CPU driver and governor, EPP, boost, the CPU clock range, the tuned profile, the sched_ext scheduler, THP and, for a storage
 * run, the drive's I/O scheduler) as one line, a warning, a history token and a then / now difference. Read-only: every value
 * comes from a world-readable file under /sys or /etc; no program is run, nothing is written.
 *
 * Idea (no code) from archmode by the ArchMode Contributors (theofficalnoodles), MIT licence,
 * https://github.com/theofficalnoodles/ArchMode: recording run conditions with benchmark results.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_RUNCOND_H
#define SRS_RUNCOND_H

#include <stddef.h>

typedef struct {
    int ok; char driver[24], governor[24], epp[32]; int epp_cpus, ncpu;   /* EPP: the common value and on how many CPUs */
    int boost;                                    /* 1 on, 0 off, -1 not known */
    int intel_turbo;                              /* 1 = this PC has intel_pstate/no_turbo (the token's "intel=1"): boost
                                                     off is then "turbo off, or a CPU without turbo" - the kernel shows
                                                     the same 1 for both - and the warning says so */
    long min_khz, max_khz, hw_min_khz, hw_max_khz;   /* the lowest of scaling_min, the highest of scaling_max; cpuinfo range */
    char tuned[48], sched[48], thp[16], iosched[24];  /* "" = none / not known */
    long long t_ms;
} rc_info;

int  rc_read(rc_info *c, const char *blockdev);   /* blockdev "nvme0n1" for storage runs, else NULL; SRS_TEST_SYSFS_ROOT aware */
void rc_capture(const char *blockdev);            /* at run start: keeps a process-wide copy */
int  rc_last(rc_info *c);                         /* that copy if captured in the last 6 h of this process; 0 = none */
void rc_line(const rc_info *c, char *out, size_t n);     /* "Run conditions: amd-pstate active, EPP performance on 16 of 16
                                                            CPUs, boost on, CPU clock range 426-5053 MHz, tuned cachyos-gaming,
                                                            scheduler scx_lavd, THP always" (+ ", I/O scheduler adios") */
int  rc_warning(const rc_info *c, char *out, size_t n);  /* 1 = a line, only for what can lower a result: boost off (on
                                                            Intel worded as a fact: turbo off, or a CPU without it) /
                                                            governor powersave (no EPP in use) / highest capped more than
                                                            1 % below the CPU's top; a clock pinned at full speed: none */
void rc_encode(const rc_info *c, char *out, size_t n);   /* one token, no spaces or tabs: "gov=performance;epp=performance;
                                                            boost=1;min=426;max=5053;hwmax=5053;tuned=cachyos-gaming;sched=
                                                            scx_lavd;thp=always;io=-" ("-" = not known; ";intel=1" after
                                                            it on a PC with intel_pstate/no_turbo). Give it at least
                                                            320 bytes: a token that does not fit whole is "-" ("" when
                                                            n < 2), never a cut one; nothing known (ok 0) is "-" too */
int  rc_decode(const char *s, rc_info *c);        /* 0 ok; "-" or garbage → -1 */
int  rc_diff(const rc_info *then, const rc_info *now, char *out, size_t n);   /* "tuned profile powersave → throughput-
                                                            performance; boost off → on"; number of differences */

#endif
