/* co_search.c - the CO search's decisions (see co_search.h): a pure state machine over csr_state, and its JSON form
 * for the search record. No I/O, no globals, no allocation except csr_json's text.
 *
 * Every CO decided here (a coarse step, the refine step, a back-off, a final-run raise) passes through clampv: into
 * [F, K] with K = min(C, b) applied last, so it is never below the floor, never above 0 and never above the core's
 * BIOS value. A core's own BIOS value is handed out as it is (it is never a write).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#include "co_search.h"
#include "tjson.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const st_words[] = { "wait", "bios_check", "stepping", "refine", "confirm", "backing_off",
                                        "found", "bios_fail", "cap_fail", "skipped" };
static const char *const ph_words[] = { "cores", "final", "late", "done" };
static const char *const note_words[] = { "none", "floor", "at_floor", "at_bios", "raised_final" };
#define NWORDS(a) ((int)(sizeof a / sizeof a[0]))

static const char W_BIOS_FAIL[] = "unstable at your BIOS value - raise it";
static const char W_SKIPPED[] = "BIOS CO above 0: not searched";
static const char W_CAP_FINAL[] = "unstable at your BIOS value with the other cores at their new values";
static const char W_LATE_BIOS[] = "machine-check error at your BIOS value";
static const char W_LATE_WAIT[] = "machine-check error before its turn, at your BIOS value";
static const char W_LATE_AFTER[] = "machine-check error after its turn";
static const char W_LATE_TEST[] = "machine-check error during its test";
static const char W_CRASH[] = "crashed the PC";

static int imax(int a, int b) { return a > b ? a : b; }
static int ok_n(const csr_state *s) { return s && s->n >= 1 && s->n <= CT_MAX_CORES; }
static int ok_idx(const csr_state *s, int i) { return ok_n(s) && i >= 0 && i < s->n; }
static int searching(int st) { return st >= CSR_BIOS_CHECK && st <= CSR_BACKING_OFF; }
static int is_final(int st) { return st == CSR_FOUND || st == CSR_BIOS_FAIL || st == CSR_CAP_FAIL || st == CSR_SKIPPED; }
static int in_co(int v) { return v >= CS_CO_MIN && v <= CS_CO_MAX; }
static int kof(const csr_state *s, int i) { return s->c[i].bios < s->cap ? s->c[i].bios : s->cap; }

/* a decided CO into [F, K]: the floor first, the ceiling (min(C, b), never above CSR_CAP) last */
static int clampv(const csr_state *s, int i, int v)
{
    int lo = s->floor < CS_CO_MIN ? CS_CO_MIN : s->floor, hi = kof(s, i);
    if (hi > CSR_CAP) hi = CSR_CAP;
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

/* the reason words: control characters become spaces (the JSON form then needs only \" and \\, and reads back the same) */
static void set_why(csr_core *c, const char *w)
{
    size_t i;
    memset(c->why, 0, sizeof c->why);
    if (!w) return;
    snprintf(c->why, sizeof c->why, "%s", w);
    for (i = 0; c->why[i]; i++) if ((unsigned char)c->why[i] < 0x20 || c->why[i] == 0x7f) c->why[i] = ' ';
}

static void bios_fail(csr_core *c, const char *why)
{
    c->state = CSR_BIOS_FAIL;
    c->found = CS_CO_NONE;
    c->failed_at = c->bios;
    c->note = CSR_NOTE_NONE;
    set_why(c, why);
}

/* "back off from x" (design 6.1 step 5, section 14 / F2): w = min(x + 2, K); w == b ends the core FOUND = b, AT_BIOS,
   without a retest (b passed the Standard set in this search); else BACKING_OFF at w (Standard). why NULL: keep it */
static void back_off(csr_state *s, int i, int x, const char *why)
{
    csr_core *c = &s->c[i];
    int w = clampv(s, i, x + CSR_BACKOFF);
    c->failed_at = x;
    if (why) set_why(c, why);
    if (w >= c->bios) {
        c->state = CSR_FOUND;
        c->found = c->bios;
        c->note = CSR_NOTE_AT_BIOS;
    } else {
        c->state = CSR_BACKING_OFF;
        c->value = w;
        c->found = CS_CO_NONE;
        c->note = CSR_NOTE_NONE;
    }
}

/* a fail charged to a searching core outside its verdict (a crash, or an error tied to it during its own test):
   BIOS_CHECK -> BIOS_FAIL; else back off from value, no refine, but never to a CO deeper than the deepest back-off a
   failure of the present step could give (so a nonsense charge cannot take the core deeper than the step it was on) */
static void charge_step(csr_state *s, int i, int value, const char *why, const char *bios_why)
{
    csr_core *c = &s->c[i];
    int deepest;
    if (c->state == CSR_WAIT || c->state == CSR_BIOS_CHECK) { bios_fail(c, bios_why); return; }
    if (!in_co(value)) value = c->value;
    switch (c->state) {
    case CSR_STEPPING: deepest = c->value + CSR_STEP_COARSE; break;
    case CSR_REFINE: deepest = c->value + CSR_STEP_FINE; break;
    case CSR_CONFIRM: deepest = s->floor + CSR_BACKOFF; break;
    default: deepest = c->value; break;                     /* BACKING_OFF w: w again (the charge may be the value before it) */
    }
    back_off(s, i, imax(value, deepest - CSR_BACKOFF), why);
}

/* a FOUND core of PH_CORES charged at x (>= found): CAP_FAIL at its ceiling, else reopened (back off from x) */
static void charge_found(csr_state *s, int i, int x, const char *cap_why, const char *why)
{
    csr_core *c = &s->c[i];
    if (c->found >= kof(s, i)) {
        c->state = CSR_CAP_FAIL;
        c->failed_at = c->found;
        c->found = CS_CO_NONE;
        c->note = CSR_NOTE_NONE;
        set_why(c, cap_why);
        return;
    }
    back_off(s, i, imax(x, c->found), why);
}

/* a final-run fail of FOUND core i (spec 6.1 step 6, F2): at its ceiling CAP_FAIL, else +2 capped at K. bump: this
   fail restarts the rotation (final_round++); 0 for the fail of a turn whose round a late error already restarted.
   The caller sets phase and cur */
static void final_fail(csr_state *s, int i, const char *why, int bump)
{
    csr_core *c = &s->c[i];
    int K = kof(s, i);
    if (c->found >= K) {
        c->state = CSR_CAP_FAIL;
        c->failed_at = c->found;
        c->found = CS_CO_NONE;
        c->note = CSR_NOTE_NONE;
        set_why(c, W_CAP_FINAL);
    } else {
        c->failed_at = c->found;
        c->found = clampv(s, i, c->found + CSR_BACKOFF);
        if (c->found >= c->bios) { c->found = c->bios; c->note = CSR_NOTE_AT_BIOS; }
        else c->note = CSR_NOTE_RAISED_FINAL;
        if (why) set_why(c, why);
    }
    if (bump) s->final_round++;
}

/* the verdict in flight is VOID (co_search.h): cur = -2 - k names core k (its PASS is dropped, its FAIL is charged to
   it), cur = -1 in PH_FINAL names no core (a late wait comes next and its verdict is dropped) */
static int void_core(const csr_state *s) { return s->cur <= -2 && -2 - s->cur < s->n ? -2 - s->cur : -1; }
static int is_void(const csr_state *s)
{
    return (s->phase == CSR_PH_CORES && s->cur <= -2) || (s->phase == CSR_PH_FINAL && s->cur < 0);
}
/* the core whose test is in flight (or comes next): cur, or the void core; -1 for none */
static int test_core(const csr_state *s) { return s->cur >= 0 ? s->cur : void_core(s); }
/* may core i be handed a CO other than its BIOS value: never a positive-BIOS core, never an excluded one */
static int writable(const csr_state *s, int i)
{
    int st = s->c[i].state;
    return s->c[i].bios <= s->cap && (st == CSR_FOUND || (st >= CSR_STEPPING && st <= CSR_BACKING_OFF));
}

static int first_found(const csr_state *s, int from)
{
    int i;
    for (i = from < 0 ? 0 : from; i < s->n; i++) if (s->c[i].state == CSR_FOUND) return i;
    return -1;
}

static int first_open(const csr_state *s)   /* the next core: the first in order that is not final */
{
    int i;
    for (i = 0; i < s->n; i++) if (!is_final(s->c[i].state)) return i;
    return -1;
}

/* where the search stands: the phase and the core of the next test (-1 for the late wait and DONE). The one place
   that decides it, for csr_next (const) and for the state's own update (settle) alike */
static void resolve(const csr_state *s, int *ph, int *idx)
{
    int p = s->phase, i = s->cur;
    *idx = -1;
    if (p == CSR_PH_CORES) {
        if (i < 0 || i >= s->n || is_final(s->c[i].state)) i = first_open(s);
        if (i >= 0) { *ph = p; *idx = i; return; }
        p = CSR_PH_FINAL;
        i = -1;
    }
    if (p == CSR_PH_FINAL) {
        if (i < 0 || i >= s->n || s->c[i].state != CSR_FOUND) i = first_found(s, 0);
        if (i >= 0) { *ph = p; *idx = i; return; }
        p = CSR_PH_LATE;   /* an empty rotation skips the final run */
    }
    *ph = p == CSR_PH_LATE ? p : CSR_PH_DONE;
}

/* make cur / phase say what resolve says (no verdict is in flight any more) */
static void settle(csr_state *s)
{
    int ph, idx;
    resolve(s, &ph, &idx);
    if (ph == CSR_PH_CORES && s->c[idx].state == CSR_WAIT) {   /* its turn: the BIOS check */
        s->c[idx].state = CSR_BIOS_CHECK;
        s->c[idx].value = s->c[idx].bios;
        s->c[idx].best_quick = CS_CO_NONE;
    }
    if (s->phase == CSR_PH_CORES && ph != CSR_PH_CORES) s->final_round = ph == CSR_PH_FINAL ? 1 : 0;
    s->phase = ph;
    s->cur = idx;
}

int csr_init(csr_state *s, const int *core, const int *bios, int n, int floor, int cap, char *why, size_t wn)
{
    const char *what = "no state";
    unsigned char seen[CT_MAX_CORES];
    int i;
    if (why && wn) why[0] = 0;
    if (!s) goto bad_nos;
    memset(s, 0, sizeof *s);
    if (n < 1 || n > CT_MAX_CORES) { what = "the number of cores is outside 1 .. 256"; goto bad; }
    if (!core || !bios) { what = "no core list"; goto bad; }
    if (floor < CS_CO_MIN || floor > 0) { what = "the lowest CO allowed is outside -50 .. 0"; goto bad; }
    if (cap != CSR_CAP) { what = "the highest CO a back-off may reach must be 0"; goto bad; }
    memset(seen, 0, sizeof seen);
    for (i = 0; i < n; i++) {
        if (core[i] < 0 || core[i] >= CT_MAX_CORES || seen[core[i]]) { what = "a core is out of range or named twice"; goto bad; }
        seen[core[i]] = 1;
        if (!in_co(bios[i])) { what = "a BIOS CO value outside -50 .. 50 (not believed)"; goto bad; }
    }
    s->floor = floor;
    s->cap = cap;
    s->n = n;
    s->phase = CSR_PH_CORES;
    s->cur = -1;
    for (i = 0; i < n; i++) {
        csr_core *c = &s->c[i];
        c->core = core[i];
        c->bios = bios[i];
        c->state = CSR_WAIT;
        c->value = bios[i];
        c->best_quick = c->found = c->failed_at = CS_CO_NONE;
        c->note = CSR_NOTE_NONE;
    }
    settle(s);
    return 0;
bad:
    memset(s, 0, sizeof *s);
bad_nos:
    if (why && wn) snprintf(why, wn, "the CO search cannot start: %s", what);
    return -1;
}

static void want_final(const csr_state *s, csr_action *a)   /* every FOUND core at its found value, the others at b */
{
    int j;
    for (j = 0; j < s->n; j++) {
        const csr_core *c = &s->c[j];
        a->want[j] = c->state == CSR_FOUND && writable(s, j) && c->found != CS_CO_NONE && c->found != c->bios ?
                     clampv(s, j, c->found) : c->bios;
    }
}

void csr_next(const csr_state *s, csr_action *a)
{
    int ph, idx, j;
    memset(a, 0, sizeof *a);
    a->kind = CSR_ACT_DONE;
    a->test_idx = a->set = -1;
    for (j = 0; j < CT_MAX_CORES; j++) a->want[j] = CS_CO_NONE;
    if (!ok_n(s)) return;
    for (j = 0; j < s->n; j++) a->want[j] = s->c[j].bios;
    if (is_void(s)) {   /* the void action: the void core's test again (its present step / its final turn), or a wait */
        int k = void_core(s);
        if (s->phase == CSR_PH_FINAL) {
            if (k >= 0 && s->c[k].state == CSR_FOUND) {
                a->kind = CSR_ACT_TEST;
                a->test_idx = k;
                a->set = CSR_STANDARD;
            } else a->kind = CSR_ACT_LATE_WAIT;
            want_final(s, a);
            return;
        }
        /* PH_CORES: the void core's present step when it is still searched, else the next test as usual */
    }
    resolve(s, &ph, &idx);
    if (ph == CSR_PH_CORES && is_void(s) && void_core(s) >= 0 && searching(s->c[void_core(s)].state)) idx = void_core(s);
    if (ph == CSR_PH_CORES) {
        const csr_core *c = &s->c[idx];
        int st = c->state == CSR_WAIT ? CSR_BIOS_CHECK : c->state;
        a->kind = CSR_ACT_TEST;
        a->test_idx = idx;
        a->set = st == CSR_STEPPING || st == CSR_REFINE ? CSR_QUICK : CSR_STANDARD;
        if (st != CSR_BIOS_CHECK && writable(s, idx)) a->want[idx] = clampv(s, idx, c->value);   /* (only the test core moves) */
    } else if (ph == CSR_PH_FINAL) {
        a->kind = CSR_ACT_TEST;
        a->test_idx = idx;
        a->set = CSR_STANDARD;
        want_final(s, a);
    } else if (ph == CSR_PH_LATE) {
        a->kind = CSR_ACT_LATE_WAIT;
        want_final(s, a);
    }
}

/* the verdict of core i's present step (PH_CORES) */
static void step(csr_state *s, int i, int pass, const char *why)
{
    csr_core *c = &s->c[i];
    int F = s->floor;
    const char *w = why && *why ? why : "failed";
    switch (c->state) {
    case CSR_BIOS_CHECK:
        if (!pass) bios_fail(c, W_BIOS_FAIL);
        else if (c->bios <= F) { c->state = CSR_FOUND; c->found = c->bios; c->note = CSR_NOTE_AT_FLOOR; }
        else if (c->bios > s->cap) { c->state = CSR_SKIPPED; set_why(c, W_SKIPPED); }   /* owner Q6: never written */
        else { c->state = CSR_STEPPING; c->value = clampv(s, i, imax(c->bios - CSR_STEP_COARSE, F)); }
        break;
    case CSR_STEPPING:
        if (pass) {
            c->best_quick = c->value;
            if (c->value <= F) { c->state = CSR_CONFIRM; c->value = clampv(s, i, F); }
            else c->value = clampv(s, i, imax(c->value - CSR_STEP_COARSE, F));
        } else {
            int p = c->best_quick != CS_CO_NONE ? c->best_quick : c->bios;
            set_why(c, w);
            if (p - c->value >= CSR_STEP_COARSE) {   /* something lies between: the refine step */
                c->failed_at = c->value;
                c->state = CSR_REFINE;
                c->value = clampv(s, i, c->value + CSR_STEP_FINE);
            } else back_off(s, i, c->value, NULL);   /* the step was clamped to the floor */
        }
        break;
    case CSR_REFINE:   /* u = v + 1: a pass leaves v the failed value, a fail u */
        if (pass) { c->best_quick = c->value; back_off(s, i, c->value - CSR_STEP_FINE, NULL); }
        else back_off(s, i, c->value, w);
        break;
    case CSR_CONFIRM:
        if (pass) { c->state = CSR_FOUND; c->found = clampv(s, i, F); c->note = CSR_NOTE_FLOOR; }
        else back_off(s, i, c->value, w);
        break;
    case CSR_BACKING_OFF:
        if (pass) { c->state = CSR_FOUND; c->found = clampv(s, i, c->value); c->note = CSR_NOTE_NONE; }
        else back_off(s, i, c->value, w);
        break;
    default:
        break;
    }
}

void csr_result(csr_state *s, int pass, const char *why)
{
    if (!ok_n(s)) return;
    switch (s->phase) {
    case CSR_PH_CORES:
        if (is_void(s)) {   /* a PASS is dropped; a FAIL is charged to the void core as it stands now */
            int k = void_core(s);
            if (!pass && k >= 0 && searching(s->c[k].state)) step(s, k, 0, why);
            s->cur = k >= 0 && searching(s->c[k].state) ? k : -1;
            settle(s);
            return;
        }
        if (s->cur < 0 || s->cur >= s->n || !searching(s->c[s->cur].state)) { settle(s); return; }
        step(s, s->cur, pass, why);
        settle(s);
        return;
    case CSR_PH_FINAL:
        if (is_void(s)) {   /* the round was restarted by a late error: a PASS is dropped, a FAIL charged to its core */
            int k = void_core(s);
            if (!pass && k >= 0 && s->c[k].state == CSR_FOUND) final_fail(s, k, why && *why ? why : "failed", 0);
            s->cur = -1;
            settle(s);
            return;
        }
        if (s->cur >= s->n || s->c[s->cur].state != CSR_FOUND) { s->cur = -1; settle(s); return; }
        if (pass) {
            int nx = first_found(s, s->cur + 1);
            if (nx >= 0) s->cur = nx;
            else { s->phase = CSR_PH_LATE; s->cur = -1; }
        } else {
            final_fail(s, s->cur, why && *why ? why : "failed", 1);
            s->cur = -1;
            settle(s);
        }
        return;
    case CSR_PH_LATE:   /* an error tied to a core came through csr_late_error; one tied to none charges nothing */
        s->phase = CSR_PH_DONE;
        s->cur = -1;
        return;
    default:
        return;
    }
}

void csr_crash(csr_state *s, int idx, int value, const char *why)
{
    csr_core *c;
    const char *w = why && *why ? why : W_CRASH;
    if (!ok_idx(s, idx)) return;
    c = &s->c[idx];
    if (s->phase == CSR_PH_DONE) return;
    if (c->state == CSR_FOUND && in_co(value) && value < c->found) {
        /* the "idle" step after a verdict that already charged that deeper value (refine -11 failed, the core ended
           at its BIOS value -10 with -11 still on it; a final turn failed and was raised): not charged twice */
        settle(s);
        return;
    }
    if (s->phase == CSR_PH_CORES) {
        if (searching(c->state) || c->state == CSR_WAIT) charge_step(s, idx, value, w, w);
        else if (c->state == CSR_FOUND) charge_found(s, idx, in_co(value) ? value : c->found, w, w);
        settle(s);   /* the PC went down: no verdict is in flight */
    } else if (c->state == CSR_FOUND) {   /* PH_FINAL / PH_LATE */
        final_fail(s, idx, w, 1);
        s->phase = CSR_PH_FINAL;
        s->cur = -1;
        settle(s);
    }
}

void csr_late_error(csr_state *s, int idx)
{
    csr_core *c;
    if (!ok_idx(s, idx)) return;
    c = &s->c[idx];
    if (s->phase == CSR_PH_CORES) {
        if (idx == test_core(s)) {
            /* the core under test (in flight) or about to be tested (between actions): its step fails, charged at the
               shallower of its step's value and the last value that passed on it (STEPPING), so never at a value that
               was not on the core; the verdict in flight is void for it (a PASS dropped, a FAIL charged to it). Once
               void for it, a second error in the same action is not charged again */
            if (s->cur >= 0 && searching(c->state)) {
                int v = c->value;
                if (c->state == CSR_STEPPING && c->best_quick != CS_CO_NONE) v = imax(v, c->best_quick);
                charge_step(s, idx, v, W_LATE_TEST, W_BIOS_FAIL);
                s->cur = -2 - idx;
                if (!searching(c->state) && first_open(s) < 0) {
                    /* it ended and was the last core: the final run is next. Its first action is a late wait with every
                       found value (the void with no core), so the verdict in flight - this core's - is dropped, and
                       no test verdict is lost when the error came between actions */
                    s->phase = CSR_PH_FINAL;
                    s->final_round = first_found(s, 0) >= 0 ? 1 : 0;
                    s->cur = -1;
                }
            }
        } else if (c->state == CSR_FOUND) charge_found(s, idx, c->found, W_LATE_BIOS, W_LATE_AFTER);
        else if (c->state == CSR_WAIT) bios_fail(c, W_LATE_WAIT);
        /* a reopened core still waiting its turn: charged once already */
    } else if ((s->phase == CSR_PH_FINAL || s->phase == CSR_PH_LATE) && c->state == CSR_FOUND) {
        /* the turn in flight (or next) keeps its core: its PASS is dropped (it ran with values that no longer hold),
           its FAIL is charged to it; a late wait in flight names no core */
        int k = s->phase == CSR_PH_FINAL ? test_core(s) : -1;
        final_fail(s, idx, W_LATE_AFTER, 1);
        s->phase = CSR_PH_FINAL;
        s->cur = k >= 0 && s->c[k].state == CSR_FOUND ? -2 - k : -1;
    }
}

int csr_ceiling(const csr_state *s, int idx)
{
    return ok_idx(s, idx) ? kof(s, idx) : CS_CO_NONE;
}

int csr_table(const csr_state *s, char *b, size_t n)
{
    int i, cnt = 0;
    size_t o = 0;
    if (b && n) b[0] = 0;
    if (!ok_n(s)) return 0;
    for (i = 0; i < s->n; i++) {
        if (s->c[i].state != CSR_FOUND) continue;
        if (b && n && o + 1 < n) {
            int k = snprintf(b + o, n - o, "%sCore %d: %d", cnt ? ", " : "", s->c[i].core, s->c[i].found);
            if (k > 0) o += (size_t)k;
            if (o >= n) o = n - 1;
        }
        cnt++;
    }
    return cnt;
}

/* ------------------------------------------------------------------ JSON */
static const char *word(const char *const *w, int nw, int v) { return v >= 0 && v < nw ? w[v] : "?"; }

static void j_co(FILE *f, const char *key, int v)
{
    if (v == CS_CO_NONE) fprintf(f, ",\"%s\":null", key);
    else fprintf(f, ",\"%s\":%d", key, v);
}

char *csr_json(const csr_state *s)
{
    char *buf = NULL;
    size_t len = 0;
    FILE *f;
    int i, n;
    if (!s) return NULL;
    if (!(f = open_memstream(&buf, &len))) return NULL;
    n = ok_n(s) ? s->n : 0;
    fprintf(f, "{\"floor\":%d,\"cap\":%d,\"n\":%d,\"phase\":\"%s\",\"cur\":%d,\"final_round\":%d,\"cores\":[",
            s->floor, s->cap, s->n, word(ph_words, NWORDS(ph_words), s->phase), s->cur, s->final_round);
    for (i = 0; i < n; i++) {
        const csr_core *c = &s->c[i];
        const char *p;
        fprintf(f, "%s{\"core\":%d,\"bios\":%d,\"state\":\"%s\"", i ? "," : "", c->core, c->bios,
                word(st_words, NWORDS(st_words), c->state));
        j_co(f, "value", c->value);
        j_co(f, "best_quick", c->best_quick);
        j_co(f, "found", c->found);
        j_co(f, "failed_at", c->failed_at);
        fprintf(f, ",\"note\":\"%s\",\"why\":\"", word(note_words, NWORDS(note_words), c->note));
        for (p = c->why; p < c->why + sizeof c->why && *p; p++) {
            unsigned char ch = (unsigned char)*p;
            if (ch == '"' || ch == '\\') { fputc('\\', f); fputc(ch, f); }
            else if (ch < 0x20 || ch == 0x7f) fputc(' ', f);   /* (set_why keeps none; as it reads back) */
            else fputc(ch, f);
        }
        fprintf(f, "\"}");
    }
    fprintf(f, "]}");
    if (fclose(f) || !buf) { free(buf); return NULL; }
    return buf;
}

/* an integer (no fraction, no exponent), or null when nul is set (CS_CO_NONE); 0 = anything else */
static int j_int(const char *v, int *out, int nul)
{
    const char *p;
    long x = 0;
    int neg = 0, digits = 0;
    if (!v) return 0;
    v = tj_ws(v);
    if (nul && !strncmp(v, "null", 4)) { p = v + 4; *out = CS_CO_NONE; goto end; }
    p = v;
    if (*p == '-') { neg = 1; p++; }
    for (; *p >= '0' && *p <= '9'; p++) { if (++digits > 7) return 0; x = x * 10 + (*p - '0'); }
    if (!digits) return 0;
    *out = (int)(neg ? -x : x);
end:
    p = tj_ws(p);
    return *p == ',' || *p == '}' || *p == ']';
}

static int j_word(const char *v, const char *const *w, int nw, int *out)
{
    char t[32];
    int i;
    if (!tj_text(v, t, sizeof t)) return 0;
    for (i = 0; i < nw; i++) if (!strcmp(t, w[i])) { *out = i; return 1; }
    return 0;
}

static int j_co_get(const char *obj, const char *key, int *out)   /* a CO value or null */
{
    return j_int(tj_key(obj, key), out, 1) && (*out == CS_CO_NONE || in_co(*out));
}

int csr_from_json(const char *obj, csr_state *s, char *why, size_t wn)
{
    const char *what = "not a CO search record", *cores, *e;
    unsigned char seen[CT_MAX_CORES];
    int i, open = 0;
    if (why && wn) why[0] = 0;
    if (!s) goto bad_nos;
    memset(s, 0, sizeof *s);
    if (!obj || *tj_ws(obj) != '{' || !(e = tj_skip(obj, 0)) || *tj_ws(e)) goto bad;
    what = "floor";
    if (!j_int(tj_key(obj, "floor"), &s->floor, 0) || s->floor < CS_CO_MIN || s->floor > 0) goto bad;
    what = "cap";
    if (!j_int(tj_key(obj, "cap"), &s->cap, 0) || s->cap != CSR_CAP) goto bad;
    what = "number of cores";
    if (!j_int(tj_key(obj, "n"), &s->n, 0) || s->n < 1 || s->n > CT_MAX_CORES) goto bad;
    what = "phase";
    if (!j_word(tj_key(obj, "phase"), ph_words, NWORDS(ph_words), &s->phase)) goto bad;
    what = "cur";
    if (!j_int(tj_key(obj, "cur"), &s->cur, 0) || s->cur < -1 - s->n || s->cur >= s->n) goto bad;
    what = "final_round";
    if (!j_int(tj_key(obj, "final_round"), &s->final_round, 0) || s->final_round < 0 || s->final_round > 1000000) goto bad;
    what = "cores";
    cores = tj_key(obj, "cores");
    if (!cores || *tj_ws(cores) != '[' || tj_at(cores, s->n) || !tj_at(cores, s->n - 1)) goto bad;
    memset(seen, 0, sizeof seen);
    for (i = 0; i < s->n; i++) {
        const char *o = tj_at(cores, i);
        csr_core *c = &s->c[i];
        int F = s->floor, K, b;
        what = "a core";
        if (!o || *tj_ws(o) != '{') goto bad;
        if (!j_int(tj_key(o, "core"), &c->core, 0) || c->core < 0 || c->core >= CT_MAX_CORES || seen[c->core]) goto bad;
        seen[c->core] = 1;
        what = "a BIOS value";
        if (!j_int(tj_key(o, "bios"), &c->bios, 0) || !in_co(c->bios)) goto bad;
        what = "a core's state";
        if (!j_word(tj_key(o, "state"), st_words, NWORDS(st_words), &c->state) ||
            !j_word(tj_key(o, "note"), note_words, NWORDS(note_words), &c->note)) goto bad;
        what = "a CO value";
        if (!j_co_get(o, "value", &c->value) || !j_co_get(o, "best_quick", &c->best_quick) ||
            !j_co_get(o, "found", &c->found) || !j_co_get(o, "failed_at", &c->failed_at)) goto bad;
        what = "a reason";
        if (!tj_text(tj_key(o, "why"), c->why, sizeof c->why)) goto bad;
        {   /* (as set_why: the record is read back exactly as it was written) */
            char t[sizeof c->why];
            memcpy(t, c->why, sizeof t);
            set_why(c, t);
        }
        /* the state against itself: the record is the way back into CO writes */
        what = "a core's state does not fit its values";
        b = c->bios;
        K = kof(s, i);
        if (c->state != CSR_FOUND && c->found != CS_CO_NONE) goto bad;
        switch (c->state) {
        case CSR_WAIT:
            if (s->phase != CSR_PH_CORES) goto bad;
            break;
        case CSR_BIOS_CHECK:
            if (s->phase != CSR_PH_CORES || c->value != b) goto bad;
            open++;
            break;
        case CSR_STEPPING: case CSR_REFINE: case CSR_CONFIRM: case CSR_BACKING_OFF:
            if (s->phase != CSR_PH_CORES || b <= F || b > s->cap || c->value == CS_CO_NONE || c->value < F ||
                c->value > K || c->value >= b) goto bad;
            if (c->best_quick != CS_CO_NONE && (c->best_quick < F || c->best_quick >= b)) goto bad;
            if (c->state == CSR_CONFIRM && c->value != F) goto bad;
            if (c->state == CSR_REFINE && c->value <= F) goto bad;
            if (c->state != CSR_BACKING_OFF) open++;
            break;
        case CSR_FOUND:   /* never on a positive-BIOS core (owner Q6): it is never searched */
            if (c->found == CS_CO_NONE || b > s->cap) goto bad;
            if (c->found != b && (c->found < F || c->found > K)) goto bad;
            break;
        case CSR_CAP_FAIL:   /* only a FOUND core becomes CAP_FAIL */
            if (b > s->cap) goto bad;
            break;
        case CSR_SKIPPED:
            if (b <= s->cap) goto bad;
            break;
        default:
            break;
        }
    }
    what = "the core under test";
    if (s->phase == CSR_PH_CORES) {
        if (s->final_round != 0 || s->cur == -1) goto bad;
        if (s->cur >= 0 && !searching(s->c[s->cur].state)) goto bad;
        /* the void core: its step was charged (back-off, AT_BIOS or BIOS_FAIL), no other core is mid-step */
        if (s->cur <= -2) {
            int st = s->c[-2 - s->cur].state;
            if (open || (st != CSR_BACKING_OFF && st != CSR_FOUND && st != CSR_BIOS_FAIL)) goto bad;
        }
        /* one core searched at a time: a core in its BIOS check, stepping, refine or confirm is the one under test */
        if (open > 1 || (open == 1 && (s->cur < 0 || s->c[s->cur].state == CSR_BACKING_OFF))) goto bad;
    } else if (s->phase == CSR_PH_FINAL) {
        if (s->cur >= 0 && s->c[s->cur].state != CSR_FOUND) goto bad;
        if (s->cur <= -2 && s->c[-2 - s->cur].state != CSR_FOUND) goto bad;
    } else if (s->cur != -1) goto bad;
    return 0;
bad:
    memset(s, 0, sizeof *s);
bad_nos:
    if (why && wn) snprintf(why, wn, "the CO search record is damaged (%s)", what);
    return -1;
}
