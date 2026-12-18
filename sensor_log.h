/* sensor_log.h - SRS 4.2.1: the timed CSV sensor log (Sensors page "Log to file", sysreport-search sensors --log).
 *
 * What it writes (docs/USER-GUIDE.md, section "Sensors", has the user's version):
 *   - FILE: CSV, one header line, then one row per interval. Columns: "time" (local time, ISO-8601 with milliseconds and
 *     the UTC offset, e.g. 2026-12-17T14:03:05.123+01:00), "elapsed [s]", "run" (the SRS test that was running at that row:
 *     the name in SRS's one-load-at-a-time lock, empty when none), then one column per sensor: "chip label [unit]".
 *     Numbers use a dot as the decimal mark whatever the desktop's language (the C locale). A reading that is missing at a
 *     row (a sensor that stopped answering, an energy counter that went down or is waiting for its next value) is an empty
 *     cell, never 0. The columns are fixed when the log starts; a sensor that appears later is not added.
 *   - FILE.summary.txt (beside it, written when the log ends): minimum, average and maximum of every column over the whole
 *     log and over each test run, and how many readings each is from. A sidecar file rather than a footer, so FILE stays a
 *     plain table any spreadsheet or script reads (Ruling, 4.2.1).
 *   - Crash safety: every row is written out (fflush) and pushed to the disk (fdatasync) before the next is read, so a log
 *     that ends in a hard reset has every row up to the last second or so.
 *   - Privacy: sensor names, readings and test names only - no host name, user name, serial number or home folder.
 *
 * The engine (this header's slog_* functions, sensor_log.c) knows nothing of where the values come from: the caller hands
 * it a list of readings (slog_val) at every row. slog_values (sensor_log_src.c) gathers SRS's own readings: every hwmon
 * sensor the Sensors page shows (with its lm-sensors label, and energy counters as watts by the 4.2.1 held-counter rule),
 * AMD graphics cards' busy and VRAM figures and energy counter (gpu_energy.h), and - only when asked - the CPU's PM table
 * fields (needs the ryzen_smu driver; read at most once a second, cpu_pm.h).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_SENSOR_LOG_H
#define SRS_SENSOR_LOG_H

#include <stddef.h>
#include <stdio.h>

#define SLOG_MAXCOL 512
#define SLOG_MAXRUN 32
#define SLOG_MAXVAL 1024                /* readings gathered at a row (slog_values in slog_run) */
#define SLOG_MIN_INTERVAL 0.5
#define SLOG_MAX_INTERVAL 60.0

/* one reading: key = a stable name for matching rows to columns ("k10temp-pci-00c3/temp1"), name = the column title without
   the unit ("k10temp Tctl"), unit ("C", "RPM", "V", "W", "A", "%", "MHz", "MiB", "GHz"), dec = decimals written, v = the
   value (NAN = no reading this time), opt = from an optional source (the PM table) */
typedef struct {
    char key[96], name[128], unit[12];
    int dec, opt;
    double v;
} slog_val;

typedef struct { long n; double sum, min, max; } slog_stat;

typedef struct {
    char key[96], name[128], unit[12];
    int dec;
    int last;            /* the index in the last row's readings (a guess that saves a search) */
    slog_stat all;
    slog_stat run[SLOG_MAXRUN];
} slog_col;

typedef struct {
    FILE *f;
    int to_stdout;
    char path[1024];
    double interval;
    double t0_mono, t0_wall, last_wall;
    long rows;
    int ncol;
    slog_col *col;                 /* ncol columns (malloc) */
    int nrun;                      /* runs seen; run names in order */
    char run_name[SLOG_MAXRUN][100];
    long run_rows[SLOG_MAXRUN];
    double run_t0[SLOG_MAXRUN], run_t1[SLOG_MAXRUN];
    int cur_run;                   /* index of the run going on at the last row, -1 none */
    int werr;                      /* a write failed (disk full, ...) */
    int sync_fail;                 /* fdatasync is not possible on this file (a pipe, ...): fflush only */
    int sync_errno;                /* why (the summary says so for a file: finding 11 of the 4.2.1 review) */
    int drop_cols;                 /* sensors picked but not logged: past SLOG_MAXCOL columns */
    int drop_vals;                 /* the most readings at one row that did not fit SRS's list (slog_run sets it) */
    int drop_runs;                 /* test runs past SLOG_MAXRUN: not in the summary's list (their rows still name them) */
    char drop_last[100];           /* the last such run's name (counted once while it goes on) */
} slog;

/* the columns of a log: the readings in v[0..nv-1] whose name or key matches one of the patterns (shell-style, case does
   not matter: "k10temp*", "*Tctl*"; none = all); a reading without a value now is still a column. Returns the number of
   columns, 0 = none matched */
int slog_pick(const slog_val *v, int nv, const char *const *pat, int npat, unsigned char *keep);
/* start: open path ("-" = standard output), write the header. keep = slog_pick's result (NULL = all). 0 = ok, -1 = error in err */
int slog_open(slog *L, const char *path, double interval, const slog_val *v, int nv, const unsigned char *keep, char *err, size_t en);
/* one row at wall-clock time wall (seconds since 1970) and monotonic time mono; run = the test running now ("" / NULL none).
   0 = ok, -1 = the row could not be written */
int slog_row(slog *L, double wall, double mono, const char *run, const slog_val *v, int nv);
/* end: close the file and write the summary beside it (FILE.summary.txt; with "-" to the stream sum_to). why = why it ended
   ("stopped", "the duration was reached", ...). sumpath (may be NULL) gets the summary's path. 0 = ok */
int slog_close(slog *L, const char *why, FILE *sum_to, char *sumpath, size_t sn);

/* helpers (exported for the tests) */
void slog_time(double wall, char *b, size_t n);                 /* ISO-8601 local time with ms and offset */
size_t slog_csv(char *out, size_t on, const char *s);           /* s as one CSV field (quoted when it needs to be) */
void slog_num(double v, int dec, char *b, size_t n);            /* v with dec decimals, C locale ("" for NAN) */
/* (Fable review of 4.2.1, finding 11) printf in the C locale: a decimal point whatever LC_NUMERIC says (summary texts) */
void slog_fmt(char *b, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
/* "1:02:03" / "4:12" for seconds */
void slog_hms(double s, char *b, size_t n);
/* a duration "90", "90s", "10m", "2h", "1h30m" in seconds; -1 = not understood */
double slog_parse_duration(const char *s);

/* every hwmon sensor of the Sensors page as readings (sec_sensors.c, the same collect() as that page); returns the count */
int sens_log_hwmon(slog_val *out, int max, int *more);   /* *more += readings that did not fit in max */
/* SRS's own readings (sensor_log_src.c; Linux images only). with_pm: add the CPU's PM table fields. Returns the count */
int slog_values(slog_val *out, int max, int with_pm, int *more);   /* *more (may be NULL) = readings that did not fit */
/* the name of the SRS test running now, from SRS's one-load-at-a-time lock ("" = none) */
void slog_current_run(char *out, size_t n);
/* 4.2.1: one line per GPU energy counter seen in this run of the program: "checked" or "unverified" and why (its cells stay
   empty until it has passed the plausibility check of gpu_energy.h). only: "drm-PCI/energy_accumulator\n" keys to include
   (NULL = every card). Returns the number of lines */
int slog_gpu_check_notes(char *out, size_t n, const char *only);


/* a whole log, start to end, with readings from slog_values: the command line runs it on its main thread, the Sensors page on
   a thread of its own. The first row is written at once, then one every interval (on a fixed schedule: a slow read does not
   make the rows drift). It ends when *stop is set, when duration (seconds, 0 = none) has passed, or when a row cannot be
   written; then the summary is written. */
typedef struct slog_job {
    /* set by the caller */
    const char *path;                  /* "-" = standard output (the summary then goes to standard error) */
    double interval, duration;
    const char *const *pat;            /* --sensors patterns (npat 0 = every sensor) */
    int npat, with_pm;
    volatile int *stop;
    void (*get_run)(char *out, size_t n, void *ud);    /* the test running now; NULL = slog_current_run */
    void (*progress)(const struct slog_job *j, void *ud);   /* after the start and after each row; may be NULL */
    void *ud;
    /* filled in */
    int ncol;
    long rows;
    double elapsed;
    char run[100];                     /* the run at the last row */
    char err[300];                     /* why it could not start, or the write error */
    char sumpath[1100];
    const char *why;                   /* how it ended: "stopped", "the duration was reached", "a row could not be written" */
} slog_job;
/* 0 = ended normally, 1 = a row could not be written (the rows before it are in the file), 2 = could not start (err) */
int slog_run(slog_job *j);
/* the column names that a log with these patterns would have (sysreport-search sensors --columns): one per line to f */
int slog_list_columns(FILE *f, const char *const *pat, int npat, int with_pm);
/* sysreport-search sensors ... (cli.c); returns the exit code */
int slog_cli(int argc, char **argv);

#endif
