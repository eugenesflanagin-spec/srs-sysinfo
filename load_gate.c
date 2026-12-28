/* load_gate.c - the one cross-chain load gate (see load_gate.h; contract section 7 and amendment AM-3).
 *
 * The matrix is the table cell[self][row] below, one line per kind of load starting, one column per row probed (in the
 * order they are probed). lg_blocked walks the R cells, lg_ask the Ask cells; a row is probed only when its cell asks
 * for it, and never the row of self's own lock (OWN cells: the caller took that lock first). Reads only.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "load_gate.h"
#include "bench.h"          /* bench_lock_other */
#include "bench_gpu.h"      /* gpu_busy */
#include "burner.h"         /* burn_active */
#include "gpu_tune_run.h"   /* gtr_running */
#include "run_record.h"     /* rr_lock_busy */

#include <stdio.h>

/* the rows, in the order they are probed: this process, then the lock files, then bench.lock last */
enum { RW_STRESS, RW_GPU, RW_BURNER_SEARCH, RW_CYCLER, RW_CO_SEARCH, RW_MEMTEST, RW_CPU_CHECK, RW_CPU_WRITE, RW_BENCH,
       RW_N };
#define NKIND (LG_CPU_WRITE + 1)   /* a kind appended to the enum later: NKIND, its line in cell and, if probed, a row */

/* a cell: - (0) = not looked at; R = refused; A = ask first; O = self's own lock: never probed (it is R by the matrix,
   but the caller holds it). "3.2" cells are - (their 3.2 code stays where it is) */
enum { N_ = 0, R_, A_, O_ };

static const unsigned char cell[NKIND][RW_N] = {
    /*                    STRESS GPU  BSEARCH CYCLER CO_S MEMT CHECK CPU_WR BENCH */
    [LG_STRESS]        = { N_,   N_,  N_,     R_,    R_,  R_,  R_,   N_,    A_ },
    [LG_GPU]           = { N_,   N_,  N_,     R_,    R_,  R_,  R_,   N_,    A_ },
    [LG_BENCH]         = { N_,   N_,  N_,     R_,    R_,  R_,  R_,   N_,    A_ },
    [LG_BURNER_SEARCH] = { N_,   N_,  O_,     R_,    R_,  R_,  R_,   N_,    N_ },
    [LG_CYCLER]        = { R_,   R_,  R_,     O_,    R_,  R_,  R_,   N_,    A_ },
    [LG_CO_SEARCH]     = { R_,   R_,  R_,     R_,    O_,  R_,  R_,   R_,    A_ },   /* AM-3: CPU_WRITE refuses it */
    [LG_MEMTEST]       = { R_,   R_,  R_,     R_,    R_,  O_,  R_,   N_,    A_ },
    [LG_CPU_CHECK]     = { R_,   R_,  R_,     R_,    R_,  R_,  O_,   N_,    A_ },
    [LG_CPU_WRITE]     = { R_,   R_,  R_,     R_,    R_,  R_,  R_,   O_,    A_ },   /* AM-3: R beside the CO search */
};

/* the lock-file rows probed by name */
static const char *const lock_name[RW_N] = {
    [RW_CYCLER] = "core-cycler.lock", [RW_CO_SEARCH] = "co-search.lock", [RW_MEMTEST] = "memtest.lock",
    [RW_CPU_CHECK] = "cpu-check.lock", [RW_CPU_WRITE] = "cpu-write.lock",
};

/* what runs and where to stop it (a lock may be this window's own: "this or another SRS window") */
static const char *const row_why[RW_N] = {
    [RW_STRESS] = "Stress & Burnin is running in this SRS window; stop it first on its page.",
    [RW_GPU] = "a GPU test is running in this SRS window; stop it first on its page.",
    [RW_BURNER_SEARCH] = "an SRS Burner search is running; wait for it or press Stop on its page.",
    [RW_CYCLER] = "a Core Cycler run is in progress in this or another SRS window; wait for it or press Stop on its page.",
    [RW_CO_SEARCH] = "a CO search is running in this or another SRS window; wait for it or press Stop on its page.",
    [RW_MEMTEST] = "a Memory Test run is in progress in this or another SRS window; wait for it or press Stop on its page.",
    [RW_CPU_CHECK] = "a CPU check is running in this or another SRS window; wait for it or press Stop on its page.",
    [RW_CPU_WRITE] = "a live CPU setting session is open in this or another SRS window; end it on its page first.",
};

/* is row rw running now? (bench: who / pid of the other holder) */
static int row_running(int rw, char *who, size_t wn, int *pid)
{
    switch (rw) {
    case RW_STRESS: return burn_active() != 0;
    case RW_GPU: return gpu_busy() != 0;
    case RW_BURNER_SEARCH: return gtr_running(NULL, NULL, 0) != 0;
    case RW_BENCH: return bench_lock_other(who, wn, pid) != 0;
    default: return rr_lock_busy(lock_name[rw]);
    }
}

/* the first row (in probe order) whose cell for self is want and that runs: its why in why. 1 = found */
static int gate(int self, int want, char *why, size_t n)
{
    int rw;
    if (n) why[0] = 0;
    if (self < 0 || self >= NKIND) return 0;
    for (rw = 0; rw < RW_N; rw++) {
        char who[100] = "";
        int pid = 0;
        if (cell[self][rw] != want || !row_running(rw, who, sizeof who, &pid)) continue;
        if (!n) return 1;
        if (rw == RW_BENCH)   /* 3.2's words (cli.c), so the callers keep their text */
            snprintf(why, n, "another SRS benchmark (%s, PID %d) is running; two loads at once skew each other's results.",
                     who[0] ? who : "a benchmark", pid);
        else snprintf(why, n, "%s", row_why[rw]);
        return 1;
    }
    return 0;
}

int lg_blocked(int self, char *why, size_t n) { return gate(self, R_, why, n); }
int lg_ask(int self, char *why, size_t n) { return gate(self, A_, why, n); }
