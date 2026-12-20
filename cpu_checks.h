/* cpu_checks.h - the CPU checks runner (SRS 4.0 "see everything", chain C, task 6): user-started CPU loads that watch what
 * the CPU does under them. Task 6 builds the runner, its gate and "Boost by core count"; task 7 adds "Clock stretch & frequency"; task 8 "V/F picture" and "Efficiency".
 *
 * The gate (contract 7, A's load_gate.h, F5), all in cpk_start on the caller's thread, in this order:
 *   1. cpu-check.lock is taken FIRST with rr_lock_take: a second CPU check (this or another SRS window) fails there;
 *   2. lg_blocked(LG_CPU_CHECK) = 1: refused with its words (another heavy load is running), the lock let go;
 *   3. lg_ask(LG_CPU_CHECK) = 1 (another process's bench.lock): CPK_ASK with its words, the lock let go; the front end asks
 *      the user and starts again with asked = 1, which skips this step. Ask is never turned into a refusal.
 * The lock is held for the whole check and let go by the runner itself when the check ends (done, Stop, a wrong result,
 * a load that stopped responding). A live CPU setting session (chain D, cpu-write.lock) does not block a check. Another
 * program loading the CPU is only a warning in the status: other programs' total use (CPK_OTHER_WARN_PCT), or else one program
 * that kept a core busy over the whole check (BUSY_CORE_WARN_PCT, 4.3).
 *
 * Boost by core count: cores are loaded in CPPC preferred order (amd_pstate rank, ties by core number), 1 .. N busy cores,
 * one pinned thread per core (its first thread), the checked Integer load (CL_INT) through A's ctest_run, secs per step
 * (15 s). A sampler thread reads one CPU monitor sample (cpu_mon.c) every CPK_SAMPLE_MS while a step runs; machine checks
 * are counted from the kernel log (mce_monitor.c) opened at the start. A wrong result or a machine-check error is never a
 * clean row: the step that had one carries wrong / mce in its row.
 *
 * PLATYPUS (the PM table at most once a second; the limiter is cpu_pm.c's, for every caller): the sampler reads every
 * CPK_SAMPLE_MS (1 s). Before a sample it asks the limiter how long until a real read is allowed and waits for it (no
 * sample when that wait would reach the step's last 0.25 s, the I-1 rule); a reading whose PM table came from the
 * limiter's cache from before its step started is dropped, so a busy-core row only ever has its own step's readings.
 * V/F and Efficiency use the same sampler and limiter; their start checks only the PM table's header and field map (cpm_read_header,
 * no pm_table read): V/F needs the per-core voltage row (CPK_VF_NO_VOLT); Efficiency needs the package power row, which cpm_get
 * gives when the row is confirmed (confirmed for 0x540104 at the C-1 commit, 2026-12-07; or a provisional row in a test via SRS_TEST_CPUSEE_CONFIRMED): otherwise cpk_start
 * refuses with CPK_EFF_PROVISIONAL, before it takes the lock. Each step's end marker reads no PM table.
 * cpk_start's topology read and each step's end marker read no PM table at all (CPM_SAMPLE_NO_PM): a marker's readings
 * never count, so a step's end adds no read.
 *
 * Files: $XDG_STATE_HOME/srs/cpu-check-run.json (the last result per check under its own key: boost, stretch, vf, eff; other keys
 * are kept as they are; "eff_history" holds the last CPK_HISTORY Efficiency runs, newest first) and, on Save, ~/.cache/srs/cpu-check-YYYYMMDD-HHMMSS.txt.
 *
 * Test hooks (SRS_TESTING=1 only): SRS_TEST_CPUSEE_SECS=k (k seconds per step, a decimal), SRS_TEST_CPUSEE_OTHER_PCT=n
 * (another program's CPU use, instead of /proc/stat), SRS_TEST_BUSY_PROC=<abs dir> (busy.c's made-up /proc for the one busy
 * program, 4.3; with SRS_TESTING=1 and no such hook busy.c reads nothing and a check has no busy window), and A's ctest hooks (SRS_TEST_CYCLER_FAULT=int, ...). The topology
 * comes from SRS_TEST_SYSFS_ROOT (as cpu_topo.c), the PM table from SRS_RSMU_DIR (cpm_report_dir), the kernel log from
 * SRS_TEST_CPUSEE_KMSG (mce_monitor.c).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_CHECKS_H
#define SRS_CPU_CHECKS_H

#include "busy.h"
#include "cpu_mon.h"
#include "cpu_topo.h"

#include <stddef.h>

enum { CPK_BOOST, CPK_STRETCH, CPK_VF, CPK_EFF };
#define CPK_SAMPLE_MS 1000          /* PLATYPUS: the PM table is read at most once a second (cpu_pm.h, CPM_READ_MIN_S) */
#define CPK_BOOST_SECS 15           /* owner Q4 */
#define CPK_STRETCH_SECS 10         /* owner Q4: seconds per core in Clock stretch & frequency */
#define CPK_LOAD_SPIN 99            /* cpk_point.load of a Clock stretch step (the timed chain; not a CL_* load) */
#define CPK_TH_MAYBE 1.5            /* owner Q4: a deciding gap (the smaller of the two measures, C-2) below this (%) is "no stretching seen" */
#define CPK_TH_SEEN  3.0            /* below this "possible stretching", else "stretching" */
#define CPK_WATCHDOG_S 10.0         /* no finished pass for this long: the load stopped responding (as the Core Cycler) */
#define CPK_OTHER_WARN_PCT 10.0     /* another program's CPU use (smoothed, CPK_OTHER_WINDOW) at or above this is a warning */
#define CPK_OTHER_WINDOW 5          /* C-2: the warning uses the median of the last 5 one-second readings, so a moment's desktop work
                                       (a window opening, a tab loading, even two such seconds) is no warning; a load that stays
                                       for most of 5 seconds is */
#define CPK_SRS_PROCS 32            /* SRS's own processes followed at most (their CPU time is not "another program") */
#define CPK_MCE_EDGE_S 1.0          /* machine checks that reach the log this soon after a step starts are "around the step
                                       boundary" (the kernel logs them a little after they happen) */
#define CPK_MAX_SECS 600            /* the longest step cpk_start takes (cpk_cfg.secs above it is refused) */
#define CPK_VF_SECS 8               /* owner Q4: seconds per load in the V/F picture */
#define CPK_EFF_SECS 60             /* owner Q4: the Efficiency run */
#define CPK_HISTORY 20              /* Efficiency runs kept in cpu-check-run.json */
#define CPK_VF_NO_VOLT "V/F needs the per-core voltage from the PM table"
#define CPK_EFF_NO_PPT "needs the package power from the PM table"
#define CPK_EFF_PROVISIONAL "needs the package power, which is confirmed at the owner's check (C-1)"

typedef struct {
    int kind; int secs; int ncores; int cores[CT_MAX_CORES];   /* ncores 0 = every core; cores[] are "Core N" numbers;
                                                                  secs <= 0 = the check's own default */
    int asked;                                                  /* 1 = the user already answered lg_ask's question */
    char co_line[300];                                          /* Efficiency's history keeps it: the Curve Optimizer line (cs_line) the front
                                                                   end read, "" = not read. The check itself never reads or writes the CO */
} cpk_cfg;

typedef struct {
    int step; double t_s; int nbusy;          /* t_s: seconds from the check's start */
    unsigned char busy[CT_MAX_CORES];         /* index-aligned with cpm_sample.core[] */
    cpm_sample s;
    double work_mhz[CT_MAX_CORES];            /* Task 7's timed chain (real MHz), -1 = not measured; set on a stretch step's end marker */
    double req_mhz[CT_MAX_CORES];             /* the PM table's requested clock of core index k, in real MHz on the basis cpm_core_mhz
                                                 uses; -1 = no requested clock (the "clk_req" row, 317+i, confirmed at C-1; a table
                                                 without it gives -1). Never taken from anywhere else (not 325 or scaling_cur_freq) */
    double target_mhz[CT_MAX_CORES];          /* the core's boost target (cpk_target_mhz), real MHz; -1 = not known */
    int load;                                 /* CL_* running, -1 = idle step (a step's end marker) */
    int mce;                                  /* machine-check errors logged during this sample; -1 = not watched */
    int wrong;                                /* 1 = this step's load computed a wrong result or stopped responding */
    /* fix round 1 */
    double step_t_s;                          /* when this point's step started (seconds from the check's start) */
    int did_not_run;                          /* 1 = the step could not run (a CPU not available, the load not started):
                                                 the reason is the status's end_why */
    int stopped_early;                        /* 1 = Stop ended this step before its time */
    int mce_boundary;                         /* 1 = this point's machine checks reached the log around a step boundary
                                                 (within CPK_MCE_EDGE_S of its step's start, or after the last load
                                                 ended): they cannot be placed in one step for certain */
} cpk_point;

/* ---- Efficiency (design row 15, task 8) ----
   A fixed workload: all-core CL_INT through cpk_worker_run (CPK_WORK_INT, one thread per core), secs (60 s). Score = whole passes
   of it; a wrong result fails the run. Energy comes from the PM table's package power (CPMF_PPT, through cpm_get, which is
   confirmed for 0x540104 at C-1; provisional on other tables): joules = the time-weighted average of the PPT readings (a trapezoid over the samples,
   one every CPK_SAMPLE_MS) times the step's real seconds, so the samples' missing first and last moments do not shorten the energy
   while the passes cover the whole step. Result: passes per joule, with the average power and clock.
   The clock is the PM table's where read (clk_src; basis_open = it is on the unconfirmed basis, C-1) else cpufreq's.
   Fields from lim_ppt on are task 8's extras (-1 = not read): the limits seen, and the machine checks of the run (mce, -1 =
   not watched, never 0 then). The runner itself adds a finished, clean run to the history (cpk_eff_save) and writes the "eff"
   key: a front end must NOT save the same run again (a second cpk_eff_save of the very same run is a no-op). A score needs at least 3
   readings covering half the run, else -1 with `why` (words in out->why for -1 / -2). co_line: the CO line the front end gave cpk_cfg (300 = A's co_line, D3 / F18). */
typedef struct { double secs, passes, joules, per_joule, avg_w, avg_mhz; long long when; char co_line[300];
                 double lim_ppt, lim_tdc, lim_edc, lim_thm; int mce, nsamp, clk_src, basis_open; double covered_s; char why[200]; } cpk_eff_run;

/* warn joins the check's own note (200), the machine-check words (240), one busy program's words (200) and another program's
   total use (300: with "the result could not be saved (...)" twice) with "; " between them: never cut (4.3 Task 17) */
#define CPK_WARN_LEN (200 + 240 + 200 + 300 + 8)
#define CPK_EFF_CMP_LEN 1024   /* eff_cmp: Efficiency's two table lines and every note line whole (cpu_checks.c's eff_compare checks the sum) */
#define CPK_IRQ_NOTES 32            /* 4.3 Task 29: cores with an interrupt note kept per check */
#define CPK_IRQ_NOTE_LEN 240        /* one note: irq_core_note's sentence (about 150 characters) and "(CPU N)" */
typedef struct { int core; char text[CPK_IRQ_NOTE_LEN]; } cpk_irq;   /* 4.3 Task 29: one core's interrupt note */
typedef struct {
    int running, kind, step, nsteps; double step_left_s;
    char status[200], warn[CPK_WARN_LEN]; int stopped, wrong; char end_why[200];
    int npts; const cpk_point *pts;           /* valid until the next cpk_tick (and kept after the check ends, until the
                                                 next cpk_start) */
    /* task 8: Efficiency. passes: whole passes of the fixed workload (all threads); eff_rc / eff: cpk_eff's answer, set when the
       check ends (0 = a score; -1 = no power; -2 = the run was not complete: stopped, wrong result, did not run; -3 = not run) */
    double passes; int eff_rc; cpk_eff_run eff;
    char live_note[600];   /* 4.0 chain D: the live CPU settings the check had (live_note.h), sampled on the runner thread at its start and end; "" = none */
    /* 4.3 Task 17: when the total warning did not fire, the one other program that kept at least BUSY_CORE_WARN_PCT of a core busy
       over the whole check (its name as the kernel keeps it, up to 15 characters; "" = none) and that %; set when the check ends,
       with its sentence in warn */
    char busy_prog[16]; double busy_core_pct;
    /* 4.3 Task 20: Efficiency's "work per joule" row with its vs last / vs best (bench_cmp.h), worked out once when the check
       ends: a small text table and its note lines, as the report shows them ("" = no score, or not an Efficiency check) */
    char eff_cmp[CPK_EFF_CMP_LEN];
    /* 4.3 Task 29: the interrupt note of a core (irq_map.h's irq_core_note over the step that loaded that core alone: Clock
       stretch, V/F's one-core steps), at most CPK_IRQ_NOTES cores; the first note a core gets is kept. Informational only:
       never in warn, status, cpk_result, a verdict or the record. Read it with cpk_irq_note */
    int nirq;
    cpk_irq irq[CPK_IRQ_NOTES];
} cpk_status;

#define CPK_ASK (-2)
/* 0 = started; -1 = refused (why: another CPU check, the run lock cannot be made, lg_blocked's words, no core to run, a
   check not built, secs above CPK_MAX_SECS, V/F without the per-core voltage, Efficiency without a confirmed package power);
   CPK_ASK = ask the user (why: lg_ask's words). Call from the thread that runs the window's other start gates */
int  cpk_start(const cpk_cfg *c, char *why, size_t n);
int  cpk_tick(cpk_status *st);                           /* 1 while running */
void cpk_stop(void);                                     /* asks the check to stop; cpk_tick shows when it has */
int  cpk_active(void);                                   /* 1 while a check runs */

/* one row per step; avg / min of the busy cores' effective clocks (the PM table's when read, else cpufreq's), vcore /
   ppt through cpm_get, thm = k10temp Tctl; -1 = not read. limiter: the CPM_LIM_* seen most often under load. mce: the
   step's machine-check errors; -1 = not watched (or not all of the step was watched and none were seen), never 0 then.
   wrong: 1 = the step's load computed a wrong result or stopped responding. did_not_run: the step could not run (no row
   values; the reason is end_why). stopped_early: Stop ended the step before its time (a partial row). mce_boundary: some
   of mce reached the log around a step boundary. mce_missed: mce > 0, but part of the step was not watched ("at least") */
typedef struct { int nbusy; double avg_mhz, min_mhz, vcore, ppt, thm; int limiter, mce, wrong;
                 int did_not_run, stopped_early, mce_boundary, mce_missed; } cpk_boost_row;
int  cpk_boost_rows(const cpk_point *p, int n, cpk_boost_row *rows, int max);   /* pure */
int  cpk_cppc_order(const cpm_sample *s, int *order);                           /* pure; ties by core number */

/* ---- Clock stretch & frequency (design rows 13 and 14, task 7) ----
   One core at a time (the CPPC order), one thread on its first thread, its sibling idle, secs per core (CPK_STRETCH_SECS).
   The thread runs the timed dependency chain (cpk_spin_mhz); the sampler reads the PM table meanwhile (once a second at most:
   the same sampler and limiter as Boost, no read at a step's end).
   (a) gap_a = 1 - eff / req: the PM table's requested vs effective clock. (b) gap_b = 1 - work / rep: the chain's real clock vs
   rep_mhz, the core's requested / target clock (req_mhz, F21). Both need req_mhz, the "clk_req" row (317+i, confirmed at C-1, C1-2): a table without it leaves both missing (-1) and the
   verdict CPK_NOT_MEASURED, never "no stretching seen".
   Gaps are in %, never below 0 (a clock above its request is no stretching); -1 = that measure missing.
   The frequency pass runs either way: best_mhz (the core's best effective clock in its step) against target_mhz.
   Effective clock: the PM table's when read (eff_src CPK_SRC_PM, as cpm_core_mhz scales it), else cpufreq's (CPK_SRC_CPUFREQ);
   gap_a uses the PM table's only. */
enum { CPK_NO_STRETCH, CPK_MAYBE_STRETCH, CPK_STRETCH_SEEN, CPK_NOT_MEASURED };
enum { CPK_SRC_NONE, CPK_SRC_PM, CPK_SRC_CPUFREQ, CPK_SRC_MIXED };   /* MIXED: a step with readings of both */
typedef struct { int core; double req_mhz, eff_mhz, work_mhz, rep_mhz, gap_a, gap_b, target_mhz, best_mhz; int verdict, mce;
                 int wrong, did_not_run, stopped_early, mce_missed, mce_boundary, eff_src,
                 best_src, pm_clk_100; double ratio;
                 int eff_unusable; double eff_over_pct; } cpk_stretch_row;   /* eff_unusable: (C11 rule) the effective clock read eff_over_pct % above the
                 requested clock (> 1 %), so measure (a) was not used and the chain alone gives at most "possible stretching" */   /* best_src: where best_mhz came from; ratio / pm_clk_100: the eCLK
                 ratio and whether the PM clock is known to be 100 MHz based (the basis the frequency % and gap (b) rest on) */
/* -1 = that measure missing. C-2 (the owner's check, 2026-12-07): each measure is an upper bound on the stretching (the effective
   clock 325+i counts the time the core slept, the chain the time another program took the core), so the SMALLER known gap decides:
   both measures must show a gap. gap_a alone (no chain) is at most CPK_MAYBE_STRETCH; gap_b alone may give any verdict */
int    cpk_stretch_verdict(double gap_a_pct, double gap_b_pct);
double cpk_stretch_gap(const cpk_stretch_row *r);                   /* the gap that decides the verdict (the smaller known one), -1 = none */
int    cpk_stretch_rows(const cpk_point *p, int n, cpk_stretch_row *rows, int max);   /* pure; one row per step, in step order */
/* a core's REQUESTED clock in real MHz from the sample's PM table (clk_req 317+i on the 100 MHz basis x the eCLK ratio, through cpm_core_mhz);
   -1 = no such field in this table or not read */
double cpk_req_mhz(const cpm_sample *s, int k);
/* highest_perf -> real MHz on one basis: nominal_mhz (CPPC nominal_freq, a 100 MHz-basis figure) * highest / nominal_perf *
   ratio (cpu_clock_ratio(): eCLK / 100). -1 when an input is missing */
double cpk_target_mhz(int highest_perf, int nominal_perf, double nominal_mhz, double ratio);
/* one core's result in words (the 4.0 "not available" sentence, which measure was used, the frequency line, the Curve Optimizer
   hint for a stretching core); did_not_run rows say so */
void   cpk_stretch_words(const cpk_stretch_row *r, char *out, size_t n);

/* pure: passes per joule from a finished Efficiency run's points. 0 = a score in *out; -1 = no PPT sample (the words are
   CPK_EFF_NO_PPT); -2 = the run was not complete or clean (stopped early, a wrong result, did not run): no score, and nothing
   for the history. out->per_joule is -1 whenever the result is not 0 */
int    cpk_eff(const cpk_point *p, int n, double passes, cpk_eff_run *out);
const char *cpk_eff_why(int rc);                                     /* the words of cpk_eff's -1 / -2, "" for 0 */
int    cpk_eff_history(cpk_eff_run *runs, int max);                  /* cpu-check-run.json's "eff_history", newest first; a damaged file is renamed .bad and gives 0 */
int    cpk_eff_save(const cpk_eff_run *r);                           /* keeps CPK_HISTORY; the whole file written aside and renamed (rr_write_synced); other keys kept */
double cpk_eff_change_pct(const cpk_eff_run *now, const cpk_eff_run *before);   /* work per joule, % ("+6.2 %" = 6.2); NAN = no comparison (either side has no score) */
void   cpk_eff_words(const cpk_eff_run *r, char *out, size_t n);

/* ---- V/F picture (design row 9, task 8) ----
   The OBSERVED curve: what the PM table reported (one core's effective clock and core voltage in the same reading) while that
   core was loaded; the SMU's own curve cannot be read. Steps (secs each, 8 s): Idle-to-load steps (CL_STEPS) on every core, a
   single thread of CL_INT on each core in the CPPC order, the same with CL_AVX2 (if the CPU has it), all-core CL_INT, all-core
   CL_AVX512 (if it has it). A core's points come from the readings of the steps it was busy in (an end marker never counts).
   Per core: an ordinary least-squares line (slope in mV per 100 MHz; NAN with fewer than 2 points or no clock spread) and the
   top point. mhz[] / volt[] keep the first 256 points; nread counts them all, and the fit and top use all.
   Never a firm curve unless it was one: basis_open (the PM clock is not scaled by the eCLK ratio and its basis is open, C-1),
   incomplete (a step did not run or was stopped early), wrong (a step's load gave a wrong result), mce / mce_unwatched. */
/* C-2 V1 (the owner's check, 2026-12-07: "slope 0.6-1.7 mV per 100 MHz" on a 7800X3D whose loaded cores sat at the boost ceiling):
   a slope is fitted only on the readings with the core awake the whole time (its effective clock at least CPK_VF_AWAKE x its own
   requested clock, clk_req 317+i; every reading where the table has no requested clock), and only when at least CPK_VF_MIN_POINTS
   of them span at least CPK_VF_MIN_SPREAD_MHZ from their 10th to their 90th percentile; else NAN with no_slope saying why.
   nfit: the readings the fit used; spread_mhz: their 10th-90th percentile spread (50 MHz steps), -1 = no reading */
#define CPK_VF_AWAKE 0.95
#define CPK_VF_MIN_POINTS 5
#define CPK_VF_MIN_SPREAD_MHZ 300.0
enum { CPK_VF_SLOPE_OK, CPK_VF_FEW_POINTS, CPK_VF_NARROW };
typedef struct { int core, npt; double mhz[256], volt[256]; double slope_mv_per_100mhz, top_mhz, top_v;
                 int nread, basis_open, incomplete, wrong, mce, mce_unwatched; int nfit, no_slope; double spread_mhz; } cpk_vf_core;
int    cpk_vf(const cpk_point *p, int n, cpk_vf_core *out, int max);   /* pure; cores with points, in order of first reading; -1 = no per-core voltage read (CPK_VF_NO_VOLT) */
void   cpk_vf_words(const cpk_vf_core *c, char *out, size_t n);

/* the result as text (malloc'd; NULL = out of memory) and Save: ~/.cache/srs/cpu-check-YYYYMMDD-HHMMSS.txt (path in
   path). 0 = saved, -1 = not (errno) */
char *cpk_report_text(const cpk_status *st);
/* (owner note n5) the run's machine checks in one line, for every check's result (the text above and the window's): "Machine checks: none
   during the run." when every reading was watched and none was logged; "Machine checks: not watched for all of the run, so SRS cannot say
   there were none." when part of the run was not watched and none was seen; "" when some were logged (the rows and the headline say so)
   or there are no readings */
const char *cpk_mce_line(const cpk_status *st);
int   cpk_save(const cpk_status *st, char *path, size_t pn);
/* 4.3 Task 29: Core <core>'s interrupt note ("core 3 also handled most of the NVMe interrupts during this test (41,000) - results on
   this core can be a little lower"), "" = none. The report prints it as "Interrupts: ..." under the core's line; the Checks tab
   adds it to the core's Details */
const char *cpk_irq_note(const cpk_status *st, int core);

/* review M-9: memory of one check's points. A point is ~11 KB, so one check keeps at most CPK_MAX_POINTS of them: past that, each step keeps
   every stride-th sample and FOLDS the others into the kept one before it (cpk_fold_point: machine-check counts add up, a wrong result,
   a boundary mark, a step that did not run and a stop are never lost), so --secs 600 on 32 threads stays under ~64 MB.
   cpk_plan_points: for nsteps steps of secs seconds, the stride (>= 1; 1 = every sample is kept) and the array size (points) */
#define CPK_MAX_POINTS 4000
int  cpk_plan_points(int nsteps, double secs, int *stride);
void cpk_fold_point(cpk_point *keep, const cpk_point *drop);
/* the points a finished check holds are released (the Checks tab keeps its own copy: one copy of the data, not two); no-op while running */
void cpk_release_points(void);

/* THE result rule of a finished check, shared by `sysreport-search cpu checks` (exit status) and the Checks tab (colour), so the
   exit status is never cleaner than the colour: 1 = it found something (red); 130 = stopped and nothing found (orange); 3 = not
   complete or not measurable (orange; an unconfirmed clock basis, eCLK not 100 while C-1 is open, counts); 0 = done, nothing found.
   msg (may be NULL when mn is 0): the reasons, each ended by sep ("\n" for the CLI, ". " for the GUI). adjust (may be NULL) is
   applied to the stretch rows before they are judged (the GUI's test-only made-up gap; it may only make a row worse) */
int   cpk_result(const cpk_status *st, char *msg, size_t mn, const char *sep, void (*adjust)(cpk_stretch_row *, int));

/* ---- another program's CPU use (the "another program is using N % CPU" warning; C-2) ----
   The share of all CPUs that is busy, minus this process (the check, its loads and sampler) and minus SRS's OWN other processes
   (srs-gui: the tray, the power recorder, another window; sysreport-search: a CPU monitor; srs-burnerd: SRS's service): they are
   not another program. A process counts as SRS's by its name (comm: srs-gui, sysreport-searc[h], srs-burnerd). The warning uses the
   median of the last CPK_OTHER_WINDOW readings. Pure parts, for tests: */
typedef struct { int pid; unsigned long long start, ticks; } cpk_proc;   /* start: field 22 of /proc/PID/stat; ticks: utime + stime */
int    cpk_srs_procs(const char *proc_root, int self_pid, cpk_proc *out, int max);   /* SRS's own processes under proc_root ("/proc")
                                                                                       other than self_pid; their number (at most max) */
int    cpk_srs_proc_reread(const char *proc_root, cpk_proc *p);   /* p->pid's ticks again; 0 = read (and still the same process: same start), -1 = gone */
/* ticks the processes in now gained since prev (a process counts only when it is in both, the same pid and start; a new one adds
   nothing for its first interval, an ended one nothing) */
unsigned long long cpk_srs_gain(const cpk_proc *prev, int np, const cpk_proc *now, int nn);
/* another program's share in %: (busy - self - srs) / total, never below 0; -1 when total is 0 */
double cpk_other_share(double d_busy, double d_total, double d_self, double d_srs);
typedef struct { double v[CPK_OTHER_WINDOW]; int n, i; } cpk_other_win;
double cpk_other_push(cpk_other_win *w, double pct);   /* adds a reading (< 0 = none, not added); the median of the last CPK_OTHER_WINDOW
                                                          once there are that many, else -1 */
/* 4.3 Task 17: ONE busy program over the whole check (busy.c; not busy_begin / busy_end, the benchmarks' one run at a time, so a
   check and a benchmark never end each other's measurement). busy_win_begin: one /proc scan now (NULL = out of memory);
   busy_win_end: one scan, the busiest other program and its one-core % over the window into r (valid; warn 2 when one program
   kept at least BUSY_CORE_WARN_PCT of a core; total_pct 0: the check has its own total; not valid under 1 s), frees w (NULL is
   fine), r->valid.
   The test hook is busy.c's (SRS_TESTING=1 and an absolute SRS_TEST_BUSY_PROC: begin/ + end/, wall_s) */
typedef struct busy_win busy_win;
busy_win *busy_win_begin(void);
int busy_win_end(busy_win *w, busy_result *r);
/* 4.3 Task 36 fix round 1 (busy.c): Efficiency's own run conditions, taken at its start (rc_capture(NULL); under SRS_TESTING=1
   only from a made-up SRS_TEST_SYSFS_ROOT), so its saved row never carries a benchmark's earlier copy */
void busy_cond_capture(void);

/* C's own pinned worker (only for what ctest_run cannot do: the timed chain, the pass count) */
enum { CPK_WORK_INT, CPK_WORK_SPIN };
typedef struct { const int *cpus; int ncpu; int work; double secs; const int *stop; } cpk_work_req;
typedef struct { double passes; long wrong; double spin_mhz[CT_MAX_CORES]; int cpu_seen[CT_MAX_CORES]; int hung; double secs;
                 int failed; char why[160]; } cpk_work_out;   /* per given CPU: spin_mhz, and sched_getcpu() of its worker.
                                                                 failed: workers that could not run (a CPU not available,
                                                                 the load or a thread not started; why says which); the
                                                                 run then ends at once and its counts are not a result */
void cpk_worker_run(const cpk_work_req *rq, cpk_work_out *out);
/* the timed dependency chain: 64 dependent "add $1, reg" per block (1 cycle each on Zen 4), counted and timed with
   CLOCK_MONOTONIC, until secs have passed or *run is not 1; adds / seconds in MHz. x86-64 only; -1 = not available here (or
   under 10 ms of it ran). The asm is volatile with the register in / out, so it cannot be dropped or folded */
double cpk_spin_mhz(volatile int *run, double secs);

#endif
