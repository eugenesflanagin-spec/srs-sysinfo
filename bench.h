/* bench.h - SIV-style CPU benchmarks and micro-measurements (run only on explicit request).
 *  - Dhrystone 2.1 (DMIPS) and Whetstone (MWIPS) per CPU, in SIV's modes
 *  - IPI / core-to-core latency matrix (cache-line ping-pong between pinned threads)
 *  - memory latency by block size (dependent pointer chase)
 * Results are saved to ~/.cache/srs/bench-<name>.txt so -save and the GUI can show the
 * last run without re-running anything.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BENCH_H
#define BENCH_H

#include "busy.h"   /* 4.3: busy_begin / busy_end for every engine */
#include "runcond.h" /* 4.3 Task 36: the run conditions (busy_cond_now's rc_info) */
#include "sec.h"
#include <stddef.h>
#include <stdint.h>

typedef enum {
    BM_AC, BM_AS, BM_DD, BM_DW, BM_EC, BM_EP, BM_LC, BM_LP, BM_PC, BM_PP, BM_COUNT
} bench_mode;

const char *bench_mode_id(bench_mode m);     /* "benchmark-ac" ... */
const char *bench_mode_desc(bench_mode m);
double dhrystone_dmips(long runs, double *secs);

/* run a benchmark mode for ~secs_per_cpu seconds per measurement; writes the result file and
   renders it into o (o may be NULL). Returns 0 ok, -1 nothing to run (e.g. no E-cores). */
int bench_run(bench_mode m, double secs_per_cpu, srs_out *o);
/* 4.3 (Task 31, spec F4): "Run on" one CCD of a two-CCD AMD chip, for the CPU Benchmark (here) and Cache & Memory
   (cm_cfg.ccd, bench_cachemem.h). ccd: X3D_RUN_ALL (-1, x3d_cache.h) = the whole CPU, the default - exactly as before 4.3
   (no pinning beyond each benchmark's own, the same settings string, no "Ran on" line); 0 / 1 = that CCD: only its CPUs are
   used (one worker per CPU, so the thread count is at most that CCD's), each worker thread pins ITSELF to one of them
   (sched_setaffinity of the calling thread: never another process, nothing system-wide, nothing to undo), the result says
   "Ran on: CCD 0 (V-Cache)" (x3d_run_label) and the settings field of the history and the rows file ends in " ccd=0", so
   a CCD run is only ever compared with runs on the same CCD (bench_cmp.c: never with whole-CPU or pre-4.3 lines; "your
   usual" RAM speed: bench_mem_usual). A CCD this CPU does not have (settings copied from another PC), or any CCD on a CPU
   without two CCDs, is refused before the run starts (nothing measured, nothing saved): "CCD 1 is not on this CPU ...". */
typedef struct { int ccd; } bench_cpu_cfg;          /* the CPU Benchmark's options besides mode and seconds */
void bench_cpu_cfg_default(bench_cpu_cfg *c);       /* ccd = X3D_RUN_ALL */
/* bench_run with options (c NULL = the defaults; bench_run = this with the defaults). Also -1 = refused (Run on: the
   sentence is in o) */
int  bench_run_cfg(bench_mode m, double secs_per_cpu, const bench_cpu_cfg *c, srs_out *o);
/* the check before a run (reads the CPU's L3 groups, x3d_read; honours SRS_TEST_SYSFS_ROOT with SRS_TESTING=1):
   0 = whole CPU (ccd X3D_RUN_ALL: pin nothing, label ""); N > 0 = that CCD's online CPUs that this process may use,
   ascending, at most max, in cpus, and label = "CCD 0 (V-Cache)"; -1 = refused, why = the sentence to show (plain words,
   "CCD 1 is not on this CPU - ..."). label / why may be NULL. Changes nothing. */
int  bench_ccd_cpus(int ccd, int *cpus, int max, char *label, size_t ln, char *why, size_t wn);
/* append " ccd=N" (the last word of the settings) when one CCD was chosen (ccd >= 0); whole CPU leaves params as they are.
   1 = done or nothing to do, 0 = no room (params unchanged: never a cut token) */
int  bench_params_ccd(char *params, size_t n, int ccd);
/* test hook (SRS_TESTING=1 only): SRS_TEST_BENCH_CCD=<n> stands for the CLI's choice until Task 33's --run-on: returns n
   when ccd is X3D_RUN_ALL (nothing chosen), else ccd */
int  bench_test_ccd(int ccd);
int bench_ipi(int max_cpus, int rounds, srs_out *o);          /* core-to-core latency matrix */
int bench_latency(long max_bytes, srs_out *o);                 /* memory latency by block size, on 4 KiB then on 2 MiB pages */
/* Stop for the engines above and Crypto, which take no cancel argument: while *cancel is set they stop at the next
   measurement boundary (CPU Benchmark: next CPU set, IPI: next pair, Latency: next block size, Crypto: next
   measurement). bench_run / bench_latency then return 1 (partial result, marked stopped), bench_ipi -2 (no result),
   bench_crypto 2 (partial, STOPPED in the history). NULL = no stop (the CLI). */
void bench_set_cancel(volatile int *cancel);
int  bench_cancelled(void);

/* ---- one load at a time across SRS processes: $XDG_RUNTIME_DIR/srs/bench.lock ("PID test name") ----
   bench_lock_other: 1 when another live process holds it (who = its test, pid = its PID); a lock of a process that
   is gone (stale) or of this process does not count. bench_lock_take writes this process's PID and test (replacing
   any other); bench_lock_release removes it only when it is still this process's. SRS_TEST_BENCH_LOCK = the file. */
int  bench_lock_other(char *who, size_t wn, int *pid);
/* 4.2.1 (the sensor log's "run" column): 1 when a live process - this one too - holds bench.lock; who = its test */
int  bench_lock_holder(char *who, size_t wn);
void bench_lock_take(const char *test);
void bench_lock_release(void);
int bench_ecores(unsigned char *is_e, int ncpu);                 /* hybrid CPUs: E-core map, returns count */
int bench_show_last(const char *name, srs_out *o);             /* render cached result, 0 if found */
/* last measured data for the GUI plots (valid after a run in this process) */
const double *bench_ipi_last(int *n);                           /* n x n matrix, ns */
int bench_latency_last(const long **sizes, const double **ns);  /* returns count; ns = the 4 KiB-page column */
const double *bench_latency_last_2m(void);   /* 2 MiB-page latency per size of bench_latency_last; < 0 = not measured */
/* 4.2: a block larger than L2 that fits a cache is "TLB-bound" when it is this much slower on 4 KiB pages than on 2 MiB pages */
#define LAT_TLB_RATIO 1.3
#define LAT_TLB_MIN_NS 1.0
/* the Level cell: "L1".."L3", "DRAM", or "<Lx>, TLB-bound (page walks)" when huge_ok and the block fits a cache and
   is larger than the L2 cache (csz[2] known; owner's rule 2026-12-14: smaller blocks just show both columns) and
   ns4k >= 1.3 * ns2m and ns4k - ns2m >= 1.0 ns */
const char *bench_lat_level(long size, const long csz[4], double ns4k, double ns2m, int huge_ok, char *buf, size_t n);


/* ---- the question these benchmarks ask before they start (the GUI dialog and the CLI prompt share the text) ---- */
enum { BA_BENCH, BA_IPI, BA_LAT, BA_PI, BA_CRYPTO, BA_PRIME };
typedef struct {
    int kind;                 /* BA_* */
    int mode;                 /* BA_BENCH: bench_mode */
    int threads;              /* BA_PI, BA_CRYPTO, BA_PRIME (clamped the way the run clamps it) */
    int cpus, rounds;         /* BA_IPI */
    int algo;                 /* BA_PI: PI_CHUDNOVSKY / PI_AGM */
    double secs;              /* BA_BENCH, BA_CRYPTO: seconds per measurement */
    double max_mb;            /* BA_LAT: largest block */
    double digits, limit;     /* BA_PI, BA_PRIME */
    int all_only;             /* BA_CRYPTO: only the all-threads pass (All Cores) */
    int ccd_k;                /* BA_BENCH, 4.3 Run on one CCD: that CCD's CPU threads (bench_ccd_cpus' count); 0 = the whole CPU */
    char ccd_label[48];       /* BA_BENCH with ccd_k: the CCD's name as bench_ccd_cpus gives it ("CCD 1", "CCD 0 (V-Cache)") */
} bench_ask;
/* title: "Start the ...?"; body: plain sentences (paragraphs split by a blank line) saying what runs,
   about how long, how many CPU threads are busy and (SRS Pi) the memory it needs.
   Returns 1 = heavy run (the default answer is No), 0 = light run, -1 = nothing would run (no question). */
int bench_ask_text(const bench_ask *a, char *title, size_t tn, char *body, size_t bn);

/* ---- shared by the benchmarks ---- */
/* 4.3 (spec 8): every engine calls busy_begin(BUSY_CPU_RUN or BUSY_IO_RUN) (busy.h) once, at the start of its measured part
   and before every path that reaches bench_save_render; an engine that returns early after it, with nothing rendered,
   calls busy_end(NULL). bench_save_render and bench_history_add end the run themselves (busy_end is idempotent). */
/* 4.3 Task 36: the run conditions (runcond.h). busy_begin keeps a copy of them at the run's start (rc_capture(NULL)); every
   engine calls busy_cond_begin(o, drive) right after its busy_begin: drive = the tested drive's /sys/block name for a
   storage run when it is known (its I/O scheduler is then part of them), else NULL; o = the run's output - a command-line
   run (gui 0) prints the "results are lower" warning (boost off, governor powersave, the highest clock capped) on stderr
   as it starts. busy_cond_now: the conditions now, with that drive (bench_save_render's "changed during the run"); 0 = not
   read. Both are in busy.c (link-clean, T43LIB). Under SRS_TESTING=1 the conditions are read only from a made-up tree
   (SRS_TEST_SYSFS_ROOT); without one nothing is captured or read. */
void busy_cond_begin(srs_out *o, const char *blockdev);
int  busy_cond_now(rc_info *now);
/* render through fn into ~/.cache/srs/bench-<name>.txt, and into o when o is not NULL */
void bench_save_render(const char *name, void (*fn)(srs_out *, void *), void *ctx, srs_out *o);
/* 4.3: every render function calls this right after its title: when another program was busy during the run, a
   "Warning: another program ..." line in orange and an empty line; (Task 36) then the run's conditions - "Run conditions:
   ..." (rc_line of the copy taken at the start), the rc_warning line in orange when one applies, "Run conditions changed
   during the run: ..." in orange when a fresh reading at the end differs - and an empty line (only while bench_save_render
   renders; else nothing; nothing for conditions that are not known) */
void bench_busy_note(srs_out *o);
/* one line per run in ~/.cache/srs/bench-history.tsv: time, test, settings, result, build, and (4.3) other_cpu_pct
   (the other programs' share of the whole CPU, %.0f; "-" = not measured), busiest (that program's name, "-" = none),
   busiest_core_pct (its % of one core, "-" = none), mem_mts and mb_bytes ("-" unless bench_history_mem set them) and
   (Task 36) conditions: rc_encode of the run conditions taken at the run's start (rc_last), "-" when not known. No field
   is ever empty. A file written before 4.3 (5 columns) or before Task 36 (10) is appended to as it is: readers take a
   missing field as "-". */
void bench_history_add(const char *test, const char *params, const char *result);
/* 4.3: the next bench_history_add's mem_mts and mb_bytes (set by Cache & Memory just before its line); used once, then
   "-" again. NULL or "" = "-"; at most 31 bytes each. */
void bench_history_mem(const char *mem_mts, const char *mb_bytes);
/* 4.3 (spec 5.3): the file bench_history_add writes to (~/.cache/srs/bench-history.tsv; /tmp/.cache/srs without HOME) */
void bench_history_path(char *out, size_t n);
/* 4.3 (spec 5.3, pure: reads only hist_path): "your usual" RAM write and copy bandwidth, in GB/s (1,000,000,000 bytes a
   second, whatever MB the runs used): the medians (3 or 5 rows: the middle one; 4: the mean of the middle two) over the
   last 5 Cache & Memory ("cachemem") lines of the file with mem_mts == mts, mb_bytes == mb_unit (1000000 or 1048576) and
   the same bandwidth settings as `settings` (this run's settings field: threads=, code=, mw=, mem= and (Run on) ccd= must
   agree, a missing mw= / mem= being the default and a missing ccd= the whole CPU; seconds= and the rest do not matter) that were not busy (other_cpu_pct >=
   BUSY_TOTAL_WARN_PCT or busiest_core_pct >= BUSY_CORE_WARN_PCT; "-" = not busy), not STOPPED, not partial, not
   RAM-NOT-VALID, and measured both RAM write and copy (finite, under 10,000,000 GB/s). A line before 4.3 (5 columns) or
   a broken one is skipped. 1 = found (at least 3 such lines); 0 = no usual yet (the outputs are not touched). */
int bench_mem_usual(const char *hist_path, const char *settings, int mts, int mb_unit, double *write_gbs, double *copy_gbs);
/* 4.3 (spec 5.3, pure): the result lines "RAM write speed / copy speed is much lower than your usual N GB/s - check memory
   interleaving and channels in the BIOS" (write first) when this run was not busy, none of its RAM results is "not
   valid" (not_valid 0), the memory speed is known (mts > 0), and that value is measured (> 0) and more than 30 % below
   the usual (> 0). All values in GB/s. Returns 0, 1 or 2. */
#define BENCH_MEM_LOW_LEN 160
int bench_mem_low(int busy_now, int not_valid, int mts, double usual_w, double usual_c, double now_w, double now_c,
                  char out[2][BENCH_MEM_LOW_LEN]);
/* "gcc 15.2.1, x86-64-v3 (AVX2), optimised": results only compare between alike builds */
const char *bench_build_tag(void);

/* ---- 4.3 (Task 20): "vs last" and "vs best" on every result (bench_cmp.h does the comparing) ----
   Per run: the engine adds each measured row (bench_cmp_add: the row's fixed saved name and unit from
   the "Row names in bench-rows.tsv" table of docs/SECTIONS/tools.md, the words the result's own table uses for it, its value, its direction
   and the value as the result shows it), then calls bench_cmp_run ONCE, after the measuring and before bench_save_render
   and bench_history_add, with the SAME params string it gives bench_history_add: it ends the busy sampler (busy_end),
   saves the rows (bcmp_save_at; save 0 = a run whose rows must never count: Stopped, an error, a failed self-test) and
   compares each row (bcmp_compare_at with the saved lines' time stamp / bcmp_cells). Both renders of bench_save_render then print the same table with
   bench_cmp_show. A run of several tests (Everyday Work: one per group) calls bench_cmp_run once per test: each call takes
   the rows added since the last one. A row that was not measured (0, below 0 - such as a -1 "not run" - or not finite) is
   never added: it is not in the table, never saved, never compared. */
#define BENCH_CMP_MAX 80   /* Memory Latency: 40 block sizes x 2 page sizes; more rows (a GPU compare of many back ends with
                              large matrices) are counted in `dropped` and named in a line under the table */
enum { BENCH_HIGHER = 1, BENCH_LOWER = -1, BENCH_NODIR = 0 };   /* = bench_cmp.h's BCMP_HIGHER_BETTER / LOWER_BETTER / NO_DIRECTION
                                                                  (bench.h does not include bench_cmp.h: its bootcheck.h clashes
                                                                  with burner_card.h in files that include both) */
typedef struct {
    char name[48], value[40];   /* the saved row name (D's contract); this run's value as the result shows it ("1234 MB/s") */
    char label[96];             /* what the table shows: the result's own words ("Memory read", "AES-128-CTR, AES-NI, all threads") */
    double v;
    int dir, done, have;        /* dir: BENCH_HIGHER / LOWER / NODIR; done: bench_cmp_run took it; have: compared with an earlier run */
    int keep_out;               /* shown with "-", never saved or compared (a RAM result that is not valid) */
    char last[40], best[40];    /* "+4.7 %", "-2.1 % ~" (~ = within normal variation), "+3.0 % (busy)", "-" */
    int clast, cbest;           /* C_GREEN better, C_RED worse, C_GRAY within normal variation or "-", C_VALUE no direction */
    int legacy, last_busy, in_noise;   /* compared with an older run (before 4.3); the last run was busy; a cell within normal variation */
    double noise_pct;           /* this row's normal variation band, % */
    int have_last, have_best, in_noise_last, in_noise_best;   /* bcmp_cmp's, for the Benchmark History item's JSON */
    double vs_last_pct, vs_best_pct;
} bench_cmp_row;
typedef struct {
    int n, dropped;             /* dropped: measured rows past BENCH_CMP_MAX (not compared, not saved; said under the table) */
    char note[160];             /* "settings changed since that run: FCLK, CO - see Boot Check" (the first row's that has one), "" */
    char cond_note[200];        /* 4.3 Task 36: "conditions differed: tuned profile ... → ..." (bcmp_cmp's, the first row's that
                                   has one), "" - a plain line under the table, never a cell's colour */
    bench_cmp_row r[BENCH_CMP_MAX];
} bench_cmp;
/* row = the saved name, label = the table's words (NULL = the saved name). Returns the row, or NULL when it was not added
   (not measured, or the table is full) */
bench_cmp_row *bench_cmp_add(bench_cmp *c, const char *row, const char *label, double v, int dir, const char *fmt, ...)
    __attribute__((format(printf, 6, 7)));
void bench_cmp_run(bench_cmp *c, const char *test, const char *params, int save);
/* "Compared with earlier runs": a table (row, this run, vs last, vs best) and its note lines in words (within normal
   variation, the last run was busy, an older run from before 4.3, the settings that changed since that run - see Boot
   Check). Nothing when no row was added. */
void bench_cmp_show(srs_out *o, const bench_cmp *c);
/* the Benchmark History item (sec_tools.c, which cannot include bench_cmp.h: see above): one saved row compared from the file
   alone, as the result did, into r (name, v, dir and the cells; value left ""); time = the time stamp of the run's own lines
   in the file (bcmp_compare_at: those lines are the run itself; NULL or "" = bcmp_compare's newest-group rule); note = the
   settings note, cnote = the conditions note (Task 36; "" = none, NULL = not wanted). 1 = compared with something.
   bench_cmp_flavour = bcmp_flavour(). */
int  bench_cmp_row_now(const char *test, const char *options, const char *time, const char *row, double v, int dir, bench_cmp_row *r,
                       char *note, size_t nn, char *cnote, size_t cn);
const char *bench_cmp_flavour(void);

/* ---- SRS Pi (bench_pi.c): pi to N decimal places, every digit checked ---- */
enum { PI_CHUDNOVSKY, PI_AGM };
#define PI_MAXDIGITS 33554432
/* the sizes with a full checksum: decimal 128K .. 32M, and "SuperPi sizes" = powers of two
   16K (16,384) .. 32M (33,554,432), the digit counts SuperPi's 16K .. 32M runs use */
typedef struct { size_t digits; int superpi; const char *label; } pi_size;
extern const pi_size pi_size_tab[];
extern const int pi_size_count;
/* 0 = right, 1 = wrong digits, -1 bad size, -2 cancelled, -3 out of memory.
   digits_out (optional) receives the malloc'd digit string (decimal places only). */
int bench_pi(size_t digits, int threads, int algo, srs_out *o, volatile int *cancel, char **digits_out);
const char *pi_stage(void);                         /* what the running calculation is doing */

/* ---- Crypto (bench_crypto.c): AES-128-CTR and SHA-256, plain C and AES-NI / SHA-NI ---- */
/* all_only = 1: only the all-threads pass (All Cores; the 1-thread column shows "skipped") */
int  bench_crypto(int threads, double secs, int all_only, srs_out *o);   /* 0 ok, 1 self-test failed */
int  crypto_selftest(char *msg, size_t mn);                /* 1 ok */
int  crypto_have_aesni(void);
int  crypto_have_shani(void);
void sha256_hex(const void *data, size_t len, char hex[65]);

/* ---- Prime sieve (bench_prime.c): count primes <= n, checked against pi(10^k) ---- */
int bench_prime(uint64_t n, int threads, srs_out *o, volatile int *cancel);   /* 0 ok, 1 wrong, -1 bad, -2 cancelled */


/* ---- Storage (bench_storage.c): read / write speed of the drive under a chosen folder ---- */
typedef struct {
    char folder[4096], mount[4096], source[4096], fstype[64], disk[64], model[128], transport[32], temp_path[4200];
    char problem[256];        /* why it cannot be tested ("" = can) */
    double free_bytes;
    double size_bytes, used_bytes;   /* 4.2: statvfs f_blocks * f_frsize, (f_blocks - f_bfree) * f_frsize */
    int usb, rotational, removable, readonly, not_a_drive, in_ram;
    int nmembers;                    /* 4.2: whole disks under the file system (btrfs devices, dm / md slaves); 1 = just disk */
    char member[4][64];
} storage_where;
typedef struct { const char *dir; double size_mb, secs; int profile, allow_usb; } storage_cfg;   /* profile 0 Standard, 1 Light */
int  storage_probe(const char *dir, storage_where *w);     /* 1 = can be tested; fills w either way */
double storage_temp_c(const storage_where *w);             /* drive temperature, 0 = no sensor */
const char *storage_stage(void);
/* 0 ok, 1 stopped, -1 not started (why says why), -2 I/O error (result shown) */
int  bench_storage(const storage_cfg *c, srs_out *o, volatile int *cancel, char *why, size_t wn);
/* 4.2: SLC cache size - one long sequential write (O_DIRECT, an unnamed file, random data, NOCOW on btrfs) until the
   speed drops (below 60 % of the cache speed for 15 s). Keeps 5 % of the file system (20-50 GB) free and writes at
   most min(free - that margin, 512 GB, max_gb). Result file bench-storage-slc.txt, history test "storage-slc". */
typedef struct { const char *dir; double max_gb; int allow_usb; } slc_cfg;   /* max_gb 0 = only the automatic limits */
/* 0 finished (drop found, the most it may write reached, or free space reached the margin), 1 stopped (partial result
   shown), -1 not started (why), -2 I/O error (result shown) */
int  bench_storage_slc(const slc_cfg *c, srs_out *o, volatile int *cancel, char *why, size_t wn);
/* the start question shared by the CLI and the window: 1 = ready (title / body filled; always a heavy run, default No),
   0 = cannot start (body = the reason). Creates nothing. */
int  slc_ask_text(const slc_cfg *c, char *title, size_t tn, char *body, size_t bn);

/* 2.4.1: before a benchmark, take SRS out of kernel same-page merging (KSM) when a tool such as animaksm turned it on
   for every program: KSM folds identical buffers into one page and the results come out too fast. Linux only. */
void bench_no_page_merge(void);

#endif
