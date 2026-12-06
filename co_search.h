/* co_search.h - the CO search's decisions (SRS 3.3 / 4.0 chain A; design 6.1 steps 3-6 with the refinements of section 14):
 * which Curve Optimizer (CO) value each core gets next, with which test set, and what a verdict means. PURE: no I/O, no
 * globals, no locks, no allocation (except csr_json). The runner (co_run.c) asks csr_next what to do, does it (writes the
 * values through srs-burnerd, runs the loads) and reports the verdict with csr_result.
 *
 * Notation: b = the core's BIOS (start) value, F = the floor (lowest CO allowed), C = the cap (CSR_CAP = 0),
 * K = min(C, b) = the core's back-off ceiling (csr_ceiling). "Back off from x": w = min(x + 2, K); w == b ends the core
 * FOUND = b, note AT_BIOS, with NO retest (b already passed the Standard set in this search); else BACKING_OFF at w with
 * the Standard set.
 *
 * Per core (PH_CORES, one core at a time, in order):
 *   WAIT -> BIOS_CHECK (b, Standard; chosen as the core under test):
 *       fail: BIOS_FAIL "unstable at your BIOS value - raise it", no search;
 *       pass: b <= F: FOUND = b (AT_FLOOR); b > C: SKIPPED (owner Q6, never written); else STEPPING at max(b - 2, F).
 *   STEPPING v (Quick, the coarse step 2, owner Q9): pass: v == F: CONFIRM at F, else STEPPING at max(v - 2, F);
 *       fail: p = the last Quick pass (or b); p - v >= 2: REFINE at v + 1 (Quick, the fine step 1), else back off from v.
 *   REFINE u = v + 1: pass: back off from v; fail: back off from u.
 *   CONFIRM F (Standard): pass: FOUND = F (FLOOR); fail: back off from F.
 *   BACKING_OFF w (Standard): pass: FOUND = w; fail: back off from w.
 *   The next core: the first core in order that is not final (WAIT, or a FOUND core reopened by a late error).
 * PH_FINAL: every FOUND core at its found value, the others at b; the Standard set rotates over the FOUND cores in
 *   order (BIOS_FAIL / CAP_FAIL / SKIPPED cores stay at b and are not in it, owner Q4). A fail on core k: found_k >= K_k:
 *   CAP_FAIL "unstable at your BIOS value with the other cores at their new values", k back at b and out of the
 *   rotation; else found_k = min(found_k + 2, K_k), note RAISED_FINAL (AT_BIOS when it reaches b); final_round++ and
 *   the rotation restarts. final_round is 1 in the first round (0 before FINAL, and when the rotation is empty).
 *   An empty rotation skips FINAL.
 * PH_LATE: one CSR_ACT_LATE_WAIT (want as in FINAL), then PH_DONE.
 *
 * Every CO the module decides (a step, a refine, a back-off, a final-run raise) is clamped into [F, K], so into
 * [CS_CO_MIN, CSR_CAP], K applied last. A core's own BIOS value is the one exception: it is never a write (a core with a
 * positive BIOS CO keeps want = b, owner Q6). In PH_CORES only the test core's want differs from its BIOS value.
 *
 * The verdict in flight: after a csr_next of kind CSR_ACT_TEST / CSR_ACT_LATE_WAIT the runner always calls csr_result
 * (or csr_crash after a crash and Resume). A csr_late_error that restarts the final run (PH_FINAL / PH_LATE), or that
 * names the core under test in PH_CORES, makes that verdict VOID: cur = -1 until the next csr_result, which is then
 * dropped (its test ran with values that no longer hold, or its own core already failed). csr_next is still valid at
 * cur == -1 (it gives the test that comes next), and csr_from_json accepts it; a dropped verdict only repeats a test.
 *
 * Indexes: test_idx, want[] and every idx argument are indexes into c[] (0 .. n - 1); "Core N" is c[i].core.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CO_SEARCH_H
#define SRS_CO_SEARCH_H

#include <stddef.h>
#include "cpu_smu.h"

#define CSR_STEP_COARSE 2           /* the first pass (owner Q9, spec 14) */
#define CSR_STEP_FINE 1             /* the refine step at the first failure */
#define CSR_BACKOFF 2
#define CSR_CAP 0
#define CSR_FLOOR_DEFAULT (-30)
enum { CSR_QUICK, CSR_STANDARD };
enum { CSR_WAIT, CSR_BIOS_CHECK, CSR_STEPPING, CSR_REFINE, CSR_CONFIRM, CSR_BACKING_OFF,
       CSR_FOUND, CSR_BIOS_FAIL, CSR_CAP_FAIL, CSR_SKIPPED };                 /* per core */
enum { CSR_PH_CORES, CSR_PH_FINAL, CSR_PH_LATE, CSR_PH_DONE };
enum { CSR_ACT_TEST, CSR_ACT_LATE_WAIT, CSR_ACT_DONE };
enum { CSR_NOTE_NONE, CSR_NOTE_FLOOR, CSR_NOTE_AT_FLOOR, CSR_NOTE_AT_BIOS, CSR_NOTE_RAISED_FINAL };
typedef struct {
    int core, bios, state, value, best_quick, found, failed_at, note;   /* value: the CO being tested (searching states);
                                       best_quick: the last Quick pass; found: FOUND's value; failed_at: the last failed
                                       value; CS_CO_NONE = none */
    char why[96];                   /* the last failure's words, or the fixed sentence of BIOS_FAIL / CAP_FAIL / SKIPPED */
} csr_core;
typedef struct {
    int floor, cap, n;
    csr_core c[CT_MAX_CORES];
    int phase, cur, final_round;    /* cur: the index under test (PH_CORES) or whose final turn it is (PH_FINAL);
                                       -1 in PH_LATE / PH_DONE, or while the verdict in flight is void (see above) */
} csr_state;
typedef struct {
    int kind, test_idx, set;        /* test_idx and set: -1 for CSR_ACT_LATE_WAIT / CSR_ACT_DONE */
    int want[CT_MAX_CORES];         /* the CO every core (index-aligned with c[]) has during this test */
} csr_action;

/* 0, or -1 with why: n in 1 .. CT_MAX_CORES, floor in CS_CO_MIN .. 0, cap == CSR_CAP, cores distinct in
   0 .. CT_MAX_CORES - 1, every BIOS value in CS_CO_MIN .. CS_CO_MAX (a value outside is not believed) */
int   csr_init(csr_state *s, const int *core, const int *bios, int n, int floor, int cap, char *why, size_t wn);
void  csr_next(const csr_state *s, csr_action *a);
void  csr_result(csr_state *s, int pass, const char *why);     /* verdict of the last CSR_ACT_TEST (or the late wait: pass = no error) */
/* "value failed on core idx" (value chosen by the crash charge, Task 11), the PC went down: no verdict follows.
   BIOS_CHECK (or WAIT): BIOS_FAIL; STEPPING / REFINE / CONFIRM / BACKING_OFF: back off from value, no refine, but
   never to a CO deeper than the deepest back-off a failure of the present step could give (STEPPING v: v + 2,
   REFINE u: u + 1, CONFIRM: F + 2, BACKING_OFF w: w), and a value outside CS_CO_MIN .. CS_CO_MAX counts as the present
   one. A FOUND core (the "idle" step after its verdict, the value still on it): a value deeper than found was already
   charged by that verdict - no change; else in PH_CORES CAP_FAIL at K or back off from max(value, found) (reopened),
   in PH_FINAL / PH_LATE a final-run fail. BIOS_FAIL / CAP_FAIL / SKIPPED, PH_DONE, a bad idx: no change */
void  csr_crash(csr_state *s, int idx, int value, const char *why);
/* a machine-check error tied to core idx, not under test (design 10: its last value + 2, capped at b). PH_CORES:
   FOUND: CAP_FAIL "machine-check error at your BIOS value" when found >= K, else back off from found (reopened);
   WAIT: BIOS_FAIL "machine-check error before its turn, at your BIOS value"; the core under test: a fail of its
   present step (as csr_crash at its value) and the verdict in flight is void; a reopened core still waiting its turn:
   no change (one error is charged once). PH_FINAL / PH_LATE: a FOUND core: a final-run fail, the verdict in flight void.
   BIOS_FAIL / CAP_FAIL / SKIPPED (F26), PH_DONE, a bad idx: no change */
void  csr_late_error(csr_state *s, int idx);
int   csr_ceiling(const csr_state *s, int idx);                /* K = min(cap, bios) of core idx; CS_CO_NONE for a bad idx */
int   csr_table(const csr_state *s, char *b, size_t n);        /* "Core 0: -27, Core 1: -24, ..." (FOUND cores only); returns the found count */
char *csr_json(const csr_state *s);                            /* malloc'd; NULL when out of memory */
/* 0 / -1 (why). Every field is checked as csr_init does, and the state against itself (a value outside [F, K], a
   state that cannot exist in its phase, cur pointing at a core that is not under test ...): the record is the way
   back into CO writes at Resume, so a damaged one is refused, never repaired. On -1 *s is zeroed (n = 0: csr_next
   gives CSR_ACT_DONE) */
int   csr_from_json(const char *obj, csr_state *s, char *why, size_t n);

#endif
