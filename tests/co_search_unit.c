/* tests/co_search_unit.c - co_search.c, the CO search's decisions (pure): every state change of a core (the BIOS check,
 * the coarse step-2 Quick pass, the refine step 1, the confirm at the floor, the +2 Standard back-off that never goes
 * above the BIOS value), the final run together and its raises, the late wait, late machine-check errors, crash charges,
 * the table, the JSON record both ways, and a property test over 10 000 random searches (a progress measure that falls
 * with every action, the bound, every CO inside its limits).
 *
 *   dist/test/co-search-unit      (make test-co-search runs it, under ASan / UBSan / LeakSanitizer)
 *
 * SAFETY: no I/O at all - nothing is written to a CPU, no load runs.
 *
 * Built with -DCO_RUN_UNIT it is the RUNNER's unit instead (co_run.c, 4.0 chain A Task 10):
 *
 *   dist/test/co-run-unit SRS-BURNERD-TEST FAKE-SYSFS.SO FAKE-SYSTEMCTL      (make test-co-search runs it too)
 *
 * whole searches against srs-burnerd's TEST build on the made-up SMU (tests/fake_sysfs.c, preloaded into the service only),
 * in a scratch root, HOME, state folder and runtime folder under a mkdtemp folder in /tmp: the writes in order, the record
 * before every write, safety stops, a program that starts mid-search, the heartbeat tied to progress, late machine-check
 * errors, Stop, an unwritable record and the load gates both ways. SAFETY: never the installed service, the real socket, the
 * real SMU or the zensmu / ruv locks; no sudo or pkexec. The loads are the Core Cycler's checked Integer load for 1 s
 * (SRS_TEST_CYCLER_SECS=1) on CPU 0 or CPU 1, one at a time (owner Q10). The service it starts is ended by its PID.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifdef CO_RUN_UNIT
#define _GNU_SOURCE
#endif
#include "co_search.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } } while (0)
/* a CHECK that prints when it passes too (the named assertions of each case) */
#define SAY(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__); } else printf("  ok    %s\n", msg); } while (0)

#ifndef CO_RUN_UNIT
/* ------------------------------------------------------------------ helpers */
#define MAXLOG 4096
typedef struct { int phase, kind, test_idx, set, state, want[16]; } rec;
static rec lg[MAXLOG];
static int nlg;

static void logit(const csr_state *s, const csr_action *a)
{
    rec *r = &lg[nlg < MAXLOG ? nlg : MAXLOG - 1];
    int j;
    r->phase = s->phase;
    r->kind = a->kind;
    r->test_idx = a->test_idx;
    r->set = a->set;
    r->state = a->test_idx >= 0 ? s->c[a->test_idx].state : -1;
    for (j = 0; j < 16; j++) r->want[j] = j < s->n ? a->want[j] : 0;
    if (nlg < MAXLOG) nlg++;
}

/* csr_next and, as the runner does, csr_begin right before the action starts (not again while one is in flight) */
static void next_(const csr_state *cs, csr_action *a)
{
    csr_state *s = (csr_state *)cs;
    csr_next(s, a);
    if (a->kind != CSR_ACT_DONE && !s->inflight) csr_begin(s, a);
}

static void init_or_die(csr_state *s, int n, const int *bios, int floor)
{
    int core[CT_MAX_CORES], i;
    char why[160] = "";
    for (i = 0; i < n; i++) core[i] = i;
    if (csr_init(s, core, bios, n, floor, CSR_CAP, why, sizeof why)) { printf("  FAIL  csr_init: %s\n", why); fails++; exit(1); }
}

/* the judge: 1 = the test passes */
typedef int (*judge_fn)(const csr_state *s, const csr_action *a, void *ctx);

/* a core is unstable at and below thr[core] (CS_CO_NONE = never) */
static int j_unstable(const csr_state *s, const csr_action *a, void *ctx)
{
    const int *thr = ctx;
    (void)s;
    if (a->kind != CSR_ACT_TEST) return 1;
    return thr[a->test_idx] == CS_CO_NONE || a->want[a->test_idx] > thr[a->test_idx];
}
static int j_pass(const csr_state *s, const csr_action *a, void *ctx) { (void)s; (void)a; (void)ctx; return 1; }

/* csr_next / csr_result until DONE; logs every action; returns the number of actions (DONE not counted), -1 = no end */
static int drive(csr_state *s, judge_fn j, void *ctx, int max)
{
    int k;
    for (k = 0; k < max; k++) {
        csr_action a;
        next_(s, &a);
        logit(s, &a);
        if (a.kind == CSR_ACT_DONE) return k;
        csr_result(s, j(s, &a, ctx), "wrong result");
    }
    return -1;
}

static int count_core_tests(int idx, int phase)
{
    int i, c = 0;
    for (i = 0; i < nlg; i++) if (lg[i].kind == CSR_ACT_TEST && lg[i].test_idx == idx && lg[i].phase == phase) c++;
    return c;
}

/* ------------------------------------------------------------------ the measures (from the public state only) */
static int imax(int a, int b) { return a > b ? a : b; }
static int ceil2(int x) { return x <= 0 ? 0 : (x + 1) / 2; }
static int kof(const csr_state *s, int i) { return s->c[i].bios < s->cap ? s->c[i].bios : s->cap; }
static int is_final(int st) { return st == CSR_FOUND || st == CSR_BIOS_FAIL || st == CSR_CAP_FAIL || st == CSR_SKIPPED; }
static int excluded(int st) { return st == CSR_BIOS_FAIL || st == CSR_CAP_FAIL || st == CSR_SKIPPED; }

/* back-off tests from the first back-off value w up to (not including) b */
static int bk(int b, int w) { return w >= b ? 0 : ceil2(b - w); }
static int cost_step(int F, int b, int v, int p)   /* STEPPING at v, the last pass p: the worst count of tests left */
{
    int pass = v <= F ? 1 + bk(b, F + 2) : cost_step(F, b, imax(v - 2, F), v);
    int fail = p - v >= 2 ? 1 + bk(b, v + 2) : bk(b, v + 2);
    return 1 + imax(pass, fail);
}
static int core_cost(const csr_state *s, int i)   /* the values still left to test on core i, worst case (PH_CORES) */
{
    const csr_core *c = &s->c[i];
    int F = s->floor, b = c->bios;
    switch (c->state) {
    case CSR_WAIT: case CSR_BIOS_CHECK:
        return (b <= F || b > s->cap) ? 1 : 1 + cost_step(F, b, imax(b - 2, F), b);
    case CSR_STEPPING: return cost_step(F, b, c->value, c->best_quick != CS_CO_NONE ? c->best_quick : b);
    case CSR_REFINE: return 1 + bk(b, c->value + 1);
    case CSR_CONFIRM: return 1 + bk(b, F + 2);
    case CSR_BACKING_OFF: return bk(b, c->value);
    default: return 0;
    }
}
/* the deepest value core i can still end FOUND at (only rises) */
static int lo_of(const csr_state *s, int i)
{
    const csr_core *c = &s->c[i];
    switch (c->state) {
    case CSR_WAIT: case CSR_BIOS_CHECK: return c->bios <= s->floor ? c->bios : s->floor;
    case CSR_STEPPING: case CSR_CONFIRM: return s->floor;
    case CSR_REFINE: return c->value + 1;
    case CSR_BACKING_OFF: return c->value;
    case CSR_FOUND: return c->found;
    default: return 0;
    }
}
static int possible(const csr_state *s, int i) { return !excluded(s->c[i].state) && s->c[i].bios <= s->cap; }
/* H: what late errors and crashes can still take away (never rises; falls with every one that changes a value) */
static long headroom(const csr_state *s)
{
    long h = 0;
    int i;
    for (i = 0; i < s->n; i++) {
        if (excluded(s->c[i].state)) continue;
        if (s->c[i].bios > s->cap) h += 1;
        else h += s->c[i].bios - lo_of(s, i) + 1;
    }
    return h;
}
/* PHI: the sum of the values still left to test, plus the possible final-run raises (R) times a round, plus the
   rounds' own tests; falls by at least 1 with every action */
static long measure(const csr_state *s)
{
    long sum = 0, R = 0, N = 0, rem;
    int i;
    if (s->phase == CSR_PH_DONE) return 0;
    for (i = 0; i < s->n; i++) {
        if (s->phase == CSR_PH_CORES) sum += core_cost(s, i);
        if (possible(s, i)) {
            int lo = lo_of(s, i), K = kof(s, i);
            N++;
            R += lo >= K ? 1 : ceil2(K - lo) + 1;
        }
    }
    if (s->phase == CSR_PH_LATE) return R * (N + 1) + 1;
    if (s->phase == CSR_PH_CORES) rem = N + 1 + (s->inflight == 2 ? 1 : 0);
    else if (s->inflight == 2 || s->cur < 0) rem = N + 2;
    else { rem = 1; for (i = s->cur; i < s->n; i++) if (s->c[i].state == CSR_FOUND) rem++; }
    return sum + R * (N + 1) + rem;
}

/* the rules every action keeps: kind, the want of every core, in PH_CORES only the test core moves */
static int action_ok(const csr_state *s, const csr_action *a, char *why, size_t wn)
{
    int j;
    if (a->kind != CSR_ACT_TEST && a->kind != CSR_ACT_LATE_WAIT && a->kind != CSR_ACT_DONE) { snprintf(why, wn, "kind %d", a->kind); return 0; }
    if (a->kind == CSR_ACT_TEST && (a->test_idx < 0 || a->test_idx >= s->n)) { snprintf(why, wn, "test_idx %d", a->test_idx); return 0; }
    if (a->kind == CSR_ACT_TEST && a->set != CSR_QUICK && a->set != CSR_STANDARD) { snprintf(why, wn, "set %d", a->set); return 0; }
    for (j = 0; j < s->n; j++) {
        int w = a->want[j], b = s->c[j].bios, K = kof(s, j);
        if (w == b) continue;
        if (excluded(s->c[j].state) || b > s->cap) { snprintf(why, wn, "want[%d] = %d written to a %s core (bios %d)", j, w, excluded(s->c[j].state) ? "BIOS_FAIL / CAP_FAIL / SKIPPED" : "positive-BIOS", b); return 0; }
        if (w < s->floor || w > K) { snprintf(why, wn, "want[%d] = %d outside [%d, %d], bios %d", j, w, s->floor, K, b); return 0; }
        if (w < CS_CO_MIN || w > CSR_CAP) { snprintf(why, wn, "want[%d] = %d outside the CO range", j, w); return 0; }
        if (s->phase == CSR_PH_CORES && j != a->test_idx) { snprintf(why, wn, "PH_CORES: core %d moved (test %d)", j, a->test_idx); return 0; }
        if (a->kind == CSR_ACT_DONE) { snprintf(why, wn, "DONE: core %d not at bios", j); return 0; }
    }
    return 1;
}

static int state_eq(const csr_state *x, const csr_state *y)
{
    int i;
    if (x->floor != y->floor || x->cap != y->cap || x->n != y->n || x->phase != y->phase || x->cur != y->cur ||
        x->final_round != y->final_round) return 0;
    for (i = 0; i < x->n; i++) {
        const csr_core *a = &x->c[i], *b = &y->c[i];
        if (a->core != b->core || a->bios != b->bios || a->state != b->state || a->value != b->value ||
            a->best_quick != b->best_quick || a->found != b->found || a->failed_at != b->failed_at || a->note != b->note ||
            strcmp(a->why, b->why)) return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ the cases of the brief */
static void t_csr_pass_to_floor(void)
{
    csr_state s;
    int bios[1] = { -10 }, i, n, ok = 1;
    printf("t_csr_pass_to_floor\n");
    init_or_die(&s, 1, bios, -30);
    nlg = 0;
    n = drive(&s, j_pass, NULL, 100);
    SAY(n == 14, "14 actions: Standard -10, 10 Quick, Standard -30, final, late wait");
    ok = lg[0].kind == CSR_ACT_TEST && lg[0].set == CSR_STANDARD && lg[0].want[0] == -10 && lg[0].phase == CSR_PH_CORES;
    SAY(ok, "first the BIOS value -10, Standard");
    for (i = 1, ok = 1; i <= 10; i++) ok &= lg[i].set == CSR_QUICK && lg[i].want[0] == -10 - 2 * i && lg[i].phase == CSR_PH_CORES;
    SAY(ok, "then Quick -12, -14 .. -30 (10 tests)");
    SAY(lg[11].set == CSR_STANDARD && lg[11].want[0] == -30 && lg[11].phase == CSR_PH_CORES && lg[11].state == CSR_CONFIRM,
        "then Standard at -30 (CONFIRM)");
    SAY(lg[12].phase == CSR_PH_FINAL && lg[12].set == CSR_STANDARD && lg[12].want[0] == -30, "then the final Standard");
    SAY(lg[13].kind == CSR_ACT_LATE_WAIT && lg[14].kind == CSR_ACT_DONE, "then the late wait, then DONE");
    SAY(s.c[0].found == -30 && s.c[0].note == CSR_NOTE_FLOOR && s.c[0].state == CSR_FOUND, "found -30, note FLOOR");
    SAY(s.phase == CSR_PH_DONE, "phase ends DONE");
}

static void t_csr_refine_pass(void)
{
    csr_state s;
    int bios[1] = { -10 }, thr[1] = { -16 };
    printf("t_csr_refine_pass\n");
    init_or_die(&s, 1, bios, -30);
    nlg = 0;
    drive(&s, j_unstable, thr, 100);
    SAY(lg[3].set == CSR_QUICK && lg[3].want[0] == -16, "Quick -16 (fails)");
    SAY(lg[4].set == CSR_QUICK && lg[4].want[0] == -15 && lg[4].state == CSR_REFINE, "refine Quick -15 (passes)");
    SAY(lg[5].set == CSR_STANDARD && lg[5].want[0] == -14 && lg[5].state == CSR_BACKING_OFF && lg[5].phase == CSR_PH_CORES,
        "back-off Standard at -14 (from -16)");
    SAY(s.c[0].found == -14 && s.c[0].failed_at == -16, "a pass gives found -14");
}

static void t_csr_refine_fail(void)
{
    csr_state s;
    int bios[1] = { -10 }, thr[1] = { -15 };
    printf("t_csr_refine_fail\n");
    init_or_die(&s, 1, bios, -30);
    nlg = 0;
    drive(&s, j_unstable, thr, 100);
    SAY(lg[4].set == CSR_QUICK && lg[4].want[0] == -15 && lg[4].state == CSR_REFINE, "refine Quick -15 (fails)");
    SAY(lg[5].set == CSR_STANDARD && lg[5].want[0] == -13 && lg[5].state == CSR_BACKING_OFF, "back-off Standard at -13");
    SAY(s.c[0].found == -13 && s.c[0].failed_at == -15, "a pass gives found -13");
}

static void t_csr_fail_backoff(void)
{
    csr_state s;
    csr_action a;
    int bios[1] = { -10 }, thr[1] = { -28 }, k;
    printf("t_csr_fail_backoff\n");
    init_or_die(&s, 1, bios, -30);
    for (k = 0; k < 100; k++) {   /* down to -26, -28 fails, refine -27 passes */
        next_(&s, &a);
        if (a.kind != CSR_ACT_TEST || s.c[0].state == CSR_BACKING_OFF) break;
        csr_result(&s, j_unstable(&s, &a, thr), "wrong result");
    }
    SAY(s.c[0].best_quick == -27 && s.c[0].failed_at == -28, "-26 passed, -28 failed, refine -27 passed");
    SAY(a.kind == CSR_ACT_TEST && a.set == CSR_STANDARD && a.want[0] == -26, "next: set == CSR_STANDARD && want[0] == -26");
}

static void t_csr_clamp_floor(void)
{
    csr_state s;
    int bios[1] = { -29 }, thr[1] = { -30 }, i, ok;
    printf("t_csr_clamp_floor\n");
    init_or_die(&s, 1, bios, -30);
    nlg = 0;
    drive(&s, j_pass, NULL, 100);
    SAY(lg[1].set == CSR_QUICK && lg[1].want[0] == -30, "the first step is Quick -30 (clamped)");
    SAY(lg[2].set == CSR_STANDARD && lg[2].want[0] == -30 && lg[2].state == CSR_CONFIRM, "a pass gives CONFIRM -30");
    init_or_die(&s, 1, bios, -30);
    nlg = 0;
    drive(&s, j_unstable, thr, 100);
    for (i = 0, ok = 1; i < nlg; i++) ok &= lg[i].state != CSR_REFINE && lg[i].want[0] >= -30 && lg[i].want[0] <= -29;
    SAY(ok, "-30 fails: no refine (p - v = 1), no want outside [-30, -29]");
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -29 && s.c[0].note == CSR_NOTE_AT_BIOS, "FOUND -29, note AT_BIOS");
    SAY(count_core_tests(0, CSR_PH_CORES) == 2, "no further test of that core (BIOS check + Quick -30 only)");
}

static void t_csr_backoff_to_bios(void)
{
    csr_state s;
    int bios[1] = { -10 }, thr[1] = { -11 }, i, ok = 1, std10 = 0;
    printf("t_csr_backoff_to_bios\n");
    init_or_die(&s, 1, bios, -30);
    nlg = 0;
    drive(&s, j_unstable, thr, 100);
    SAY(lg[1].want[0] == -12 && lg[2].want[0] == -11 && lg[2].state == CSR_REFINE, "Quick -12 fails, refine -11 fails");
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS, "FOUND -10, note AT_BIOS");
    for (i = 0; i < nlg; i++) {
        if (lg[i].want[0] == -9) ok = 0;
        if (lg[i].phase == CSR_PH_CORES && lg[i].kind == CSR_ACT_TEST && lg[i].set == CSR_STANDARD && lg[i].want[0] == -10) std10++;
    }
    SAY(std10 == 1, "no Standard retest at -10 (only the BIOS check)");
    SAY(ok, "no action with want[0] == -9");
}

static int j_chain(const csr_state *s, const csr_action *a, void *ctx)
{
    int v = a->want[0];
    (void)s; (void)ctx;
    if (a->kind != CSR_ACT_TEST) return 1;
    return !(v <= -13 || (v == -11 && a->set == CSR_STANDARD));
}

static void t_csr_backoff_chain_bios(void)
{
    csr_state s;
    int bios[1] = { -10 }, i, ok = 1;
    printf("t_csr_backoff_chain_bios\n");
    init_or_die(&s, 1, bios, -30);
    nlg = 0;
    drive(&s, j_chain, NULL, 100);
    SAY(lg[2].want[0] == -14 && lg[2].set == CSR_QUICK, "-14 coarse fails");
    SAY(lg[3].want[0] == -13 && lg[3].state == CSR_REFINE, "refine -13 fails");
    SAY(lg[4].want[0] == -11 && lg[4].set == CSR_STANDARD && lg[4].state == CSR_BACKING_OFF, "Standard -11 fails");
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS, "FOUND -10 AT_BIOS");
    for (i = 0; i < nlg; i++) ok &= lg[i].want[0] <= -10;
    SAY(ok, "no want for the searched core is ever above its bios");
}

static int j_core0_fails(const csr_state *s, const csr_action *a, void *ctx)
{
    (void)s; (void)ctx;
    return !(a->kind == CSR_ACT_TEST && a->test_idx == 0);
}

static int j_core0_fails_cores(const csr_state *s, const csr_action *a, void *ctx)
{
    (void)ctx;
    return !(a->kind == CSR_ACT_TEST && a->test_idx == 0 && s->phase == CSR_PH_CORES);
}

static void t_csr_bios_fail(void)
{
    csr_state s;
    int bios[2] = { -10, -10 }, i, ok = 1, quick = 0, fin = 0;
    printf("t_csr_bios_fail\n");
    init_or_die(&s, 2, bios, -30);
    nlg = 0;
    drive(&s, j_core0_fails, NULL, 200);
    SAY(s.c[0].state == CSR_BIOS_FAIL && !strcmp(s.c[0].why, "unstable at your BIOS value - raise it"),
        "BIOS_FAIL \"unstable at your BIOS value - raise it\"");
    for (i = 0; i < nlg; i++) {
        ok &= lg[i].want[0] == -10;
        if (lg[i].test_idx == 0 && (lg[i].set == CSR_QUICK || lg[i].state == CSR_STEPPING)) quick++;
        if (lg[i].test_idx == 0 && lg[i].phase == CSR_PH_FINAL) fin++;
    }
    SAY(count_core_tests(0, CSR_PH_CORES) == 1 && !quick, "no STEPPING action ever for that core");
    SAY(ok, "its want stays bios in every later action");
    SAY(!fin && count_core_tests(1, CSR_PH_FINAL) == 1, "the final rotation has core 1 only (owner Q4)");
    SAY(s.c[1].state == CSR_FOUND && s.c[1].found == -30, "core 1 searched on");
}

static void t_csr_bios_below_floor(void)
{
    csr_state s;
    int bios[1] = { -35 }, i, ok = 1;
    printf("t_csr_bios_below_floor\n");
    init_or_die(&s, 1, bios, -30);
    nlg = 0;
    drive(&s, j_pass, NULL, 100);
    SAY(count_core_tests(0, CSR_PH_CORES) == 1 && lg[0].set == CSR_STANDARD && lg[0].want[0] == -35, "one Standard test at -35");
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -35 && s.c[0].note == CSR_NOTE_AT_FLOOR, "FOUND -35, note AT_FLOOR");
    for (i = 0; i < nlg; i++) ok &= lg[i].want[0] == -35;
    SAY(ok, "no write action (every want == -35)");
}

static void t_csr_bios_positive(void)
{
    csr_state s;
    int bios[2] = { 3, -10 }, i, ok = 1;
    printf("t_csr_bios_positive\n");
    init_or_die(&s, 2, bios, -30);
    nlg = 0;
    drive(&s, j_pass, NULL, 200);
    SAY(s.c[0].state == CSR_SKIPPED && !strcmp(s.c[0].why, "BIOS CO above 0: not searched"), "SKIPPED \"BIOS CO above 0: not searched\"");
    for (i = 0; i < nlg; i++) ok &= lg[i].want[0] == 3;
    SAY(ok, "no action has want != bios for it (never written, owner Q6)");
    SAY(count_core_tests(0, CSR_PH_CORES) == 1 && count_core_tests(0, CSR_PH_FINAL) == 0, "one BIOS check, not in the final run");
}

static void t_csr_only_test_core_moves(void)
{
    csr_state s;
    int bios[4] = { -5, -10, -20, -2 }, thr[4] = { -17, CS_CO_NONE, -21, -3 }, i, ok = 1;
    char why[160] = "";
    printf("t_csr_only_test_core_moves\n");
    init_or_die(&s, 4, bios, -30);
    nlg = 0;
    drive(&s, j_unstable, thr, 500);
    for (i = 0; i < nlg; i++) {
        int j;
        if (lg[i].phase != CSR_PH_CORES) continue;
        for (j = 0; j < 4; j++) if (j != lg[i].test_idx && lg[i].want[j] != bios[j]) { ok = 0; snprintf(why, sizeof why, "action %d core %d", i, j); }
    }
    if (!ok) printf("        %s\n", why);
    SAY(ok, "in every PH_CORES action every want[j] == bios[j] for j != test_idx");
    SAY(s.phase == CSR_PH_DONE && s.c[0].found == -15 && s.c[1].found == -30 && s.c[2].found == -20 && s.c[3].found == -2,
        "the four found values (-15, -30, -20, -2 AT_BIOS)");
}

/* fail the first final turn of core `idx` */
typedef struct { const int *thr; int idx, done; } fin_ctx;
static int j_final_fail(const csr_state *s, const csr_action *a, void *ctx)
{
    fin_ctx *f = ctx;
    if (a->kind == CSR_ACT_TEST && s->phase == CSR_PH_FINAL && a->test_idx == f->idx && !f->done) { f->done = 1; return 0; }
    return j_unstable(s, a, (void *)f->thr);
}

static void t_csr_final_repeat(void)
{
    csr_state s;
    csr_action a;
    int bios[3] = { -10, -10, -10 }, thr[3] = { CS_CO_NONE, -22, CS_CO_NONE }, k;
    fin_ctx f = { thr, 1, 0 };
    printf("t_csr_final_repeat\n");
    init_or_die(&s, 3, bios, -30);
    for (k = 0; k < 500 && !f.done; k++) {
        next_(&s, &a);
        csr_result(&s, j_final_fail(&s, &a, &f), "wrong result");
    }
    SAY(f.done && s.c[1].state == CSR_FOUND && s.c[1].found == -18 && s.c[1].note == CSR_NOTE_RAISED_FINAL,
        "core 1 (found -20, bios -10) fails its final turn: found[1] == -18, RAISED_FINAL");
    SAY(s.final_round == 2, "final_round == 2");
    next_(&s, &a);
    SAY(a.kind == CSR_ACT_TEST && s.phase == CSR_PH_FINAL && a.test_idx == 0 && a.want[0] == -30 && a.want[1] == -18 && a.want[2] == -30,
        "the rotation restarts at core 0 with every found value applied");
    nlg = 0;
    drive(&s, j_pass, NULL, 100);
    SAY(s.phase == CSR_PH_DONE && s.c[1].found == -18 && count_core_tests(0, CSR_PH_FINAL) == 1 && count_core_tests(2, CSR_PH_FINAL) == 1,
        "round 2 runs all three cores and ends DONE");
}

static void t_csr_final_at_bios_fail(void)
{
    csr_state s;
    csr_action a;
    int bios[3] = { -10, -10, -10 }, thr[3] = { CS_CO_NONE, -11, CS_CO_NONE }, k, i, ok = 1;
    fin_ctx f = { thr, 1, 0 };
    printf("t_csr_final_at_bios_fail\n");
    init_or_die(&s, 3, bios, -30);
    for (k = 0; k < 500 && !f.done; k++) {
        if (s.phase == CSR_PH_FINAL && s.c[1].state != CSR_FOUND) break;
        next_(&s, &a);
        if (s.phase == CSR_PH_FINAL && a.test_idx == 1)
            SAY(s.c[1].note == CSR_NOTE_AT_BIOS && s.c[1].found == -10 && a.want[1] == -10, "core 1 is FOUND at its bios (AT_BIOS)");
        csr_result(&s, j_final_fail(&s, &a, &f), "wrong result");
    }
    SAY(s.c[1].state == CSR_CAP_FAIL && !strcmp(s.c[1].why, "unstable at your BIOS value with the other cores at their new values"),
        "it fails its final turn: CAP_FAIL \"unstable at your BIOS value with the other cores at their new values\"");
    SAY(s.final_round == 2, "final_round == 2");
    nlg = 0;
    drive(&s, j_pass, NULL, 100);
    for (i = 0; i < nlg; i++) ok &= lg[i].want[1] == -10 && !(lg[i].phase == CSR_PH_FINAL && lg[i].test_idx == 1);
    SAY(ok, "want[1] == bios from then on, the rotation without core 1");
    SAY(count_core_tests(0, CSR_PH_FINAL) == 1 && count_core_tests(2, CSR_PH_FINAL) == 1 && s.phase == CSR_PH_DONE, "cores 0 and 2 rotate on, DONE");
}

static void t_csr_late_reopen(void)
{
    csr_state s;
    csr_action a;
    int bios[3] = { -10, -10, -10 }, thr[3] = { -22, CS_CO_NONE, CS_CO_NONE }, k, i, first0 = -1, first2 = -1;
    printf("t_csr_late_reopen\n");
    init_or_die(&s, 3, bios, -30);
    for (k = 0; k < 100; k++) {
        next_(&s, &a);
        if (a.test_idx == 1) break;
        csr_result(&s, j_unstable(&s, &a, thr), "wrong result");
    }
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -20 && s.phase == CSR_PH_CORES, "core 0 FOUND at -20 (bios -10), core 1 under test");
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -18 && s.cur == 1, "the late error reopens core 0 at -18; core 1's test goes on");
    csr_result(&s, 1, NULL);
    nlg = 0;
    drive(&s, j_pass, NULL, 200);
    for (i = 0; i < nlg; i++) {
        if (lg[i].kind != CSR_ACT_TEST || lg[i].phase != CSR_PH_CORES) continue;
        if (lg[i].test_idx == 0 && first0 < 0) first0 = i;
        if (lg[i].test_idx == 2 && first2 < 0) first2 = i;
    }
    SAY(first0 >= 0 && lg[first0].set == CSR_STANDARD && lg[first0].want[0] == -18, "it is searched again, Standard at -18");
    SAY(first0 >= 0 && first2 > first0, "before the next WAIT core (core 2)");
    SAY(s.c[0].found == -18 && s.c[0].state == CSR_FOUND, "a pass gives found -18");
}

static void t_csr_late_wait_core(void)
{
    csr_state s;
    csr_action a;
    int bios[3] = { -10, -10, -10 };
    printf("t_csr_late_wait_core\n");
    init_or_die(&s, 3, bios, -30);
    next_(&s, &a);
    csr_late_error(&s, 2);
    SAY(s.c[2].state == CSR_BIOS_FAIL && strstr(s.c[2].why, "before its turn") &&
        !strcmp(s.c[2].why, "machine-check error before its turn, at your BIOS value"),
        "BIOS_FAIL \"machine-check error before its turn, at your BIOS value\"");
    csr_result(&s, 1, NULL);
    nlg = 0;
    drive(&s, j_pass, NULL, 200);
    SAY(!count_core_tests(2, CSR_PH_CORES) && !count_core_tests(2, CSR_PH_FINAL), "core 2 is never tested");
}

static void t_csr_late_skipped(void)
{
    csr_state s, before;
    csr_action a;
    int bios[3] = { 3, -10, -10 };
    printf("t_csr_late_skipped\n");
    init_or_die(&s, 3, bios, -30);
    next_(&s, &a);
    csr_result(&s, 1, NULL);
    SAY(s.c[0].state == CSR_SKIPPED, "core 0 (bios +3) SKIPPED");
    before = s;
    csr_late_error(&s, 0);
    SAY(!memcmp(&before, &s, sizeof s), "a late error on a SKIPPED core: no change (F26)");
}

static void t_csr_crash_value(void)
{
    csr_state s;
    csr_action a;
    int bios[1] = { -10 }, k, ok = 1;
    printf("t_csr_crash_value\n");
    init_or_die(&s, 1, bios, -30);
    for (k = 0; k < 100; k++) {
        next_(&s, &a);
        if (a.want[0] == -28) break;
        csr_result(&s, 1, NULL);
    }
    SAY(s.c[0].state == CSR_STEPPING && s.c[0].value == -28, "STEPPING at -28");
    csr_crash(&s, 0, -27, "crash");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -25 && !strcmp(s.c[0].why, "crash") && s.c[0].failed_at == -27,
        "csr_crash(0, -27, \"crash\"): BACKING_OFF at -25");
    next_(&s, &a);
    SAY(a.set == CSR_STANDARD && a.want[0] == -25, "next: Standard -25");
    nlg = 0;
    drive(&s, j_core0_fails_cores, NULL, 100);
    for (k = 0; k < nlg; k++) ok &= lg[k].state != CSR_REFINE && !(lg[k].test_idx == 0 && lg[k].set == CSR_QUICK) && lg[k].want[0] <= -10;
    SAY(ok, "no REFINE action (and no Quick) after the crash");
    SAY(s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS, "every back-off failing ends FOUND -10 AT_BIOS");
}

/* ------------------------------------------------------------------ more transitions (every rule of the brief) */
static void t_csr_confirm_fail(void)
{
    csr_state s;
    int bios[1] = { -10 };
    printf("t_csr_confirm_fail\n");
    init_or_die(&s, 1, bios, -14);
    nlg = 0;
    /* -12 Q, -14 Q pass; the CONFIRM at the floor (Standard) is the one that fails */
    {
        csr_action a;
        int k;
        for (k = 0; k < 100; k++) {
            next_(&s, &a);
            logit(&s, &a);
            if (a.kind == CSR_ACT_DONE) break;
            csr_result(&s, !(s.phase == CSR_PH_CORES && s.c[0].state == CSR_CONFIRM), "wrong result");
        }
    }
    SAY(lg[2].want[0] == -14 && lg[2].set == CSR_QUICK, "Quick -14 at the floor passes");
    SAY(lg[3].want[0] == -14 && lg[3].set == CSR_STANDARD && lg[3].state == CSR_CONFIRM, "CONFIRM Standard -14 fails");
    SAY(lg[4].want[0] == -12 && lg[4].set == CSR_STANDARD && lg[4].state == CSR_BACKING_OFF, "back off from the floor: Standard -12");
    SAY(s.c[0].found == -12 && s.c[0].note == CSR_NOTE_NONE && s.c[0].failed_at == -14, "a pass gives found -12");
}

static void t_csr_bios_at_floor_and_zero(void)
{
    csr_state s;
    int bios[3] = { -30, 0, -31 }, i, ok = 1;
    printf("t_csr_bios_at_floor_and_zero\n");
    init_or_die(&s, 3, bios, -30);
    nlg = 0;
    drive(&s, j_pass, NULL, 200);
    SAY(s.c[0].found == -30 && s.c[0].note == CSR_NOTE_AT_FLOOR && count_core_tests(0, CSR_PH_CORES) == 1, "bios == F: FOUND = b, AT_FLOOR");
    SAY(s.c[1].found == -30 && s.c[1].note == CSR_NOTE_FLOOR, "bios 0 (== cap) is searched");
    SAY(s.c[2].found == -31 && s.c[2].note == CSR_NOTE_AT_FLOOR, "bios -31 < F: AT_FLOOR");
    for (i = 0; i < nlg; i++) ok &= lg[i].want[1] <= 0 && lg[i].want[1] >= -30;
    SAY(ok, "bios 0: every want in [F, 0]");
}

static void t_csr_crash_states(void)
{
    csr_state s;
    csr_action a;
    int bios[2] = { -10, -10 }, thr[2] = { -16, CS_CO_NONE }, k;
    printf("t_csr_crash_states\n");
    /* BIOS_CHECK */
    init_or_die(&s, 2, bios, -30);
    next_(&s, &a);
    csr_crash(&s, 0, -10, "crashed the PC");
    SAY(s.c[0].state == CSR_BIOS_FAIL && !strcmp(s.c[0].why, "crashed the PC") && s.cur == 1 && s.c[1].state == CSR_BIOS_CHECK,
        "BIOS_CHECK crash: BIOS_FAIL, the next core");
    /* REFINE u = -15, charged at u */
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (s.c[0].state == CSR_REFINE) break; csr_result(&s, j_unstable(&s, &a, thr), "x"); }
    csr_crash(&s, 0, -15, "crash");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -13, "REFINE -15 crash at -15: BACKING_OFF -13");
    /* REFINE u = -15, charged at the value before (-16, still on the core) */
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (s.c[0].state == CSR_REFINE) break; csr_result(&s, j_unstable(&s, &a, thr), "x"); }
    csr_crash(&s, 0, -16, "crash");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -14, "REFINE -15 crash charged -16: BACKING_OFF -14");
    /* BACKING_OFF w = -14, charged at the deeper value still on the core (-16): w is tested again (Task 11 table) */
    next_(&s, &a);
    csr_crash(&s, 0, -16, "crash");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -14, "BACKING_OFF -14 crash charged -16 (not applied yet): retest -14");
    csr_crash(&s, 0, -14, "crash");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12, "BACKING_OFF -14 crash at -14: BACKING_OFF -12");
    /* garbage values */
    csr_crash(&s, 0, -50, "crash");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12, "a charge deeper than any back-off of the step: never deeper than -12");
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (a.want[0] == -20) break; csr_result(&s, 1, NULL); }
    csr_crash(&s, 0, CS_CO_NONE, "crash");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -18, "STEPPING -20, charge CS_CO_NONE: counts as -20, BACKING_OFF -18");
    csr_crash(&s, 0, 40, "crash");
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS, "a charge of +40: back to the BIOS value, AT_BIOS");
    /* CONFIRM */
    init_or_die(&s, 2, bios, -14);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (s.c[0].state == CSR_CONFIRM) break; csr_result(&s, 1, NULL); }
    csr_crash(&s, 0, -14, "crash");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12, "CONFIRM -14 crash: BACKING_OFF -12");
    /* FOUND in PH_CORES (the idle step after its last pass) */
    init_or_die(&s, 2, bios, -14);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (a.test_idx == 1) break; csr_result(&s, 1, NULL); }
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -14, "core 0 FOUND -14");
    csr_crash(&s, 0, -14, "crashed the PC");
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12 && s.cur == 1, "FOUND -14 crash at -14: reopened at -12, core 1 goes on");
    /* FINAL */
    init_or_die(&s, 2, bios, -14);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL) break; csr_result(&s, 1, NULL); }
    csr_crash(&s, 1, -14, "crashed the PC");
    SAY(s.c[1].found == -12 && s.c[1].note == CSR_NOTE_RAISED_FINAL && s.final_round == 2 && s.cur == 0, "FINAL crash: a final-run fail (+2), restart at core 0");
    next_(&s, &a);
    SAY(a.test_idx == 0 && s.phase == CSR_PH_FINAL, "the next action is core 0's final turn (no verdict is dropped after a crash)");
    /* no change */
    {
        csr_state b2;
        int bb[2] = { 3, -10 };
        init_or_die(&s, 2, bb, -30);
        next_(&s, &a);
        csr_result(&s, 1, NULL);
        b2 = s;
        csr_crash(&s, 0, -10, "crash");
        csr_crash(&s, 7, -10, "crash");
        csr_crash(&s, -1, -10, "crash");
        SAY(!memcmp(&b2, &s, sizeof s), "SKIPPED core, bad idx: no change");
    }
}

/* the "idle" crash (Task 11: the value still on the core after its verdict): a value the verdict already charged is
   not charged again */
static void t_csr_crash_idle_no_double(void)
{
    csr_state s, b2;
    csr_action a;
    int bios[2] = { -10, -10 }, b1[1] = { -10 }, thr[2] = { -11, CS_CO_NONE }, t1[1] = { -11 }, k;
    printf("t_csr_crash_idle_no_double\n");
    /* PH_CORES: Quick -12 fails, refine -11 fails -> FOUND -10 AT_BIOS; -11 still on the core */
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); csr_result(&s, j_unstable(&s, &a, thr), "wrong result"); if (s.c[0].state == CSR_FOUND) break; }
    SAY(s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS && s.phase == CSR_PH_CORES, "core 0 FOUND -10 AT_BIOS after refine -11 failed");
    b2 = s;
    csr_crash(&s, 0, -11, "crashed the PC");
    SAY(!memcmp(&b2, &s, sizeof s), "crash with -11 (already failed) on the core: no change, not CAP_FAIL");
    /* the last core: the phase is already FINAL */
    init_or_die(&s, 1, b1, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); csr_result(&s, j_unstable(&s, &a, t1), "wrong result"); if (s.c[0].state == CSR_FOUND) break; }
    SAY(s.phase == CSR_PH_FINAL && s.c[0].found == -10, "the last core: FOUND -10, phase FINAL");
    b2 = s;
    csr_crash(&s, 0, -11, "crashed the PC");
    SAY(!memcmp(&b2, &s, sizeof s), "FINAL, crash with -11 on the core: no change, not CAP_FAIL");
    /* FINAL after a raise: found -20 failed its turn -> -18, -20 still on the core */
    init_or_die(&s, 2, bios, -20);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL) break; csr_result(&s, 1, NULL); }
    csr_result(&s, 0, "wrong result");
    SAY(s.c[0].found == -18 && s.final_round == 2, "core 0's final turn failed: -20 -> -18, round 2");
    b2 = s;
    csr_crash(&s, 0, -20, "crashed the PC");
    SAY(!memcmp(&b2, &s, sizeof s), "crash with -20 (already charged) on the core: no second raise");
    csr_crash(&s, 0, -18, "crashed the PC");
    SAY(s.c[0].found == -16 && s.final_round == 3 && s.cur == 0, "crash with its found value -18 on the core: raised to -16 (Task 11's charge)");
    csr_crash(&s, 0, CS_CO_NONE, "crashed the PC");
    SAY(s.c[0].found == -14 && s.final_round == 4, "a charge that is not believable counts as its found value");
}

static void t_csr_late_found_at_bios_cores(void)
{
    csr_state s;
    csr_action a;
    int bios[3] = { -10, -35, -10 }, thr[3] = { -11, CS_CO_NONE, CS_CO_NONE }, k;
    printf("t_csr_late_found_at_bios_cores\n");
    init_or_die(&s, 3, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (a.test_idx == 2) break; csr_result(&s, j_unstable(&s, &a, thr), "x"); }
    SAY(s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS && s.c[1].found == -35 && s.c[1].note == CSR_NOTE_AT_FLOOR,
        "core 0 FOUND AT_BIOS, core 1 FOUND AT_FLOOR");
    csr_late_error(&s, 0);
    csr_late_error(&s, 1);
    SAY(s.c[0].state == CSR_CAP_FAIL && !strcmp(s.c[0].why, "machine-check error at your BIOS value") &&
        s.c[1].state == CSR_CAP_FAIL, "a late error at the BIOS value: CAP_FAIL \"machine-check error at your BIOS value\"");
    SAY(s.cur == 2, "core 2's test goes on");
    {
        csr_state b2 = s;
        csr_late_error(&s, 0);
        SAY(!memcmp(&b2, &s, sizeof s), "a late error on a CAP_FAIL core: no change");
    }
}

static void t_csr_late_reopen_waiting(void)
{
    csr_state s, b2;
    csr_action a;
    int bios[2] = { -10, -10 }, thr[2] = { -22, CS_CO_NONE }, k;
    printf("t_csr_late_reopen_waiting\n");
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (a.test_idx == 1) break; csr_result(&s, j_unstable(&s, &a, thr), "x"); }
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -18, "reopened at -18");
    b2 = s;
    csr_late_error(&s, 0);
    SAY(!memcmp(&b2, &s, sizeof s), "a second late error while it waits its turn: no change (charged once)");
}

static void t_csr_late_test_core(void)
{
    csr_state s;
    csr_action a;
    int bios[1] = { -10 }, k;
    printf("t_csr_late_test_core\n");
    init_or_die(&s, 1, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (a.want[0] == -16) break; csr_result(&s, 1, NULL); }
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12 && s.cur == 0 && s.inflight == 2,
        "an error tied to the core under test, in flight (STEPPING -16, -14 passed): charged at -14, so back-off -12; the action in flight is void");
    SAY(csr_result(&s, 1, NULL) == 0 && s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12 && s.cur == 0 && !s.inflight,
        "its PASS is dropped: -12 is not FOUND untested");
    next_(&s, &a);
    csr_result(&s, 1, NULL);
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -12, "the real test of -12 finds it");
}

static void t_csr_late_final(void)
{
    csr_state s;
    csr_action a;
    int bios[3] = { -10, -10, -10 }, k;
    printf("t_csr_late_final\n");
    init_or_die(&s, 3, bios, -20);
    for (k = 0; k < 200; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL && a.test_idx == 1) break; csr_result(&s, 1, NULL); }
    SAY(s.phase == CSR_PH_FINAL && s.final_round == 1 && a.test_idx == 1, "core 1's final turn in flight (round 1)");
    csr_late_error(&s, 2);
    SAY(s.c[2].found == -18 && s.c[2].note == CSR_NOTE_RAISED_FINAL && s.final_round == 2 && s.cur == 1 && s.inflight == 2,
        "a late error on core 2: +2, round 2, core 1's turn in flight is void");
    csr_result(&s, 1, NULL);
    SAY(s.cur == 0 && s.phase == CSR_PH_FINAL && s.c[1].found == -20, "core 1's PASS is dropped; the rotation restarts at core 0");
    for (k = 0; k < 200; k++) { next_(&s, &a); if (a.kind == CSR_ACT_LATE_WAIT) break; csr_result(&s, 1, NULL); }
    SAY(a.kind == CSR_ACT_LATE_WAIT && a.want[0] == -20 && a.want[1] == -20 && a.want[2] == -18, "the late wait with every found value");
    csr_late_error(&s, 0);
    SAY(s.phase == CSR_PH_FINAL && s.inflight == 2 && s.c[0].found == -18 && s.final_round == 3, "a late error in the wait: back to the final run, round 3, the wait void");
    csr_result(&s, 1, NULL);
    SAY(s.phase == CSR_PH_FINAL && s.cur == 0, "the wait's verdict is dropped; core 0 first");
    nlg = 0;
    drive(&s, j_pass, NULL, 100);
    SAY(s.phase == CSR_PH_DONE && count_core_tests(0, CSR_PH_FINAL) == 1 && count_core_tests(1, CSR_PH_FINAL) == 1 &&
        count_core_tests(2, CSR_PH_FINAL) == 1, "a full clean round, then DONE");
    /* late error on the turn's own core in FINAL, when it is at its BIOS value and the last in the rotation */
    {
        int b1[1] = { -10 }, t1[1] = { -11 };
        init_or_die(&s, 1, b1, -20);
        for (k = 0; k < 100; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL) break; csr_result(&s, j_unstable(&s, &a, t1), "x"); }
        csr_late_error(&s, 0);
        SAY(s.c[0].state == CSR_CAP_FAIL && s.phase == CSR_PH_FINAL && s.inflight == 2, "its own core at bios: CAP_FAIL, verdict void");
        csr_result(&s, 1, NULL);
        next_(&s, &a);
        SAY(s.phase == CSR_PH_LATE && a.kind == CSR_ACT_LATE_WAIT && a.want[0] == -10, "the empty rotation: one late wait at bios");
        csr_result(&s, 1, NULL);
        SAY(s.phase == CSR_PH_DONE, "then DONE");
    }
}

/* I-1: a late error during another core's final turn drops only a PASS; a FAIL is charged to the core under test */
static void t_csr_late_final_fail_kept(void)
{
    csr_state s;
    csr_action a;
    int bios[2] = { -10, -10 }, k;
    printf("t_csr_late_final_fail_kept\n");
    init_or_die(&s, 2, bios, -20);
    for (k = 0; k < 200; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL && a.test_idx == 1) break; csr_result(&s, 1, NULL); }
    csr_late_error(&s, 0);
    SAY(s.c[0].found == -18 && s.final_round == 2 && s.cur == 1 && s.inflight == 2, "core 1's turn in flight, a late error on core 0: -18, round 2, core 1's turn void");
    csr_result(&s, 0, "wrong result");
    SAY(s.c[1].found == -18 && s.c[1].note == CSR_NOTE_RAISED_FINAL && !strcmp(s.c[1].why, "wrong result") && s.c[1].failed_at == -20,
        "core 1's FAIL is charged to core 1: -20 -> -18, with its words");
    SAY(s.final_round == 2 && s.cur == 0 && s.phase == CSR_PH_FINAL, "one restart for the aborted round (final_round stays 2), core 0 first");
}

/* I-2: an error reported between a verdict and the next csr_next (P2 of the review) */
static void t_csr_late_between_actions(void)
{
    csr_state s;
    csr_action a;
    int bios[2] = { -10, -10 }, k;
    printf("t_csr_late_between_actions\n");
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); csr_result(&s, 1, NULL); if (a.want[0] == -14) break; }
    SAY(s.c[0].state == CSR_STEPPING && s.c[0].value == -16 && s.c[0].best_quick == -14, "-14 passed; -16 is next and was never on the core");
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12 && !s.inflight, "the error is charged at -14 (the value on the core): back-off -12, never -14; nothing void");
    next_(&s, &a);
    SAY(a.test_idx == 0 && a.set == CSR_STANDARD && a.want[0] == -12, "the next test is Standard -12 on core 0");
    csr_result(&s, 0, "wrong result");
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS, "its FAIL is charged, not dropped: FOUND -10 AT_BIOS");
    /* FINAL, between turns: the next turn's verdict counts */
    init_or_die(&s, 2, bios, -20);
    for (k = 0; k < 200; k++) { next_(&s, &a); csr_result(&s, 1, NULL); if (s.phase == CSR_PH_FINAL && s.cur == 1) break; }
    csr_late_error(&s, 0);
    SAY(!s.inflight && s.c[0].found == -18 && s.final_round == 2 && s.cur == 0, "FINAL between turns: core 0 -18, round 2, the rotation restarts at core 0");
    next_(&s, &a);
    SAY(a.test_idx == 0 && a.want[0] == -18, "core 0's turn comes next, at -18");
    csr_result(&s, 0, "wrong result");
    SAY(s.c[0].found == -16 && s.final_round == 3, "and its FAIL is charged to core 0 (nothing was void)");
}

/* pinned: an error tied to the core under test, then that core's own FAIL, is charged twice (conservative) */
static void t_csr_late_own_core_double(void)
{
    csr_state s;
    csr_action a;
    int bios[2] = { -10, -10 }, k;
    printf("t_csr_late_own_core_double\n");
    init_or_die(&s, 2, bios, -20);
    for (k = 0; k < 200; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL && a.test_idx == 1) break; csr_result(&s, 1, NULL); }
    csr_late_error(&s, 1);
    csr_result(&s, 0, "wrong result");
    SAY(s.c[1].found == -16 && s.final_round == 2, "FINAL: a late error on the turn's own core, then its FAIL: -20 -> -18 -> -16 (charged twice)");
    init_or_die(&s, 1, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (a.want[0] == -16) break; csr_result(&s, 1, NULL); }
    csr_late_error(&s, 0);
    csr_result(&s, 0, "wrong result");
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS,
        "PH_CORES: the same: back-off -12 from the error, then the FAIL backs off again to -10 (AT_BIOS)");
}

/* the hole of fix round 1, closed by csr_begin: a between-actions error that ends the core about to be tested voids
   nothing, so the next core's FAIL is seen */
static void t_csr_late_hole(void)
{
    csr_state s;
    csr_action a;
    int bios[3] = { -10, -10, -10 }, k;
    printf("t_csr_late_hole\n");
    init_or_die(&s, 3, bios, -12);
    for (k = 0; k < 100; k++) { next_(&s, &a); csr_result(&s, 1, NULL); if (s.cur == 1) break; }
    SAY(s.c[1].state == CSR_BIOS_CHECK && s.c[0].state == CSR_FOUND, "core 0 FOUND, core 1's BIOS check is next");
    csr_late_error(&s, 1);
    SAY(s.c[1].state == CSR_BIOS_FAIL && s.cur == 2 && !s.inflight, "an error on core 1 between actions: BIOS_FAIL, core 2 next, nothing void");
    next_(&s, &a);
    SAY(a.test_idx == 2 && a.want[2] == -10, "csr_next: core 2's BIOS check");
    SAY(csr_result(&s, 0, "wrong result") == 0 && s.c[2].state == CSR_BIOS_FAIL, "its FAIL is seen: core 2 BIOS_FAIL (the hole is closed)");
    /* the same with a back-off that reaches the BIOS value */
    {
        int b2[2] = { -10, -10 }, t2[2] = { -11, CS_CO_NONE };
        init_or_die(&s, 2, b2, -30);
        for (k = 0; k < 100; k++) { next_(&s, &a); csr_result(&s, j_unstable(&s, &a, t2), "wrong result"); if (s.c[0].state == CSR_BACKING_OFF || s.c[0].state == CSR_FOUND) break; }
        s.c[0].state = CSR_BACKING_OFF; s.c[0].value = -12; s.c[0].found = CS_CO_NONE; s.cur = 0;   /* about to test -12 */
        csr_late_error(&s, 0);
        SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS && s.cur == 1 && !s.inflight,
            "between actions, BACKING_OFF -12 about to be tested: FOUND -10 AT_BIOS, core 1 next, nothing void");
        next_(&s, &a);
        SAY(a.test_idx == 1 && csr_result(&s, 0, "wrong result") == 0 && s.c[1].state == CSR_BIOS_FAIL, "core 1's FAIL is seen");
    }
}

/* C-1 defence in depth: whatever the state says, a core with a positive BIOS CO or an excluded core is never written */
static void t_csr_never_write_excluded(void)
{
    csr_state s, w;
    csr_action a;
    int bios[2] = { -10, -10 }, k, st;
    printf("t_csr_never_write_excluded\n");
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 200; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL) break; csr_result(&s, 1, NULL); }
    w = s;
    w.c[1].bios = 3;
    next_(&w, &a);
    SAY(a.want[1] == 3, "FINAL: a FOUND core whose BIOS CO is +3 gets want = +3, never its found value");
    w.phase = CSR_PH_LATE; w.cur = -1;
    next_(&w, &a);
    SAY(a.kind == CSR_ACT_LATE_WAIT && a.want[1] == 3, "the late wait: the same");
    for (st = CSR_BIOS_FAIL; st <= CSR_SKIPPED; st++) {
        w = s;
        w.c[1].state = st;   /* found -30 left in place */
        next_(&w, &a);
        SAY(a.want[1] == -10, st == CSR_BIOS_FAIL ? "a BIOS_FAIL core with a found value left: want = bios" :
                              st == CSR_CAP_FAIL ? "a CAP_FAIL core with a found value left: want = bios" : "a SKIPPED core with a found value left: want = bios");
    }
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 4; k++) { next_(&s, &a); csr_result(&s, 1, NULL); }
    w = s;
    w.c[0].bios = 3;   /* STEPPING at -16 on a +3 core */
    next_(&w, &a);
    SAY(a.want[0] == 3, "PH_CORES: the test core with a +3 BIOS CO is not written");
}

/* csr_begin: the runner marks each action as started; csr_result without it is refused */
static void t_csr_begin_contract(void)
{
    csr_state s, b2;
    csr_action a, other;
    int bios[2] = { -10, -10 }, k;
    printf("t_csr_begin_contract\n");
    init_or_die(&s, 2, bios, -30);
    b2 = s;
    SAY(csr_result(&s, 0, "wrong result") == -1 && !memcmp(&b2, &s, sizeof s), "csr_result with no action begun: refused (-1), nothing changes");
    csr_next(&s, &a);
    other = a;
    other.test_idx = 1;
    SAY(csr_begin(&s, &other) == -1 && !s.inflight, "csr_begin of an action csr_next did not give: refused");
    other = a;
    other.want[0] = -12;
    SAY(csr_begin(&s, &other) == -1 && !s.inflight, "csr_begin with other values: refused");
    SAY(csr_begin(&s, NULL) == -1 && csr_begin(NULL, &a) == -1, "NULL: refused");
    SAY(csr_begin(&s, &a) == 0 && s.inflight == 1, "csr_begin of csr_next's action: begun");
    SAY(csr_begin(&s, &a) == -1 && s.inflight == 1, "a second csr_begin while it is in flight: refused");
    SAY(csr_result(&s, 1, NULL) == 0 && !s.inflight && s.c[0].state == CSR_STEPPING, "csr_result: 0, applied");
    SAY(csr_result(&s, 1, NULL) == -1 && s.c[0].state == CSR_STEPPING && s.c[0].value == -12, "a second csr_result: refused, nothing changes");
    csr_next(&s, &a);
    csr_begin(&s, &a);
    csr_crash(&s, 0, -12, "crashed the PC");
    SAY(!s.inflight && csr_result(&s, 1, NULL) == -1, "after csr_crash no action is in flight: csr_result refused");
    for (k = 0; k < 300; k++) { csr_next(&s, &a); if (a.kind == CSR_ACT_DONE) break; csr_begin(&s, &a); csr_result(&s, 1, NULL); }
    SAY(a.kind == CSR_ACT_DONE && csr_begin(&s, &a) == -1 && csr_result(&s, 1, NULL) == -1, "DONE: nothing to begin, nothing to report");
}

/* N-1 (review round 2, P5a): a crash after a void that ended the core under test leaves the state settled, so the
   next action's FAIL is charged to the core it was begun on */
static void t_csr_crash_after_void_final(void)
{
    csr_state s;
    csr_action a;
    int bios[2] = { -28, -28 }, k, f1;
    printf("t_csr_crash_after_void_final\n");
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 100 && s.phase == CSR_PH_CORES; k++) { next_(&s, &a); csr_result(&s, 1, NULL); }
    for (k = 0; k < 100 && s.c[0].state == CSR_FOUND && s.c[0].found < -28; k++) { next_(&s, &a); csr_result(&s, a.test_idx != 0, "f"); }
    SAY(s.phase == CSR_PH_FINAL && s.c[0].found == -28 && s.c[1].found == -30, "FINAL: core 0 raised to its BIOS value -28, core 1 at -30");
    next_(&s, &a);
    SAY(a.test_idx == 0, "core 0's turn begun");
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_CAP_FAIL && s.inflight == 2, "a late error on it in flight: CAP_FAIL, the turn void");
    csr_crash(&s, 0, -28, "crash");
    SAY(!s.inflight && s.phase == CSR_PH_FINAL && s.cur == 1, "csr_crash on the ended core: no action in flight, settled on core 1");
    next_(&s, &a);
    f1 = s.c[1].found;
    SAY(a.test_idx == 1 && s.cur == 1 && s.inflight == 1, "core 1's turn begun on core 1");
    SAY(csr_result(&s, 0, "core 1 failed") == 0 && s.c[1].found == f1 + 2, "P5a: core 1's real FAIL is charged (-30 -> -28), not dropped");
}

/* a crash after a late error made a final turn void: the round restarts (as the record says), so the raised core
   gets its final turn (mutant N3) */
static void t_csr_crash_after_void_restart(void)
{
    csr_state s, r;
    csr_action a;
    int bios[2] = { -10, -10 }, k;
    char why[160], *j;
    printf("t_csr_crash_after_void_restart\n");
    init_or_die(&s, 2, bios, -20);
    for (k = 0; k < 200; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL && a.test_idx == 1) break; csr_result(&s, 1, NULL); }
    csr_late_error(&s, 0);
    SAY(s.c[0].found == -18 && s.inflight == 2 && s.cur == 1, "core 1's turn in flight; a late error raises core 0 to -18, the turn void");
    j = csr_json(&s);
    csr_crash(&s, 99, 0, "crashed the PC");
    SAY(!s.inflight && s.phase == CSR_PH_FINAL && s.cur == 0, "a crash charged to no core: the round restarts at core 0");
    SAY(j && !csr_from_json(j, &r, why, sizeof why) && !memcmp(&s, &r, sizeof s), "the same state as the record written before the crash");
    free(j);
    next_(&s, &a);
    SAY(a.test_idx == 0 && a.want[0] == -18, "core 0's final turn at -18 comes next");
}

/* N-1 (P5b): the same in PH_CORES, a crash with a bad index after a void that ended the core under test */
static void t_csr_crash_after_void_cores(void)
{
    csr_state s;
    csr_action a;
    int bios[2] = { -10, -10 };
    printf("t_csr_crash_after_void_cores\n");
    init_or_die(&s, 2, bios, -30);
    next_(&s, &a);
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_BIOS_FAIL && s.inflight == 2, "core 0's BIOS check in flight, a late error on it: BIOS_FAIL, void");
    csr_crash(&s, 99, 0, "x");
    SAY(!s.inflight && s.cur == 1 && s.c[1].state == CSR_BIOS_CHECK, "csr_crash with a bad index: no action in flight, settled on core 1");
    next_(&s, &a);
    SAY(a.test_idx == 1 && s.cur == 1, "core 1's BIOS check begun on core 1");
    csr_result(&s, 0, "core 1 failed its BIOS check");
    SAY(s.c[1].state == CSR_BIOS_FAIL, "P5b: core 1's real FAIL is charged (BIOS_FAIL), not dropped");
}

/* csr_begin settles first and refuses an action that is not on cur (defence for N-1) */
static void t_csr_begin_settles(void)
{
    csr_state s;
    csr_action a;
    int bios[2] = { -10, -10 };
    printf("t_csr_begin_settles\n");
    init_or_die(&s, 2, bios, -30);
    s.c[0].state = CSR_BIOS_FAIL;   /* cur 0 points at an ended core (a stale state) */
    csr_next(&s, &a);
    SAY(a.test_idx == 1 && csr_begin(&s, &a) == 0 && s.cur == 1 && s.c[1].state == CSR_BIOS_CHECK && s.inflight == 1,
        "csr_begin settles a stale cur first: the action and cur are both core 1");
    csr_result(&s, 0, "wrong result");
    SAY(s.c[1].state == CSR_BIOS_FAIL, "its FAIL is charged to core 1");
}

/* two errors tied to the core under test in one action (mutant H7), and after the first ended it at its BIOS value */
static void t_csr_late_twice_one_action(void)
{
    csr_state s;
    csr_action a;
    int bios[1] = { -10 }, k;
    printf("t_csr_late_twice_one_action\n");
    init_or_die(&s, 1, bios, -30);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (a.want[0] == -16) break; csr_result(&s, 1, NULL); }
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12 && s.inflight == 2, "first error in flight: back-off -12, void");
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_BACKING_OFF && s.c[0].value == -12, "a second error in the same action, core still searched: not charged again (-12)");
    csr_result(&s, 1, NULL);
    /* the first error ends it at its BIOS value: a second one is a machine-check error at the BIOS value */
    init_or_die(&s, 1, bios, -30);
    next_(&s, &a); csr_result(&s, 1, NULL);   /* -10 passes; STEPPING -12 */
    next_(&s, &a);
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_FOUND && s.c[0].found == -10 && s.c[0].note == CSR_NOTE_AT_BIOS, "first error at -12 (charged at -10's pass): FOUND -10 AT_BIOS");
    csr_late_error(&s, 0);
    SAY(s.c[0].state == CSR_CAP_FAIL && !strcmp(s.c[0].why, "machine-check error at your BIOS value"),
        "a second error in the same action now that it sits at its BIOS value: CAP_FAIL (the safe side)");
    SAY(csr_result(&s, 0, "wrong result") == 0 && s.c[0].state == CSR_CAP_FAIL, "the action's FAIL changes nothing more (the core is out)");
}

static void t_csr_empty_rotation(void)
{
    csr_state s;
    int bios[2] = { -10, 4 }, i, ok = 1;
    printf("t_csr_empty_rotation\n");
    init_or_die(&s, 2, bios, -30);
    nlg = 0;
    drive(&s, j_core0_fails, NULL, 100);
    for (i = 0; i < nlg; i++) ok &= lg[i].phase != CSR_PH_FINAL && lg[i].want[0] == -10 && lg[i].want[1] == 4;
    SAY(nlg == 4 && ok, "BIOS_FAIL + SKIPPED: no final run, nothing written");
    SAY(lg[2].kind == CSR_ACT_LATE_WAIT && lg[3].kind == CSR_ACT_DONE && s.final_round == 0, "one late wait, then DONE (final_round 0)");
    {
        csr_state b2 = s;
        csr_late_error(&s, 0);
        csr_result(&s, 0, "x");
        csr_crash(&s, 0, -10, "x");
        SAY(!memcmp(&b2, &s, sizeof s), "after DONE nothing changes");
    }
}

static void t_csr_late_wait_fail_untied(void)
{
    csr_state s;
    csr_action a;
    int bios[1] = { -10 }, k;
    printf("t_csr_late_wait_fail_untied\n");
    init_or_die(&s, 1, bios, -12);
    for (k = 0; k < 100; k++) { next_(&s, &a); if (a.kind == CSR_ACT_LATE_WAIT) break; csr_result(&s, 1, NULL); }
    csr_result(&s, 0, "an error not tied to a core");
    SAY(s.phase == CSR_PH_DONE && s.c[0].found == -12, "an untied error in the late wait: DONE, nothing charged (the runner marks it)");
}

static void t_csr_table(void)
{
    csr_state s;
    int core[3] = { 2, 5, 7 }, bios[3] = { -10, -10, 3 }, thr[3] = { -28, -25, CS_CO_NONE }, cnt;
    char why[160], b[200], small[12];
    printf("t_csr_table\n");
    SAY(!csr_init(&s, core, bios, 3, -30, CSR_CAP, why, sizeof why), "init with Core 2, 5, 7");
    drive(&s, j_unstable, thr, 200);
    cnt = csr_table(&s, b, sizeof b);
    SAY(cnt == 2 && !strcmp(b, "Core 2: -26, Core 5: -23"), "\"Core 2: -26, Core 5: -23\", 2 found (Core 7 skipped)");
    cnt = csr_table(&s, small, sizeof small);
    SAY(cnt == 2 && strlen(small) == sizeof small - 1, "a small buffer is cut, still the count");
    SAY(csr_table(&s, NULL, 0) == 2, "NULL buffer: the count");
    SAY(csr_ceiling(&s, 0) == -10 && csr_ceiling(&s, 2) == 0 && csr_ceiling(&s, 3) == CS_CO_NONE && csr_ceiling(&s, -1) == CS_CO_NONE,
        "csr_ceiling: min(cap, bios); CS_CO_NONE for a bad idx");
}

static void t_csr_init_bad(void)
{
    csr_state s;
    int core[2] = { 0, 1 }, bios[2] = { -10, -10 }, dup[2] = { 3, 3 }, bad[2] = { -10, -51 }, hi[2] = { 51, 0 }, cbad[2] = { 0, CT_MAX_CORES };
    char why[160];
    printf("t_csr_init_bad\n");
    why[0] = 0;
    SAY(csr_init(&s, core, bios, 2, -51, CSR_CAP, why, sizeof why) == -1 && why[0], "F < -50: -1");
    why[0] = 0;
    SAY(csr_init(&s, core, bios, 2, 1, CSR_CAP, why, sizeof why) == -1 && why[0], "F > 0: -1");
    why[0] = 0;
    SAY(csr_init(&s, core, bios, 2, -30, 1, why, sizeof why) == -1 && why[0] &&
        csr_init(&s, core, bios, 2, -30, -5, why, sizeof why) == -1, "C != 0: -1");
    why[0] = 0;
    SAY(csr_init(&s, core, bios, 0, -30, CSR_CAP, why, sizeof why) == -1 && why[0] &&
        csr_init(&s, core, bios, -3, -30, CSR_CAP, why, sizeof why) == -1, "n < 1: -1");
    SAY(csr_init(&s, core, bios, CT_MAX_CORES + 1, -30, CSR_CAP, why, sizeof why) == -1, "n > CT_MAX_CORES: -1");
    SAY(csr_init(&s, dup, bios, 2, -30, CSR_CAP, why, sizeof why) == -1, "the same core twice: -1");
    SAY(csr_init(&s, cbad, bios, 2, -30, CSR_CAP, why, sizeof why) == -1, "a core number out of range: -1");
    SAY(csr_init(&s, core, bad, 2, -30, CSR_CAP, why, sizeof why) == -1 && csr_init(&s, core, hi, 2, -30, CSR_CAP, why, sizeof why) == -1,
        "a BIOS value outside -50 .. 50: -1");
    SAY(csr_init(&s, NULL, bios, 2, -30, CSR_CAP, why, sizeof why) == -1 && csr_init(&s, core, NULL, 2, -30, CSR_CAP, why, sizeof why) == -1,
        "NULL lists: -1");
    SAY(csr_init(&s, core, bios, 2, -50, CSR_CAP, NULL, 0) == 0, "F = -50 is fine (why may be NULL)");
}

/* ------------------------------------------------------------------ JSON */
/* r read back from s's record j: equal to s when no action is in flight; else no action in flight and the same record */
static int same_resume(const csr_state *s, const csr_state *r, const char *j)
{
    char *j2;
    int ok;
    if (!s->inflight) return state_eq(s, r) && !memcmp(s, r, sizeof *s);
    j2 = csr_json(r);
    ok = !r->inflight && j2 && !strcmp(j, j2);
    free(j2);
    return ok;
}

static char *json_of(const csr_state *s) { char *j = csr_json(s); if (!j) { printf("  FAIL  csr_json NULL\n"); fails++; exit(1); } return j; }

static void t_csr_json_roundtrip(void)
{
    csr_state s, r;
    csr_action a;
    int core[3] = { 0, 3, 6 }, bios[3] = { -10, 3, -12 }, thr[3] = { -17, CS_CO_NONE, CS_CO_NONE }, k, ok = 1, steps = 0;
    char why[160], *j;
    printf("t_csr_json_roundtrip\n");
    csr_init(&s, core, bios, 3, -30, CSR_CAP, why, sizeof why);
    for (k = 0; k < 300; k++) {   /* every state on the way, each one through JSON and back */
        next_(&s, &a);
        j = json_of(&s);
        if (csr_from_json(j, &r, why, sizeof why) || !same_resume(&s, &r, j)) { ok = 0; printf("        step %d: %s\n%s\n", k, why, j); }
        free(j);
        steps++;
        if (a.kind == CSR_ACT_DONE) break;
        if (k == 3) csr_late_error(&s, 2);   /* a WAIT core: BIOS_FAIL with its words */
        if (k == 6) csr_crash(&s, 0, -16, "crashed \"the\" PC\\\n");   /* escapes */
        else csr_result(&s, j_unstable(&s, &a, thr), "wrong result");
    }
    SAY(ok && steps > 10, "csr_json then csr_from_json gives an equal state, at every step");
    {   /* the void verdict (cur -1) survives too */
        int b1[2] = { -10, -10 };
        init_or_die(&s, 2, b1, -20);
        for (k = 0; k < 100; k++) { next_(&s, &a); if (s.phase == CSR_PH_FINAL) break; csr_result(&s, 1, NULL); }
        csr_late_error(&s, 1);   /* during core 0's turn: core 1 raised, core 0's turn void */
        j = json_of(&s);
        SAY(s.inflight == 2 && !csr_from_json(j, &r, why, sizeof why) && !r.inflight && r.phase == CSR_PH_FINAL && r.cur == 0 &&
            r.c[1].found == -18 && r.final_round == 2, "a record written mid-action resumes with no action in flight (the void dropped, the round restarted)");
        free(j);
    }
}

static int bad_json(const char *t, const char *what)
{
    csr_state r;
    char why[160] = "";
    int rc = csr_from_json(t, &r, why, sizeof why);
    if (rc != -1 || !why[0] || r.n != 0) { printf("        %s: rc %d why \"%s\"\n", what, rc, why); return 0; }
    return 1;
}

static int good_json(const char *t, const csr_state *want)
{
    csr_state r;
    char why[160] = "";
    if (csr_from_json(t, &r, why, sizeof why)) { printf("        refused: %s\n", why); return 0; }
    return !memcmp(&r, want, sizeof r);
}

static char *subst(const char *src, const char *from, const char *to)
{
    const char *p = strstr(src, from);
    size_t n = strlen(src) - strlen(from) + strlen(to) + 1;
    char *o = malloc(n);
    if (!o || !p) { free(o); return NULL; }
    memcpy(o, src, (size_t)(p - src));
    strcpy(o + (p - src), to);
    strcat(o, p + strlen(from));
    return o;
}

static void t_csr_json_bad(void)
{
    csr_state s;
    csr_action a;
    int bios[2] = { -10, -10 }, k, ok;
    char *j, *t, cut[4096];
    printf("t_csr_json_bad\n");
    init_or_die(&s, 2, bios, -30);
    for (k = 0; k < 3; k++) { next_(&s, &a); csr_result(&s, 1, NULL); }   /* core 0 STEPPING at -16 */
    j = json_of(&s);
    SAY(strlen(j) < sizeof cut, "the record fits the test's buffer");
    for (k = 1, ok = 1; k < (int)strlen(j); k++) {   /* every truncation */
        memcpy(cut, j, (size_t)k);
        cut[k] = 0;
        if (!bad_json(cut, "truncated")) { ok = 0; printf("        at %d\n", k); break; }
    }
    SAY(ok, "truncated (at every length): -1 and a why");
    SAY(bad_json("", "empty") && bad_json("[]", "array") && bad_json("null", "null"), "empty / not an object: -1");
    {
        csr_state r;
        char why[80] = "";
        SAY(csr_from_json(NULL, &r, why, sizeof why) == -1 && why[0], "NULL: -1");
    }
    t = subst(j, "\"floor\":-30", "\"floor\":\"-30\""); SAY(t && bad_json(t, "floor string"), "floor as a string: -1"); free(t);
    t = subst(j, "\"n\":2", "\"n\":2.5"); SAY(t && bad_json(t, "n fraction"), "n not an integer: -1"); free(t);
    t = subst(j, "\"phase\":\"cores\"", "\"phase\":3"); SAY(t && bad_json(t, "phase number"), "phase as a number: -1"); free(t);
    t = subst(j, "\"phase\":\"cores\"", "\"phase\":\"later\""); SAY(t && bad_json(t, "phase word"), "an unknown phase: -1"); free(t);
    t = subst(j, "\"state\":\"stepping\"", "\"state\":\"flying\""); SAY(t && bad_json(t, "state word"), "an unknown state: -1"); free(t);
    t = subst(j, "\"bios\":-10", "\"bios\":true"); SAY(t && bad_json(t, "bios bool"), "bios as true: -1"); free(t);
    t = subst(j, "\"why\":\"\"", "\"why\":5"); SAY(t && bad_json(t, "why number"), "why as a number: -1"); free(t);
    t = subst(j, "\"cores\":[", "\"cores\":{\"x\":["); SAY(t && bad_json(t, "cores object"), "cores not an array: -1"); free(t);
    t = subst(j, "\"n\":2", "\"n\":257"); SAY(t && bad_json(t, "n big"), "n > CT_MAX_CORES: -1"); free(t);
    t = subst(j, "\"n\":2", "\"n\":3"); SAY(t && bad_json(t, "n vs cores"), "n not the number of cores: -1"); free(t);
    t = subst(j, "\"n\":2", "\"n\":0"); SAY(t && bad_json(t, "n 0"), "n 0: -1"); free(t);
    t = subst(j, "\"cap\":0", "\"cap\":5"); SAY(t && bad_json(t, "cap"), "cap != 0: -1"); free(t);
    t = subst(j, "\"floor\":-30", "\"floor\":-60"); SAY(t && bad_json(t, "floor low"), "floor < -50: -1"); free(t);
    t = subst(j, "\"bios\":-10", "\"bios\":-70"); SAY(t && bad_json(t, "bios low"), "bios outside -50..50: -1"); free(t);
    t = subst(j, "\"core\":1", "\"core\":0"); SAY(t && bad_json(t, "dup core"), "the same core twice: -1"); free(t);
    t = subst(j, "\"cur\":0", "\"cur\":1"); SAY(t && bad_json(t, "cur waiting"), "cur on a core that is not under test: -1"); free(t);
    t = subst(j, "\"cur\":0", "\"cur\":9"); SAY(t && bad_json(t, "cur big"), "cur out of range: -1"); free(t);
    t = subst(j, "\"value\":-16", "\"value\":-31"); SAY(t && bad_json(t, "value below floor"), "a value below the floor: -1"); free(t);
    t = subst(j, "\"value\":-16", "\"value\":-9"); SAY(t && bad_json(t, "value above bios"), "a value above the bios (K): -1"); free(t);
    t = subst(j, "\"value\":-16", "\"value\":-16,\"x\":1"); SAY(t && good_json(t, &s), "an unknown key is ignored (a newer SRS)"); free(t);
    t = subst(j, "]}", "]}x"); SAY(t && bad_json(t, "trailing"), "text after the object: -1"); free(t);
    t = subst(j, "\"core\":0,\"bios\":-10", "\"core\":0,\"bios\":3"); SAY(t && bad_json(t, "stepping +3"), "a core with a BIOS CO of +3 stepping: -1 (M3)"); free(t);
    t = subst(j, "\"value\":-16", "\"value\":-10"); SAY(t && bad_json(t, "value == bios"), "a stepping value equal to the bios: -1 (M5)"); free(t);
    t = subst(j, "\"core\":1,\"bios\":-10,\"state\":\"wait\"", "\"core\":1,\"bios\":-10,\"state\":\"bios_check\"");
    SAY(t && bad_json(t, "two open"), "two cores searched at once: -1 (M11)"); free(t);
    t = subst(j, "\"core\":1,\"bios\":-10,\"state\":\"wait\"", "\"core\":1,\"bios\":-51,\"state\":\"wait\"");
    SAY(t && bad_json(t, "wait bios -51"), "a waiting core with bios -51: -1 (M15)"); free(t);
    t = subst(j, "\"core\":1,\"bios\":-10,\"state\":\"wait\"", "\"core\":1,\"bios\":51,\"state\":\"wait\"");
    SAY(t && bad_json(t, "wait bios 51"), "a waiting core with bios 51: -1"); free(t);
    t = subst(j, "\"cur\":0", "\"cur\":-1"); SAY(t && bad_json(t, "cores cur -1"), "PH_CORES with cur -1: -1"); free(t);
    t = subst(j, "\"cur\":0", "\"cur\":-2"); SAY(t && bad_json(t, "cur -2"), "cur -2: -1"); free(t);
    free(j);
    {   /* SKIPPED needs a positive BIOS CO (M9); BIOS_FAIL with one is fine; CAP_FAIL with one cannot be */
        int bp[2] = { 3, -10 };
        csr_state r;
        char why[160];
        init_or_die(&s, 2, bp, -30);
        next_(&s, &a);
        csr_result(&s, 1, NULL);
        j = json_of(&s);
        SAY(strstr(j, "\"state\":\"skipped\"") != NULL, "core 0 (+3) SKIPPED");
        t = subst(j, "\"core\":0,\"bios\":3", "\"core\":0,\"bios\":-5"); SAY(t && bad_json(t, "skipped -5"), "SKIPPED with bios -5: -1 (M9)"); free(t);
        free(j);
        init_or_die(&s, 2, bp, -30);
        next_(&s, &a);
        csr_result(&s, 0, "wrong result");
        j = json_of(&s);
        SAY(s.c[0].state == CSR_BIOS_FAIL && !csr_from_json(j, &r, why, sizeof why) && !memcmp(&s, &r, sizeof s), "BIOS_FAIL with bios +3 is accepted (a legitimate state)");
        free(j);
        r = s;
        r.c[0].state = CSR_CAP_FAIL;
        j = json_of(&r);
        SAY(bad_json(j, "cap_fail +3"), "CAP_FAIL with bios +3: -1 (it cannot arise)");
        free(j);
    }
    init_or_die(&s, 2, bios, -30);
    /* found outside -50..50, and a FOUND value that cannot be */
    for (k = 0; k < 40; k++) { next_(&s, &a); if (s.c[0].state == CSR_FOUND) break; csr_result(&s, 1, NULL); }
    j = json_of(&s);
    t = subst(j, "\"found\":-30", "\"found\":-31"); SAY(t && bad_json(t, "found below floor"), "found -31 below the floor -30: -1 (M7)"); free(t);
    t = subst(j, "\"core\":0,\"bios\":-10", "\"core\":0,\"bios\":3"); SAY(t && bad_json(t, "found +3 bios"), "FOUND -30 on a core with a BIOS CO of +3: -1 (C-1)"); free(t);
    t = subst(j, "\"core\":0,\"bios\":-10", "\"core\":0,\"bios\":50"); SAY(t && bad_json(t, "found +50 bios"), "FOUND -30 on a core with a BIOS CO of +50: -1 (C-1, the fuzzer's case)"); free(t);
    t = subst(j, "\"found\":-30", "\"found\":-51"); SAY(t && bad_json(t, "found -51"), "found -51: -1"); free(t);
    t = subst(j, "\"found\":-30", "\"found\":51"); SAY(t && bad_json(t, "found 51"), "found 51: -1"); free(t);
    t = subst(j, "\"found\":-30", "\"found\":-5"); SAY(t && bad_json(t, "found above bios"), "found above the bios: -1"); free(t);
    t = subst(j, "\"found\":-30", "\"found\":null"); SAY(t && bad_json(t, "found null"), "FOUND without a value: -1"); free(t);
    t = subst(j, "\"found\":-30", "\"found\":\"-30\""); SAY(t && bad_json(t, "found string"), "found as a string: -1"); free(t);
    free(j);
}

/* ------------------------------------------------------------------ the property test */
static unsigned long long rs;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (unsigned)(rs >> 11); }
static int rr(int lo, int hi) { return lo + (int)(rnd() % (unsigned)(hi - lo + 1)); }

static long bound_of(const csr_state *s)   /* sum_i(|b_i - F| + 4 + ceil(|F| / 2)) + n * (1 + sum_i(ceil(|b_i - F| / 2) + 1)) */
{
    long a = 0, r = 0;
    int i, F = s->floor;
    for (i = 0; i < s->n; i++) {
        int d = abs(s->c[i].bios - F);
        a += d + 4 + ceil2(abs(F));
        r += ceil2(d) + 1;
    }
    return a + (long)s->n * (1 + r);
}

static void t_csr_random_terminates(void)
{
    int seed, bad_measure = 0, bad_bound = 0, bad_want = 0, bad_end = 0, bad_h = 0;
    long most = 0;
    char why[200] = "", first[300] = "";
    printf("t_csr_random_terminates\n");
    for (seed = 1; seed <= 10000; seed++) {
        csr_state s;
        csr_action a;
        int bios[16], n, F, i, k, pass_pct;
        long phi, bound, h;
        rs = 0x9E3779B97F4A7C15ull * (unsigned long long)seed;
        n = rr(1, 16);
        F = rr(-50, 0);
        for (i = 0; i < n; i++) bios[i] = rr(-50, 5);
        pass_pct = rr(20, 98);
        init_or_die(&s, n, bios, F);
        bound = bound_of(&s);
        phi = measure(&s);
        h = headroom(&s);
        for (k = 0;; k++) {
            long p2, h2;
            next_(&s, &a);
            if (!action_ok(&s, &a, why, sizeof why)) { if (!bad_want++) snprintf(first, sizeof first, "seed %d action %d: %s", seed, k, why); break; }
            if (a.kind == CSR_ACT_DONE) break;
            if (k >= bound) { if (!bad_bound++) snprintf(first, sizeof first, "seed %d: past the bound %ld", seed, bound); break; }
            csr_result(&s, rr(1, 100) <= pass_pct, "wrong result");
            p2 = measure(&s);
            h2 = headroom(&s);
            if (p2 >= phi) { if (!bad_measure++) snprintf(first, sizeof first, "seed %d action %d: measure %ld -> %ld", seed, k, phi, p2); }
            if (h2 > h) { if (!bad_h++) snprintf(first, sizeof first, "seed %d action %d: headroom %ld -> %ld", seed, k, h, h2); }
            phi = p2;
            h = h2;
        }
        if (k > most) most = k;
        if (s.phase != CSR_PH_DONE) bad_end++;
        for (i = 0; i < n; i++) {
            const csr_core *c = &s.c[i];
            int K = c->bios < 0 ? c->bios : 0;
            if (!is_final(c->state)) bad_end++;
            if (c->state == CSR_FOUND && c->found != c->bios && (c->found < F || c->found > K)) bad_end++;
        }
    }
    if (first[0]) printf("        first problem: %s\n", first);
    SAY(!bad_measure, "a progress measure falls with every action (values left to test + possible final-run raises)");
    SAY(!bad_h, "what late errors could take away never grows with a verdict");
    SAY(!bad_bound, "DONE within the bound sum_i(|b_i - F| + 4 + ceil(|F| / 2)) + n * (1 + sum_i(ceil(|b_i - F| / 2) + 1))");
    SAY(!bad_want, "every want is in [F, K_i] (so in [CS_CO_MIN, CSR_CAP]) or equals bios; in PH_CORES only the test core moves");
    SAY(!bad_end, "every search ends DONE, every core final, every found value in [F, K] or the BIOS value");
    printf("        (10 000 searches, the longest %ld actions)\n", most);
}

/* the state through JSON and back: read back exactly, never refused (a refused record would block Resume) */
static int rt_ok(const csr_state *s, char *why, size_t wn)
{
    csr_state r;
    char *j = csr_json(s);
    int ok = j && !csr_from_json(j, &r, why, wn) && same_resume(s, &r, j);
    if (j && ok) why[0] = 0;
    else if (!j) snprintf(why, wn, "csr_json NULL");
    else if (!why[0]) snprintf(why, wn, "read back differently");
    free(j);
    return ok;
}

/* the same with late errors and crashes in between (legitimate charges and nonsense ones), and every state through JSON */
static void t_csr_random_events(void)
{
    int seed, bad_want = 0, bad_end = 0, bad_measure = 0, bad_h = 0, bad_json = 0, evs = 0;
    char why[200] = "", first[300] = "";
    printf("t_csr_random_events\n");
    for (seed = 1; seed <= 4000; seed++) {
        csr_state s;
        csr_action a;
        int bios[16], n, F, i, k, budget, events = 0;
        long bound;
        rs = 0xD1B54A32D192ED03ull * (unsigned long long)seed;
        n = rr(1, 12);
        F = rr(-50, 0);
        for (i = 0; i < n; i++) bios[i] = rr(-50, 50);
        init_or_die(&s, n, bios, F);
        bound = bound_of(&s);
        budget = rr(0, 25);
        for (k = 0; k < 20 * bound; k++) {
            long phi, h, p2, h2;
            int ev = rr(1, 100);
            next_(&s, &a);
            if (!action_ok(&s, &a, why, sizeof why)) { if (!bad_want++) snprintf(first, sizeof first, "seed %d action %d: %s", seed, k, why); break; }
            if (a.kind == CSR_ACT_DONE) break;
            if (!rt_ok(&s, why, sizeof why)) { if (!bad_json++) snprintf(first, sizeof first, "seed %d json after next: %s", seed, why); }
            if (events < budget && ev <= 12) {   /* a late error on any core, mid-test */
                csr_state b4 = s;
                h = headroom(&s); phi = measure(&s);
                csr_late_error(&s, rr(-1, n));
                h2 = headroom(&s); p2 = measure(&s);
                if (memcmp(&b4, &s, sizeof s) && !(h2 < h || (h2 == h && p2 <= phi))) { if (!bad_h++) snprintf(first, sizeof first, "seed %d late: H %ld->%ld phi %ld->%ld", seed, h, h2, phi, p2); }
                if (!rt_ok(&s, why, sizeof why)) { if (!bad_json++) snprintf(first, sizeof first, "seed %d json after late error: %s", seed, why); }
                events++;
            }
            if (events < budget && ev > 12 && ev <= 20) {   /* the PC went down: a crash charge instead of a verdict */
                int idx = rr(0, 2) ? a.test_idx : rr(-1, n), v;
                int pv = idx >= 0 && idx < n ? s.c[idx].value : 0;
                switch (rr(0, 6)) {
                case 0: v = pv; break;
                case 1: v = pv + 2; break;
                case 2: v = pv - 1; break;
                case 3: v = pv - 2; break;
                case 4: v = CS_CO_NONE; break;
                case 5: v = rr(-60, 60); break;
                default: v = idx >= 0 && idx < n && s.c[idx].found != CS_CO_NONE ? s.c[idx].found : pv; break;
                }
                h = headroom(&s); phi = measure(&s);
                csr_crash(&s, idx, v, "crashed the PC");
                h2 = headroom(&s);
                if (h2 > h) { if (!bad_h++) snprintf(first, sizeof first, "seed %d crash: H %ld->%ld", seed, h, h2); }
                if (!rt_ok(&s, why, sizeof why)) { if (!bad_json++) snprintf(first, sizeof first, "seed %d json after crash: %s", seed, why); }
                events++;
                evs++;
                continue;
            }
            h = headroom(&s); phi = measure(&s);
            csr_result(&s, rr(0, 3) != 0, "wrong result");
            h2 = headroom(&s); p2 = measure(&s);
            if (p2 >= phi) { if (!bad_measure++) snprintf(first, sizeof first, "seed %d action %d: measure %ld -> %ld", seed, k, phi, p2); }
            if (h2 > h) { if (!bad_h++) snprintf(first, sizeof first, "seed %d result: H %ld->%ld", seed, h, h2); }
            if (!rt_ok(&s, why, sizeof why)) { if (!bad_json++) snprintf(first, sizeof first, "seed %d json after verdict: %s", seed, why); }
            if (events < budget && rr(1, 100) <= 6) {   /* a late error between this verdict and the next action */
                csr_state b4 = s;
                h = headroom(&s); phi = measure(&s);
                csr_late_error(&s, rr(-1, n));
                h2 = headroom(&s); p2 = measure(&s);
                if (memcmp(&b4, &s, sizeof s) && !(h2 < h || (h2 == h && p2 <= phi))) { if (!bad_h++) snprintf(first, sizeof first, "seed %d late between: H %ld->%ld phi %ld->%ld", seed, h, h2, phi, p2); }
                if (!rt_ok(&s, why, sizeof why)) { if (!bad_json++) snprintf(first, sizeof first, "seed %d json after late error between: %s", seed, why); }
                events++;
            }
            if (rr(1, 20) == 1) {   /* Resume from the record: go on with the state read back */
                csr_state r;
                char *j = csr_json(&s);
                if (j && !csr_from_json(j, &r, why, sizeof why)) s = r;
                free(j);
            }
        }
        if (s.phase != CSR_PH_DONE) { if (!bad_end++) snprintf(first, sizeof first, "seed %d: no end after %d actions", seed, k); }
        evs += events;
    }
    if (first[0]) printf("        first problem: %s\n", first);
    SAY(!bad_want, "with late errors and crashes: every want in [F, K_i] or bios; only the test core moves in PH_CORES");
    SAY(!bad_measure, "with late errors and crashes: every verdict lowers the measure");
    SAY(!bad_h, "an event never raises what is left to take away; one that changes a value lowers it (or the measure)");
    SAY(!bad_json, "every state on the way (after every action, late error, crash and verdict) round-trips through JSON");
    SAY(!bad_end, "every search ends DONE");
    printf("        (4 000 searches, %d events)\n", evs);
}

/* the threshold model: every core is unstable at and below a hidden value thr (CS_CO_NONE = never). Without late
   errors the result is exact: BIOS_FAIL iff bios <= thr, SKIPPED iff bios > 0 (and stable there), else FOUND at F
   when thr < F, else at min(thr + 2, bios) (bios itself when bios <= F). With late errors (mid-action and between actions) a FOUND
   value is still above every value that FAILED a test on that core */
static void t_csr_random_threshold(void)
{
    int seed, bad_exact = 0, bad_above = 0, bad_want = 0, bad_end = 0, runs = 0;
    char why[200] = "", first[300] = "";
    printf("t_csr_random_threshold\n");
    for (seed = 1; seed <= 6000; seed++) {
        csr_state s;
        csr_action a;
        int bios[16], thr[16], maxfail[16], n, F, i, k, late = seed % 2 == 0;
        long bound;
        rs = 0xA0761D6478BD642Full * (unsigned long long)seed;
        n = rr(1, 12);
        F = rr(-50, 0);
        for (i = 0; i < n; i++) { bios[i] = rr(-50, 5); thr[i] = rr(0, 5) ? rr(-55, 5) : CS_CO_NONE; maxfail[i] = CS_CO_NONE; }
        init_or_die(&s, n, bios, F);
        bound = bound_of(&s);
        for (k = 0; k < 20 * bound + 100; k++) {
            int pass;
            next_(&s, &a);
            if (!action_ok(&s, &a, why, sizeof why)) { if (!bad_want++) snprintf(first, sizeof first, "seed %d action %d: %s", seed, k, why); break; }
            if (a.kind == CSR_ACT_DONE) break;
            if (late && rr(1, 100) <= 4) csr_late_error(&s, rr(0, n - 1));   /* mid-action */
            pass = j_unstable(&s, &a, thr);
            if (!pass && a.kind == CSR_ACT_TEST && a.want[a.test_idx] > maxfail[a.test_idx]) maxfail[a.test_idx] = a.want[a.test_idx];
            csr_result(&s, pass, "wrong result");
            if (late && rr(1, 100) <= 4) csr_late_error(&s, rr(0, n - 1));   /* between actions */
        }
        runs++;
        if (s.phase != CSR_PH_DONE) { if (!bad_end++) snprintf(first, sizeof first, "seed %d: no end", seed); continue; }
        for (i = 0; i < n; i++) {
            const csr_core *c = &s.c[i];
            int b = bios[i], th = thr[i], st = c->state;
            if (st == CSR_FOUND && maxfail[i] != CS_CO_NONE && c->found <= maxfail[i]) {
                if (!bad_above++) snprintf(first, sizeof first, "seed %d core %d: found %d, but %d failed", seed, i, c->found, maxfail[i]);
            }
            if (!late) {
                int ok, want_found = b <= F ? b : (th == CS_CO_NONE || th < F ? F : (th + 2 > b ? b : th + 2));
                if (th != CS_CO_NONE && b <= th) ok = st == CSR_BIOS_FAIL;
                else if (b > s.cap) ok = st == CSR_SKIPPED;
                else ok = st == CSR_FOUND && c->found == want_found;
                if (!ok && !bad_exact++) snprintf(first, sizeof first, "seed %d core %d: bios %d thr %d F %d -> state %d found %d (want %d)", seed, i, b, th, F, st, c->found, want_found);
            }
        }
    }
    if (first[0]) printf("        first problem: %s\n", first);
    SAY(!bad_exact, "no late errors: BIOS_FAIL iff bios <= thr, SKIPPED iff bios > 0, else FOUND exactly at F (thr < F) or min(thr + 2, bios)");
    SAY(!bad_above, "with late errors too: every FOUND value is above every value that failed a test on that core");
    SAY(!bad_want, "every action keeps the want rules (nothing written to an excluded or positive-BIOS core)");
    SAY(!bad_end, "every search ends DONE");
    printf("        (%d searches, half with late errors mid-action and between actions)\n", runs);
}

/* csr_from_json fuzzed: a valid record with one field changed (any value, any word, null, a fraction ...) is refused,
   or every decision of the state it gives keeps the rules, all the way to DONE */
static void t_csr_json_fuzz(void)
{
    static const char *const repl[] = { "null", "true", "1.5", "-1000", "\"x\"", "\"found\"", "\"stepping\"", "\"backing_off\"",
        "\"bios_fail\"", "\"cap_fail\"", "\"skipped\"", "\"wait\"", "\"bios_check\"", "\"refine\"", "\"confirm\"", "\"final\"",
        "\"late\"", "\"done\"", "\"cores\"", "\"at_bios\"", "\"floor\"", "\"none\"", "\"raised_final\"", "\"at_floor\"" };
    int seed, accepted = 0, bad_want = 0, bad_end = 0, tried = 0;
    char why[200] = "", first[300] = "";
    printf("t_csr_json_fuzz\n");
    for (seed = 1; seed <= 20000; seed++) {
        csr_state s, r;
        csr_action a;
        int bios[8], n, F, i, k, steps, nv = 0, pick, m;
        int vpos[512];
        char *j, buf[8192], tok[32];
        size_t vend;
        long bound;
        rs = 0xE7037ED1A0B428DBull * (unsigned long long)seed;
        n = rr(1, 6);
        F = rr(-50, 0);
        for (i = 0; i < n; i++) bios[i] = rr(-50, 50);
        init_or_die(&s, n, bios, F);
        steps = rr(0, 60);
        for (k = 0; k < steps; k++) {
            next_(&s, &a);
            if (a.kind == CSR_ACT_DONE) break;
            if (rr(1, 10) == 1) csr_late_error(&s, rr(0, n - 1));
            csr_result(&s, rr(0, 2) != 0, "wrong result");
        }
        j = csr_json(&s);
        if (!j || strlen(j) >= sizeof buf - 64) { free(j); continue; }
        for (i = 0; j[i] && nv < 512; i++) if (j[i] == ':' && j[i + 1] != '[' && j[i + 1] != '{') vpos[nv++] = i + 1;
        pick = vpos[rr(0, nv - 1)];
        vend = (size_t)pick;
        if (j[vend] == '"') { vend++; while (j[vend] && j[vend] != '"') vend++; if (j[vend]) vend++; }
        else while (j[vend] && j[vend] != ',' && j[vend] != '}' && j[vend] != ']') vend++;
        m = rr(0, 2);
        if (m == 0) snprintf(tok, sizeof tok, "%d", rr(-60, 60));
        else if (m == 1) snprintf(tok, sizeof tok, "%d", rr(-3, 8));
        else snprintf(tok, sizeof tok, "%s", repl[rr(0, (int)(sizeof repl / sizeof repl[0]) - 1)]);
        snprintf(buf, sizeof buf, "%.*s%s%s", pick, j, tok, j + vend);
        free(j);
        tried++;
        if (csr_from_json(buf, &r, why, sizeof why)) continue;
        accepted++;
        bound = bound_of(&r);
        for (k = 0; k < 20 * bound + 200; k++) {
            next_(&r, &a);
            if (!action_ok(&r, &a, why, sizeof why)) { if (!bad_want++) snprintf(first, sizeof first, "seed %d (%s) action %d: %s", seed, tok, k, why); break; }
            if (a.kind == CSR_ACT_DONE) break;
            if (rr(1, 20) == 1) csr_late_error(&r, rr(0, r.n - 1));
            csr_result(&r, rr(0, 2) != 0, "wrong result");
        }
        if (r.phase != CSR_PH_DONE && !bad_want) { if (!bad_end++) snprintf(first, sizeof first, "seed %d (%s): no end", seed, tok); }
    }
    if (first[0]) printf("        first problem: %s\n", first);
    SAY(!bad_want, "a record with one field changed is refused, or every decision keeps the rules (no write to an excluded or positive-BIOS core, every CO in [F, K])");
    SAY(!bad_end, "and the search it gives ends DONE");
    printf("        (%d records changed, %d accepted)\n", tried, accepted);
}

/* the runner's whole sequence, live: begin, late errors during and between actions, crashes instead of verdicts,
   verdicts. No action is begun on another core than cur, and no real FAIL is ever dropped */
static void t_csr_live_sequence(void)
{
    int seed, mismatch = 0, dropped = 0, bad_want = 0, no_end = 0, fails_seen = 0;
    char why[200] = "", first[300] = "";
    printf("t_csr_live_sequence\n");
    for (seed = 1; seed <= 8000; seed++) {
        csr_state s;
        csr_action a;
        int bios[12], n, F, i, k;
        long bound;
        rs = 0x8BB84B93962EACC9ull * (unsigned long long)seed;
        n = rr(1, 8);
        F = rr(-50, 0);
        for (i = 0; i < n; i++) bios[i] = rr(-50, 8);
        init_or_die(&s, n, bios, F);
        bound = bound_of(&s);
        for (k = 0; k < 40 * bound + 200; k++) {
            int ev;
            csr_next(&s, &a);
            if (!action_ok(&s, &a, why, sizeof why)) { if (!bad_want++) snprintf(first, sizeof first, "seed %d: %s", seed, why); break; }
            if (a.kind == CSR_ACT_DONE) break;
            if (csr_begin(&s, &a)) { if (!mismatch++) snprintf(first, sizeof first, "seed %d action %d: csr_begin refused csr_next's action", seed, k); break; }
            if (a.kind == CSR_ACT_TEST && s.cur != a.test_idx) { if (!mismatch++) snprintf(first, sizeof first, "seed %d action %d: begun on core %d, cur %d", seed, k, a.test_idx, s.cur); }
            while (rr(1, 100) <= 8) csr_late_error(&s, rr(-1, n));   /* during the action */
            ev = rr(1, 100);
            if (ev <= 5) {   /* the PC went down: a crash charge instead of a verdict */
                int idx = rr(0, 2) ? a.test_idx : rr(-1, n);
                csr_crash(&s, idx, idx >= 0 && idx < n ? (rr(0, 1) ? s.c[idx].value : rr(-55, 55)) : 0, "crashed the PC");
            } else {
                int pass = rr(0, 2) != 0, real = s.inflight == 1 && a.kind == CSR_ACT_TEST;
                csr_core before = a.test_idx >= 0 ? s.c[a.test_idx] : s.c[0];
                csr_result(&s, pass, "wrong result");
                if (!pass && real) {
                    fails_seen++;
                    if (!memcmp(&before, &s.c[a.test_idx], sizeof before)) { if (!dropped++) snprintf(first, sizeof first, "seed %d action %d: core %d's real FAIL dropped", seed, k, a.test_idx); }
                }
            }
            while (rr(1, 100) <= 6) csr_late_error(&s, rr(-1, n));   /* between actions */
        }
        if (s.phase != CSR_PH_DONE) { if (!no_end++) snprintf(first, sizeof first, "seed %d: no end", seed); }
    }
    if (first[0]) printf("        first problem: %s\n", first);
    SAY(!mismatch, "every action csr_next gives is begun (csr_begin 0) on cur, the core it tests");
    SAY(!dropped, "no real FAIL (an action no late error made void) is ever dropped");
    SAY(!bad_want, "every action keeps the want rules");
    SAY(!no_end, "every search ends DONE");
    printf("        (8 000 searches, %d real FAILs reported)\n", fails_seen);
}

#else
/* ================================================================== the runner (co_run.c), CO_RUN_UNIT
 * Built as dist/test/co-run-unit: whole searches against srs-burnerd's TEST build on the made-up SMU (tests/fake_sysfs.c,
 * preloaded into the service only), in a scratch root / HOME / state folder / runtime folder. The made-up CPU is a Ryzen 7
 * 7800X3D: 8 cores x 2 threads (the service's write gate needs all 8 cores of the CCD, ruling V1), every core at CO -10; the
 * searches cover Core 0 and Core 1 only (cor_cfg.cores), one load (SRS_TEST_CO_LOADS=int) of 1 s (SRS_TEST_CYCLER_SECS=1) on
 * one CPU at a time (CPU 0 or CPU 1). The service is started and stopped here, by its own PID; nothing else is touched. */
#include "co_run.h"
#include "cpu_tune.h"
#include "cpu_agree.h"
#include "cpu_loads.h"
#include "cycler.h"
#include "load_gate.h"
#include "run_record.h"
#include "sec.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* this process's other loads (load_gate.c's rows 1 and 3): stand-ins, as tests/load_gate_harness.c and tests/cycler_unit.c */
static int g_burn, g_bench_other;
int burn_active(void) { return g_burn; }
int gpu_busy(void) { return 0; }
int gtr_running(int *pid, char *run, size_t rn) { if (pid) *pid = 0; if (rn) run[0] = 0; return 0; }
int bench_lock_other(char *who, size_t wn, int *pid)
{
    if (wn) snprintf(who, wn, "%s", g_bench_other ? "Memory bandwidth" : "");
    if (pid) *pid = g_bench_other ? 4242 : 0;
    return g_bench_other;
}
const srs_item sec_tools[1], sec_cpu[1], sec_machine[1], sec_sensors[1], sec_storage[1], sec_network[1], sec_os[1], sec_gpu[1],
               sec_bus[1], sec_siv[1];

static char T[64], R[200], SOCK[200], FLOG[200], SVST[200], KMSG[200], RECLOG[200], SRSST[200], DLOG[200], SMU[260];
static const char *BIN, *SHIM, *SYSCTL;
static pid_t DPID;

static double mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}
static void nap(double s)
{
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&ts, &ts) && errno == EINTR) { }
}
static void wr(const char *path, const char *text, size_t len)
{
    FILE *f = fopen(path, "w");
    if (f) { fwrite(text, 1, len, f); fclose(f); }
}
static void wrs(const char *path, const char *text) { wr(path, text, strlen(text)); }
/* mkdir -p of a formatted path */
static void mkp(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mkp(const char *fmt, ...)
{
    char p[600], *s;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p, sizeof p, fmt, ap);
    va_end(ap);
    for (s = p + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; }
    mkdir(p, 0755);
}
static void putf(const char *val, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(const char *val, const char *fmt, ...)
{
    char p[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p, sizeof p, fmt, ap);
    va_end(ap);
    wrs(p, val);
}
static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *b;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = malloc((size_t)(n > 0 ? n : 0) + 1);
    if (b) { b[fread(b, 1, (size_t)(n > 0 ? n : 0), f)] = 0; }
    fclose(f);
    return b;
}
static void rmrf_in(const char *dir)   /* our own mkdtemp folders only */
{
    char cmd[700];
    if (strncmp(dir, T, strlen(T)) || strlen(T) < 12) return;
    snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s' && chmod 700 '%s'", dir, dir, dir);
    if (system(cmd)) { /* best effort */ }
}

/* ---- the made-up PC: a Ryzen 7 7800X3D, 8 cores x 2 threads (core i = CPUs i, i+8), one CCD, every core at CO -10 */
static void machine(void)
{
    int i, t;
    char b[32];
    for (i = 0; i < 8; i++)
        for (t = 0; t < 2; t++) {
            int cpu = i + t * 8;
            mkp("%s/sys/devices/system/cpu/cpu%d/topology", R, cpu);
            mkp("%s/sys/devices/system/cpu/cpu%d/cache/index3", R, cpu);
            mkp("%s/sys/devices/system/cpu/cpu%d/cpufreq", R, cpu);
            snprintf(b, sizeof b, "%d", i);
            putf(b, "%s/sys/devices/system/cpu/cpu%d/topology/core_id", R, cpu);
            putf("0", "%s/sys/devices/system/cpu/cpu%d/topology/physical_package_id", R, cpu);
            putf("0", "%s/sys/devices/system/cpu/cpu%d/topology/die_id", R, cpu);
            snprintf(b, sizeof b, "%d,%d", i, i + 8);
            putf(b, "%s/sys/devices/system/cpu/cpu%d/topology/thread_siblings_list", R, cpu);
            putf("0", "%s/sys/devices/system/cpu/cpu%d/cache/index3/id", R, cpu);
            putf("5100000", "%s/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", R, cpu);
        }
    mkp("%s/sys/devices/system/machinecheck/machinecheck0", R);
    putf("1", "%s/sys/devices/system/machinecheck/machinecheck0/check_interval", R);   /* the late wait: 2 s */
    mkp("%s/sys/class/hwmon/hwmon3", R);
    putf("k10temp", "%s/sys/class/hwmon/hwmon3/name", R);
    putf("71250", "%s/sys/class/hwmon/hwmon3/temp1_input", R);
    mkp("%s/proc/sys/kernel/random", R);
    putf("0123abcd-4567-89ab-cdef-0123456789ab\n", "%s/proc/sys/kernel/random/boot_id", R);
    putf("processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: AMD Ryzen 7 7800X3D 8-Core Processor\n\n", "%s/proc/cpuinfo", R);
    mkp("%s/run/lock", R);
    mkp("%s/var/run", R);
    mkp("%s/etc/systemd/system", R);
}
static void fake_co_all(int v)
{
    char p[300], b[800] = "";
    int i;
    for (i = 0; i < 8; i++) snprintf(b + strlen(b), sizeof b - strlen(b), "0x00%d00000 %d\n", i, v);
    for (i = 0; i < 8; i++) snprintf(b + strlen(b), sizeof b - strlen(b), "0x10%d00000 -15\n", i);
    snprintf(p, sizeof p, "%s/fake_co", SMU);
    wrs(p, b);
}
static void driver(void)
{
    char p[300], z[24] = { 0 };
    mkp("%s", SMU);
    snprintf(p, sizeof p, "%s/codename", SMU); wrs(p, "20\n");
    snprintf(p, sizeof p, "%s/smu_args", SMU); wr(p, z, 24);
    snprintf(p, sizeof p, "%s/rsmu_cmd", SMU); wr(p, z, 4);
    snprintf(p, sizeof p, "%s/mp1_smu_cmd", SMU); wr(p, z, 4);
    fake_co_all(-10);
}
/* the CO of cores 0..7 as the made-up SMU holds them */
static void cos8(int *v)
{
    char p[300], *b, *l;
    int i;
    for (i = 0; i < 8; i++) v[i] = 999;
    snprintf(p, sizeof p, "%s/fake_co", SMU);
    if (!(b = slurp(p))) return;
    for (l = b; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        unsigned m;
        int co;
        if (sscanf(l, "0x%x %d", &m, &co) == 2 && !(m & 0xF00FFFFFu) && ((m >> 20) & 0xF) < 8) v[(m >> 20) & 0xF] = co;
    }
    free(b);
}
static int all_at(int want)
{
    int v[8], i;
    cos8(v);
    for (i = 0; i < 8; i++) if (v[i] != want) return 0;
    return 1;
}

/* ---- srs-burnerd's test build, started and stopped by its own PID */
static void svc_stop(void)
{
    int i, st;
    if (DPID <= 0) return;
    kill(DPID, SIGTERM);
    for (i = 0; i < 100; i++) { if (waitpid(DPID, &st, WNOHANG) == DPID) { DPID = 0; return; } nap(0.05); }
    kill(DPID, SIGKILL);
    waitpid(DPID, &st, 0);
    DPID = 0;
}
static const char *g_svc_extra;   /* one more "NAME=VALUE" for the next service start (NULL = none) */
static int svc_start(const char *fault, const char *hb_ms)
{
    double t0;
    struct stat sb;
    pid_t p;
    wrs(FLOG, "");
    unlink(DLOG);
    fflush(stdout);
    p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        int fd;
        prctl(PR_SET_PDEATHSIG, SIGKILL);   /* an ASan abort of this unit skips its cleanup: the service goes with it */
        if ((fd = open(DLOG, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600)) >= 0) { dup2(fd, 1); dup2(fd, 2); }
        setenv("LD_PRELOAD", SHIM, 1);
        setenv("FAKE_SYSFS_ROOT", R, 1);
        setenv("FAKE_SYSFS_LOG", FLOG, 1);
        if (fault && *fault) setenv("FAKE_SYSFS_FAULT", fault, 1); else unsetenv("FAKE_SYSFS_FAULT");
        if (hb_ms) setenv("SRS_BURNERD_TEST_HEARTBEAT_MS", hb_ms, 1); else unsetenv("SRS_BURNERD_TEST_HEARTBEAT_MS");
        if (g_svc_extra) { char e[200]; snprintf(e, sizeof e, "%s", g_svc_extra); if (strchr(e, '=')) { *strchr(e, '=') = 0; setenv(e, strchr(g_svc_extra, '=') + 1, 1); } }
        execl(BIN, BIN, (char *)NULL);
        _exit(127);
    }
    DPID = p;
    t0 = mono();
    while (mono() - t0 < 15) {
        char *d = slurp(DLOG);
        int ready = d && strstr(d, "srs-burnerd: ready");
        free(d);
        if (ready && !stat(SOCK, &sb) && S_ISSOCK(sb.st_mode)) return 0;
        nap(0.05);
    }
    printf("  FAIL  the service did not start\n");
    fails++;
    return -1;
}
/* a fresh service (FAULT for the made-up SMU, HB_MS its heartbeat time or NULL), every core at -10, no records */
static int fresh(const char *fault, const char *hb_ms)
{
    char p[300];
    svc_stop();
    fake_co_all(-10);
    rmrf_in(SVST);
    rmrf_in(SRSST);
    unlink(RECLOG);
    wrs(KMSG, "");
    snprintf(p, sizeof p, "rm -rf '%s/proc/4343'", R);
    if (system(p)) { /* best effort */ }
    return svc_start(fault, hb_ms);
}

/* ---- what the logs say */
typedef struct { int core, co; } set_t;
/* the CO writes the made-up SMU saw, in order (0x06 on rsmu_cmd: arg0 = core << 20 | co & 0xFFFF on CCD 0) */
static int sets_of(set_t *o, int max)
{
    char *b = slurp(FLOG), *l;
    int n = 0;
    if (!b) return 0;
    for (l = b; l && *l && n < max; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        char *a = strstr(l, "rsmu_cmd\t0x06 arg 0x"), *e = strchr(l, '\n');
        unsigned v;
        if (a && (!e || a < e) && sscanf(a + 20, "%x", &v) == 1) { o[n].core = (int)((v >> 20) & 0xF); o[n].co = (short)(v & 0xFFFF); n++; }
    }
    free(b);
    return n;
}
/* the SMU commands (rsmu_cmd lines) before the k-th set (0-based) and up to the foreign line (-1 = none) */
static void cmd_counts(int k, int *before_set, int *before_foreign)
{
    char *b = slurp(FLOG), *l;
    int n = 0, s = 0;
    *before_set = *before_foreign = -1;
    if (!b) return;
    for (l = b; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        char *e = strchr(l, '\n');
        size_t len = e ? (size_t)(e - l) : strlen(l);
        if (memmem(l, len, "foreign ok", 10) && *before_foreign < 0) *before_foreign = n;
        if (memmem(l, len, "rsmu_cmd\t0x", 11)) {
            if (memmem(l, len, "rsmu_cmd\t0x06", 13) && s++ == k) *before_set = n;
            n++;
        }
    }
    free(b);
}
typedef struct { char state[16], phase[16]; int core, value, prev; long long ms; } rl_t;
/* the record history (SRS_TEST_CO_REC_LOG): one line per record write */
static int reclog(rl_t *o, int max)
{
    char *b = slurp(RECLOG), *l;
    int n = 0;
    if (!b) return 0;
    for (l = b; l && *l && n < max; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
        if ((o[n].ms = 0), sscanf(l, "%15s %15s %d %d %d %lld", o[n].state, o[n].phase, &o[n].core, &o[n].value, &o[n].prev, &o[n].ms) >= 5) n++;
    free(b);
    return n;
}
static int rl_find(const rl_t *r, int n, int from, const char *phase, int core, int value)
{
    int i;
    for (i = from < 0 ? 0 : from; i < n; i++) if (!strcmp(r[i].phase, phase) && r[i].core == core && (value == 999 || r[i].value == value)) return i;
    return -1;
}
/* wait until the record history has PHASE for CORE (at VALUE; 999 = any): 1 = seen */
static int wait_rec(const char *phase, int core, int value, double max_s)
{
    static rl_t r[400];
    double t0 = mono();
    cor_status st;
    while (mono() - t0 < max_s) {
        int n = reclog(r, 400);
        if (rl_find(r, n, 0, phase, core, value) >= 0) return 1;
        if (!cor_tick(&st)) return 0;
        nap(0.02);
    }
    return 0;
}
static const char *rec_state(void)   /* the record's "state" (static) */
{
    static char s[32];
    char p[300], *b, *a;
    s[0] = 0;
    snprintf(p, sizeof p, "%s/co-search-run.json", SRSST);
    if ((b = slurp(p)) && (a = strstr(b, "\"state\":\""))) sscanf(a + 9, "%31[^\"]", s);
    free(b);
    return s;
}

static void cfg2(cor_cfg *c, int n, int c0, int c1, int floor)
{
    cor_cfg_default(c);
    c->ncores = n;
    c->cores[0] = c0;
    c->cores[1] = c1;
    c->co_floor = floor;
}
static int run_end(cor_status *st, double max_s)
{
    double t0 = mono();
    while (cor_tick(st)) {
        if (mono() - t0 > max_s) { cor_stop_wait(); cor_tick(st); return 0; }
        nap(0.05);
    }
    return 1;
}
static int row_of(const cor_status *st, int core)
{
    int i;
    for (i = 0; i < st->nrows; i++) if (st->row[i].core == core) return i;
    return -1;
}
static int found_of(const cor_status *st, int core)
{
    int i = row_of(st, core);
    return i >= 0 && st->row[i].state == CSR_FOUND ? st->row[i].found : 999;
}
static void show_end(const cor_status *st)
{
    printf("        (status: %s | end_why: %s | back: %s)\n", st->status, st->end_why, st->back_why);
}

/* ---- t_run_finds (+ t_run_only_test_core, t_run_return_own_step, t_run_final_no_return, t_late_wait_want: one search) */
static int g_cmds_per_read = -1, g_set_m12;   /* for t_co_changed_midstep: SMU commands per full read, commands before set 0 -12 */
static void t_run_finds(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    static set_t s[200];
    static rl_t r[400];
    int ns, nr, i, ok, late_seen = 0, late_ok = 0, nrun;
    double t0;
    printf("t_run_finds\n");
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CO_UNSTABLE", "0:-13", 1);
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (Core 0 and Core 1, floor -14, core 0 unstable at -13 and below)");
    if (why[0]) printf("        (why: %s)\n", why);
    t0 = mono();
    while (cor_tick(&st) && mono() - t0 < 90) {
        if (st.phase == CSR_PH_LATE && !late_seen) {   /* t_late_wait_want: during the late wait every found value is applied */
            int v[8];
            late_seen = 1;
            cos8(v);
            late_ok = v[0] == -11 && v[1] == -14 && v[2] == -10 && v[7] == -10;
        }
        nap(0.05);
    }
    unsetenv("SRS_TEST_CO_UNSTABLE");
    show_end(&st);
    SAY(!st.running && st.rec_kind == COR_REC_DONE && !st.safety_stop && !st.stopped && !st.not_started && st.began, "the search ends DONE (no stop of any kind; began)");
    SAY(!strcmp(rec_state(), "done"), "the record says \"done\"");
    SAY(found_of(&st, 0) == -11, "Core 0: Standard -10, Quick -12 pass, Quick -14 fail, refine -13 fail, back-off Standard -11 pass: found -11");
    SAY(found_of(&st, 1) == -14, "Core 1: Quick -12, -14 pass, confirm Standard -14: found -14");
    SAY(!strcmp(st.table, "Core 0: -11, Core 1: -14"), "the table: \"Core 0: -11, Core 1: -14\"");
    if (strcmp(st.table, "Core 0: -11, Core 1: -14")) printf("        (table: %s)\n", st.table);
    SAY(all_at(-10), "every core reads -10 after the end");
    SAY(st.returned == 1, "the service confirmed the start values back");
    SAY(cor_verdict_color(&st) == C_GREEN, "the verdict is green (finished, nothing less certain)");
    ns = sets_of(s, 200);
    {
        static const set_t want[] = { { 0, -12 }, { 0, -14 }, { 0, -13 }, { 0, -11 }, { 0, -10 }, { 1, -12 }, { 1, -14 }, { 0, -11 } };
        ok = ns >= 8;
        for (i = 0; ok && i < 8; i++) ok = s[i].core == want[i].core && s[i].co == want[i].co;
        SAY(ok, "the made-up SMU's writes: 0:-12 0:-14 0:-13 0:-11 0:-10 (return) 1:-12 1:-14 0:-11 (final run), then the end's returns");
        if (!ok) { printf("        (sets:"); for (i = 0; i < ns; i++) printf(" %d:%d", s[i].core, s[i].co); printf(")\n"); }
        ok = ns >= 10;
        for (i = 8; ok && i < ns; i++) ok = s[i].co == -10;
        SAY(ok && ns == 10, "... and only the end's two returns after them (each found value back to -10)");
    }
    nr = reclog(r, 400);
    {   /* review focus: the record is synced before each write request and names the core being written */
        int k = 0;
        ok = 1;
        for (i = 0; i < nr; i++)
            if (!strcmp(r[i].phase, "applying") || !strcmp(r[i].phase, "returning")) {
                if (k >= ns || s[k].core != r[i].core || s[k].co != r[i].value) ok = 0;
                k++;
            }
        SAY(ok && k == 8, "every write request of the runner has its own record write before it, naming that core and value, in order");
    }
    {   /* t_run_only_test_core: at every set during PH_CORES (the first 7), at most one core differs from -10 */
        int v[8] = { -10, -10, -10, -10, -10, -10, -10, -10 }, bad = 0, j;
        for (i = 0; i < 7 && i < ns; i++) {
            int d = 0;
            v[s[i].core] = s[i].co;
            for (j = 0; j < 8; j++) d += v[j] != -10;
            if (d > 1) bad = 1;
        }
        SAY(!bad && ns >= 7, "t_run_only_test_core: during the per-core part only the core under test differs from -10");
    }
    {   /* t_run_return_own_step */
        int ret = rl_find(r, nr, 0, "returning", 0, -10), bios1 = rl_find(r, nr, 0, "testing", 1, -10);
        SAY(ret >= 0 && bios1 > ret, "t_run_return_own_step: core 0's return to -10 (in-flight \"returning\", core 0) comes before core 1's BIOS check");
        SAY(ret >= 0 && r[ret].prev == -11, "... and names the value it leaves (-11)");
        SAY(rl_find(r, nr, 0, "applying", 1, 999) > ret && rl_find(r, nr, 0, "applying", 1, 999) > bios1, "... core 1 is not written before its BIOS check ended");
    }
    {   /* t_run_final_no_return: in FINAL, one write (core 0 back to -11), none between turns */
        int fin = rl_find(r, nr, 0, "applying", 0, -11), last;
        last = fin;
        while (last >= 0 && rl_find(r, nr, last + 1, "applying", 0, -11) >= 0) last = rl_find(r, nr, last + 1, "applying", 0, -11);
        nrun = 0;
        for (i = last + 1; i < nr; i++) if (!strcmp(r[i].phase, "returning") || !strcmp(r[i].phase, "applying")) nrun++;
        SAY(last >= 0 && nrun == 0, "t_run_final_no_return: after the final run's one write (core 0 to -11) no set comes until the end");
        SAY(rl_find(r, nr, last, "testing", 0, -11) > last && rl_find(r, nr, last, "testing", 1, -14) > last,
            "... and the final run tests core 0 at -11 and core 1 at -14 with both applied");
        SAY(rl_find(r, nr, 0, "late_wait", -1, 999) > last, "... then the late wait");
    }
    SAY(late_seen && late_ok, "t_late_wait_want: during the late wait the made-up SMU holds every found value (-11, -14), the others -10");
    {   /* for t_co_changed_midstep: SMU commands between set 0:-12 and set 0:-14 = read-back + before + after (3 full reads) */
        int a, b, f;
        cmd_counts(0, &a, &f);
        cmd_counts(1, &b, &f);
        if (a >= 0) g_set_m12 = a;
        if (a >= 0 && b > a && (b - a - 1) % 3 == 0) g_cmds_per_read = (b - a - 1) / 3;
        SAY(g_cmds_per_read == 16, "(the made-up SMU: 16 commands per read of every core - 2 passes of 8)");
    }
}

/* the index spaces: a core list that is not 0, 1 */
static void t_run_order(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    set_t s[100];
    int ns;
    printf("t_run_order\n");
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CO_UNSTABLE", "0:-12", 1);
    cfg2(&c, 2, 1, 0, -12);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: Core 1 first, then Core 0 (floor -12; core 0 unstable at -12)");
    SAY(run_end(&st, 60), "it ends");
    unsetenv("SRS_TEST_CO_UNSTABLE");
    show_end(&st);
    SAY(st.nrows == 2 && st.row[0].core == 1 && st.row[1].core == 0, "the rows in the asked order: Core 1, Core 0");
    SAY(found_of(&st, 1) == -12 && found_of(&st, 0) == -10, "Core 1 found -12; Core 0 failed -12, refine -11 passed, back-off capped at its BIOS -10");
    SAY(!strcmp(st.table, "Core 1: -12, Core 0: -10"), "the table follows the order: \"Core 1: -12, Core 0: -10\"");
    if (strcmp(st.table, "Core 1: -12, Core 0: -10")) printf("        (table: %s)\n", st.table);
    ns = sets_of(s, 100);
    SAY(ns >= 3 && s[0].core == 1 && s[0].co == -12 && s[1].core == 1 && s[1].co == -10 && s[2].core == 0 && s[2].co == -12,
        "the writes go to the right cores: 1:-12, 1:-10 (return), 0:-12");
    SAY(st.row[0].cpus_n >= 1 && st.row[0].cpus[0] == 1 && st.row[1].cpus[0] == 0, "Core 1 is loaded on CPU 1, Core 0 on CPU 0");
    SAY(all_at(-10) && st.rec_kind == COR_REC_DONE, "done, every core back at -10");
}

static void t_co_changed_midstep(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "", fault[96];
    int i, a = -1, f = -1;
    printf("t_co_changed_midstep\n");
    if (g_set_m12 <= 0) { SAY(0, "the command count from t_run_finds is known"); return; }
    /* core 1 (mask 0x00100000) set to -5 by "another program" right after the read before core 0's Quick -12 test */
    snprintf(fault, sizeof fault, "smu-foreign-after-%d:0x00100000:-5", g_set_m12 + 1 + 2 * 16);   /* 16 per read: 2 passes of 8 cores */
    if (fresh(fault, NULL)) return;
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0");
    SAY(run_end(&st, 60), "it ends");
    show_end(&st);
    cmd_counts(0, &a, &f);
    SAY(a >= 0 && f == a + 1 + 2 * 16, "(the other program's write came after the read-back and the read before the test)");
    SAY(st.safety_stop && st.rec_kind == COR_REC_SAFETY && !strcmp(rec_state(), "safety"), "a safety stop: record kind SAFETY");
    SAY(strstr(st.end_why, "CO changed") != NULL, "end_why says \"CO changed\"");
    i = row_of(&st, 0);
    SAY(i >= 0 && st.row[i].state == CSR_STEPPING && st.row[i].best == CS_CO_NONE, "no PASS is recorded for core 0's step at -12");
    SAY(all_at(-10), "every core is back at -10 (core 1's -5 too)");
}

static void t_safety_mismatch(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    printf("t_safety_mismatch\n");
    if (fresh("smu-set-wrong-core-once", NULL)) return;
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0");
    SAY(run_end(&st, 60), "it ends");
    show_end(&st);
    SAY(st.safety_stop && st.rec_kind == COR_REC_SAFETY && !strcmp(rec_state(), "safety"), "the first write lands on the next core: a safety stop, record kind SAFETY");
    SAY(st.end_why[0] != 0, "end_why has the service's words");
    SAY(all_at(-10), "every core is back at -10 (the return goes from the read)");
    SAY(cor_verdict_color(&st) == C_RED, "the verdict is red");
}

static void t_smu_tool_mid_search(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "", p[300];
    int ok;
    printf("t_smu_tool_mid_search\n");
    if (fresh(NULL, NULL)) return;
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0");
    ok = wait_rec("testing", 0, -10, 20);   /* core 0's BIOS check runs: RyzenAdj starts now, before the first write */
    snprintf(p, sizeof p, "%s/proc/4343", R);
    mkp("%s", p);
    snprintf(p, sizeof p, "%s/proc/4343/cmdline", R);
    wr(p, "ryzenadj\0--stapm-limit=1\0", 25);
    SAY(ok, "(RyzenAdj appeared in the made-up /proc during the first step)");
    SAY(run_end(&st, 60), "it ends");
    show_end(&st);
    SAY(st.stopped && !st.safety_stop && st.rec_kind == COR_REC_STOPPED && !strcmp(rec_state(), "stopped"), "stopped, record kind STOPPED (resumable)");
    SAY(strstr(st.end_why, "RyzenAdj") != NULL, "end_why names RyzenAdj");
    SAY(all_at(-10) && sets_of((set_t[4]){ { 0, 0 } }, 4) == 0, "nothing was written; every core at -10");
    snprintf(p, sizeof p, "rm -rf '%s/proc/4343'", R);
    if (system(p)) { /* best effort */ }
}

/* a begin refused with a question: the runner asks (not_started + ask), never answers itself */
static void t_ask_at_begin(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "", p[300];
    printf("t_ask_at_begin\n");
    if (fresh(NULL, NULL)) return;
    snprintf(p, sizeof p, "%s/proc/4343", R);
    mkp("%s", p);
    snprintf(p, sizeof p, "%s/proc/4343/cmdline", R);
    wr(p, "ryzenadj\0--stapm-limit=1\0", 25);
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (the begin runs in the controller)");
    SAY(run_end(&st, 30), "it ends at once");
    SAY(st.not_started && st.ask == CTUNE_ASK_SMU_TOOL && strstr(st.end_why, "RyzenAdj"), "not started: the question \"another SMU program\" (RyzenAdj) for the caller");
    SAY(!st.began, "began: 0 (the session never began)");
    {
        cor_cfg ca = c;
        char w2[300] = "";
        ca.accept_current = 1;
        SAY(cor_start(&ca, w2, sizeof w2) == -1 && strstr(w2, "start once without it"),
            "accept_current on a start that was not asked: refused, saying it answers that question only (never dropped silently)");
    }
    SAY(st.rec_kind == COR_REC_NONE && rec_state()[0] == 0, "no search record");
    SAY(cor_verdict_color(&st) != C_GREEN, "never green");
    c.ignore_smu_tool = 1;
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start with the user's Continue: 0");
    SAY(wait_rec("testing", 0, -10, 20), "... the search runs");
    cor_stop_wait();
    cor_tick(&st);
    SAY(st.stopped && strstr(st.tools, "RyzenAdj"), "Stop; the report keeps the program the user carried on with");
    SAY(all_at(-10), "every core at -10");
    snprintf(p, sizeof p, "rm -rf '%s/proc/4343'", R);
    if (system(p)) { /* best effort */ }
}

static void t_hb_needs_progress(void)
{
    cor_cfg c;
    cor_status st;
    ctune_svc sv;
    char why[300] = "";
    double t0, gone = -1;
    printf("t_hb_needs_progress\n");
    setenv("SRS_TEST_CO_HB_MS", "300", 1);
    setenv("SRS_TEST_CO_PROGRESS_MS", "1000", 1);
    /* control: no hang - the session lives through 3 s although the service gives up a silent one after 1 s */
    if (fresh(NULL, "1000")) return;
    setenv("SRS_TEST_CO_UNSTABLE", "0:-13", 1);
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "control: cor_start: 0 (heartbeat 300 ms, progress window 1 s, service timeout 1 s)");
    nap(3.0);
    memset(&sv, 0, sizeof sv);
    SAY(ctune_status(&sv) == 0 && sv.sess_open == 1 && cor_tick(&st), "control: after 3 s the session is still open and the search runs");
    cor_stop_wait();
    cor_tick(&st);
    SAY(st.stopped && all_at(-10), "control: Stop, every core at -10");
    unsetenv("SRS_TEST_CO_UNSTABLE");
    /* the controller stuck before a write: no progress, so no heartbeat; the service returns the start values */
    if (fresh(NULL, "1000")) return;
    setenv("SRS_TEST_CO_HANG_WRITE", "1", 1);
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0, "hang: cor_start: 0");
    SAY(wait_rec("applying", 0, -12, 20), "hang: the controller stops before its first write request");
    t0 = mono();
    while (mono() - t0 < 6) {
        memset(&sv, 0, sizeof sv);
        if (ctune_status(&sv) == 0 && !sv.sess_open && sv.last_have && sv.last_ok && all_at(-10)) { gone = mono() - t0; break; }
        nap(0.1);
    }
    printf("        (session gone after %.1f s)\n", gone);
    SAY(gone >= 0 && gone <= 3.0, "hang: the session is gone (start values back) within 1 s + 1 s + 1 s of margin");
    SAY(cor_tick(&st), "hang: the search still runs (it does not know yet)");
    cor_stop_wait();
    cor_tick(&st);
    SAY(!st.running && (st.stopped || st.safety_stop) && all_at(-10), "hang: Stop ends it; every core at -10");
    SAY(cor_verdict_color(&st) != C_GREEN, "hang: never green");
    unsetenv("SRS_TEST_CO_HANG_WRITE");
    unsetenv("SRS_TEST_CO_HB_MS");
    unsetenv("SRS_TEST_CO_PROGRESS_MS");
}

#define HDR "mce: [Hardware Error]: Machine check events logged\n"
#define BLK(cpu, unit) \
    "[Hardware Error]: Corrected error, no action required.\n" \
    "[Hardware Error]: CPU:" #cpu " (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|SyndV|-|-|-]: 0x9820000000010150\n" \
    "[Hardware Error]: IPID: 0x000300b020069600\n" \
    "[Hardware Error]: " unit " Ext. Error Code: 1\n"
static void klog(const char *text)
{
    FILE *f = fopen(KMSG, "a");
    if (f) { fputs(text, f); fclose(f); }
}

static void t_late_error_reopen(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    static rl_t r[400];
    int nr, k1, re, i;
    printf("t_late_error_reopen\n");
    if (fresh(NULL, NULL)) return;
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (no core unstable: core 0 is found at -14 first)");
    SAY(wait_rec("testing", 1, -12, 40), "core 1's Quick -12 runs");
    klog(HDR BLK(0, "Decode Unit"));   /* CPU 0 = core 0, which is found at -14 */
    SAY(run_end(&st, 90), "it ends");
    show_end(&st);
    nr = reclog(r, 400);
    k1 = rl_find(r, nr, 0, "testing", 1, -12);
    re = rl_find(r, nr, k1 < 0 ? 0 : k1, "testing", 0, -12);
    i = row_of(&st, 0);
    SAY(i >= 0 && st.row[i].mce == 1, "the error is tied to core 0 (1 machine-check error)");
    SAY(k1 >= 0 && re > k1, "core 0 is reopened: tested again at -12 (its found -14 + 2) after core 1 began");
    SAY(found_of(&st, 0) == -12 && found_of(&st, 1) == -14, "core 0 found -12, core 1 found -14");
    {   /* the reopened core 0 is tested while core 1 holds a test value: core 1 goes back first, as its own step */
        set_t s[100];
        int ns = sets_of(s, 100), j, first1 = -1, re0 = -1, v[8] = { -10, -10, -10, -10, -10, -10, -10, -10 }, bad = 0, k;
        for (j = 0; j < ns; j++) if (s[j].core == 1 && s[j].co == -12) { first1 = j; break; }
        for (j = first1 + 1; first1 >= 0 && j < ns; j++) if (s[j].core == 0 && s[j].co == -12) { re0 = j; break; }
        SAY(re0 > 0 && s[re0 - 1].core == 1 && s[re0 - 1].co == -10, "core 1 is written back to -10 before core 0 gets -12 again");
        for (j = 0; j <= re0 && j < ns; j++) {
            int d = 0;
            v[s[j].core] = s[j].co;
            for (k = 0; k < 8; k++) d += v[k] != -10;
            if (d > 1) bad = 1;
        }
        SAY(re0 > 0 && !bad, "... and up to then at most one core differs from -10 at every write");
    }
    SAY(st.rec_kind == COR_REC_DONE && all_at(-10), "done; every core at -10");
}

/* lock holders in another process: a child takes NAME with rr_lock_take and holds it until told */
static pid_t hold_lock(const char *name, int *tell)
{
    int up[2], down[2];
    char b = 0;
    pid_t p;
    if (pipe(up) || pipe(down)) return -1;
    fflush(stdout);
    p = fork();
    if (p == 0) {
        int fd = rr_lock_take(name);
        char x = fd >= 0;
        if (write(up[1], &x, 1) != 1 || read(down[0], &x, 1) != 1) { /* parent gone */ }
        _exit(0);
    }
    close(up[1]);
    close(down[0]);
    if (read(up[0], &b, 1) != 1 || !b) { close(up[0]); close(down[1]); return -1; }
    close(up[0]);
    *tell = down[1];
    return p;
}
static void let_go(pid_t p, int tell)
{
    char b = 1;
    int st;
    if (p <= 0) return;
    if (write(tell, &b, 1) != 1) { /* child gone */ }
    close(tell);
    waitpid(p, &st, 0);
}

static void t_gates(void)
{
    cor_cfg c;
    cor_status st;
    cc_cfg cc;
    char why[300] = "", w2[300] = "";
    int tell = -1, rc;
    pid_t p;
    printf("t_gates\n");
    if (fresh(NULL, NULL)) return;
    cfg2(&c, 2, 0, 1, -14);
    p = hold_lock("core-cycler.lock", &tell);
    SAY(p > 0, "(a Core Cycler run lock held by another process)");
    SAY(cor_start(&c, why, sizeof why) == -1 && strstr(why, "Core Cycler"), "a Core Cycler run: cor_start refuses with the gate's words");
    printf("        (why: %s)\n", why);
    let_go(p, tell);
    p = hold_lock("memtest.lock", &tell);
    why[0] = 0;
    SAY(p > 0 && cor_start(&c, why, sizeof why) == -1 && strstr(why, "Memory Test"), "a Memory Test run: cor_start refuses (the gate's Memory Test row)");
    let_go(p, tell);
    p = hold_lock("co-search.lock", &tell);
    why[0] = 0;
    SAY(p > 0 && cor_start(&c, why, sizeof why) == -1 && strstr(why, "CO search"), "a CO search in another process: cor_start refuses (its run lock)");
    SAY(cor_running_anywhere() && !cor_active(), "cor_running_anywhere: 1 (cor_active: 0, not this process)");
    cc_cfg_default(&cc);
    cc.loads = 1u << CL_INT;
    cc.ncores = 1;
    w2[0] = 0;
    rc = cc_start(&cc, w2, sizeof w2);
    if (!rc) cc_stop();   /* (a gate that let it start: stopped at once) */
    SAY(rc == -1 && strstr(w2, "CO search"), "a CO search: cc_start refuses (the Core Cycler's gate)");
    printf("        (why: %s)\n", w2);
    let_go(p, tell);
    g_burn = 1;
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == -1 && strstr(why, "Stress & Burnin"), "burn_active(): cor_start refuses");
    g_burn = 0;
    g_bench_other = 1;
    why[0] = 0;
    SAY(lg_ask(LG_CO_SEARCH, w2, sizeof w2) == 1 && strstr(w2, "benchmark"), "another process's bench.lock: lg_ask(LG_CO_SEARCH) = 1 (the front ends ask)");
    SAY(cor_start(&c, why, sizeof why) == 0, "... and cor_start itself does not refuse for it");
    SAY(cor_active() && cor_running_anywhere(), "cor_active and cor_running_anywhere: 1 while it runs");
    g_bench_other = 0;
    w2[0] = 0;
    rc = cc_start(&cc, w2, sizeof w2);
    if (!rc) cc_stop();
    SAY(rc == -1 && strstr(w2, "CO search"), "this process's own CO search: cc_start refuses too");
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == -1, "a second cor_start while one runs: refused");
    cor_stop_wait();
    cor_tick(&st);
    SAY(!cor_active() && !cor_running_anywhere() && all_at(-10), "after Stop: neither; every core at -10");
}

static void t_stop(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    printf("t_stop\n");
    if (fresh(NULL, NULL)) return;
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0");
    SAY(wait_rec("testing", 0, -12, 20), "core 0's Quick -12 runs");
    nap(0.3);
    cor_stop_wait();
    SAY(!cor_tick(&st), "cor_stop_wait returns with the search ended");
    show_end(&st);
    SAY(st.stopped && !st.safety_stop && st.rec_kind == COR_REC_STOPPED && !strcmp(rec_state(), "stopped"), "record kind STOPPED");
    SAY(st.returned == 1 && all_at(-10), "every core back at -10 (confirmed)");
    SAY(cor_verdict_color(&st) != C_GREEN, "not green");
}

static void t_record_fail_ends(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    int ok;
    printf("t_record_fail_ends\n");
    if (fresh(NULL, NULL)) return;
    cfg2(&c, 2, 0, 1, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0");
    ok = wait_rec("testing", 0, -10, 20);
    chmod(SRSST, 0500);   /* the state folder: no new file can be made in it (the record is written as PATH.new + rename) */
    SAY(ok, "(the state folder made unwritable during the first step)");
    SAY(run_end(&st, 60), "it ends");
    chmod(SRSST, 0700);
    show_end(&st);
    SAY(!st.running && st.safety_stop && st.rec_kind == COR_REC_SAFETY, "the record could not be written: the search ends (a safety stop, not resumed)");
    SAY(strstr(st.end_why, "record") != NULL, "end_why says the record could not be written");
    SAY(all_at(-10) && sets_of((set_t[4]){ { 0, 0 } }, 4) == 0, "no write after that; every core at -10");
}

/* ------------------------------------------------------------------ fix round 1 (review task-10-review.md) */
static void fake_co_core(int core, int v)   /* one core of the made-up SMU to v (before the service reads it) */
{
    char p[300], *b, *l, out[1200] = "";
    snprintf(p, sizeof p, "%s/fake_co", SMU);
    if (!(b = slurp(p))) return;
    for (l = b; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        unsigned m;
        int co;
        char line[80];
        if (sscanf(l, "0x%x %d", &m, &co) != 2) continue;
        if (m == ((unsigned)core << 20)) co = v;
        snprintf(line, sizeof line, "0x%08X %d\n", m, co);
        snprintf(out + strlen(out), sizeof out - strlen(out), "%s", line);
    }
    free(b);
    wrs(p, out);
}
/* a file's flock held by a child until told (its PID; *tell = the pipe to let it go) */
static pid_t hold_file(const char *path, int *tell)
{
    int up[2], down[2];
    char b = 0;
    pid_t p;
    if (pipe(up) || pipe(down)) return -1;
    fflush(stdout);
    p = fork();
    if (p == 0) {
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        char x = fd >= 0 && !flock(fd, LOCK_EX);
        if (write(up[1], &x, 1) != 1 || read(down[0], &x, 1) != 1) { /* parent gone */ }
        _exit(0);
    }
    close(up[1]);
    close(down[0]);
    if (read(up[0], &b, 1) != 1 || !b) { close(up[0]); close(down[1]); return -1; }
    close(up[0]);
    *tell = down[1];
    return p;
}
static char *render_text(const cor_status *st)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    srs_out o;
    if (!f) return NULL;
    so_text_init(&o, f);
    cor_render(&o, st, NULL);
    fclose(f);
    return buf;
}

/* I-4: before the begin is answered the verdict never says "the search is going" */
static void t_began_words(void)
{
    static cor_status st;
    char *t;
    printf("t_began_words\n");
    memset(&st, 0, sizeof st);
    st.running = 1;
    st.phase = -1;
    t = render_text(&st);
    SAY(t && strstr(t, "not yet - beginning the session") && !strstr(t, "the search is going"), "running, not began: \"beginning the session\", never \"the search is going\"");
    free(t);
    st.began = 1;
    st.phase = CSR_PH_CORES;
    t = render_text(&st);
    SAY(t && strstr(t, "the search is going"), "began: \"the search is going\"");
    free(t);
}

/* I-3: cor_stop returns at once while a slow end runs; cor_tick reports when the session is back */
static void t_stop_nonblocking(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    double t0, took;
    int still;
    printf("t_stop_nonblocking\n");
    if (fresh("smu-set-pause-ms:1500", NULL)) return;   /* every set (the end's return too) 1.5 s slower */
    cfg2(&c, 1, 0, 0, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0");
    SAY(wait_rec("testing", 0, -12, 30), "core 0's Quick -12 runs (core 0 holds -12)");
    t0 = mono();
    cor_stop();
    took = mono() - t0;
    still = cor_tick(&st);
    printf("        (cor_stop took %.3f s)\n", took);
    SAY(took < 0.1, "cor_stop returns within 100 ms");
    SAY(still, "... while the end is still going (the slow return of core 0)");
    SAY(run_end(&st, 60), "cor_tick then reports the end");
    SAY(st.stopped && st.rec_kind == COR_REC_STOPPED && st.returned == 1 && all_at(-10), "STOPPED, the start values back (confirmed), every core -10");
}

/* I-1: a session left held by the last run is ended before the next begin (not stuck until SRS restarts) */
static void t_begin_held(void)
{
    cor_cfg c;
    cor_status st;
    ctune_svc sv;
    char why[300] = "";
    double t0;
    printf("t_begin_held\n");
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CO_KEEP_SESSION", "1", 1);
    cfg2(&c, 1, 0, 0, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "first search: cor_start: 0");
    SAY(wait_rec("testing", 0, -12, 30), "core 0 holds -12");
    cor_stop_wait();
    cor_tick(&st);
    unsetenv("SRS_TEST_CO_KEEP_SESSION");
    memset(&sv, 0, sizeof sv);
    SAY(st.stopped && !st.returned && strstr(st.back_why, "not ended") && ctune_status(&sv) == 0 && sv.sess_open == 1,
        "the end left the session held (test hook): not returned, said, the service still holds it");
    SAY(cor_verdict_color(&st) != C_GREEN, "... never green");
    unlink(RECLOG);
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0, "second search: cor_start: 0");
    t0 = mono();
    while (cor_tick(&st) && !st.began && mono() - t0 < 30) nap(0.05);
    SAY(st.began && !st.not_started, "... the held session was ended first and the new one began");
    SAY(wait_rec("testing", 0, -10, 30), "... and the new search runs (core 0's BIOS check)");
    cor_stop_wait();
    cor_tick(&st);
    memset(&sv, 0, sizeof sv);
    SAY(st.returned == 1 && all_at(-10) && ctune_status(&sv) == 0 && sv.sess_open == 0, "Stop: every core -10, no session left in the service");
    /* a Stop while the earlier session is being ended never begins a new one */
    if (fresh("smu-set-pause-ms:1500", NULL)) return;
    setenv("SRS_TEST_CO_KEEP_SESSION", "1", 1);
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0 && wait_rec("testing", 0, -12, 30), "Stop during the earlier end: a session left held at -12");
    cor_stop_wait();
    unsetenv("SRS_TEST_CO_KEEP_SESSION");
    unlink(RECLOG);
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0, "... cor_start: 0 (it begins by ending the held session: a slow return)");
    nap(0.2);
    cor_stop();
    SAY(run_end(&st, 60), "... Stop pressed during that end: it ends");
    show_end(&st);
    memset(&sv, 0, sizeof sv);
    SAY(!st.began && st.not_started && st.rec_kind == COR_REC_NONE && strstr(st.end_why, "stopped before the session began"),
        "... no new session began (not started: stopped before the session began)");
    SAY(all_at(-10) && ctune_status(&sv) == 0 && sv.sess_open == 0, "... the earlier session ended, every core -10, no session in the service");
}

/* I-2: a late machine-check error on the core under test between its write's record and the write: no deeper value, no load */
static void t_void_before_write(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    set_t s[100];
    int ns, j, deep = 0, i;
    printf("t_void_before_write\n");
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CO_PAUSE_APPLY", "0:-14:2500", 1);
    cfg2(&c, 1, 0, 0, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (core 0, floor -14)");
    SAY(wait_rec("applying", 0, -14, 30), "the record of core 0's write of -14 is synced (the runner pauses before the request)");
    klog(HDR BLK(0, "Decode Unit"));   /* CPU 0 = core 0: its Quick -12 step is charged late */
    SAY(run_end(&st, 90), "it ends");
    unsetenv("SRS_TEST_CO_PAUSE_APPLY");
    show_end(&st);
    ns = sets_of(s, 100);
    for (j = 0; j < ns; j++) if (s[j].core == 0 && s[j].co <= -13) deep = 1;
    i = row_of(&st, 0);
    SAY(!deep, "no write of -14 (or -13) reached the made-up SMU after -12 was charged");
    SAY(i >= 0 && st.row[i].mce == 1 && found_of(&st, 0) >= -12 && found_of(&st, 0) != 999, "core 0: 1 error, found at -12 or less deep");
    SAY(st.rec_kind == COR_REC_DONE && all_at(-10), "done, every core -10");
}

/* I-5: a machine-check error on the core under test fails its step */
static void t_mce_test_core(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    static rl_t r[400];
    int nr, k, i;
    printf("t_mce_test_core\n");
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CYCLER_SECS", "3", 1);   /* the report completes (1 s of quiet) inside the step */
    cfg2(&c, 1, 0, 0, -12);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (core 0, floor -12, 3 s steps)");
    SAY(wait_rec("testing", 0, -12, 30), "core 0's Quick -12 runs");
    klog(HDR BLK(0, "Decode Unit"));
    SAY(run_end(&st, 120), "it ends");
    setenv("SRS_TEST_CYCLER_SECS", "1", 1);
    nr = reclog(r, 400);
    k = rl_find(r, nr, 0, "testing", 0, -12);
    i = row_of(&st, 0);
    SAY(i >= 0 && st.row[i].mce == 1, "the error is tied to core 0");
    SAY(k >= 0 && rl_find(r, nr, k + 1, "testing", 0, -11) > k, "core 0's -12 step FAILED: the refine step -11 follows");
    SAY(found_of(&st, 0) == -10 && st.rec_kind == COR_REC_DONE && all_at(-10), "core 0 found -10 (the back-off capped at its BIOS value); done");
}

/* I-5: the heartbeat finds the session over in the middle of a test; a set finds it lost */
static void t_session_over_mid_test(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    int i;
    printf("t_session_over_mid_test\n");
    setenv("SRS_TEST_CYCLER_SECS", "3", 1);
    setenv("SRS_TEST_CO_HB_MS", "2500", 1);   /* beats slower than the service's 1 s: it gives the session up during the BIOS test */
    if (fresh(NULL, "1000")) return;
    cfg2(&c, 1, 0, 0, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "HB_OVER: cor_start: 0");
    SAY(run_end(&st, 60), "HB_OVER: it ends");
    show_end(&st);
    i = row_of(&st, 0);
    SAY(st.stopped && !st.safety_stop && st.rec_kind == COR_REC_STOPPED && strstr(st.end_why, "the service ended the session"),
        "HB_OVER: STOPPED with the heartbeat's words");
    SAY(i >= 0 && (st.row[i].state == CSR_BIOS_CHECK || st.row[i].state == CSR_WAIT), "HB_OVER: the step's verdict is dropped (no BIOS pass recorded)");
    SAY(st.returned == 1 && all_at(-10) && cor_verdict_color(&st) != C_GREEN, "HB_OVER: start values confirmed back (last_return); not green");
    setenv("SRS_TEST_CYCLER_SECS", "2", 1);
    setenv("SRS_TEST_CO_HB_MS", "60000", 1);   /* no beat at all: the next set finds no session */
    if (fresh(NULL, "1000")) return;
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0, "LOST: cor_start: 0");
    SAY(run_end(&st, 60), "LOST: it ends");
    show_end(&st);
    SAY(st.stopped && !st.safety_stop && st.rec_kind == COR_REC_STOPPED && (strstr(st.end_why, "no longer has the session") || strstr(st.end_why, "ended the session")),
        "LOST: the set finds no session: STOPPED with the words");
    SAY(all_at(-10) && sets_of((set_t[4]){ { 0, 0 } }, 4) == 0, "LOST: nothing written; every core -10");
    setenv("SRS_TEST_CYCLER_SECS", "1", 1);
    unsetenv("SRS_TEST_CO_HB_MS");
}

/* I-5: the runner's own write guard (the service would refuse too: the words prove the runner stopped it first) */
static void t_write_guard(void)
{
    static const char *const bad[3] = { "0:3", "0:-20", "0:-12:5" },
                             *const what[3] = { "a positive CO (+3)", "below the floor (-20 < -14)", "a core this search does not change (core 5)" };
    int k;
    printf("t_write_guard\n");
    for (k = 0; k < 3; k++) {
        cor_cfg c;
        cor_status st;
        char why[300] = "", m[200];
        if (fresh(NULL, NULL)) return;
        setenv("SRS_TEST_CO_BAD_WANT", bad[k], 1);
        cfg2(&c, 1, 0, 0, -14);
        snprintf(m, sizeof m, "%s: cor_start 0, it ends", what[k]);
        SAY(cor_start(&c, why, sizeof why) == 0 && run_end(&st, 60), m);
        unsetenv("SRS_TEST_CO_BAD_WANT");
        snprintf(m, sizeof m, "%s: a SAFETY stop by the runner itself, nothing sent", what[k]);
        SAY(st.safety_stop && st.rec_kind == COR_REC_SAFETY && strstr(st.end_why, "nothing was sent (an SRS fault)"), m);
        snprintf(m, sizeof m, "%s: no write reached the made-up SMU; every core -10", what[k]);
        SAY(sets_of((set_t[4]){ { 0, 0 } }, 4) == 0 && all_at(-10), m);
    }
}

/* I-5: ctune_set NOT_SENT (no service) and an end that is not confirmed; UNKNOWN (no answer); cpu-session-returning */
static void t_set_outcomes(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "", lock[300], *t;
    int tell = -1;
    pid_t lp;
    printf("t_set_outcomes\n");
    /* NOT_SENT: the service is gone between the record of the first write and the request; the end cannot be confirmed */
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CYCLER_SECS", "2", 1);
    setenv("SRS_TEST_CO_PAUSE_APPLY", "0:-12:2000", 1);
    cfg2(&c, 1, 0, 0, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "NOT_SENT: cor_start: 0");
    SAY(wait_rec("applying", 0, -12, 30), "NOT_SENT: the record of core 0's write of -12 (the runner pauses before the request)");
    svc_stop();   /* SIGTERM by its PID: the record stays, nothing is written */
    SAY(run_end(&st, 60), "NOT_SENT: it ends");
    unsetenv("SRS_TEST_CO_PAUSE_APPLY");
    show_end(&st);
    SAY(st.stopped && !st.safety_stop && st.rec_kind == COR_REC_STOPPED, "NOT_SENT: the search ends STOPPED (resumable)");
    SAY(!st.returned && strstr(st.back_why, "not confirmed back"), "the end is not confirmed: returned 0, back_why says so");
    t = render_text(&st);
    SAY(t && strstr(t, "The start values are not confirmed back") && cor_verdict_color(&st) != C_GREEN, "... the report says it (red), never green");
    free(t);
    /* the next Start: the earlier session (ended unconfirmed above) is unknown to this new service: never begun over, red */
    if (fresh("smu-set-pause-ms:3000", NULL)) return;
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0 && run_end(&st, 60), "earlier session: cor_start: 0, it ends");
    show_end(&st);
    SAY(st.not_started && !st.began && !st.ask && strstr(st.back_why, "check the CO values") && cor_verdict_color(&st) == C_RED,
        "... not started, red, with the service's \"check the CO values\" words (no begin over values that may be the earlier session's)");
    SAY(sets_of((set_t[4]){ { 0, 0 } }, 4) == 0, "... nothing written");
    /* UNKNOWN: the user's next Start shows that note before it begins; then the service dies while a set waits for its answer */
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0, "UNKNOWN: cor_start: 0");
    cor_tick(&st);
    SAY(strstr(st.earlier, "check the CO values") != NULL, "the next Start shows the earlier session's note at once (before it begins)");
    SAY(wait_rec("applying", 0, -12, 30), "UNKNOWN: core 0's write of -12 is sent");
    nap(0.8);
    if (DPID > 0) { kill(DPID, SIGKILL); waitpid(DPID, NULL, 0); DPID = 0; }
    SAY(run_end(&st, 90), "UNKNOWN: it ends");
    show_end(&st);
    SAY(st.began && strstr(st.earlier, "an earlier CO session of this window") && cor_verdict_color(&st) != C_GREEN,
        "I-1: not stuck: that Start began, the earlier session still named on its result (never green)");
    SAY(st.safety_stop && st.rec_kind == COR_REC_SAFETY && strstr(st.end_why, "no readable answer"), "UNKNOWN: a SAFETY stop, \"no readable answer\"");
    SAY(!st.returned, "UNKNOWN: the return is not confirmed (no service)");
    /* cpu-session-returning: the service gave the silent session up and cannot put it back yet (ZenSMU's lock is held) */
    setenv("SRS_TEST_CO_HB_MS", "60000", 1);
    g_svc_extra = "SRS_BURNERD_TEST_CPU_RETRY_MS=1000";
    snprintf(lock, sizeof lock, "%s/run/lock/zensmu.lock", R);
    wrs(lock, "");
    chmod(lock, 0644);
    if (fresh(NULL, "1000")) { g_svc_extra = NULL; return; }
    g_svc_extra = NULL;
    setenv("SRS_TEST_CYCLER_SECS", "3", 1);
    why[0] = 0;   /* the UNKNOWN case left its session unconfirmed: this Start says so (red) and begins nothing */
    SAY(cor_start(&c, why, sizeof why) == 0 && run_end(&st, 60) && st.not_started && strstr(st.back_why, "check the CO values"),
        "returning: the first Start after the unconfirmed UNKNOWN end: not started, red, with the words");
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0, "returning: the next Start: cor_start: 0");
    SAY(wait_rec("testing", 0, -10, 30), "returning: core 0's BIOS check runs (no heartbeat)");
    lp = hold_file(lock, &tell);
    SAY(lp > 0, "returning: ZenSMU's lock held by another program");
    {
        double t0 = mono();
        while (cor_tick(&st) && mono() - t0 < 6) nap(0.05);
    }
    let_go(lp, tell);
    SAY(run_end(&st, 60), "returning: it ends");
    show_end(&st);
    SAY(st.stopped && !st.safety_stop && st.rec_kind == COR_REC_STOPPED, "returning: the set meets cpu-session-returning: STOPPED");
    SAY(st.returned == 1 && all_at(-10), "returning: once the lock is let go the service's return is confirmed; every core -10");
    unlink(lock);
    unsetenv("SRS_TEST_CO_HB_MS");
    setenv("SRS_TEST_CYCLER_SECS", "1", 1);
}

/* M-1: core 0 at BIOS 0, not searched: the service's "core 0 not confirmed" never makes this search orange */
static void t_core0_zero_not_searched(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    printf("t_core0_zero_not_searched\n");
    if (fresh(NULL, NULL)) return;
    svc_stop();
    fake_co_core(0, 0);
    if (svc_start(NULL, NULL)) return;
    cfg2(&c, 1, 1, 1, -12);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (Core 1 only; core 0 at CO 0)");
    SAY(run_end(&st, 60), "it ends");
    show_end(&st);
    SAY(st.rec_kind == COR_REC_DONE && found_of(&st, 1) == -12 && !st.unconfirmed && !st.back_why[0], "done, core 1 found -12, nothing unconfirmed");
    SAY(cor_verdict_color(&st) == C_GREEN, "green: core 0 was never written by this search");
    fake_co_all(-10);
}

/* fix round 2: a late error on the core under test after its write and CO read, before its load: the action is void, no load at -14 */
static void t_void_before_test(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    static rl_t r[400];
    int nr, i;
    printf("t_void_before_test\n");
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CO_PAUSE_TEST", "0:-14:2500", 1);
    cfg2(&c, 1, 0, 0, -14);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (core 0, floor -14)");
    SAY(wait_rec("testing", 0, -14, 30), "core 0 holds -14; the runner pauses after its CO read, before the test begins");
    klog(HDR BLK(0, "Decode Unit"));
    SAY(run_end(&st, 90), "it ends");
    unsetenv("SRS_TEST_CO_PAUSE_TEST");
    show_end(&st);
    nr = reclog(r, 400);
    i = row_of(&st, 0);
    SAY(rl_find(r, nr, 0, "testing", 0, -13) < 0, "the error is charged as a late one (the last Quick pass -12): no -14 FAIL, so no refine at -13");
    SAY(i >= 0 && st.row[i].mce == 1 && found_of(&st, 0) >= -12 && found_of(&st, 0) != 999 && st.rec_kind == COR_REC_DONE && all_at(-10),
        "core 0: 1 error, found at -12 or less deep; done, every core -10");
}

/* fix round 2: a late error that restarts the final run ends the load running then (no verdict), not after its whole time */
static void t_void_final_tick(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    static rl_t r[400];
    int nr, k, j, cnt = 0;
    double t0;
    printf("t_void_final_tick\n");
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CYCLER_SECS", "4", 1);
    cfg2(&c, 2, 0, 1, -12);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (Core 0 and Core 1, floor -12, 4 s steps)");
    t0 = mono();
    while (cor_tick(&st) && mono() - t0 < 120) {   /* the final run's test of core 1: the third "testing 1 -12" */
        nr = reclog(r, 400);
        for (cnt = 0, j = 0; j < nr; j++) if (!strcmp(r[j].phase, "testing") && r[j].core == 1 && r[j].value == -12) cnt++;
        if (cnt >= 3) break;
        nap(0.05);
    }
    SAY(cnt >= 3, "core 1's final-run test runs");
    klog(HDR BLK(0, "Decode Unit"));   /* core 0, found at -12: a final-run failure restarts the round */
    SAY(run_end(&st, 120), "it ends");
    setenv("SRS_TEST_CYCLER_SECS", "1", 1);
    show_end(&st);
    nr = reclog(r, 400);
    for (cnt = 0, k = -1, j = 0; j < nr; j++)
        if (!strcmp(r[j].phase, "testing") && r[j].core == 1 && r[j].value == -12 && ++cnt == 3) k = j;
    SAY(k >= 0 && k + 1 < nr, "(the record after that test is there)");
    if (k >= 0 && k + 1 < nr) printf("        (that load ran %.1f s of its 4 s)\n", (r[k + 1].ms - r[k].ms) / 1000.0);
    SAY(k >= 0 && k + 1 < nr && r[k + 1].ms - r[k].ms < 2600, "the load was ended when the error came (well before its 4 s)");
    SAY(found_of(&st, 0) == -10 && found_of(&st, 1) == -12 && st.final_round >= 2 && st.rec_kind == COR_REC_DONE && all_at(-10),
        "core 0 raised to -10 (its BIOS value), core 1 -12, the round restarted; done, every core -10");
}

/* M-1, positive: core 0 at CO 0 and written back to 0 by this search: "unconfirmed", never green */
static void t_core0_zero_searched(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "";
    printf("t_core0_zero_searched\n");
    if (fresh(NULL, NULL)) return;
    svc_stop();
    fake_co_core(0, 0);
    if (svc_start(NULL, NULL)) return;
    cfg2(&c, 2, 0, 1, -2);
    SAY(cor_start(&c, why, sizeof why) == 0, "cor_start: 0 (core 0 at CO 0, Core 0 and Core 1, floor -2)");
    SAY(run_end(&st, 60), "it ends");
    show_end(&st);
    SAY(st.rec_kind == COR_REC_DONE && found_of(&st, 0) == -2 && st.unconfirmed == 1, "done; core 0 found -2; core 0 written back to 0 by this search: unconfirmed");
    SAY(cor_verdict_color(&st) != C_GREEN, "never green");
    fake_co_all(-10);
}

/* fix round 2: a retried begin (after ending a held session) never re-sends the user's Continue: the SMU-tool question is asked afresh */
static void t_retry_asks_fresh(void)
{
    cor_cfg c;
    cor_status st;
    char why[300] = "", p[300];
    printf("t_retry_asks_fresh\n");
    if (fresh(NULL, NULL)) return;
    setenv("SRS_TEST_CO_KEEP_SESSION", "1", 1);
    cfg2(&c, 1, 0, 0, -14);
    SAY(cor_start(&c, why, sizeof why) == 0 && wait_rec("testing", 0, -10, 30), "a session left held (test hook)");
    cor_stop_wait();
    unsetenv("SRS_TEST_CO_KEEP_SESSION");
    snprintf(p, sizeof p, "%s/proc/4343", R);
    mkp("%s", p);
    snprintf(p, sizeof p, "%s/proc/4343/cmdline", R);
    wr(p, "ryzenadj\0--stapm-limit=1\0", 25);   /* RyzenAdj starts while the earlier session is held */
    c.ignore_smu_tool = 1;   /* a Continue the user gave for something else (a front end's pre-Start answer) */
    why[0] = 0;
    SAY(cor_start(&c, why, sizeof why) == 0 && run_end(&st, 60), "cor_start with ignore_smu_tool 1: it ends");
    show_end(&st);
    SAY(st.not_started && !st.began && st.ask == CTUNE_ASK_SMU_TOOL && strstr(st.end_why, "RyzenAdj"),
        "the held session was ended, and the retried begin ASKED about RyzenAdj (the Continue was not re-sent)");
    SAY(all_at(-10) && sets_of((set_t[4]){ { 0, 0 } }, 4) == 0, "nothing written; every core -10");
    snprintf(p, sizeof p, "rm -rf '%s/proc/4343'", R);
    if (system(p)) { /* best effort */ }
}

/* CO_RUN_ONLY=name[,name..]: run only those cases (the mutant runs); unset = every case */
static int run_only(const char *name)
{
    const char *o = getenv("CO_RUN_ONLY"), *p;
    size_t l = strlen(name);
    if (!o || !*o) return 1;
    for (p = strstr(o, name); p; p = strstr(p + 1, name))
        if ((p == o || p[-1] == ',') && (p[l] == 0 || p[l] == ',')) return 1;
    return 0;
}
#define RUN(t) do { if (run_only(#t)) t(); } while (0)

static int run_main(int argc, char **argv)
{
    char b[300];
    if (argc < 4) { printf("usage: %s SRS-BURNERD-TEST FAKE-SYSFS.SO FAKE-SYSTEMCTL\n", argv[0]); return 2; }
    BIN = argv[1];
    SHIM = argv[2];
    SYSCTL = argv[3];
    snprintf(T, sizeof T, "/tmp/srscr.XXXXXX");
    if (!mkdtemp(T)) { perror("mkdtemp"); return 2; }
    snprintf(R, sizeof R, "%s/root", T);
    snprintf(SMU, sizeof SMU, "%s/sys/kernel/ryzen_smu_drv", R);
    snprintf(SOCK, sizeof SOCK, "%s/run/srs-burnerd.sock", T);
    snprintf(FLOG, sizeof FLOG, "%s/writes.log", T);
    snprintf(DLOG, sizeof DLOG, "%s/daemon.log", T);
    snprintf(SVST, sizeof SVST, "%s/svstate", T);
    snprintf(KMSG, sizeof KMSG, "%s/kmsg", T);
    snprintf(RECLOG, sizeof RECLOG, "%s/reclog", T);
    snprintf(SRSST, sizeof SRSST, "%s/home/.local/state/srs", T);
    mkp("%s/run", T);
    mkp("%s/etc/srs-burner", T);
    mkp("%s/home/.config", T);
    mkp("%s/home/.cache", T);
    mkp("%s", SRSST);
    mkp("%s", SVST);
    mkp("%s/xdg", T);
    chmod(SVST, 0700);
    { char x[300]; snprintf(x, sizeof x, "%s/xdg", T); chmod(x, 0700); }
    machine();
    driver();
    snprintf(b, sizeof b, "allowed_uids = %d\n", (int)getuid());
    { char p[300]; snprintf(p, sizeof p, "%s/etc/srs-burner/srs-burnerd.conf", T); wrs(p, b); chmod(p, 0644);
      snprintf(b, sizeof b, "cpu_agreement = %d\n", CPU_AGREEMENT_VERSION);
      snprintf(p, sizeof p, "%s/etc/srs-burner/cpu.conf", T); wrs(p, b); chmod(p, 0644);
      setenv("SRS_BURNERD_CONFIG", (snprintf(p, sizeof p, "%s/etc/srs-burner/srs-burnerd.conf", T), p), 1); }
    snprintf(b, sizeof b, "%s/home", T); setenv("HOME", b, 1);
    snprintf(b, sizeof b, "%s/home/.config", T); setenv("XDG_CONFIG_HOME", b, 1);
    snprintf(b, sizeof b, "%s/home/.cache", T); setenv("XDG_CACHE_HOME", b, 1);
    snprintf(b, sizeof b, "%s/home/.local/state", T); setenv("XDG_STATE_HOME", b, 1);
    snprintf(b, sizeof b, "%s/xdg", T); setenv("XDG_RUNTIME_DIR", b, 1);
    snprintf(b, sizeof b, "%s/bench.lock", T); setenv("SRS_TEST_BENCH_LOCK", b, 1);
    setenv("SRS_TESTING", "1", 1);
    setenv("SRS_TEST_SYSFS_ROOT", R, 1);
    setenv("SRS_BURNERD_SOCKET", SOCK, 1);
    setenv("SRS_BURNERD_STATE", SVST, 1);
    setenv("SRS_BURNERD_SYSTEMCTL", SYSCTL, 1);
    snprintf(b, sizeof b, "%s/systemctl.log", T); setenv("FAKE_SYSTEMCTL_LOG", b, 1);
    snprintf(b, sizeof b, "%s/nonexistent", T); setenv("FAKE_SYSTEMCTL_DIR", b, 1);
    setenv("SRS_TEST_CYCLER_KMSG", KMSG, 1);
    setenv("SRS_TEST_CYCLER_SECS", "1", 1);
    setenv("SRS_TEST_CO_LOADS", "int", 1);
    setenv("SRS_TEST_CO_REC_LOG", RECLOG, 1);
    unsetenv("DBUS_SESSION_BUS_ADDRESS");
    wrs(KMSG, "");
    printf("co_run unit tests (srs-burnerd's test build on the made-up SMU, scratch %s)\n", T);
    RUN(t_gates);
    RUN(t_run_finds);
    RUN(t_run_order);
    RUN(t_co_changed_midstep);
    RUN(t_safety_mismatch);
    RUN(t_smu_tool_mid_search);
    RUN(t_ask_at_begin);
    RUN(t_hb_needs_progress);
    RUN(t_late_error_reopen);
    RUN(t_stop);
    RUN(t_record_fail_ends);
    /* fix round 1 */
    RUN(t_began_words);
    RUN(t_stop_nonblocking);
    RUN(t_begin_held);
    RUN(t_void_before_write);
    RUN(t_mce_test_core);
    RUN(t_session_over_mid_test);
    RUN(t_write_guard);
    RUN(t_set_outcomes);
    RUN(t_core0_zero_not_searched);
    /* fix round 2 */
    RUN(t_void_before_test);
    RUN(t_void_final_tick);
    RUN(t_core0_zero_searched);
    RUN(t_retry_asks_fresh);
    svc_stop();
    {
        char cmd[200];
        chmod(SRSST, 0700);
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", T);
        if (system(cmd)) { /* best effort */ }
    }
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
#endif

int main(int argc, char **argv)
{
#ifdef CO_RUN_UNIT
    return run_main(argc, argv);
#else
    (void)argc;
    (void)argv;
    printf("co_search unit tests\n");
    t_csr_pass_to_floor();
    t_csr_refine_pass();
    t_csr_refine_fail();
    t_csr_fail_backoff();
    t_csr_clamp_floor();
    t_csr_backoff_to_bios();
    t_csr_backoff_chain_bios();
    t_csr_bios_fail();
    t_csr_bios_below_floor();
    t_csr_bios_positive();
    t_csr_only_test_core_moves();
    t_csr_final_repeat();
    t_csr_final_at_bios_fail();
    t_csr_late_reopen();
    t_csr_late_wait_core();
    t_csr_late_skipped();
    t_csr_crash_value();
    t_csr_confirm_fail();
    t_csr_bios_at_floor_and_zero();
    t_csr_crash_states();
    t_csr_crash_idle_no_double();
    t_csr_late_found_at_bios_cores();
    t_csr_late_reopen_waiting();
    t_csr_late_test_core();
    t_csr_late_final();
    t_csr_late_final_fail_kept();
    t_csr_late_between_actions();
    t_csr_late_own_core_double();
    t_csr_late_hole();
    t_csr_never_write_excluded();
    t_csr_begin_contract();
    t_csr_crash_after_void_final();
    t_csr_crash_after_void_restart();
    t_csr_crash_after_void_cores();
    t_csr_begin_settles();
    t_csr_late_twice_one_action();
    t_csr_empty_rotation();
    t_csr_late_wait_fail_untied();
    t_csr_table();
    t_csr_init_bad();
    t_csr_json_roundtrip();
    t_csr_json_bad();
    t_csr_random_terminates();
    t_csr_random_events();
    t_csr_random_threshold();
    t_csr_json_fuzz();
    t_csr_live_sequence();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
#endif
}
