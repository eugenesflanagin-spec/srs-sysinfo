/* burner_search.c - SRS Burner's searches, the deciding part (see burner_search.h): axes, plan, judge, suggestion,
 * the event lines and the run records. Pure: no I/O, no globals but the axis table, no allocation.
 *
 * Based on Tux Burner's AMD Auto-UV ladder (auto_uv/amd_sweep.py; Copyright (C) 2026 Eugene Flanagin, a fork of
 * PenguinBurner by jpietek; both GPL-3.0-or-later), rewritten in C; the changes are listed in burner_search.h.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "burner_search.h"
#include "burner_pulse.h"
#include "tjson.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

const bs_axis bs_axes[BS_AX_N] = {
    /* id, title, key, what, unit, sign, dir, step def/min/max, margin def/min/max, neutral, judge */
    { "undervolt", "Find a safe undervolt", "voltage_offset_mv", "voltage offset", "mV", 1, -1, 10, 5, 25, 20, 10, 50, 0, BSJ_ERRORS,
      0, 2000, "deepest", "its undervolt floor" },
    /* the core clock offset: up in 25 MHz steps, the suggestion 50 MHz lower (design 4.6); it pauses at the suggested cap */
    { "overclock", "Find a safe overclock", "sclk_offset_mhz", "core clock offset", "MHz", 1, 1, 25, 10, 100, 50, 25, 200, 0, BSJ_SPEED_DROP,
      1, 5000, "highest", "its clock ceiling" },
    /* the power limit: DOWN only, from the lower of the present and the factory limit (3.1.0: or, typed to confirm, from
       a start above factory up to the present limit); step 0 = a sixth row at the card's lowest limit (bs_check works it
       out); no margin (a table, not a failure search) */
    { "efficiency", "Find best efficiency", "power_limit_w", "power limit", "W", 0, -1, 0, 5, 200, 0, 0, 0, 0, BSJ_TABLE,
      0, 2000, "lowest", "the card's lowest power limit" },
    /* the highest memory clock (3.0 phase 9): UP in 25 MHz steps from the clock the card has now (3.1.0: always from it,
       never from below it), to the driver's highest
       (design 4.6); no margin of its own - the suggestion is ONE STEP below the step with the best bandwidth */
    { "vram", "Find best VRAM speed", "mclk_max_mhz", "memory clock", "MHz", 0, 1, 25, 5, 100, 0, 0, 0, 0, BSJ_BANDWIDTH,
      0, 5000, "highest", "the driver's highest memory clock" },
};

const char *bs_val(int axis, int v, char *b, size_t n)
{
    const bs_axis *a = &bs_axes[axis >= 0 && axis < BS_AX_N ? axis : 0];
    if (v == BS_NONE || v == BS_UNKNOWN) snprintf(b, n, "?");
    else snprintf(b, n, a->sign ? "%+d" : "%d", v);
    return b;
}

int bs_axis_find(const char *id)
{
    int i;
    for (i = 0; id && i < BS_AX_N; i++) if (!strcmp(id, bs_axes[i].id)) return i;
    return -1;
}

void bs_cfg_default(bs_cfg *c, int axis)
{
    const bs_axis *a = &bs_axes[axis >= 0 && axis < BS_AX_N ? axis : 0];
    memset(c, 0, sizeof *c);
    c->axis = axis >= 0 && axis < BS_AX_N ? axis : 0;
    c->start = a->judge == BSJ_ERRORS ? a->neutral : BS_NONE;   /* the clock and the power limit: from the card (bs_check) */
    /* the VRAM search: 0 = "the default", worked out from the start in bs_check (bs_vram_def_step: 25 MHz, or more on a
       card whose memory clock is above 2500 MHz, where 25 MHz is below the 1 % a step needs) */
    c->step = a->judge == BSJ_BANDWIDTH ? 0 : a->def_step;
    c->drop_pct = BS_DEF_DROP_PCT;
    c->share_pct = BS_DEF_SHARE_PCT;
    c->stop = BS_NONE;
    c->seconds = BS_DEF_SECONDS;
    c->margin = a->def_margin;
    c->final_s = BS_DEF_FINAL_S;
    c->final_on_s = BS_DEF_FINAL_ON_S;
    c->final_off_s = BS_DEF_FINAL_OFF_S;
}

int bs_vram_min_step(int start)
{
    if (start <= 0 || start == BS_NONE) return bs_axes[BS_AX_VRAM].min_step;
    return (int)(((long long)start + 99) / 100);   /* 100 * step / start >= 2 * BS_BW_MIN_GAIN_PCT (1 %) */
}

int bs_vram_def_step(int start)
{
    const bs_axis *a = &bs_axes[BS_AX_VRAM];
    int s = bs_vram_min_step(start);
    s = (s + 4) / 5 * 5;
    if (s < a->def_step) s = a->def_step;
    if (s > a->max_step) s = a->max_step;
    return s;
}

int bs_eff_floor(int lowest, int factory)
{
    int f = lowest == BS_NONE ? 1 : lowest;
    if (factory != BS_NONE && factory >= 1 && (factory + 1) / 2 > f) f = (factory + 1) / 2;
    return f < 1 ? 1 : f;
}

/* is a past b in the direction of the search (deeper for the undervolt) */
static int past(const bs_axis *a, int x, int b) { return ((long long)x - b) * a->dir > 0; }
static int shallower(const bs_axis *a, int x, int b) { return past(a, b, x) ? x : b; }   /* the less deep of the two */

/* the undervolt's default last value and typed-confirmation edge: the suggested floor, but never deeper than -110 mV (a
   floor the administrator moved deeper moves the suggestion, not the default end: BS_DEEP_CONFIRM_MV) */
static int deep_edge(const bs_cfg *c, const bs_bounds *b)
{
    return c->axis == BS_AX_VOLTAGE && b->suggest_floor != BS_NONE && b->suggest_floor < BS_DEEP_CONFIRM_MV ? BS_DEEP_CONFIRM_MV : b->suggest_floor;
}

int bs_check(bs_cfg *c, const bs_bounds *b, int deep_ok, char *why, size_t n)
{
    const bs_axis *a;
    int hard, def, neutral, tdef;
    char v1[16], v2[16];
    if (n) why[0] = 0;
    if (c->axis < 0 || c->axis >= BS_AX_N) { snprintf(why, n, "there is no such search"); return -1; }
    a = &bs_axes[c->axis];
    if (b->driver_lo == BS_NONE || b->driver_hi == BS_NONE || b->floor == BS_NONE || b->suggest_floor == BS_NONE) {
        snprintf(why, n, "the card's driver or SRS's GPU service does not report the range of the %s, so SRS does not search it", a->what);
        return -1;
    }
    if (a->judge == BSJ_TABLE && b->origin == BS_NONE) {
        snprintf(why, n, "the card's driver does not report its power limit and its factory power limit, so SRS cannot tell which "
                 "values are at or below both and does not search");
        return -1;
    }
    /* 3.0 phase 9 triple check: also with a start given - it is checked against the card's present memory clock below */
    if (a->judge == BSJ_BANDWIDTH && b->now == BS_NONE) {
        snprintf(why, n, "the card's driver does not show its highest memory clock now, so SRS does not know where to start (and cannot "
                 "check a start against it)");
        return -1;
    }
    /* the memory clock starts at the card's present value (SRS cannot read the factory value; design 7.z item 7), and
       the start is its own neutral value: nothing below it is ever suggested */
    if (a->judge == BSJ_BANDWIDTH && c->start == BS_NONE) c->start = b->now;
    /* the default VRAM step: the smallest that can show a rise at this start (25 MHz, or more above 2500 MHz) */
    if (a->judge == BSJ_BANDWIDTH && c->step == 0) c->step = bs_vram_def_step(c->start);
    neutral = a->judge == BSJ_TABLE ? b->origin : a->judge == BSJ_BANDWIDTH ? c->start : a->neutral;
    /* the far end SRS's GPU service writes: its floor (ceiling), never past the driver's own range */
    hard = a->dir < 0 ? (b->driver_lo > b->floor ? b->driver_lo : b->floor) : (b->driver_hi < b->floor ? b->driver_hi : b->floor);
    if (c->start == BS_NONE)   /* the clock: from the card's present offset when it is above 0 (design 4.6), else from 0 */
        c->start = a->pause && b->now != BS_NONE && past(a, b->now, neutral) && !past(a, b->now, hard) ? b->now : neutral;
    /* the table's default last row: the "suggested floor" (half of factory, bs_eff_floor), or the card's lowest limit
       when the start is at or below that already */
    tdef = shallower(a, hard, b->suggest_floor);
    if (a->judge == BSJ_TABLE && !past(a, tdef, c->start)) tdef = hard;
    if (a->judge == BSJ_TABLE && c->step == 0) {   /* a few rows: a fifth of the way to the last row each (3.0 phase 8 triple
                                                       check: to --to when given, else to the default last row) */
        long long room = ((long long)(c->stop != BS_NONE ? c->stop : tdef) - c->start) * a->dir;
        c->step = room / 5 > a->max_step ? a->max_step : room / 5 < a->min_step ? a->min_step : (int)(room / 5);
    }
    if (c->step < a->min_step || c->step > a->max_step) { snprintf(why, n, "the step must be %d to %d %s", a->min_step, a->max_step, a->unit); return -1; }
    if (c->margin < a->min_margin || c->margin > a->max_margin) {
        if (a->max_margin == 0 && a->judge == BSJ_BANDWIDTH)
            snprintf(why, n, "%s has no margin to set: it suggests one step below the step with the best bandwidth (set the step instead)", a->title);
        else if (a->max_margin == 0) snprintf(why, n, "%s has no safety margin (it suggests a row of its table)", a->title);
        else snprintf(why, n, "the safety margin must be %d to %d %s", a->min_margin, a->max_margin, a->unit);
        return -1;
    }
    if (a->judge == BSJ_SPEED_DROP && (c->drop_pct < 1 || c->drop_pct > 10)) { snprintf(why, n, "the speed drop that ends the search must be 1 to 10 percent"); return -1; }
    if (a->judge == BSJ_TABLE && (c->share_pct < 50 || c->share_pct > 100)) { snprintf(why, n, "the share of full speed to keep must be 50 to 100 percent"); return -1; }
    if (c->seconds < 1 || c->seconds > 3600) { snprintf(why, n, "the seconds per step must be 1 to 3600"); return -1; }
    if (c->final_s < 0 || c->final_s > 7200) { snprintf(why, n, "the final check must be 0 (none) to 7200 seconds"); return -1; }
    if (c->final_s && (c->final_on_s < 1 || c->final_on_s > 3600 || c->final_off_s < 0 || c->final_off_s > 600)) {
        snprintf(why, n, "the final check's load and pause must be 1 to 3600 and 0 to 600 seconds"); return -1;
    }
    if (c->final_s && (c->final_s + c->final_on_s - 1) / c->final_on_s > 60) {
        snprintf(why, n, "the final check would need more than 60 load cycles: make each load longer"); return -1;
    }
    if (c->pulse_on_s || c->pulse_off_s) {   /* 4.2.1: the pulsed load */
        if (c->axis != BS_AX_VOLTAGE) { snprintf(why, n, "the pulsed load belongs to the undervolt search"); return -1; }
        if (!bpl_ok(c->pulse_on_s, c->pulse_off_s)) {
            snprintf(why, n, "the pulsed load's full-load and idle parts must be %d to %d seconds each", BPL_MIN_S, BPL_MAX_S); return -1;
        }
        if (c->seconds < c->pulse_on_s + c->pulse_off_s) {
            snprintf(why, n, "with the pulsed load each step must last at least one whole pulse (%d s)", c->pulse_on_s + c->pulse_off_s); return -1;
        }
    }
    /* the default stop: never past the suggested floor (-110 mV), whatever the service's floor allows. A pausing axis
       (the clock) plans to the service's ceiling and asks at the suggested cap while it runs (design 4.6). The power
       limit's "suggested floor" is the default last row (3.0 phase 8 triple check: the higher of the card's lowest limit
       and half of its factory limit); a lower --to needs no typed number (a lower limit is the safe direction) */
    def = a->pause ? hard : a->judge == BSJ_TABLE ? tdef : shallower(a, hard, deep_edge(c, b));
    /* 3.1.0 (the owner's hands-on test, 2026-12-01): a card whose present power limit is ABOVE its factory limit (374 W of
       304 W) may have its table start above factory - never above the limit it has now (the search never raises it),
       never above the driver's highest - when the user typed the start value (above_ok). Without the typed number, or
       on a card at or below factory, the start is at most the lower of the two, as before */
    if (past(a, neutral, c->start) && !(a->judge == BSJ_TABLE && c->above_ok && b->now != BS_NONE && c->start <= b->now &&
                                         c->start <= b->driver_hi)) {
        if (a->judge == BSJ_TABLE && b->now != BS_NONE && b->now > neutral && c->start <= b->now && c->start <= b->driver_hi)
            snprintf(why, n, "the start (%d %s) is above the card's factory power limit (%d %s). A start above factory - at most the card's "
                     "present limit, %d %s - must be typed to confirm it (the window's Start dialog asks for it; on the command line: "
                     "--confirm start=%d). Without it the start is %d %s or lower. This search never raises the power limit",
                     c->start, a->unit, neutral, a->unit, b->now, a->unit, c->start, neutral, a->unit);
        else if (a->judge == BSJ_TABLE && b->now != BS_NONE && b->now > neutral)
            snprintf(why, n, "the start must be %d %s or lower: the power limit the card has now (a start above the factory limit, %d %s, "
                     "is typed to confirm it). This search never raises the power limit", b->now, a->unit, neutral, a->unit);
        else if (a->judge == BSJ_TABLE)
            snprintf(why, n, "the start must be %d %s or lower: the lower of the card's present power limit and its factory limit. This "
                     "search never raises the power limit", neutral, a->unit);
        else snprintf(why, n, "the start must be %d %s or %s", a->neutral, a->unit, a->dir < 0 ? "lower" : "higher");
        return -1;
    }
    if (a->judge == BSJ_BANDWIDTH && c->start < b->driver_lo) {
        snprintf(why, n, "the start (%d %s) is below the card's lowest memory clock that SRS's GPU service writes (%d %s)", c->start, a->unit, b->driver_lo, a->unit);
        return -1;
    }
    /* 3.1.0 (the owner's hands-on test, 2026-12-01): never a start BELOW the memory clock the card has now either. A
       start of 1259 MHz on a card at 1375 MHz made the search's first write LOWER the memory clock, and that one change
       froze the PC (the display engine waits on the memory's retraining). The search only goes up from the card's
       memory clock now: its first step measures the card as it is, without a write (gpu_tune_run.c set_value) */
    if (a->judge == BSJ_BANDWIDTH && c->start < b->now) {
        snprintf(why, n, "the start (%d %s) is below the memory clock the card has now (%d %s): Find best VRAM speed starts at the card's "
                 "memory clock now and only goes up - it never lowers it (changing the memory clock while the screen is on can freeze "
                 "the whole PC on some cards, and lowering it gains nothing here)", c->start, a->unit, b->now, a->unit);
        return -1;
    }
    /* 3.0 phase 9 triple check: never a start ABOVE the memory clock the card has now - the first write would be a jump
       without steps, and a first bandwidth measured past the useful point would be the clean reference every later step
       is compared with */
    if (a->judge == BSJ_BANDWIDTH && c->start > b->now) {
        snprintf(why, n, "the start (%d %s) is above the memory clock the card has now (%d %s): this search starts at it, so its "
                 "first step is never a jump and its first bandwidth is a clean reference", c->start, a->unit, b->now, a->unit);
        return -1;
    }
    /* ... and a step large enough to show a rise: a step must be BS_BW_MIN_GAIN_PCT faster than the best, so a memory clock
       rise of less than twice that could never pass */
    if (a->judge == BSJ_BANDWIDTH && c->start > 0 && 100.0 * c->step / c->start < 2.0 * BS_BW_MIN_GAIN_PCT) {
        int need = bs_vram_min_step(c->start);
        snprintf(why, n, "a step of %d %s is only %.2f %% of the start (%d %s): a bandwidth rise that small cannot be told from the probe's "
                 "noise (each step must be more than %.1f %% faster than the best). Use a step of at least %d %s", c->step, a->unit,
                 100.0 * c->step / c->start, c->start, a->unit, BS_BW_MIN_GAIN_PCT, need, a->unit);
        return -1;
    }
    if (past(a, c->start, hard)) {
        snprintf(why, n, "the start (%s %s) is past the %s value SRS's GPU service writes (%s %s)", bs_val(c->axis, c->start, v1, sizeof v1), a->unit,
                 a->far_word, bs_val(c->axis, hard, v2, sizeof v2), a->unit);
        return -1;
    }
    if (c->stop == BS_NONE) c->stop = def;
    if (past(a, c->stop, hard)) {
        if (a->judge == BSJ_TABLE)
            snprintf(why, n, "%d %s is below the card's lowest power limit (%d %s)", c->stop, a->unit, hard, a->unit);
        else
            snprintf(why, n, "%+d %s is past the %s value SRS's GPU service writes (%+d %s: %s, or the driver's range). "
                     "Only the administrator can move the %s (srs-burnerd --set-limit, with its warning)", c->stop, a->unit, a->far_word, hard, a->unit,
                     a->edge_word, a->dir < 0 ? "floor" : "ceiling");
        return -1;
    }
    if (a->judge == BSJ_TABLE && c->stop < 1) {   /* a driver that reports a lowest limit of 0 W: never a row below 1 W */
        snprintf(why, n, "the last power limit must be 1 W or more");
        return -1;
    }
    if (!a->pause && a->judge != BSJ_TABLE && past(a, c->stop, deep_edge(c, b)) && !deep_ok) {
        snprintf(why, n, "%+d %s is past the suggested floor (%+d %s): a search that deep needs the value typed to confirm it", c->stop, a->unit,
                 deep_edge(c, b), a->unit);
        return -1;
    }
    if (past(a, c->start, c->stop)) {
        snprintf(why, n, "the last value (%s %s) must not come before the start (%s %s)", bs_val(c->axis, c->stop, v1, sizeof v1), a->unit,
                 bs_val(c->axis, c->start, v2, sizeof v2), a->unit);
        return -1;
    }
    if (((long long)c->stop - c->start) * a->dir / c->step + 1 > BS_MAX_STEPS) {
        snprintf(why, n, "that would be more than %d values: use a larger step or a nearer last value", BS_MAX_STEPS); return -1;
    }
    if (a->judge == BSJ_BANDWIDTH && ((long long)c->stop - c->start) * a->dir / c->step + 1 < BS_VRAM_MIN_VALUES) {
        snprintf(why, n, "there is no room to search: from %d to %d %s in %d %s steps are fewer than %d values, and the suggestion is one step "
                 "below the best and never the start (the driver's highest memory clock is %d %s)", c->start, c->stop, a->unit, c->step, a->unit,
                 BS_VRAM_MIN_VALUES, hard, a->unit);
        return -1;
    }
    /* (3.1.0: a Quick tune Test of one power limit is a table of one row: it measures, and suggests nothing) */
    if (a->judge == BSJ_TABLE && ((long long)c->stop - c->start) * a->dir < c->step && !(c->one_row && c->stop == c->start)) {
        snprintf(why, n, "there is no lower power limit to compare with: the start (%d %s) is less than one step (%d %s) above the last value "
                 "(%d %s; the card's lowest power limit is %d %s)", c->start, a->unit, c->step, a->unit, c->stop, a->unit, hard, a->unit);
        return -1;
    }
    if (b->crash == BS_UNKNOWN) {   /* its value cannot be read: no value is known to be safe from it */
        snprintf(why, n, "an earlier search did not finish, and SRS cannot read at which value (its note is damaged). Forget that step "
                 "first (it was not proven safe): burner search forget-crash, or Forget this step... on the page");
        return -1;
    }
    if (b->crash != BS_NONE) {   /* a step that never finished: stop one step before it */
        int before = b->crash - a->dir * c->step;
        if (past(a, c->stop, before)) c->stop = before;
        if (a->judge == BSJ_BANDWIDTH && past(a, c->start, b->crash)) {   /* 3.1.0: a note BELOW the card's memory clock now */
            snprintf(why, n, "an earlier search's step at %s %s - below the memory clock the card has now - never finished (the PC locked up "
                     "or restarted, the search was killed, or it ended without the card confirmed back on its start values). This search "
                     "only goes up from %d %s, but SRS cannot tell what made that step fail. Forget that step first (it was not proven safe): "
                     "Forget this step... on the page, or burner search forget-crash vram", bs_val(c->axis, b->crash, v1, sizeof v1), a->unit,
                     c->start, a->unit);
            return -1;
        }
        if (!past(a, b->crash, c->start) || past(a, c->start, c->stop)) {
            snprintf(why, n, "an earlier search's step at %s %s never finished (the PC locked up or restarted, the search was killed, or it "
                     "ended without the card confirmed back on its start values), and this search would reach it. Forget that step first "
                     "(it was not proven safe)", bs_val(c->axis, b->crash, v1, sizeof v1), a->unit);
            return -1;
        }
        /* 3.0 phase 9: the VRAM search stopped one step below the note must still have its three values, or it could
           never suggest anything */
        if (a->judge == BSJ_BANDWIDTH && ((long long)c->stop - c->start) * a->dir / c->step + 1 < BS_VRAM_MIN_VALUES) {
            snprintf(why, n, "an earlier search's step at %s %s never finished, so this search stops one step below it - which leaves fewer "
                     "than %d values, and no suggestion could come of them. Forget that step first (it was not proven safe), or use a smaller step (--step)",
                     bs_val(c->axis, b->crash, v1, sizeof v1), a->unit, BS_VRAM_MIN_VALUES);
            return -1;
        }
    }
    return 0;
}

int bs_plan(const bs_cfg *c, int *out, int max)
{
    const bs_axis *a = &bs_axes[c->axis >= 0 && c->axis < BS_AX_N ? c->axis : 0];
    int k = 0, v = c->start;
    if (c->step <= 0 || c->stop == BS_NONE) return 0;
    while (k < max && k < BS_MAX_STEPS && !past(a, v, c->stop)) { out[k++] = v; v += a->dir * c->step; }
    return k;
}

/* ---------------------------------------------------------------- the judge */
static long num_l(const char *v)
{
    double d = -1;
    if (!v || tj_decimal(tj_ws(v), &d) == tj_ws(v)) return -1;
    return d < 0 ? -1 : d > 1e15 ? -1 : (long)d;
}
static double num_d(const char *v)
{
    double d = -1;
    if (!v || tj_decimal(tj_ws(v), &d) == tj_ws(v)) return -1;
    return isfinite(d) ? d : -1;
}
/* a speed (GFLOPS): a finite number from 0 to 10^8 (100 million GFLOPS = 100 PFLOPS: about a thousand times what the
   fastest graphics card of today does in GPU Burnin's fp32); anything else is no speed (-1) - 3.0 phase 8 triple check:
   "1e400" or 99999999999 must not win the table or end the next step as a "speed drop" */
#define BS_GFLOPS_MAX 1e8
static double num_speed(const char *v) { double d = num_d(v); return d >= 0 && d <= BS_GFLOPS_MAX ? d : -1; }
/* a bandwidth (GB/s) for the bandwidth rule (3.0 phase 9 triple check): the whole JSON value must be the number - "612.5abc"
   is not 612.5 - finite, from BS_BW_MIN_GBS (a 1e-320 is not a measurement) to BS_BW_MAX_GBS; else -1 */
static double num_bw(const char *v)
{
    double d = -1;
    const char *e;
    if (!v || (e = tj_decimal(tj_ws(v), &d)) == tj_ws(v)) return -1;
    e = tj_ws(e);
    if (*e && *e != ',' && *e != '}' && *e != ']') return -1;
    return isfinite(d) && d >= BS_BW_MIN_GBS && d <= BS_BW_MAX_GBS ? d : -1;
}
/* a whole count >= 1 of the JSON value (the probe's size, its copies): the whole value an integer; else 0 */
static int num_count(const char *v)
{
    double d = -1;
    const char *e;
    if (!v || (e = tj_decimal(tj_ws(v), &d)) == tj_ws(v)) return 0;
    e = tj_ws(e);
    if (*e && *e != ',' && *e != '}' && *e != ']') return 0;
    return isfinite(d) && d >= 1 && d <= 1e6 && d == (double)(int)d ? (int)d : 0;
}

double bs_bw_need_pct(int best_mhz, int mhz)
{
    double p = BS_BW_MIN_GAIN_PCT;
    if (best_mhz > 0 && mhz > best_mhz) {
        double q = 25.0 * (mhz - best_mhz) / best_mhz;   /* a quarter of the clock's rise, in percent */
        if (q > p) p = q;
    }
    return p;
}

void bs_final_progress(char *b, size_t n, const char *val, int index, int total, int passed, int load_s, int pause_s,
                       double in_load_s, int pausing)
{
    char left[48] = "", pass[40] = "";
    if (!b || !n) return;
    if (index < 1) index = 1;
    if (total < index) total = index;
    if (passed < 0) passed = 0;
    if (pause_s < 0) pause_s = 0;
    if (load_s > 0) {   /* (an estimate: each load takes about 5 s more than its seconds, to start and to end GPU Burnin) */
        double t, per = load_s + 5.0;
        if (pausing) t = (index < total ? pause_s : 0) + (total - index) * per + (total - index > 0 ? total - index - 1 : 0) * (double)pause_s;
        else t = (in_load_s >= 0 && in_load_s < per ? per - in_load_s : 0) + (total - index) * (per + pause_s);
        if (t >= 60) snprintf(left, sizeof left, " - about %d min left", (int)((t + 30) / 60));   /* (the nearest minute) */
        else if (t > 0) snprintf(left, sizeof left, " - less than a minute left");
    }
    if (pausing && index >= total) snprintf(b, n, "Final check at %s: all %d loads passed.", val ? val : "?", total);
    else if (pausing)
        snprintf(b, n, "Final check at %s: load %d of %d passed (%d passed so far) - pause %d s, load %d of %d next%s.", val ? val : "?", index,
                 total, passed, pause_s, index + 1, total, left);
    else {
        if (passed > 0) snprintf(pass, sizeof pass, " - %d passed", passed);
        snprintf(b, n, "Final check at %s: load %d of %d%s%s.", val ? val : "?", index, total, pass, left);
    }
}

const char *bs_failure_words(const char *f)
{
    static const struct { const char *k, *w; } t[] = {
        { "", "passed" }, { "compute-errors", "wrong results" }, { "kernel-reset", "GPU reset in the kernel log" },
        { "service-reset", "GPU reset seen by SRS's GPU service" }, { "no-answer", "the GPU stopped answering" },
        { "device-lost", "device lost" }, { "runtime-error", "GPU runtime error" }, { "timeout", "the test hung (did not finish in time)" },
        { "crash", "the test program crashed" }, { "card-gone", "the card disappeared" },
        { "temperature-limit", "temperature limit (no verdict)" }, { "stopped", "stopped (no verdict)" },
        { "not-started", "the test could not start (no verdict)" }, { "setup-error", "the test did not run as asked (no verdict)" },
        { "session-ended", "SRS's GPU service ended the session (no verdict)" }, { "refused", "refused by SRS's GPU service (a limit)" },
        { "apply-failed", "the value could not be set (no verdict)" },
        { "other-card-reset", "a GPU reset of another card (no verdict)" },
        { "unknown-card-reset", "a GPU reset SRS could not pin on this card (no verdict)" },
        { "service-restarted", "SRS's GPU service restarted (no verdict)" },
        { "kernel-log-gap", "the kernel log overran or could not be read, so a GPU reset may have been missed (no verdict)" },
        { "service-gone", "SRS's GPU service stopped running (no verdict)" },
        { "stuck", "the test did not end even after SIGKILL (stuck in the graphics driver)" },
        { "card-unreadable", "SRS could not read the card's folder (no verdict)" },
        { "session-unconfirmed", "SRS could not confirm the card stayed on the value in the search's session (no verdict)" },
        { "files-unwritable", "a file of the search could not be written (no verdict)" },
        { "speed-drop", "the speed dropped (past the useful point)" },
        { "no-speed", "the test reported no speed, so the speed rule cannot be applied (no verdict)" },
        { "no-power", "the card reported no power draw, so work per watt cannot be worked out (no verdict)" },
        { "power-implausible", "the power readings do not fit the row's power limit (no verdict)" },
        { "vram-errors", "wrong values read back from video memory" },
        { "memory-errors", "the card's memory error counters rose" },
        { "bandwidth-flat", "the bandwidth stopped rising (no wrong values)" },
        { "bandwidth-fell", "the bandwidth fell (no wrong values)" },
        { "no-bandwidth", "the test reported no bandwidth, so the bandwidth rule cannot be applied (no verdict)" },
        { "probe-changed", "the bandwidth probe used another buffer size than before, so it cannot be compared (no verdict)" },
        { "vram-incomplete", "the VRAM pattern load did not read all of the filled memory back (no verdict)" },
        { "load-too-short", "the test's set-up took more than half of the step, too little load for a verdict (no verdict)" },
        { "memory-counters-unclear", "the memory error counters could not be compared (no verdict)" },
    };
    size_t i;
    for (i = 0; f && i < sizeof t / sizeof t[0]; i++) if (!strcmp(f, t[i].k)) return t[i].w;
    return f && *f ? f : "passed";
}

static void out_set(bs_step_out *o, int v, const char *f, const char *fmt, const char *arg)
{
    o->verdict = v;
    o->failure = f;
    snprintf(o->detail, sizeof o->detail, fmt, arg ? arg : "");
}

static void judge_core(const bs_step_in *in, bs_step_out *o);
/* 3.0 RTM L57: a VRAM step on a graphics card with less than 1 GiB filled says that only part of the memory was tested */
void bs_judge(const bs_step_in *in, bs_step_out *o)
{
    judge_core(in, o);
    if (in->json && tj_key(in->json, "tool") && tj_true(tj_key(in->json, "partial_fill"))) {
        double mb = num_d(tj_key(in->json, "fill_mb"));
        size_t l = strlen(o->detail);
        if (mb > 0) snprintf(o->detail + l, sizeof o->detail - l, "%sonly %.0f MiB of the video memory was tested (less than 1 GiB was free)", l ? "; " : "", mb);
        else snprintf(o->detail + l, sizeof o->detail - l, "%sonly part of the video memory was tested (less than 1 GiB was free)", l ? "; " : "");
    }
}

static void judge_core(const bs_step_in *in, bs_step_out *o)
{
    const char *j = in->json, *mx;
    char res[24] = "", end[24] = "", reason[240] = "";
    int ex = in->exit_code, x;
    memset(o, 0, sizeof *o);
    o->failure = "";
    o->errors = o->iterations = -1;
    o->seconds = o->gflops = -1;
    o->hot_c = o->power_w = o->clock_mhz = BS_NONE;
    o->bw = -1;
    o->passes = o->fill_parts = -1;
    /* the step test's own numbers, when its JSON is there (it is another program's text: tj_* stop at anything broken) */
    if (j && tj_key(j, "tool")) {
        tj_text(tj_key(j, "result"), res, sizeof res);
        tj_text(tj_key(j, "end"), end, sizeof end);
        tj_text(tj_key(j, "reason"), reason, sizeof reason);
        o->errors = num_l(tj_key(j, "errors"));
        o->iterations = num_l(tj_key(j, "iterations"));
        o->seconds = num_d(tj_key(j, "seconds"));
        o->gflops = num_speed(tj_key(j, "gflops_avg"));
        mx = tj_key(j, "max");
        if (tj_num(tj_key(mx, "junction_c"), &x)) o->hot_c = x;
        if (tj_num(tj_key(mx, "edge_c"), &x) && (o->hot_c == BS_NONE || x > o->hot_c)) o->hot_c = x;
        if (tj_num(tj_key(mx, "power_w"), &x)) o->power_w = x;
        if (tj_num(tj_key(mx, "clock_mhz"), &x)) o->clock_mhz = x;
        {   /* the VRAM load's bandwidth probe (3.0 phase 9): the whole value a number from BS_BW_MIN_GBS to BS_BW_MAX_GBS, else
               none; its buffer size and copies per run as whole counts; its coverage (3.0 phase 9 triple check) */
            o->bw = num_bw(tj_key(j, "bandwidth_gbs"));
            o->probe_mb = num_count(tj_key(j, "probe_mb"));
            o->probe_reps = num_count(tj_key(j, "probe_reps"));
            o->passes = num_l(tj_key(j, "passes"));
            o->fill_parts = num_l(tj_key(j, "fill_parts"));
            o->closing = tj_true(tj_key(j, "closing_check"));
        }
    } else j = NULL;
    /* failures first, the most exact finding first; then the endings without a verdict */
    if (in->card_gone) { out_set(o, BSV_FAIL, "card-gone", "the card was gone from the system during the step (the driver lost it)", NULL); return; }
    if (ex == 11 || (o->errors > 0)) {
        char b[40];
        snprintf(b, sizeof b, "%ld", o->errors > 0 ? o->errors : 0);
        if (in->vram_load)   /* 3.0 phase 9: the VRAM pattern load compares every value it reads back */
            out_set(o, BSV_FAIL, "vram-errors", o->errors > 0 ? "%s wrong values read back from video memory" : "wrong values read back from video memory",
                    o->errors > 0 ? b : NULL);
        else out_set(o, BSV_FAIL, "compute-errors", o->errors > 0 ? "%s wrong results" : "wrong results", o->errors > 0 ? b : NULL);
        return;
    }
    if (in->mem_errors > 0) {
        out_set(o, BSV_FAIL, "memory-errors", in->mem_errors == 2 ? "the card's memory error counters (the driver's ras/umc_err_count) rose between "
                "the step before and this one, while the card was being set to this memory clock: the memory corrected or found errors" :
                "the card's memory error counters (the driver's ras/umc_err_count) rose during the step: the memory corrected or found errors", NULL);
        return;
    }
    if (ex == 14) { out_set(o, BSV_FAIL, "kernel-reset", "a GPU reset or ring timeout in the kernel log during the step: %s", reason[0] ? reason : "(no details)"); return; }
    if (in->kmsg_events > 0) { out_set(o, BSV_FAIL, "kernel-reset", "a GPU reset or ring timeout for this card in the kernel log during the step (seen by the search itself)", NULL); return; }
    if (in->svc_resets > 0) { out_set(o, BSV_FAIL, "service-reset", "SRS's GPU service saw a GPU reset during the step (the kernel's device event)", NULL); return; }
    if (ex == 13) {
        /* 3.0 phase 9 triple check: the VRAM load ran too short to read every part back - no finding about the card */
        if (!strcmp(end, "incomplete")) {
            /* 3.0 RTM final fixes: GPU Burnin's own no-verdict endings - its kernel-log watch lost lines (F8), the compute
               load's set-up took more than half of the step (F15), the VRAM load too short to read its fill back */
            if (j && num_l(tj_key(j, "kernel_records_lost")) > 0)
                out_set(o, BSV_NOVERDICT, "kernel-log-gap", "GPU Burnin's own kernel-log watch missed lines during the step (%s)", reason[0] ? reason : "lines lost");
            else if (in->vram_load)
                out_set(o, BSV_NOVERDICT, "vram-incomplete", "the test ended before it had read all of the filled video memory back: %s", reason[0] ? reason : "(no details)");
            else out_set(o, BSV_NOVERDICT, "load-too-short", "the test's set-up took most of the step, so it ran too little load for a verdict: %s", reason[0] ? reason : "(no details)");
            return;
        }
        if (!strcmp(end, "device-lost")) out_set(o, BSV_FAIL, "device-lost", "the GPU runtime reported device lost: %s", reason[0] ? reason : "(no details)");
        else if (!strcmp(end, "no-answer")) out_set(o, BSV_FAIL, "no-answer", "the GPU stopped answering: %s", reason[0] ? reason : "(no details)");
        else out_set(o, BSV_FAIL, "runtime-error", "the test ended early with an error: %s", reason[0] ? reason : "(no details)");
        return;
    }
    /* a test that does not end even after SIGKILL is stuck in the graphics driver: this card hung (3.0 phase 6 review 3:
       judged before the endings without a verdict below, so another card's reset at the same time cannot hide it) */
    if (in->stuck) { out_set(o, BSV_FAIL, "stuck", "the test did not end even after SIGKILL: it is stuck in the graphics driver (the GPU hung)", NULL); return; }
    /* SRS could not read the card's folder (not a card that disappeared: an error such as no file descriptor left) */
    if (in->card_unknown) { out_set(o, BSV_NOVERDICT, "card-unreadable", "SRS could not read the card's folder under /sys during the step, so it cannot tell whether the card stayed there", NULL); return; }
    /* the runner ended the test itself for these: its signal or its deadline is not this card's crash or hang */
    if (in->svc_gone) { out_set(o, BSV_NOVERDICT, "service-gone", "SRS's GPU service stopped running during the step; nothing can put the card back until it runs again", NULL); return; }
    if (in->svc_restarted) { out_set(o, BSV_NOVERDICT, "service-restarted", "SRS's GPU service restarted during the step, so its reset watch missed what came before", NULL); return; }
    /* 3.0 Codex review run 3 F8: the search's own kernel-log reader missed lines (as a restarted service missed events) */
    if (in->kmsg_gap) { out_set(o, BSV_NOVERDICT, "kernel-log-gap", "SRS's reader of the kernel log missed lines during the step (%s), so a GPU reset among them would not have been seen", in->kmsg_gap); return; }
    if (in->svc_unclear) { out_set(o, BSV_NOVERDICT, "unknown-card-reset", "SRS's GPU service saw a GPU reset during the step that SRS could not pin on this card: no verdict", NULL); return; }
    if (in->svc_other) { out_set(o, BSV_NOVERDICT, "other-card-reset", "SRS's GPU service saw a GPU reset of another card during the step: no verdict for this card", NULL); return; }
    if (in->timed_out) { out_set(o, BSV_FAIL, "timeout", "the test did not finish in time and was ended (the GPU may have hung)", NULL); return; }
    /* the runner ended the test itself for these two: its signal is not a crash */
    if (in->session_lost) { out_set(o, BSV_NOVERDICT, "session-ended", "SRS's GPU service ended the search's tuning session; it puts the start values back itself", NULL); return; }
    if (in->stopped || ex == 10) { out_set(o, BSV_NOVERDICT, "stopped", "stopped before the step was finished", NULL); return; }
    if (in->signal > 0) {
        char b[24];
        snprintf(b, sizeof b, "%d", in->signal);
        out_set(o, BSV_FAIL, "crash", "the test program was ended by signal %s (it crashed)", b);
        return;
    }
    /* 3.0 phase 9 triple check: the memory error counters could not be compared (after every finding above) */
    if (in->mem_unclear) { out_set(o, BSV_NOVERDICT, "memory-counters-unclear", "SRS cannot tell whether the memory found errors during the step: %s", in->mem_unclear); return; }
    if (ex == 15) {   /* (3.0 RTM L54: also a temperature sensor that stopped answering - its reason says so) */
        if (strstr(reason, "temperature sensor stopped answering"))
            out_set(o, BSV_NOVERDICT, "temperature-limit", "the test ended because %s: not a stability verdict", reason);
        else out_set(o, BSV_NOVERDICT, "temperature-limit", "the card reached the temperature limit (%s): a cooling limit, not a stability verdict",
                     reason[0] ? reason : "no details");
        return;
    }
    if (ex == 12) { out_set(o, BSV_NOVERDICT, "not-started", "the test could not start: %s", reason[0] ? reason : "(no details)"); return; }
    if (ex == 0) {
        if ((j && !strcmp(res, "pass")) || (in->pause && !j)) {
            /* 3.0 phase 9 triple check: a VRAM load passes only when it read every part back at least once (one whole pass,
               as many parts checked as filled) and did the closing check - also in the final check */
            if (in->vram_load && j && !in->pause && (o->passes < 1 || !o->closing || o->fill_parts < 1 || o->iterations < o->fill_parts)) {
                char b[160];
                snprintf(b, sizeof b, "%ld parts checked of %ld filled, %ld whole passes, %s", o->iterations, o->fill_parts, o->passes,
                         o->closing ? "closing check done" : "no closing check");
                out_set(o, BSV_NOVERDICT, "vram-incomplete", "the test passed, but it did not read all of the filled video memory back (%s)", b);
                return;
            }
            /* 3.0 triple check: a pass only when the runner confirmed after the test that the search's session was still
               open and the card on the tested value */
            if (in->unconfirmed) { out_set(o, BSV_NOVERDICT, "session-unconfirmed", "the test passed, but %s, so SRS cannot be sure the card ran the tested value the whole time", in->unconfirmed); return; }
            /* the speed rules of the clock and the power-limit search (never for a pause or a final-check load) */
            if (!in->pause && in->speed_rule != BS_SPEED_NONE) {
                int pct = in->drop_pct >= 1 && in->drop_pct <= 10 ? in->drop_pct : BS_DEF_DROP_PCT;
                if (in->speed_rule != BS_SPEED_BANDWIDTH && !(o->gflops > 0)) {
                    out_set(o, BSV_NOVERDICT, "no-speed", "the test passed but reported no speed, so SRS cannot tell whether this value was faster or slower", NULL);
                    return;
                }
                if (in->speed_rule == BS_SPEED_TABLE && !(in->watts > 0)) {
                    out_set(o, BSV_NOVERDICT, "no-power", "the test passed, but the card reported no power draw during it, so work per watt cannot be worked out", NULL);
                    return;
                }
                /* 3.0 phase 8 triple check: a power reading that does not fit the row is not a measurement. A card at a
                   power limit draws about that limit under full load: a mean below 30 % or above 110 % of it, readings
                   in fewer than half of the samples, or readings that stopped before half of the step give no verdict
                   (a wrong row would otherwise become a "checked" suggestion) */
                if (in->speed_rule == BS_SPEED_TABLE) {
                    char b[160];
                    if (in->watts_limit > 0 && (!isfinite(in->watts) || in->watts < in->watts_limit * 0.30 || in->watts > in->watts_limit * 1.10)) {
                        snprintf(b, sizeof b, "%.0f W drawn on average at a power limit of %d W (%.0f %%; believable is 30 to 110 %%)", in->watts,
                                 in->watts_limit, 100.0 * in->watts / in->watts_limit);
                        out_set(o, BSV_NOVERDICT, "power-implausible", "the test passed, but the power readings do not fit the row: %s", b);
                        return;
                    }
                    if (in->samples > 0 && in->watts_samples * 2 < in->samples) {
                        snprintf(b, sizeof b, "%d of %d samples had a power reading", in->watts_samples, in->samples);
                        out_set(o, BSV_NOVERDICT, "power-implausible", "the test passed, but the card reported its power draw for too little of the step (%s)", b);
                        return;
                    }
                    if (in->seconds_planned > 0 && in->watts_last_t < in->seconds_planned / 2.0) {
                        snprintf(b, sizeof b, "the last one %.1f s into a %d s step", in->watts_last_t, in->seconds_planned);
                        out_set(o, BSV_NOVERDICT, "power-implausible", "the test passed, but the card's power readings stopped early (%s)", b);
                        return;
                    }
                }
                /* 3.0 phase 9, the memory clock: the bandwidth probe must say a bandwidth, measured with the same buffer
                   size as the steps before; a step that is not FASTER than the best step before it fails - graphics memory
                   re-sends what arrived wrong (EDC) without one wrong value, so a memory clock that is too high shows up
                   as bandwidth that stops rising or falls (design 4.6; flat counts too: the safer reading) */
                if (in->speed_rule == BS_SPEED_BANDWIDTH) {
                    char b[200];
                    if (!(o->bw > 0)) { out_set(o, BSV_NOVERDICT, "no-bandwidth", "the test passed but its bandwidth probe reported no bandwidth, so SRS cannot tell whether this memory clock was faster", NULL); return; }
                    /* 3.0 phase 9 triple check: a probe that does not say its size and its copies cannot be compared later */
                    if (o->probe_mb < 1 || o->probe_reps < 1) { out_set(o, BSV_NOVERDICT, "no-bandwidth", "the test passed but its bandwidth probe did not say its buffer size and its copies, so later steps could not be compared with it", NULL); return; }
                    if ((in->probe_mb > 0 && o->probe_mb != in->probe_mb) || (in->probe_reps > 0 && o->probe_reps != in->probe_reps)) {
                        snprintf(b, sizeof b, "%d MiB in runs of %d copies, the steps before %d MiB in runs of %d", o->probe_mb, o->probe_reps, in->probe_mb, in->probe_reps);
                        out_set(o, BSV_NOVERDICT, "probe-changed", "the test passed, but its bandwidth probe was not the same as before (%s), so the bandwidths cannot be compared", b);
                        return;
                    }
                    /* a step must beat the best step before by MORE than the noise (3.0 phase 9 triple check: any rise passed) */
                    o->need_pct = bs_bw_need_pct(in->best_value, in->value);
                    if (in->best_bw > 0 && !(o->bw - in->best_bw > in->best_bw * o->need_pct / 100.0 * (1.0 + 1e-9))) {   /* (a hair of rounding: exactly the needed rise is not more) */
                        int fell = o->bw < in->best_bw * (100 - BS_BW_NOISE_PCT) / 100.0;
                        o->verdict = BSV_FAIL;
                        o->failure = fell ? "bandwidth-fell" : "bandwidth-flat";
                        snprintf(o->detail, sizeof o->detail, "no wrong values, but the bandwidth %s: %.1f GB/s against %.1f GB/s at the best step before (%+.2f %%; "
                                 "a faster step needs more than +%.2f %%). The memory is past its useful point: it re-sends data that arrived wrong "
                                 "instead of getting faster", fell ? "fell" : "stopped rising", o->bw, in->best_bw,
                                 100.0 * (o->bw - in->best_bw) / in->best_bw, o->need_pct);
                        return;
                    }
                }
                if (in->speed_rule == BS_SPEED_DROP && in->prev_gflops > 0 && o->gflops < in->prev_gflops * (100 - pct) / 100.0) {
                    o->verdict = BSV_FAIL;
                    o->failure = "speed-drop";
                    snprintf(o->detail, sizeof o->detail, "no wrong results, but the speed fell to %.1f GFLOPS from %.1f at the step before (more than %d %% "
                             "lower): the card is past its useful point (it stretches its clock or throttles)", o->gflops, in->prev_gflops, pct);
                    return;
                }
                if (in->speed_rule == BS_SPEED_DROP && in->best_gflops > 0 && o->gflops < in->best_gflops * (100 - 2 * pct) / 100.0) {
                    o->verdict = BSV_FAIL;
                    o->failure = "speed-drop";
                    snprintf(o->detail, sizeof o->detail, "no wrong results, but the speed fell to %.1f GFLOPS from %.1f at the fastest step so far (more than "
                             "%d %% lower): the card is past its useful point (it stretches its clock or throttles)", o->gflops, in->best_gflops, 2 * pct);
                    return;
                }
            }
            o->verdict = BSV_PASS;
            return;
        }
        out_set(o, BSV_NOVERDICT, "setup-error", "the test ended without a result that says it passed", NULL);
        return;
    }
    {
        char b[24];
        snprintf(b, sizeof b, "%d", ex);
        out_set(o, BSV_NOVERDICT, "setup-error", ex == 2 ? "the test did not accept its options (exit 2)" : "the test ended with exit code %s", b);
    }
}

int bs_svc_restarted(long last_resets, long last_seen, const char *last_id, long resets, long seen, const char *id)
{
    if (last_resets < 0) return 0;   /* no earlier read: the baseline */
    if (resets < last_resets) return 1;
    if (seen >= 0 && last_seen >= 0 && seen < last_seen) return 1;
    return last_id && id && last_id[0] && id[0] && strcmp(last_id, id) != 0;
}

int bs_reset_events(const char *answer, const char *pci, double since_boot_s, int *mine, int *others, int *kept)
{
    const char *ev, *e;
    int i;
    *mine = *others = *kept = 0;
    if (!answer || !tj_true(tj_key(answer, "ok")) || !(ev = tj_key(tj_key(answer, "result"), "events"))) return -1;
    for (i = 0; i < TJ_MAX_ELEMS && (e = tj_at(ev, i)); i++) {   /* (bounded: 3.0 phase 10 triple check) */
        char kind[24] = "", p2[20] = "";
        double b = 0;
        const char *bv = tj_key(e, "boot_s");
        (*kept)++;
        if (bv) tj_decimal(tj_ws(bv), &b);
        if (b < since_boot_s) continue;   /* before the window (the request takes whole seconds: the rest of that second) */
        tj_text(tj_key(e, "kind"), kind, sizeof kind);
        tj_text(tj_key(e, "pci"), p2, sizeof p2);
        if (!p2[0] || !strcmp(kind, "events-lost") || (pci && !strcasecmp(p2, pci))) (*mine)++;   /* no card named: every card's */
        else (*others)++;
    }
    return 0;
}

void bs_svc_pin(long seen, int bad, int m, int o, int kept, int kept_max, int one_gpu, int *mine, int *others, int *unclear, int *pinned)
{
    *mine = *others = *unclear = *pinned = 0;
    if (seen <= 0) return;
    if (!bad && m) { *mine = m; return; }
    if (bad || kept >= kept_max || o < seen) {
        if (one_gpu) { *mine = (int)seen; *pinned = 1; } else *unclear = (int)seen;
        return;
    }
    *others = o;
}

int bs_suggest(const bs_cfg *c, const bs_bounds *b, int have_good, int last_good, int *out, char *why, size_t n)
{
    const bs_axis *a = &bs_axes[c->axis >= 0 && c->axis < BS_AX_N ? c->axis : 0];
    int s;
    *out = BS_NONE;
    if (n) why[0] = 0;
    if (a->judge == BSJ_TABLE) { snprintf(why, n, "this search suggests a row of its table, not a value with a margin"); return 0; }
    if (!have_good) { snprintf(why, n, "no step passed, so there is nothing to suggest"); return 0; }
    if (a->judge == BSJ_BANDWIDTH) {
        /* one step below the step with the best bandwidth (design 4.6), a value that ran and passed - and never the start:
           the card is on it already */
        if (c->step <= 0 || last_good == BS_NONE || c->start == BS_NONE) { snprintf(why, n, "no step passed, so there is nothing to suggest"); return 0; }
        s = last_good - c->step;
        if (s <= c->start) {
            snprintf(why, n, "the best bandwidth was at %d %s; one step below it (%d %s) is not above the start (%d %s), so no higher memory clock "
                     "is suggested", last_good, a->unit, s, a->unit, c->start, a->unit);
            return 0;
        }
        *out = s;
        return 1;
    }
    s = last_good - a->dir * c->margin;                         /* the margin, back toward factory */
    if (past(a, a->neutral, s)) s = a->neutral;                 /* never past 0 mV the other way (no overvolt) */
    /* never past the suggested floor; past the suggested cap only when the user typed the number at this search's pause */
    if (b->suggest_floor != BS_NONE && past(a, s, b->suggest_floor) && !(a->pause && c->past_ok)) s = b->suggest_floor;
    if (s == a->neutral) {
        snprintf(why, n, "the %s value that passed (%+d %s) with the %d %s safety margin leaves no %s to suggest", a->far_word, last_good, a->unit,
                 c->margin, a->unit, a->dir < 0 ? "undervolt" : "overclock");
        return 0;
    }
    *out = s;
    return 1;
}

int bs_table_suggest(const bs_row *r, int n, int share_pct, int *idx, char *why, size_t wn)
{
    int i, best = -1, kept = 0;
    double base, be;
    *idx = -1;
    if (wn) why[0] = 0;
    if (share_pct < 50 || share_pct > 100) share_pct = BS_DEF_SHARE_PCT;
    if (n < 2) { snprintf(why, wn, "fewer than two rows passed, so there is nothing to compare"); return 0; }
    if (!(r[0].gflops > 0) || !(r[0].watts > 0)) { snprintf(why, wn, "the first row has no speed or no power draw to compare with"); return 0; }
    base = r[0].gflops / r[0].watts;
    be = base;
    for (i = 1; i < n; i++) {
        double e;
        if (r[i].value >= r[0].value || !(r[i].gflops > 0) || !(r[i].watts > 0)) continue;   /* only lower limits, only whole rows */
        if (r[i].gflops < r[0].gflops * share_pct / 100.0) continue;                           /* too slow: below the share to keep */
        kept++;
        e = r[i].gflops / r[i].watts;
        if (e > be) { be = e; best = i; }   /* strictly better; of two equal rows the higher limit (the earlier, faster row) */
    }
    if (best < 0) {
        if (!kept) snprintf(why, wn, "no lower power limit kept %d %% of the speed at %d W", share_pct, r[0].value);
        else snprintf(why, wn, "no lower power limit did more work per watt than %d W while keeping %d %% of its speed", r[0].value, share_pct);
        return 0;
    }
    *idx = best;
    return 1;
}

int bs_typed_is(const char *typed, int v)
{
    char want[16], t[16];
    size_t a = 0, e;
    if (!typed) return 0;
    snprintf(want, sizeof want, "%d", v);
    while (typed[a] == ' ' || typed[a] == '\t') a++;
    e = strlen(typed);
    while (e > a && (typed[e - 1] == ' ' || typed[e - 1] == '\t' || typed[e - 1] == '\n' || typed[e - 1] == '\r')) e--;
    if (e - a == 0 || e - a >= sizeof t) return 0;
    memcpy(t, typed + a, e - a);
    t[e - a] = 0;
    if (!strcmp(t, want)) return 1;
    return t[0] == '+' && !strcmp(t + 1, want);
}

int bs_answer_parse(const char *text, const char *run, char *typed, size_t n)
{
    char fm[40] = "", r[80] = "";
    if (n) typed[0] = 0;
    if (!text || !run || !run[0] || strlen(text) > 512 || *tj_ws(text) != '{' || !tj_skip(text, 0)) return BS_ANSWER_NONE;
    if (!tj_text(tj_key(text, "format"), fm, sizeof fm) || strcmp(fm, "srs-burner-answer")) return BS_ANSWER_NONE;
    if (!tj_text(tj_key(text, "run"), r, sizeof r) || strcmp(r, run)) return BS_ANSWER_NONE;
    if (tj_true(tj_key(text, "decline"))) return BS_ANSWER_DECLINE;
    if (!tj_text(tj_key(text, "typed"), typed, n)) { if (n) typed[0] = 0; return BS_ANSWER_NONE; }
    return BS_ANSWER_TYPED;
}

int bs_ras_parse(const char *t, long long *sum)
{
    static const char *const k[] = { "ue:", "ce:", "de:" };
    long long tot = 0;
    int seen[3] = { 0, 0, 0 }, i;
    const char *p = t;
    *sum = 0;
    if (!t || strlen(t) > 4096) return 0;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        for (i = 0; i < 3; i++) {
            if (l > 3 && !strncmp(p, k[i], 3)) {
                const char *q = p + 3;
                long long v = 0;
                int d = 0;
                while (q < p + l && *q == ' ') q++;
                while (q < p + l && *q >= '0' && *q <= '9' && d < 16) { v = v * 10 + (*q - '0'); q++; d++; }
                if (!d || q != p + l || seen[i]) return 0;   /* not a plain count, or twice: not a file SRS knows */
                seen[i] = 1;
                tot += v;
            }
        }
        if (!e) break;
        p = e + 1;
    }
    if (!seen[0] || !seen[1]) return 0;   /* "Query currently inaccessible", or anything else */
    *sum = tot;
    return 1;
}

void bs_ras_start(bs_ras *t, int ok, long long sum)
{
    t->state = ok ? 1 : 0;
    t->last = ok ? sum : 0;
}

int bs_ras_next(bs_ras *t, int ok, long long sum, const char **why)
{
    *why = NULL;
    if (!ok) {
        if (t->state != 1) return BS_RAS_SAME;   /* never readable in this search (no counters, or not now): not judged */
        *why = "the card's memory error counters (ras/umc_err_count) could be read before, and now they cannot";
        return BS_RAS_UNCLEAR;
    }
    if (t->state != 1) {
        t->state = 1;
        t->last = sum;
        *why = "the card's memory error counters (ras/umc_err_count) became readable in the middle of the search, so what they counted "
               "before is not known";
        return BS_RAS_UNCLEAR;
    }
    if (sum > t->last) { t->last = sum; return BS_RAS_ROSE; }
    if (sum < t->last) {
        t->last = sum;
        *why = "the card's memory error counters (ras/umc_err_count) went down (they were reset), so a rise cannot be told";
        return BS_RAS_UNCLEAR;
    }
    return BS_RAS_SAME;
}

/* ---------------------------------------------------------------- the event lines */
static const char *const ev_names[] = { "", "search_start", "step_start", "sample", "step_result", "quiet_wait", "step_back",
                                        "final_check", "final_result", "note", "search_end", "session_end", "pause", "pause_end" };

static int num_or(const char *v, int dflt) { int x; return tj_num(v, &x) ? x : dflt; }

int bs_event_parse(const char *line, bs_event *e)
{
    char k[24] = "", vd[16] = "";
    size_t i;
    memset(e, 0, sizeof *e);
    e->partial = BS_NONE;
    e->value = e->hot_c = e->power_w = e->clock_mhz = e->suggestion = e->last_good = e->start_value = e->end_value = BS_NONE;
    e->verdict = -1;
    e->gflops = e->step_t_s = -1;
    if (!line || strlen(line) > 16384 || *tj_ws(line) != '{' || !tj_skip(line, 0)) return 0;
    if (!tj_text(tj_key(line, "event"), k, sizeof k)) return 0;
    for (i = 1; i < sizeof ev_names / sizeof ev_names[0]; i++) if (!strcmp(k, ev_names[i])) e->kind = (int)i;
    if (e->kind == BSE_UNKNOWN) return 0;
    e->value = num_or(tj_key(line, "value"), BS_NONE);
    e->index = num_or(tj_key(line, "index"), 0);
    e->total = num_or(tj_key(line, "total"), 0);
    e->seconds = num_or(tj_key(line, "seconds"), 0);
    e->t_s = num_d(tj_key(line, "t_s"));
    e->step_t_s = num_d(tj_key(line, "step_t_s"));
    e->gflops = num_d(tj_key(line, "gflops"));
    e->hot_c = num_or(tj_key(line, "hot_c"), BS_NONE);
    e->power_w = num_or(tj_key(line, "power_w"), BS_NONE);
    e->clock_mhz = num_or(tj_key(line, "clock_mhz"), BS_NONE);
    e->errors = num_l(tj_key(line, "errors"));
    if (tj_text(tj_key(line, "verdict"), vd, sizeof vd))
        e->verdict = !strcmp(vd, "pass") ? BSV_PASS : !strcmp(vd, "fail") ? BSV_FAIL : !strcmp(vd, "limit") ? BSV_LIMIT : BSV_NOVERDICT;
    tj_text(tj_key(line, "failure"), e->failure, sizeof e->failure);
    tj_text(tj_key(line, "detail"), e->detail, sizeof e->detail);
    tj_text(tj_key(line, "text"), e->text, sizeof e->text);
    e->safe_return = tj_true(tj_key(line, "safe_return"));   /* (3.1.0) */
    tj_text(tj_key(line, "safe_text"), e->safe_text, sizeof e->safe_text);
    if (tj_num(tj_key(line, "suggestion"), &e->suggestion)) e->have_suggestion = 1; else e->suggestion = BS_NONE;
    if (tj_num(tj_key(line, "last_good"), &e->last_good)) e->have_good = 1; else e->last_good = BS_NONE;
    e->checked = tj_true(tj_key(line, "checked"));
    e->returned = tj_true(tj_key(line, "returned"));
    e->start_value = num_or(tj_key(line, "start_value"), BS_NONE);
    e->end_value = num_or(tj_key(line, "end_value"), BS_NONE);
    if (e->kind == BSE_START && e->start_value == BS_NONE) e->start_value = num_or(tj_key(line, "now"), BS_NONE);   /* (3.1.0: the page's header) */
    e->final_load_s = num_or(tj_key(line, "final_load_s"), 0);
    e->final_pause_s = num_or(tj_key(line, "final_pause_s"), 0);
    e->pulse_on_s = num_or(tj_key(line, "pulse_on_s"), 0);   /* (4.2.1) */
    e->pulse_off_s = num_or(tj_key(line, "pulse_off_s"), 0);
    e->final_passed = num_or(tj_key(line, "final_passed"), 0);
    e->final_total = num_or(tj_key(line, "final_total"), 0);
    tj_text(tj_key(line, "final_check_end"), e->final_end, sizeof e->final_end);   /* (3.1.0) */
    tj_text(tj_key(line, "run"), e->run, sizeof e->run);
    tj_text(tj_key(line, "card"), e->card, sizeof e->card);
    tj_text(tj_key(line, "ending"), e->ending, sizeof e->ending);
    tj_text(tj_key(line, "card_session"), e->card_session, sizeof e->card_session);
    e->ok = tj_true(tj_key(line, "ok"));
    e->skipped = tj_true(tj_key(line, "skipped"));
    e->service_gone = tj_true(tj_key(line, "service_gone"));
    if (tj_num(tj_key(line, "partial_suggestion"), &e->partial)) e->have_partial = 1; else e->partial = BS_NONE;
    tj_text(tj_key(line, "kind"), e->search, sizeof e->search);
    e->to = num_or(tj_key(line, "to"), BS_NONE);
    e->cap = num_or(tj_key(line, "cap"), BS_NONE);
    e->wait_s = num_or(tj_key(line, "wait_s"), 0);
    e->confirmed = tj_true(tj_key(line, "confirmed"));
    e->watts = num_d(tj_key(line, "watts"));
    e->past_cap = tj_true(tj_key(line, "past_cap"));
    e->bw = num_d(tj_key(line, "bandwidth_gbs"));
    if (!(e->bw > 0 && e->bw <= BS_BW_MAX_GBS)) e->bw = -1;
    return 1;
}

int bs_record_parse(const char *t, bs_record *r)
{
    const char *p, *c;
    memset(r, 0, sizeof *r);
    r->last_good = r->suggestion = r->last_value = BS_NONE;
    if (!t || *tj_ws(t) != '{' || !tj_skip(t, 0)) return 0;
    if (!tj_text(tj_key(t, "format"), r->kind, sizeof r->kind) || strcmp(r->kind, "srs-burner-run")) return 0;
    r->kind[0] = 0;
    tj_text(tj_key(t, "run"), r->run, sizeof r->run);
    tj_text(tj_key(t, "kind"), r->kind, sizeof r->kind);
    tj_text(tj_key(t, "started"), r->started, sizeof r->started);
    c = tj_key(t, "card");
    tj_text(tj_key(c, "pci"), r->card, sizeof r->card);
    tj_text(tj_key(c, "name"), r->name, sizeof r->name);
    p = tj_key(t, "plan");
    r->start = num_or(tj_key(p, "start"), BS_NONE);
    r->stop = num_or(tj_key(p, "stop"), BS_NONE);
    r->step = num_or(tj_key(p, "step"), 0);
    r->seconds = num_or(tj_key(p, "seconds"), 0);
    r->steps_done = num_or(tj_key(t, "steps_done"), 0);
    if (tj_num(tj_key(t, "last_good"), &r->last_good)) r->have_good = 1; else r->last_good = BS_NONE;
    if (tj_num(tj_key(t, "suggestion"), &r->suggestion)) r->have_suggestion = 1; else r->suggestion = BS_NONE;
    r->checked = tj_true(tj_key(t, "checked"));
    if (tj_num(tj_key(t, "partial_suggestion"), &r->partial)) r->have_partial = 1; else r->partial = BS_NONE;
    tj_text(tj_key(t, "ending"), r->ending, sizeof r->ending);
    tj_text(tj_key(t, "failure"), r->failure, sizeof r->failure);
    tj_text(tj_key(t, "summary"), r->summary, sizeof r->summary);
    r->past_cap = tj_true(tj_key(t, "past_cap_confirmed"));
    {   /* the plan's last value (the range in history: "290 .. 215 W", not the plan's stop 212) */
        const char *vs = tj_key(p, "values"), *e;
        int i, x;
        r->last_value = BS_NONE;
        for (i = 0; i < BS_MAX_STEPS && (e = tj_at(vs, i)); i++) if (tj_num(e, &x)) r->last_value = x;
    }
    if (!tj_num(tj_key(t, "first_fail"), &r->first_fail)) r->first_fail = BS_NONE;   /* (3.1.0) */
    r->pulse_on_s = num_or(tj_key(p, "pulse_on_s"), 0);   /* (4.2.1; an older record: steady) */
    r->pulse_off_s = num_or(tj_key(p, "pulse_off_s"), 0);
    if (!bpl_ok(r->pulse_on_s, r->pulse_off_s)) r->pulse_on_s = r->pulse_off_s = 0;
    return r->run[0] != 0;
}

void bs_vf_add(bs_vf *v, double clock_mhz, double mv)
{
    int b;
    if (!v || !isfinite(clock_mhz) || !isfinite(mv) || clock_mhz < BS_VF_MIN_MHZ || mv < 100 || mv > 2000) return;
    b = (int)(clock_mhz / BS_VF_BIN_MHZ);
    if (b < 0 || b >= BS_VF_BINS) return;
    v->n[b]++;
    v->sum[b] += mv;
    v->total++;
}

const char *bs_vf_word(int r)
{
    return r == BS_VF_LOWER ? "lower" : r == BS_VF_NOT_LOWER ? "not-lower" : r == BS_VF_UNCLEAR ? "unclear" : "cannot-compare";
}

int bs_vf_compare(const bs_vf *base, const bs_vf *step, int offset_mv, double *diff_mv, char *out, size_t n)
{
    double wsum = 0, dsum = 0, d;
    int b, m = 0;
    if (diff_mv) *diff_mv = 0;
    if (!base) {
        snprintf(out, n, "SRS cannot tell from the readings whether the undervolt took effect: the search did not begin at 0 mV, so there "
                 "is no measurement of the same load without an offset to compare with (the file always shows the value SRS wrote)");
        return BS_VF_CANNOT;
    }
    if (!step || !base->total || !step->total) {
        snprintf(out, n, "SRS cannot tell from the readings whether the undervolt took effect: the card reports no core voltage under load "
                 "(hwmon in0_input), so only the file's value is known, and the file shows what SRS wrote either way");
        return BS_VF_CANNOT;
    }
    for (b = 0; b < BS_VF_BINS; b++)
        if (base->n[b] >= 2 && step->n[b] >= 2) {
            int w = base->n[b] < step->n[b] ? base->n[b] : step->n[b];
            dsum += w * (step->sum[b] / step->n[b] - base->sum[b] / base->n[b]);
            wsum += w;
            m += w;
        }
    if (m < BS_VF_MIN_SAMPLES) {
        snprintf(out, n, "SRS cannot tell from the readings whether the undervolt took effect: the core clock under load was not the same "
                 "as at 0 mV often enough to compare the voltage at the same clock (a card held by its power limit runs a higher clock "
                 "with an undervolt instead)");
        return BS_VF_CANNOT;
    }
    d = dsum / wsum;
    if (diff_mv) *diff_mv = d;
    if (offset_mv > -BS_VF_MIN_OFFSET_MV) {
        snprintf(out, n, "SRS cannot tell from the readings whether an offset of %d mV took effect: it is smaller than the voltage reading "
                 "varies (measured %+.0f mV against 0 mV at the same clock)", offset_mv, d);
        return BS_VF_CANNOT;
    }
    if (d <= offset_mv * 0.5) {
        snprintf(out, n, "the undervolt took effect: under the same load and at the same core clock the card measured %.0f mV less than at "
                 "0 mV (offset %d mV)", -d, offset_mv);
        return BS_VF_LOWER;
    }
    if (d >= offset_mv * 0.2) {
        snprintf(out, n, "the undervolt may NOT be active: under the same load and at the same core clock the card measured about the same "
                 "voltage as at 0 mV (%+.0f mV; offset %d mV), although the file shows the offset. On Linux before 7.3.9 a power-limit "
                 "change after the commit could drop it silently; a newer kernel, or Go back to factory settings and set it again, fixes "
                 "that", d, offset_mv);
        return BS_VF_NOT_LOWER;
    }
    snprintf(out, n, "unclear whether the whole undervolt took effect: at the same core clock the card measured %.0f mV less than at 0 mV, "
             "less than half of the %d mV offset", -d, offset_mv);
    return BS_VF_UNCLEAR;
}

void bs_load_text(const bs_cfg *c, char *out, size_t n)
{
    if (!n) return;
    if (c->pulse_on_s > 0 && c->pulse_off_s > 0) {
        int ch = bpl_changes(c->seconds, c->pulse_on_s, c->pulse_off_s) + 1;
        snprintf(out, n, "load: pulsed - %d s of full load, then %d s idle, again and again: about %d sudden change%s from idle to full "
                 "load in each %d s step (the step's time includes the idle parts)%s", c->pulse_on_s, c->pulse_off_s, ch, ch == 1 ? "" : "s",
                 c->seconds, c->final_s ? "; each load of the final check is pulsed the same way" : "");
    } else snprintf(out, n, "load: steady - full load for the whole step");
}

int bs_failure_unstable(const char *f)
{
    static const char *const k[] = { "compute-errors", "kernel-reset", "service-reset", "no-answer", "device-lost", "runtime-error",
                                     "timeout", "crash", "card-gone", "stuck", "vram-errors", "memory-errors", NULL };
    int i;
    for (i = 0; f && k[i]; i++) if (!strcmp(f, k[i])) return 1;
    return 0;
}

int bs_value_unsafe(int axis, int v, int bad)
{
    if (v == BS_NONE || bad == BS_NONE || v == BS_UNKNOWN || bad == BS_UNKNOWN) return 0;
    if (axis == BS_AX_VOLTAGE) return v <= bad;
    if (axis == BS_AX_CLOCK || axis == BS_AX_VRAM) return v >= bad;
    return 0;
}

/* ---------------------------------------------------------------- the warning before a search (window and command line) */
static const struct { const char *head, *text; } warn_pars[] = {
    { "This search can crash the PC or the graphics driver.",
      "It is meant to find the point where your card stops working correctly, so it will usually get there. When it does, "
      "the screen can freeze or go black, the graphics driver can reset, programs and games can crash, the PC can restart "
      "or lock up, and unsaved work can be lost. Save your work and close other programs before you start." },
    { "Full load for a long time.",
      "Every step loads the card fully with GPU Burnin: high power draw, heat and fan noise for the whole search. A weak "
      "power supply or poor cooling can make the PC shut down." },
    { "Damage.",
      "An undervolt by itself rarely harms hardware, but a card that clocks higher at the same power limit runs its power "
      "stages and cables just as hard, and crashes and hard resets are not free of risk for your data and your system." },
    { "Warranty.", "Running the card outside its factory settings is at your own risk." },
    { "Your decision and your responsibility.",
      "SRS stops at the first failure and keeps a safety margin, but no test proves that a value is stable in every "
      "program or game." },
    { "How it is undone.",
      "The search ends on the values the card had when it began. If SRS itself dies, SRS's GPU service puts those values "
      "back after a quiet wait. If the screen freezes and does not come back, hold the power button: the card starts at "
      "factory settings (or LACT's), SRS applies nothing unchecked at start-up, and the next search stops above the step "
      "that was running." },
};

/* "Find a safe overclock": the same weight as the undervolt's warning, and its own risks */
static const struct { const char *head, *text; } warn_oc[] = {
    { "This search can crash the PC or the graphics driver.",
      "It raises the card's clock step by step until the card stops working correctly or stops getting faster, so it will "
      "usually reach that point. When it does, the screen can freeze or go black, the graphics driver can reset, programs "
      "and games can crash, the PC can restart or lock up, and unsaved work can be lost. Save your work and close other "
      "programs before you start." },
    { "Full load for a long time.",
      "Every step loads the card fully with GPU Burnin: high power draw, heat and fan noise for the whole search. A weak "
      "power supply or poor cooling can make the PC shut down." },
    { "Damage.",
      "Overclocking runs the card outside what its maker tested. It can shorten the life of the card, and repeated crashes "
      "and hard resets are not free of risk for your hardware, your data and your system. This search changes ONLY the "
      "clock offset: it never raises the power limit and never raises the voltage, and SRS never suggests more power." },
    { "Warranty.", "Overclocking can void the card's warranty. Running the card outside its factory settings is at your own risk." },
    { "The suggested cap.",
      "The search pauses before the first value above the suggested cap (+500 MHz) and goes on only if you then type the "
      "number it shows. Without that it ends there. Clock offsets above the cap have frozen and reset cards in testing." },
    { "Your decision and your responsibility.",
      "SRS stops at the first failure, stops when the card gets slower instead of faster, and keeps a safety margin, but "
      "no test proves that a value is stable in every program or game." },
    { "How it is undone.",
      "The search ends on the values the card had when it began. If SRS itself dies, SRS's GPU service puts those values "
      "back after a quiet wait. If the screen freezes and does not come back, hold the power button: the card starts at "
      "factory settings (or LACT's), SRS applies nothing unchecked at start-up, and the next search stops below the step "
      "that was running." },
};
/* "Find best efficiency": it only lowers the power limit, but it is still a long full-load test */
static const struct { const char *head, *text; } warn_eff[] = {
    { "This search only LOWERS the power limit.",
      "It tests a few power limits at or below both the limit the card has now and its factory limit, and never a higher one. There is one exception: if the card's limit is now above factory, and you chose to start there and typed the number, the search goes down from that start. It never goes above the limit the card has now. SRS never suggests more power than factory. A "
      "lower power limit makes the card slower, not less stable." },
    { "Full load for a long time.",
      "Every row loads the card fully with GPU Burnin: high power draw, heat and fan noise for the whole search. A weak "
      "power supply or poor cooling can make the PC shut down. Save your work and close other programs before you start." },
    { "It can still crash.",
      "If the card is not stable as it is set now (an undervolt or a clock offset somebody set before), a full load can "
      "show that: the screen can freeze, the graphics driver can reset, the PC can lock up, and unsaved work can be lost. "
      "The search then ends and suggests nothing." },
    { "Warranty.", "Running the card outside its factory settings is at your own risk." },
    { "Your decision and your responsibility.",
      "The table shows what SRS measured with one test; other programs and games can behave differently." },
    { "How it is undone.",
      "The search ends on the values the card had when it began. If SRS itself dies, SRS's GPU service puts those values "
      "back after a quiet wait. If the screen freezes and does not come back, hold the power button: the card starts at "
      "factory settings (or LACT's), and SRS applies nothing unchecked at start-up." },
};

/* "Find best VRAM speed": the same weight as the other searches, and its own risks */
static const struct { const char *head, *text; } warn_vram[] = {
    { "This search can crash the PC or the graphics driver.",
      "It raises the card's memory clock step by step until the video memory returns a wrong value, stops getting faster, or "
      "the card stops working correctly, so it will usually reach that point. When it does, the screen can freeze, flicker "
      "or show coloured blocks, the graphics driver can reset, programs and games can crash, the PC can restart or lock up, "
      "and unsaved work can be lost. Changing the VRAM speed can freeze the whole PC on some cards even at a speed the memory "
      "handles, because the card retrains its memory while the screen is on: every change, the first one too. The search "
      "starts at the card's memory clock now and only goes up. Save your work and close other programs before you start." },
    { "Silent errors.",
      "Video memory clocked too fast can give wrong data without any error message: wrong results in programs, broken "
      "pictures, damaged files that a program writes. Graphics memory re-sends data that arrived wrong, which hides the "
      "errors and costs speed; SRS therefore also stops when the speed stops rising, but no test proves that a memory clock "
      "is free of errors in every program." },
    { "Full load for a long time.",
      "Every step fills most of the free video memory with GPU Burnin's VRAM pattern and reads it back for the whole step: "
      "high load, heat on the memory chips and fan noise. Other programs that need video memory meanwhile, the desktop "
      "too, can become slow, stutter or fail. A weak power supply or poor cooling can make the PC shut down. The "
      "temperature limit watches the hotspot (or edge) and, when the card has one, the memory's own sensor." },
    { "Damage.",
      "A raised memory clock runs the memory outside what its maker tested. It can shorten the life of the card, and "
      "repeated crashes and hard resets are not free of risk for your hardware, your data and your system. This search "
      "changes ONLY the memory clock, within the driver's range: it never raises the power limit, never changes the voltage "
      "or the core clock, and does not touch the memory timings." },
    { "Warranty.", "Overclocking the memory can void the card's warranty. Running the card outside its factory settings is at your own risk." },
    { "Your decision and your responsibility.",
      "SRS stops at the first wrong value and when the bandwidth stops rising (a step must be clearly faster than the best "
      "before it), and suggests one step below the best, but no test proves that a memory clock is stable in every program "
      "or game." },
    { "How it is undone.",
      "The search ends on the values the card had when it began. If SRS itself dies, SRS's GPU service puts those values "
      "back after a quiet wait. If the screen freezes and does not come back, hold the power button: the card starts at "
      "factory settings (or LACT's), SRS applies nothing unchecked at start-up, and the next search stops below the step "
      "that was running." },
};

const char *bs_warning_par(int axis, int i, const char **head)
{
#define PICK(t) do { if (i < 0 || (size_t)i >= sizeof t / sizeof t[0]) return NULL; if (head) *head = t[i].head; return t[i].text; } while (0)
    if (axis == BS_AX_CLOCK) PICK(warn_oc);
    if (axis == BS_AX_POWER) PICK(warn_eff);
    if (axis == BS_AX_VRAM) PICK(warn_vram);
    PICK(warn_pars);
#undef PICK
}
