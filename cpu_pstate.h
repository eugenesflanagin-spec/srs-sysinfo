/* cpu_pstate.h - the kernel's amd_pstate / cpufreq files that SRS 4.0 reads and (in srs-burnerd only) writes: the global
 * boost switch, the energy performance preference (EPP) and each core's highest clock (scaling_max_freq).
 *
 * Two files, split on purpose (M14):
 *   cpu_pstate.c   the reads, the expect rule and the match rule. Linked into the client (srs-gui, sysreport-search) and
 *                  into srs-burnerd. The files are world-readable.
 *   cpu_pstate_w.c the three writers (cpw_ps_set_*). Linked into srs-burnerd and its test builds ONLY. "No write in the GUI
 *                  or the command line process" rests on this link, not on discipline: tests/never-list-test.sh checks the
 *                  nm of srs-gui and sysreport-search (no cpw_ps_set_ symbol) and the Makefile lines.
 *
 * "Core N" is the N of cpu_topo (0-based). Both SMT siblings of a core have a policy of their own (amd_pstate makes one
 * policy per CPU thread); a highest-clock write goes to both, an EPP write to every policy, a boost write to the one global
 * file (the kernel then visits every policy).
 *
 * The rules follow the Linux kernel source (v7.4-rc5; the owner's ruling: where the research note's Part B and the source
 * differ, the source wins; checked in a v7.4-rc5 tree): drivers/cpufreq/cpufreq.c (boost, scaling_max_freq), drivers/cpufreq/amd-pstate.c (EPP, boost).
 *   boost    "0" / "1" to cpufreq/boost. 0 sets every policy's cpuinfo_max_freq to the nominal clock at once; 1 sets it to
 *            amd_pstate_max_freq at once, but the scaling_max_freq / scaling_min_freq of the policies catch up LATER (a
 *            work queue), so a read right after the write can still show the boost-off values.
 *   max      scaling_max_freq shows clamp(request, cpuinfo_min_freq, cpuinfo_max_freq). The kernel keeps the REQUEST, so a
 *            max clock above the boost-off ceiling is accepted, reads as the ceiling, and comes back after boost 1. A max
 *            below scaling_min_freq pulls the shown minimum down to it.
 *   epp      under the performance governor any EPP but "performance" is EBUSY (research B.2).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_PSTATE_H
#define SRS_CPU_PSTATE_H

#include <stddef.h>

#include "cpu_topo.h"

#define CPW_EPP_MAX 32
#define CPW_MAX_TOL_KHZ 1000   /* R-6: a highest clock matches within +-1000 kHz */
#define CPW_MAX_POLICY 15      /* the service unit grants policy0 .. policy15 only (R-14: one Raphael CCD, 8 cores, 16 threads) */

typedef struct {
    int ok; char why[240];                      /* ok = amd-pstate-epp in active mode, files readable, siblings agree */
    int usable;                                 /* ok without the sibling check: the driver, the mode and the files are right (a return may
                                                   still write when a core's threads disagree: the write is the repair) */
    char driver[32], governor[24], mode[12];
    int boost;                                  /* 0/1, -1 = no file */
    char epp[CPW_EPP_MAX], epp_avail[160];
    int epp_locked; char epp_why[120];
    int n, core[CT_MAX_CORES];
    long max_khz[CT_MAX_CORES], min_khz[CT_MAX_CORES], top_khz[CT_MAX_CORES];   /* scaling_max_freq; amd_pstate_lowest_nonlinear_freq; cpuinfo_max_freq */
    /* the rest is for the expect rule (all 0 / unknown when the file is missing) */
    long floor_khz[CT_MAX_CORES];               /* cpuinfo_min_freq */
    long pmax_khz[CT_MAX_CORES];                /* amd_pstate_max_freq: the top with boost on (does not change with boost) */
    long smin_khz[CT_MAX_CORES];                /* scaling_min_freq as shown */
    long nominal_khz;                           /* cpu0's acpi_cppc/nominal_freq in kHz: the top with boost off; 0 = not known */
    long req_max_khz[CT_MAX_CORES];             /* the highest clock REQUESTED (the kernel keeps it, the file shows it clamped); */
    long req_min_khz[CT_MAX_CORES];             /*   0 = not known: the shown value stands in. The caller (the return) may fill them. */
    int boost_mixed;                            /* a policy's own boost file differs from the global one */
    int epp_mixed;                              /* two policies show different EPP words */
    int ncpu[CT_MAX_CORES];                     /* the CPU list of this read (Core N -> its threads), so a writer does not read the topology twice */
    int cpu[CT_MAX_CORES][CT_MAX_SMT];
    signed char epp_code[CT_MAX_CORES][CT_MAX_SMT];   /* each thread's EPP word: 0 performance, 1 balance_performance, 2 balance_power, 3 power; -1 = any other word
                                                   (default, dynamic(profile:x), a number) or no file: a word SRS cannot put back */
    int epp_lock_gov;                           /* epp_locked only because of the performance governor (every policy reads a concrete word) */
    int smin_slack[CT_MAX_CORES];               /* expect only: this core's shown minimum may be higher than expected (a rising maximum
                                                   brings back a minimum request the caller cannot see) */
} cpw_ps_state;

enum { CPW_PS_OK, CPW_PS_REFUSED, CPW_PS_MISMATCH, CPW_PS_IOERR };
enum { CPW_W_BOOST, CPW_W_EPP, CPW_W_MAX };

/* Read the whole state under root ("" = the real /sys). 0 = state filled (see s->ok), -1 = not even the CPU list. */
int  cpw_ps_read(const char *root, cpw_ps_state *s);

/* cpu_pstate_w.c (srs-burnerd only). Each returns CPW_PS_*; why gets the sentence the UI shows (empty on OK).
 *   REFUSED   nothing was written, or the kernel refused with an errno and the file still reads the old value
 *   MISMATCH  the write was accepted but the state is not what the kernel should show, or a failed write changed something
 *             (for a NEW change the caller stops; for a RETURN see below)
 *   IOERR     a file could not be read */
int  cpw_ps_set_boost(const char *root, int on, char *why, size_t n);
int  cpw_ps_set_epp(const char *root, const char *word, char *why, size_t n);     /* every policy */
int  cpw_ps_set_max(const char *root, int core, long khz, char *why, size_t n);   /* both siblings */

/* The same three for a RETURN: the session puts its START values back. A return takes the START RECORD (a cpw_ps_state read when the
 * session began, the caller may fill req_max_khz / req_min_khz from its own record) and writes ONLY what that record holds - boost
 * start->boost, each thread's own start EPP word (start->epp_code), each core's start highest clock (start->req_max_khz[core], else
 * start->max_khz[core]) - so a value outside the record cannot be passed in. They are never refused for a half-changed or passive PC:
 * they skip the new-change checks (threads that disagree, the clock bound, the EPP lock, passive mode); only the grant (policy0 ..
 * policy15) and a record that does not fit this PC (another core count) stop them. A return that wrote still reads back and compares
 * the WHOLE state: it reports
 *   OK        the whole state is clean and as recorded (a boost-on and a max clock are checked exactly against the record's requests)
 *   MISMATCH  it WROTE, but the state is not clean - another core is still half-changed, the mode is not active, a program interfered;
 *             this is not "nothing was done": THE RETURN LOOP (Task 6/7) MUST GO ON THROUGH EVERY RETURN of the session whatever an
 *             earlier one said, and only then report the session as not clean
 *   REFUSED   the kernel gave an errno and nothing changed;  IOERR  the files could not be read.
 * Linked with the writers, so srs-burnerd only. Mixed concrete EPP words at the start (policies with different words) are put back
 * per policy by cpw_ps_return_epp; a NEW EPP change on such a PC is allowed because of that. */
int  cpw_ps_return_boost(const char *root, const cpw_ps_state *start, char *why, size_t n);
int  cpw_ps_return_epp(const char *root, const cpw_ps_state *start, char *why, size_t n);
int  cpw_ps_return_max(const char *root, const cpw_ps_state *start, int core, char *why, size_t n);

/* cpu_pstate.c: */
/* The whole state the kernel should show after ONE write: the asked item changed, everything else unchanged, except what the
 * kernel couples to it (a boost write moves the top and, through it, every max clock; a max write below scaling_min_freq pulls
 * the shown minimum down). what = CPW_W_*; on for BOOST; epp for EPP; core and khz for MAX. expect may be the same object as
 * before. The requested clocks (req_max_khz) are carried over, so expect(expect(before, boost 0), boost 1) is the way back. */
void cpw_ps_expect(const cpw_ps_state *before, int what, int on, const char *epp, int core, long khz, cpw_ps_state *expect);
int  cpw_ps_same(const cpw_ps_state *got, const cpw_ps_state *expect, char *diff, size_t n);   /* 1 = matches by the rules above */
int  cpw_ps_equal(const cpw_ps_state *a, const cpw_ps_state *b);   /* 1 = nothing differs at all (exact; the proof of "nothing changed") */
int  cpw_ps_epp_word_ok(const char *word);       /* [a-z_], 1..31 chars */
/* L14: a highest clock is allowed between the core's min_khz and the top in effect NOW (cpuinfo_max_freq as read now, which a
 * boost-off may have lowered); start_khz, the core's value when the session began, is always allowed (0 = none). 1 = allowed. */
/* Fails CLOSED: when the core's lowest clock or top clock is not known (0) nothing is allowed. */
int  cpw_ps_max_allowed(const cpw_ps_state *now, int core, long khz, long start_khz, char *why, size_t n);

/* The kernel-power programs running under root ("" = the real /proc): ", "-separated names (power-profiles-daemon, tuned, TLP ...), "" = none seen.
   Reads /proc only. One table for srs-burnerd (bcp_pstate_programs) and the client (ctune_programs). */
void cpw_pstate_programs(const char *root, char *b, size_t n);

#endif
