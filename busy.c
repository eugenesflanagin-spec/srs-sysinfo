/* busy.c - another program was busy during a benchmark or check (SRS 4.3). See busy.h. Read only (/proc).
 *
 * Task 1 (the shared scaffold): stubs that compile and report "no result" (valid 0); stream C fills them in (Task 15).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "busy.h"

#include <string.h>

void busy_begin(int kind)
{
    (void)kind;
}

void busy_end(busy_result *r)
{
    if (r) memset(r, 0, sizeof *r);
}

int busy_last(busy_result *r)
{
    if (r) memset(r, 0, sizeof *r);
    return 0;
}

int busy_warning(const busy_result *r, char *out, size_t n)
{
    (void)r;
    if (out && n) out[0] = 0;
    return 0;
}

int busy_scan(const char *proc_root, int self_pid, busy_proc *out, int max)
{
    (void)proc_root; (void)self_pid; (void)out; (void)max;
    return 0;
}

double busy_top(const busy_proc *a, int na, const busy_proc *b, int nb, double wall_s, long hz, unsigned long long run_start,
                char *prog, size_t pn, double *sum_core_pct)
{
    (void)a; (void)na; (void)b; (void)nb; (void)wall_s; (void)hz; (void)run_start;
    if (prog && pn) prog[0] = 0;
    if (sum_core_pct) *sum_core_pct = 0;
    return 0;
}

double busy_median5(const double *v, int n)
{
    (void)v; (void)n;
    return 0;
}
