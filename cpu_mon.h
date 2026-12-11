/* cpu_mon.h - one CPU monitor sample (SRS 4.0 "see everything", chain C, task 4).
 *
 * Everything the Monitor and Per core tabs show, read once as the user and never written: the SMU PM table (through
 * cpu_pm.c, field by field via cpm_get - a provisional row is "not read" until the owner's check on a real CPU, C-1),
 * the per-core cpufreq clock, the CPPC rank, EPP, the driver, the measured base clock (eCLK) and k10temp Tctl. From these
 * the limiter rule (R-j) names what holds the CPU back. No MSR is read here (MSRs are on demand only, never in a loop).
 *
 * Clock basis (Task 1 item 5): scaling_cur_freq is APERF/MPERF x the measured TSC rate, so it already includes the base
 * clock and is never scaled. The SMU's requested clock (PM table 317+i) is on a 100 MHz basis (decided at C-1 on a 7800X3D,
 * 2026-12-07: cpm_sample.pm_clk_100 = 1), so it is multiplied by cpu_clock_ratio(); the SMU's effective clock (325+i) is measured
 * and already real MHz, never multiplied (release fix 2026-12-10, C11: cpmc_per_100).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_MON_H
#define SRS_CPU_MON_H

#include <stddef.h>
#include "cpu_pm.h"
#include "cpu_topo.h"

enum { CPM_LIM_UNKNOWN, CPM_LIM_NONE, CPM_LIM_PPT, CPM_LIM_TDC, CPM_LIM_EDC, CPM_LIM_THM };
#define CPM_LIMIT_PCT 95.0
#define CPM_USE_PPT 0
#define CPM_USE_TDC 1
#define CPM_USE_EDC 2
#define CPM_USE_THM 3

typedef struct {
    double t_s;                         /* CLOCK_MONOTONIC */
    int pm_ok, pm_via_service; char pm_why[200]; cpm_vals pm;
    double base_mhz, ratio;             /* measured base clock (eCLK), base / 100 */
    int ncore, core[CT_MAX_CORES], cpu0[CT_MAX_CORES];   /* "Core N" and its first thread */
    int cur_mhz[CT_MAX_CORES];          /* scaling_cur_freq / 1000 (already real), -1 */
    int rank[CT_MAX_CORES];             /* amd_pstate_prefcore_ranking, else amd_pstate_highest_perf, -1 */
    char epp[40], driver[24];
    double use[4];                      /* PPT TDC EDC THM use %, -1 = not known */
    int limiter;                        /* CPM_LIM_* */
    double tctl;                        /* k10temp Tctl in degrees C, -1 = not found (the THM limit applies to Tctl) */
    int pm_clk_100;                     /* 1 = the PM requested clock is on a 100 MHz basis (decided at C-1: 1); see cpmc_per_100 */
    double limit_value[4], limit_limit[4];   /* the value / limit each use came from (-1 = not read), for "142 of 142 W" */
    double pm_age_s;                    /* PLATYPUS: the PM table's age (0 = read for this sample; > 0 = the limiter's cached table
                                           of that many seconds ago); -1 = no table */
} cpm_sample;

/* pmdir: a ryzen_smu folder, or NULL = cpm_report_dir() (SRS_RSMU_DIR; the real driver never in a test). sysroot: in front
   of /sys ("" = the real system). 0 = something read (cores or the PM table), -1 = nothing. Never writes, no MSR, no SMU
   command; the PM table's header and gates run before pm_table is opened. */
int    cpm_sample_read(const char *pmdir, const char *sysroot, cpm_sample *s);
/* the same; flags CPM_SAMPLE_NO_PM = do not read the PM table at all (pm_ok 0, pm_age_s -1): for a caller that needs only the
   cores, ranks and cpufreq (the CPU checks' topology and step-end markers), so it costs no PM table read */
#define CPM_SAMPLE_NO_PM 1
int    cpm_sample_read_opts(const char *pmdir, const char *sysroot, cpm_sample *s, int flags);
/* the use % array {PPT, TDC, EDC, THM} -> CPM_LIM_*: the highest use >= CPM_LIMIT_PCT; ties go to the first; all -1 = UNKNOWN */
int    cpm_limiter(const double use[4]);
/* ONE rule for every "Held back by" line (the [cpu-monitor] page and report, the CPU Tuning window): the line's text in b and which
   kind it is. CPM_HELD_CLEAN (the only green, "Not held by a power, current or temperature limit ...") needs ALL FOUR limits read
   (use >= 0) and every row behind them checked on a real CPU; one limit read, or a row not checked yet, is CPM_HELD_PARTIAL
   ("Not held back by the limits that were read (N of 4 read; TDC, EDC, THM not read ...)", never green). CPM_HELD_NAMED = a limit
   at 95 % or more (orange); CPM_HELD_UNKNOWN = nothing read. cpm_held_back_with: assume_checked = 1 treats every row as checked
   (tests only: no row of a real table is checked for all four limits before the check on a real CPU, C-1) */
enum { CPM_HELD_UNKNOWN, CPM_HELD_NAMED, CPM_HELD_PARTIAL, CPM_HELD_CLEAN };
int    cpm_held_back(const cpm_sample *s, char *b, size_t n);
int    cpm_held_back_with(const cpm_sample *s, int assume_checked, char *b, size_t n);
/* the limiter's word: "PPT", "TDC", "EDC", "THM" ("" otherwise) */
const char *cpm_limiter_word(int lim);
/* the limiter as the machine-readable outputs (JSON "limiter", CSV) say it: "unknown" (no limit read), "ppt" / "tdc" / "edc" / "thm"
   (held by it), "none" (all four limits read and none near), or "partial (N of 4 read)" when fewer than four were read and none of
   those is near: never "none", which would say the CPU is free of every limit. b gets the text, which is also returned */
const char *cpm_limiter_state(const cpm_sample *s, char *b, size_t n);
/* the PM column cpmc of core k as real MHz as shown (the clock columns, CPMC_CLK_EFF and CPMC_CLK_REQ; a resting core, a bad state: -1) */
double cpm_core_mhz(const cpm_sample *s, int cpmc, int k);
/* 1 = that per-core PM clock is worked out at a 100 MHz base clock and is multiplied by the eCLK ratio (CPMC_CLK_REQ); 0 = it is
   already real MHz (CPMC_CLK_EFF, measured). The one place the basis is decided */
int cpmc_per_100(int cpmc);
/* 4.0.1 (owner note n2): the per-core columns that a PM table may or may not fill - the requested clock (clk_req, 317+i), per-core
   power and C0. ONE rule for the [cpu-monitor] page and the CPU Tuning window's Per core table: a column is shown when at least one
   core has a value for it in this sample, and left out when none has. No PM table SRS knows has a checked place for per-core power
   or C0 yet, so those two are 0 today. cpm_percore_hidden: the sentence that says which of them were left out ("" = none) */
enum { CPM_PCOL_REQ, CPM_PCOL_POWER, CPM_PCOL_C0, CPM_PCOL_N };
int    cpm_percore_shown(const cpm_sample *s, int pcol);
void   cpm_percore_hidden(const cpm_sample *s, char *b, size_t n);
struct srs_out; struct cs_read_s;
/* the [cpu-monitor] page; co: the CO read (NULL = none shown) */
void   cpm_render_monitor(struct srs_out *o, const cpm_sample *s, const struct cs_read_s *co);
/* the sample as one JSON object; malloc'd, NULL = out of memory */
char  *cpm_sample_json(const cpm_sample *s, const struct cs_read_s *co);

#endif
