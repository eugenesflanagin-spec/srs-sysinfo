/* busy.h - another program was busy during a benchmark or check (SRS 4.3): which program, how much of one core and of the
 * whole CPU, from /proc read as the user (at most one /proc/stat read per BUSY_SAMPLE_MS, one /proc scan at the start and
 * at the end of a run). Kernel threads are never named as "another program" (their time is part of a CPU run's total); SRS itself and its
 * children never count. Read only.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_BUSY_H
#define SRS_BUSY_H

#include <stddef.h>

#define BUSY_SAMPLE_MS 500
#define BUSY_TOTAL_WARN_PCT 10.0      /* = CPK_OTHER_WARN_PCT */
#define BUSY_CORE_WARN_PCT 50.0
enum { BUSY_CPU_RUN, BUSY_IO_RUN };   /* IO: storage, net, GPU runs: the total comes from the per-program scan, never /proc/stat */
typedef struct {
    int valid, warn;                  /* warn: 0 none, 1 other programs >= 10 % of all CPUs, 2 one program >= 50 % of a core */
    double total_pct;                 /* other programs' share of all CPUs (peak 5-reading median; short runs: the mean) */
    char prog[16];                    /* busiest other program (comm), "" = none */
    double prog_core_pct, prog_total_pct;
    long long ended_ms;               /* CLOCK_MONOTONIC of busy_end; a result older than 60 s is never used */
} busy_result;
typedef struct { int pid; unsigned long long start, ticks; char comm[16]; } busy_proc;
void busy_begin(int kind);
void busy_end(busy_result *r);        /* idempotent: a second call returns the same result */
int  busy_last(busy_result *r);       /* the last ended run's result if younger than 60 s; 0 = none */
int  busy_warning(const busy_result *r, char *out, size_t n);   /* 1 = a line was written */
/* pure (tests) */
int    busy_scan(const char *proc_root, int self_pid, busy_proc *out, int max);
double busy_top(const busy_proc *a, int na, const busy_proc *b, int nb, double wall_s, long hz, unsigned long long run_start,
                char *prog, size_t pn, double *sum_core_pct);   /* the busiest program's one-core %; *sum = all others' */
double busy_median5(const double *v, int n);

#endif
