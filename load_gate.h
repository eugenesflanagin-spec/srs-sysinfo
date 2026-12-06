/* load_gate.h - one gate for every SRS load that must not run beside another (4.0, contract section 7): may a load of
 * kind self start now? lg_blocked = refused (R), lg_ask = ask first (3.2's bench.lock rule: warn, Start asks, the CLI
 * refuses without a terminal and --yes starts). Both say in why, in plain words, which other load runs and where to stop
 * it. Reads only: they take no lock, start nothing and change nothing.
 *
 * The rows (what each kind of running load is probed by), in the order lg_blocked looks at them:
 *   1. this process:   LG_STRESS = burn_active(), LG_GPU = gpu_busy()
 *   2. lock files, all processes, probed by NAME (rr_lock_busy) or through their owner's helper:
 *        LG_BURNER_SEARCH = gtr_running() (burner-search.lock), LG_CYCLER = core-cycler.lock, LG_CO_SEARCH =
 *        co-search.lock, LG_MEMTEST = memtest.lock, LG_CPU_CHECK = cpu-check.lock, LG_CPU_WRITE = cpu-write.lock
 *   3. last, LG_BENCH = bench_lock_other() (bench.lock held by another live process)
 * The first row that refuses (or asks) names the load in why.
 *
 * The matrix (R = lg_blocked 1, Ask = lg_ask 1, - = 0; "3.2" cells keep their 3.2 code and give 0 here):
 *   self \ running   STRESS/GPU  BENCH  BURNER_SEARCH  heavy (CYCLER, CO_SEARCH, MEMTEST, CPU_CHECK)  CPU_WRITE
 *   STRESS/GPU/BENCH    3.2       Ask       3.2              R                                           -
 *   BURNER_SEARCH       3.2       3.2       R (own row)      R                                           -
 *   CYCLER/MEMTEST/
 *     CPU_CHECK         R         Ask       R                R (own row skipped)                         -
 *   CO_SEARCH           R         Ask       R                R (own row skipped)                         R
 *   CPU_WRITE           R         Ask       R                R                                           - (own row)
 * LG_CPU_WRITE (chain D's live CPU session) and the CO search exclude each other (amendment AM-3). Of the other loads, a
 * live CPU session refuses none (column "-"), and every heavy load, the Burner search and this window's Stress & Burnin
 * or GPU test refuse a live CPU write (its row, section 7's "Live CPU write by D").
 *
 * Own row. lg_blocked(self) never probes the row of self's own lock (core-cycler.lock for LG_CYCLER, burner-search.lock
 * for LG_BURNER_SEARCH, cpu-write.lock for LG_CPU_WRITE, ...): the caller takes its own lock FIRST with rr_lock_take (a
 * second run of the same kind fails there), then calls lg_blocked. (The matrix's R of a Burner search against a Burner
 * search is that own lock: gtr_running also sees this process's own lock, so probing it would refuse the search that
 * just took it.) Two different loads starting at once may then both be
 * refused, but never both run. LG_BENCH's own column stays Ask: bench_lock_other never counts this process's own
 * bench.lock, so a benchmark is asked only about another process's.
 *
 * This process's own locks count. rr_lock_busy probes through a new open file description, so a lock this same process
 * holds (another page of this window) is reported as busy like another process's. That is why why says "in this or
 * another SRS window".
 *
 * Call lg_* from the thread that runs the window's other start gates (the GTK main thread; the CLI's main thread), as
 * 3.2's own gates: bench_lock_other and gtr_running keep static state.
 * srs-burnerd's one-session rule (cpu-session-active) stays the service-side net behind this gate.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_LOAD_GATE_H
#define SRS_LOAD_GATE_H

#include <stddef.h>

/* the kinds of load (append only: the values are shared by chains A, B, C and D) */
enum { LG_STRESS,           /* Stress & Burnin (this process) */
       LG_GPU,              /* a GPU test (this process) */
       LG_BENCH,            /* a benchmark (bench.lock) */
       LG_BURNER_SEARCH,    /* an SRS Burner search (burner-search.lock) */
       LG_CYCLER,           /* the Core Cycler (core-cycler.lock) */
       LG_CO_SEARCH,        /* the CO search (co-search.lock) */
       LG_MEMTEST,          /* Memory Test (memtest.lock) */
       LG_CPU_CHECK,        /* a CPU check (cpu-check.lock) */
       LG_CPU_WRITE };      /* AM-3: chain D's live CPU session (cpu-write.lock, held by D's client for the whole session) */

/* 1 = refused (R): why (n bytes) names the other load and where to stop it, as a sentence that starts in lower case
   ("a Core Cycler run is going in this or another SRS window; wait for it or press Stop on its page."). 0 = not refused
   (why = ""). A self that is not one of the kinds above is never refused (nor asked) */
int lg_blocked(int self, char *why, size_t n);

/* 1 = ask first (another process's bench.lock): why = "another SRS benchmark (TEST, PID N) is running; two loads at once
   skew each other's results." (3.2's words). 0 = no need to ask (why = ""). Call it after lg_blocked said 0 */
int lg_ask(int self, char *why, size_t n);

#endif
