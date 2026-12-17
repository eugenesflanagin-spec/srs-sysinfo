/* burner_search.h - SRS Burner's searches, the part that decides (no I/O, no globals, no allocation): the axis a
 * search changes, the values it tests, how a finished step is judged, the value it suggests, and the event lines the
 * search runner writes and the window reads back. The runner that does the work is gpu_tune_run.c.
 *
 * One engine, several axes (design 4.6). An axis is a row of bs_axes[]: which value it changes, which way, its step,
 * its margin, how its steps are judged and which way the suggestion steps back. Three axes are built:
 *   - the voltage offset ("Find a safe undervolt", SRS 3.0 phase 6), judged by errors (BSJ_ERRORS);
 *   - the core clock offset ("Find a safe overclock", phase 8), BSJ_SPEED_DROP: every rule of BSJ_ERRORS, and a step
 *     that passes but is slower than the step before it (more than drop_pct, default 2 %; or twice that below the
 *     fastest step so far) fails with "speed-drop": the card is past its useful point (it stretches its clock or
 *     throttles). The search PAUSES before the first value past the suggested cap (+500 MHz) and goes on only when the
 *     user types the search's last value then (the runner asks; never before the search, never by --yes); only then
 *     may a suggestion lie above the cap (bs_cfg.past_ok);
 *   - the power limit ("Find best efficiency", phase 8), BSJ_TABLE: not a failure search but a table. Every value is
 *     at or BELOW the lower of the card's present power limit and its factory limit (bs_bounds.origin) - the search
 *     never raises the power limit - every row runs, and the suggestion is the row that did the most work per watt
 *     while keeping share_pct (default 90 %) of the first row's speed (bs_table_suggest). A failure in a row means
 *     the card is not stable as it is: nothing is suggested. 3.1.0 (the owner's hands-on test): when the card's
 *     present limit is ABOVE its factory limit, the table may start above factory - at most at the present limit,
 *     never above the driver's highest - but only when the user typed the start value to confirm it (bs_cfg.above_ok:
 *     the window's Start dialog, the command line's --confirm start=W). It still only goes DOWN from its start, and
 *     the suggestion is still a row below factory. A Quick tune Test of one power limit is a table of one row
 *     (bs_cfg.one_row): it measures, and suggests nothing.
 *   - the highest memory clock ("Find best VRAM speed", phase 9), BSJ_BANDWIDTH: each step runs GPU Burnin's checked VRAM
 *     pattern load (every value read back from video memory is compared: one wrong value fails the step, like the
 *     other checked loads) followed by a bandwidth probe (several short checked copies, the median). Graphics memory
 *     checks its data on the wire and silently re-sends what arrived wrong (EDC), so memory clocked too fast often
 *     shows NO wrong values - it just gets slower. A step that passes with no wrong values but whose bandwidth is not
 *     higher than the best step before it FAILS ("bandwidth-flat" / "bandwidth-fell"): the memory stopped getting
 *     faster. The search starts at the memory clock the card has now (SRS cannot read the factory value) - 3.1.0:
 *     always there, never below it (bs_check refuses another start; the first step measures the card as it is, with no
 *     write) - only goes up, never past the driver's highest, and suggests ONE STEP below the step with the best bandwidth - never the
 *     start itself. It changes only the memory clock: never the power limit, the voltage or the core clock.
 *
 * The search rules kept here (owner's rules, never loosened):
 *   - the deepest value a search tests is the undervolt floor of SRS's GPU service (default -110 mV), never deeper than
 *     the driver's own range, and by default never deeper than the suggested floor (-110 mV): a deeper search needs
 *     the floor moved by the administrator (srs-burnerd --set-limit, with its strong warning) AND the value typed
 *     again for this search (bs_check's deep_ok);
 *   - a step that never finished (the marker of an earlier search: the PC locked up or restarted) makes every later
 *     search stop one step above it;
 *   - the first failure ends the search; a step the service refuses because of a limit is a limit, not a failure; a
 *     step that ended without a verdict (temperature limit, stopped, could not start) ends the search without any
 *     suggestion;
 *   - the suggestion keeps a margin (default 20 mV shallower than the deepest step that passed) and is never deeper
 *     than the suggested floor (-110 mV) nor above 0 mV (no overvolt).
 *
 * Based on Tux Burner's AMD Auto-UV ladder (auto_uv/amd_sweep.py: plan_ladder, classify_srs_exit, tier_plans and the
 * rung marker; Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek; both GPL-3.0-or-later),
 * rewritten in C. Changes from it: an axis table instead of one voltage ladder; the floor of the search is the
 * service's (Tux Burner: its own app floor and -150 mV); SRS's GPU service's reset watch and the runner's own kernel
 * log, a step deadline and a vanished card are judged too; a no-verdict ending gives no suggestion; a step that never
 * finished is kept until the user forgets it (Tux Burner forgot it at the end of the next ladder); one suggestion with
 * its margin instead of three tiers (tiers are a profile label in SRS, phase 7).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_SEARCH_H
#define BURNER_SEARCH_H

#include <limits.h>
#include <stddef.h>

#define BS_NONE INT_MIN
#define BS_UNKNOWN (INT_MIN + 1)    /* a step that never finished at a value SRS cannot read (a damaged marker or note) */
#define BS_MAX_STEPS 128

/* how the steps of an axis are judged (later axes add theirs; see the head of this file) */
enum { BSJ_ERRORS = 1,              /* wrong results, resets, hangs, a lost card */
       BSJ_SPEED_DROP,              /* ... and a step that passes but is slower than the one before (the core clock) */
       BSJ_TABLE,                   /* every row runs; the best work per watt is suggested (the power limit) */
       BSJ_BANDWIDTH };             /* wrong values, resets, ... and a step whose bandwidth stopped rising (the memory clock) */

enum { BS_AX_VOLTAGE, BS_AX_CLOCK, BS_AX_POWER, BS_AX_VRAM, BS_AX_N };
typedef struct {
    const char *id;                 /* the command line's word: "undervolt" */
    const char *title;              /* "Find a safe undervolt" */
    const char *key;                /* the value's JSON name (as srs-burnerd's): "voltage_offset_mv" */
    const char *what, *unit;        /* "voltage offset", "mV" */
    int sign;                       /* shown with + / - */
    int dir;                        /* -1: every step is lower than the one before */
    int def_step, min_step, max_step;
    int def_margin, min_margin, max_margin;
    int neutral;                    /* the suggestion never goes past it the other way (0 mV: no overvolt). The power
                                       limit has no fixed one: bs_bounds.origin */
    int judge;                      /* BSJ_* */
    int pause;                      /* the search pauses before the first value past the suggested limit and asks */
    int note_max;                   /* a marker or note value further from 0 than this was not written by SRS */
    const char *far_word;           /* "deepest" / "highest" / "lowest": the far end of the search, in words */
    const char *edge_word;          /* whose limit that end is: "its undervolt floor" / "its clock ceiling" / ... */
} bs_axis;
extern const bs_axis bs_axes[BS_AX_N];
int bs_axis_find(const char *id);   /* -1 = no such axis */
/* a value of the axis as text, without its unit: "+25", "-110", "0" (an offset); "290" (the power limit) */
const char *bs_val(int axis, int v, char *b, size_t n);

#define BS_DEF_SECONDS 60           /* per step (design 7.x: 60 s) */
#define BS_DEF_FINAL_S 600          /* the final check, 10 minutes of load */
#define BS_DEF_FINAL_ON_S 60        /* ... in load / pause cycles */
#define BS_DEF_FINAL_OFF_S 15
#define BS_DEF_LIMIT_C 95           /* the step test's temperature limit (GPU Burnin's own default is 100 C) */
#define BS_QUIET_S 15               /* after a failure nothing is written until the reset watches were quiet this long */

typedef struct {
    int axis;                       /* BS_AX_* */
    int start, step, stop;          /* stop: the last value that may be tested (BS_NONE = the default, bs_check) */
    int seconds, margin;
    int final_s, final_on_s, final_off_s;   /* final_s 0 = no final check (the result is then "not checked") */
    int drop_pct;                   /* BSJ_SPEED_DROP: a step this much slower than the one before fails (1 .. 10 %, default 2) */
    int share_pct;                  /* BSJ_TABLE: the share of the first row's speed a suggestion must keep (50 .. 100, default 90) */
    int past_ok;                    /* a pausing axis: the user typed the last value at the pause of THIS search, so values
                                       (and a suggestion) past the suggested limit are allowed. Set by the runner only */
    int above_ok;                   /* 3.1.0, the power limit: the user typed the start value, so a start above the factory
                                       limit (up to the card's present limit, bs_bounds.now) is allowed. Set only by the
                                       caller that took the typed number (--confirm start=W, the window's Start dialog) */
    int one_row;                    /* 3.1.0, the power limit: a Quick tune Test of one value - a table of one row (start ==
                                       stop) is allowed; it measures that row and suggests nothing */
    int pulse_on_s, pulse_off_s;    /* 4.2.1, the undervolt only: a pulsed load (burner_pulse.h) - every load of the search
                                       (each step's test and each load of the final check) is pulse_on_s of full load, then
                                       pulse_off_s idle, again and again (gpu-burn --pulse); 0/0 = a steady load (default) */
} bs_cfg;
#define BS_DEF_DROP_PCT 2
#define BS_DEF_SHARE_PCT 90
#define BS_PAUSE_WAIT_S 600         /* how long a search waits at its pause for the typed number before it ends there */
/* "Find best VRAM speed": a bandwidth this much below the best step before is said as "fell", one within it as "flat"
   (both FAIL: the memory stopped getting faster), and the largest bandwidth believed (GB/s; 10^5 = 100 TB/s, about ten
   times today's fastest graphics memory) */
#define BS_BW_NOISE_PCT 1
#define BS_BW_MAX_GBS 1e5
#define BS_BW_MIN_GBS 0.01          /* ... and the smallest (10 MB/s: below it a "bandwidth" is a broken number, not a measurement) */
/* 3.0 phase 9 triple check: a step passes only when its bandwidth beats the best step before by MORE than this (percent),
   or by more than a quarter of the memory clock's own rise when that is more (bs_bw_need_pct): a rise inside the probe's
   noise is not "faster". A step whose whole clock rise is below twice this cannot show a rise, so bs_check refuses it */
#define BS_BW_MIN_GAIN_PCT 0.5
#define BS_VRAM_MIN_VALUES 3        /* the suggestion is one step below the best and never the start: fewer values cannot give one */

/* (3.0) the undervolt search's default last value and the edge past which its last value needs the typed value (the
   window's typed confirmation, the command line's --confirm to=MV): -110 mV, also when the administrator moved the floor
   (and with it the suggested floor) deeper. A search goes past it only when asked to */
#define BS_DEEP_CONFIRM_MV (-110)

/* what the card, the service and earlier searches allow */
typedef struct {
    int driver_lo, driver_hi;       /* the driver's own range (OD_RANGE) */
    int floor;                      /* SRS's GPU service's undervolt floor (its limits file; default -110 mV) */
    int suggest_floor;              /* the deepest value SRS suggests: -110 mV, or the administrator's floor when it was
                                       moved deeper (3.0, "follow the moved floor"; srs-burnerd reports it) */
    int crash;                      /* a step that never finished in an earlier search (BS_NONE = none; BS_UNKNOWN = at a
                                       value SRS cannot read: no search until it is forgotten) */
    int now;                        /* the card's value now (BS_NONE = not known) */
    int origin;                     /* the power limit: the lower of the card's present limit and its factory limit - no
                                       value above it is ever suggested, nor tested unless the user typed a start above
                                       factory (bs_cfg.above_ok: then up to now, the present limit). BS_NONE on the other axes (their
                                       neutral value is fixed). For the clock, floor is the service's clock ceiling and
                                       suggest_floor the suggested cap; for the power limit both are the driver's lowest;
                                       for the memory clock both are the driver's highest, and driver_lo is the higher of
                                       the driver's lowest and the card's lowest memory clock (OD_MCLK "0:") */
} bs_bounds;

void bs_cfg_default(bs_cfg *c, int axis);
/* "Find best efficiency": the default last row - the higher of the card's lowest power limit and half of its factory
   limit, never below 1 W (3.0 phase 8 triple check: a driver that reports a lowest limit of 0 W). factory BS_NONE or
   below 1 = not known: the lowest limit (at least 1 W) */
int bs_eff_floor(int lowest, int factory);
/* "Find best VRAM speed": the default step - the smallest one that can show a rise (bs_check refuses a step below 1 % of the
   start, twice BS_BW_MIN_GAIN_PCT), rounded up to 5 MHz, and never below the axis' 25 MHz: max(25, ceil(start / 100))
   rounded up to 5 (25 MHz up to 2500 MHz, 30 MHz at 2518 MHz). A start of 0 or less (or BS_NONE): 25. Never above 100 */
int bs_vram_def_step(int start);
/* ... and the smallest step bs_check takes at that start: ceil(start / 100) (1 % of it; 14 MHz at 1375, 26 MHz at 2518) */
int bs_vram_min_step(int start);
/* fills in c->stop when it is BS_NONE and checks every number against the axis and b. deep_ok: the user typed the
   stop value for a search past the suggested floor. 0 = fine; -1 = not allowed, why says why in plain words */
int bs_check(bs_cfg *c, const bs_bounds *b, int deep_ok, char *why, size_t n);
/* the values to test, the start first (most careful first). Returns the count (0 = none) */
int bs_plan(const bs_cfg *c, int *out, int max);

/* a finished step */
enum { BSV_PASS, BSV_FAIL,          /* unstable: the search ends, the suggestion steps back from the last good value */
       BSV_NOVERDICT,               /* the search ends without a suggestion (nothing is marked unstable) */
       BSV_LIMIT };                 /* the GPU service refused the value: a limit, as if the floor was reached */
typedef struct {
    int exit_code;                  /* the step test's exit code, -1 = none (it was ended by a signal or never ran) */
    int signal;                     /* > 0: ended by this signal (a crash, or the runner's kill after the deadline) */
    int timed_out;                  /* the runner ended it after its deadline (planned seconds + grace) */
    int stuck;                      /* it did not end even after SIGKILL (stuck in the graphics driver): a failure */
    int pause;                      /* not a test run: the final check's pause between two loads (exit_code 0, no json);
                                       judged by the same rules, and a pause with no finding passes */
    int card_gone;                  /* the card was gone from /sys during or after the step */
    int svc_resets;                 /* new resets SRS's GPU service saw for this card during the step (kernel device
                                       events; its lost events and resets it could not pin on a card count here too) */
    int svc_other;                  /* resets it saw only for another card (decision 7.s (c): no verdict, not a failure) */
    int svc_unclear;                /* resets SRS could not pin on a card (no answer, or the service's list was full): no verdict */
    int svc_restarted;              /* its reset count went down: the service restarted during the step (no verdict) */
    int svc_gone;                   /* the service stopped answering the connection (no verdict; nothing can put the card back) */
    int kmsg_events;                /* the runner's own kernel-log events for this card during the step */
    const char *kmsg_gap;           /* NULL, or why the runner's kernel-log reader missed lines during the step (the log
                                       overran it, a read error): a reset may be among them, so no verdict ("kernel-log-gap";
                                       3.0 Codex review run 3 F8) */
    int stopped;                    /* the user stopped the search */
    int session_lost;               /* SRS's GPU service ended the search's tuning session (it then returns by itself) */
    int card_unknown;               /* SRS could not read the card's folder under /sys (not ENOENT: no file descriptor left,
                                       ...), so it cannot tell whether the card stayed: no verdict (3.0 triple check) */
    const char *unconfirmed;        /* NULL, or why the runner could not confirm after the test that the session was still
                                       open and the card on the tested value: a pass then has no verdict (3.0 triple check) */
    const char *json;               /* the step test's last JSON line (gpu-burn --json), NULL = none */
    int speed_rule;                 /* 0 = none (the undervolt, every final-check load); BS_SPEED_DROP: a pass needs a
                                       speed, and one that dropped fails; BS_SPEED_TABLE: a pass needs a speed and watts */
    double prev_gflops, best_gflops;   /* BS_SPEED_DROP: the speed of the step before and the fastest so far (<= 0: none yet) */
    int drop_pct;
    double watts;                   /* BS_SPEED_TABLE: the mean power draw the runner saw in the step's samples (<= 0: none) */
    /* 3.0 phase 8 triple check: is that power draw believable? (0 = not given: not judged) */
    int watts_limit;                /* the row's power limit (W): a mean draw below 30 % or above 110 % of it has no verdict */
    int samples, watts_samples;     /* the step's samples after the load began, and how many of them had a power reading:
                                       fewer than half with one has no verdict */
    double watts_last_t;            /* the time of the last sample with a power reading; before half of seconds_planned:
                                       no verdict (the readings stopped) */
    int seconds_planned;
    /* 3.0 phase 9, "Find best VRAM speed" */
    int vram_load;                  /* the step test ran GPU Burnin's VRAM pattern load: wrong values are "vram-errors"; a
                                       pass needs one whole pass over the fill and the closing check (else "vram-incomplete") */
    int mem_errors;                 /* the card's memory error counters (amdgpu ras/umc_err_count) rose: 1 during the step,
                                       2 between the step before and this one (bs_ras_next) */
    const char *mem_unclear;        /* NULL, or why the counters could not be compared (they became unreadable, appeared, or
                                       went down: bs_ras_next): no verdict */
    double best_bw;                 /* BS_SPEED_BANDWIDTH: the best bandwidth of the steps before (GB/s; <= 0: none yet) */
    int probe_mb;                   /* ... and the bandwidth probe's buffer size they used (MiB; 0 = none yet): a step whose
                                       probe used another size cannot be compared, so it has no verdict */
    int probe_reps;                 /* ... and its copies per timed run (0 = none yet): the same rule */
    int value, best_value;          /* the memory clock of this step and of the best step before (MHz; 0 = not given): the
                                       rise a faster step needs (bs_bw_need_pct) */
} bs_step_in;
enum { BS_SPEED_NONE, BS_SPEED_DROP, BS_SPEED_TABLE, BS_SPEED_BANDWIDTH };
typedef struct {
    int verdict;                    /* BSV_* */
    const char *failure;            /* a short word ("" = passed): compute-errors, kernel-reset, service-reset, no-answer,
                                       device-lost, runtime-error, timeout, crash, card-gone, temperature-limit, stopped,
                                       not-started, setup-error, session-ended, refused, apply-failed, other-card-reset,
                                       unknown-card-reset, service-restarted, service-gone, stuck, card-unreadable,
                                       session-unconfirmed, files-unwritable, speed-drop, no-speed, no-power,
                                       power-implausible (3.0 phase 8 triple check: power readings that do not fit the
                                       row's limit, or cover too little of the step); phase 9: vram-errors, memory-errors,
                                       bandwidth-flat, bandwidth-fell, no-bandwidth, probe-changed; triple check:
                                       vram-incomplete, memory-counters-unclear; Codex review run 3: kernel-log-gap (also GPU
                                       Burnin's own watch's lost lines), load-too-short (the compute load's set-up took more
                                       than half of the step) */
    char detail[300];               /* plain words */
    long errors, iterations;
    double seconds, gflops;         /* the step test's own numbers (-1 = not given) */
    int hot_c, power_w, clock_mhz;  /* hottest / highest during the step (BS_NONE = not given) */
    double bw;                      /* the VRAM load's bandwidth probe: the median (GB/s; -1 = not given) */
    int probe_mb;                   /* ... its buffer size (MiB; 0 = not given) */
    int probe_reps;                 /* ... its copies per timed run (0 = not given) */
    long passes, fill_parts;        /* the VRAM load: whole passes over the fill, and its parts (-1 = not given) */
    int closing;                    /* ... the closing check ran (JSON closing_check true) */
    double need_pct;                /* BS_SPEED_BANDWIDTH: the rise this step needed over the best before (percent) */
} bs_step_out;
/* the rise (percent) a VRAM step at mhz needs over the best step, at best_mhz, to count as faster: BS_BW_MIN_GAIN_PCT, or a
   quarter of the memory clock's own rise in percent when that is more (0 or unknown clocks: BS_BW_MIN_GAIN_PCT) */
double bs_bw_need_pct(int best_mhz, int mhz);
void bs_judge(const bs_step_in *in, bs_step_out *out);
/* the label of a failure word, for tables ("wrong results", "GPU reset", ...) */
const char *bs_failure_words(const char *failure);
/* 3.1.0 (the owner stopped a final check twice, thinking it ran forever: the row showed only "56 s of 60", which began
   again with every load): the final check's whole progress in one line. val: the value, as shown ("-130 mV"); index:
   the load running (or, pausing, the one that just passed), 1 .. total; passed: loads that passed so far; load_s /
   pause_s: one load and the pause after it (load_s 0 = not known: an older runner's log - no time left is said);
   in_load_s: seconds into the running load; pausing: the pause after load index. "about N min left" counts ~5 s of
   start-up per load, as the runner takes it, rounded to the nearest minute (the default check: 10 x 65 s + 9 x 15 s,
   about 13 min - as the search page's result and the guide say). */
void bs_final_progress(char *b, size_t n, const char *val, int index, int total, int passed, int load_s, int pause_s,
                       double in_load_s, int pausing);

/* SRS's GPU service's reset watch, read twice (3.0 triple check: these decisions of the runner, unit-tested). Did the
   service restart between the two reads? Another start id (when both reads have one), or a reset count or an event
   count (seen; -1 = not given) lower than the earlier one. 1 = it restarted */
int bs_svc_restarted(long last_resets, long last_seen, const char *last_id, long resets, long seen, const char *id);
/* the events of one gpu_reset_events answer (srs-burnerd's JSON line) from since_boot_s on (seconds since the PC
   started; an event before it is not counted): *mine = this card's (pci), those that name no card and lost events,
   *others = another card's, *kept = every event the answer holds. 0 = read; -1 = not an answer SRS understands */
int bs_reset_events(const char *answer, const char *pci, double since_boot_s, int *mine, int *others, int *kept);
/* which card `seen` new resets were about: bad = the events could not be asked; m, o, kept as bs_reset_events gave them.
   A reset of this card: *mine. When SRS cannot tell (bad, the service's list of its last kept_max is full, or fewer
   events of another card came back than were counted) and none is this card's: *unclear - unless the PC has one
   graphics card only (one_gpu): then they are this card's (*mine, *pinned = 1). Else only another card's: *others */
void bs_svc_pin(long seen, int bad, int m, int o, int kept, int kept_max, int one_gpu, int *mine, int *others, int *unclear, int *pinned);

/* the suggestion from the deepest value that passed (have_good = 0: none passed). 1 = *out is the suggestion (the
   margin stepped back, never past the suggested floor or the neutral value); 0 = none (why says why). The memory clock
   (BSJ_BANDWIDTH): last_good is the step with the best bandwidth (every step that passed was faster than all before
   it); the suggestion is one step below it, and never the start (c->start) or below */
int bs_suggest(const bs_cfg *c, const bs_bounds *b, int have_good, int last_good, int *out, char *why, size_t n);

/* "Find best efficiency": the rows that passed, the first one first (the start: the full speed). 1 = rows[*idx] is the
   suggestion: the row with the most work per watt (speed / mean watts) among those BELOW the first row's value that
   kept share_pct of the first row's speed, and only when it beats the first row's own work per watt; 0 = none (why).
   The first row itself is never suggested (the card is on it already, or on more) */
typedef struct { int value; double gflops, watts; } bs_row;
int bs_table_suggest(const bs_row *rows, int n, int share_pct, int *idx, char *why, size_t wn);

/* the typed number of the pause at the suggested cap: does typed name the value v? The same rule as Try a setting's
   typed confirmation of a clock offset (burner_warn.c bw_typed_ok): spaces around it are ignored, "+600" is "600",
   nothing else is. 1 = yes */
int bs_typed_is(const char *typed, int v);
/* the answer file of that pause (written by "burner search continue" or the window for ONE run, read once by the search
   while it waits): BS_ANSWER_TYPED = it is for run and carries what the user typed (typed; the caller checks it with
   bs_typed_is), BS_ANSWER_DECLINE = it is for run and declines, BS_ANSWER_NONE = anything else (not an answer, another
   run's, broken, too long) */
enum { BS_ANSWER_NONE, BS_ANSWER_TYPED, BS_ANSWER_DECLINE };
int bs_answer_parse(const char *text, const char *run, char *typed, size_t n);

/* 3.0 phase 9: the card's memory error counters, amdgpu's ras/umc_err_count ("ue: N", "ce: N" and, on newer kernels,
   "de: N", one per line; "Query currently inaccessible" when the driver cannot ask now). 1 = read: *sum = ue + ce + de
   (each 0 .. 10^15); 0 = not counts SRS can read (the step is not judged by them then) */
int bs_ras_parse(const char *text, long long *sum);
/* 3.0 phase 9 triple check: the counters across the WHOLE search (they were compared only before and after one step, and
   only when both reads worked). bs_ras_start with the read at the search's start (ok, sum); bs_ras_next with every later
   read (before and after each step). BS_RAS_SAME = nothing to judge (no rise; or never readable in this search - most
   desktop cards have no counters); BS_RAS_ROSE = higher than the last good read (a failure); BS_RAS_UNCLEAR = they cannot
   be compared (*why): unreadable after a good read, readable for the first time in the middle of the search (what came
   before is not known), or lower than before (reset) - no verdict */
typedef struct { int state; long long last; } bs_ras;   /* state 0 = not readable so far in this search, 1 = last is good */
enum { BS_RAS_SAME, BS_RAS_ROSE, BS_RAS_UNCLEAR };
void bs_ras_start(bs_ras *t, int ok, long long sum);
int bs_ras_next(bs_ras *t, int ok, long long sum, const char **why);

/* the warning shown before every search of this axis, the same in the window and on the command line (design 4.4: one
   warning for the whole search): paragraph i, *head its bold lead-in; NULL after the last */
const char *bs_warning_par(int axis, int i, const char **head);

/* ---- the event stream: one JSON object per line, written by the runner (stdout with --events, and its run's event
   log), read by the window. Each line has "event"; bs_event_parse reads the fields the window shows. */
enum { BSE_UNKNOWN, BSE_START, BSE_STEP, BSE_SAMPLE, BSE_RESULT, BSE_WAIT, BSE_BACK, BSE_FINAL, BSE_FINAL_RESULT,
       BSE_NOTE, BSE_END, BSE_SESSION_END,
       BSE_PAUSE,                   /* the search waits for the typed number before it goes past the suggested limit */
       BSE_PAUSE_END };             /* ... and how that ended: confirmed, or not (declined, no answer, a finding) */
typedef struct {
    int kind;                       /* BSE_* */
    int value, index, total;        /* step value, its number (1 ..) and the planned count */
    int seconds;                    /* planned seconds of this step / final check */
    double t_s;                     /* seconds since the search began */
    double step_t_s, gflops;        /* sample: seconds into the step, speed now */
    int hot_c, power_w, clock_mhz;
    long errors;
    int verdict;                    /* BSV_*, -1 = none */
    char failure[24], detail[300], text[1024];   /* (text: the whole result summary - 3.0 phase 8 triple check) */
    int suggestion, have_suggestion, checked, last_good, have_good;
    int returned;                   /* search_end: the card is confirmed back on its start values (1), not confirmed (0) */
    char ending[24];                /* search_end: completed, failure, limit, no-verdict, not-started ("" = not given) */
    int service_gone;               /* search_end: SRS's GPU service stopped running: nothing can put the card back */
    int ok;                         /* step_back, session_end: it worked */
    int skipped;                    /* step_back: left out on purpose - another program changed or staged another of the
                                       card's values, and a step back would commit it too (RTM review L85) */
    int partial, have_partial;      /* search_end: the partial suggestion after Stop or the temperature limit (7.s (d)):
                                       NOT checked by the final check, and not a suggestion (have_suggestion stays 0) */
    int start_value, end_value;     /* search_end: what the card read at the start and at the end (BS_NONE = not known);
                                       search_start (3.1.0): start_value = its "now", the card's value when it began */
    char card_session[16];          /* search_end (3.0 triple check): does SRS's GPU service still hold a session for the
                                       card at the end: "none" (nothing puts it back by itself), "held" (it is still being
                                       put back / given up), "unknown" (SRS could not read it); "" = an older runner */
    char run[64], card[16];
    char search[24];                /* search_start: the search's word (undervolt, overclock, efficiency) */
    int to, cap, wait_s;            /* pause: the search's last value (what must be typed), the suggested limit, the wait */
    int confirmed;                  /* pause_end: the number was typed (the search goes on past the limit) */
    double watts;                   /* step_result: the mean power draw during the step (-1 = not given) */
    int past_cap;                   /* search_end: the suggestion lies past the suggested limit (confirmed at the pause) */
    double bw;                      /* step_result / sample: the VRAM load's bandwidth (GB/s; -1 = not given) */
    int safe_return;                /* search_end (3.1.0): a start value had crashed the card, so other values were put
                                       back (safe_text says which and why; "returned" means back on THOSE values) */
    char safe_text[1024];
    int final_load_s, final_pause_s;   /* search_start (3.1.0): one load of the final check and the pause after it (0 = not
                                          given: an older runner's log - the window then shows no time left) */
    int final_passed, final_total;     /* search_end (3.1.0): loads of the final check that passed / planned (0/0 = none ran) */
    int pulse_on_s, pulse_off_s;       /* search_start (4.2.1): the pulsed load (0/0 = steady, also an older runner's log) */
    char final_end[24];                /* search_end (3.1.0): why the final check asked for did not pass - stopped,
                                          temperature-limit, service-gone, session-ended ("" = not given: it passed, failed or
                                          was not asked for, or an older runner's log). Not "failure": after steps that ended
                                          on a failing value, ending stays "failure" with that step's reason */
} bs_event;
/* one line -> e. 1 = an event SRS knows; 0 = not one (broken, too long, unknown) */
int bs_event_parse(const char *line, bs_event *e);
/* ---- 4.2.1: did the undervolt take effect? (drm/amd 5935: on Linux before 7.3.9 the driver could drop the voltage offset
   silently while pp_od_clk_voltage still showed it). The only proof SRS has is the card's measured core voltage (hwmon
   in0_input, "vddgfx") under the load the search runs anyway: the same load at 0 mV (the search's first step, when it begins
   there) against a step with an offset, compared at the same core clock - an undervolt lowers the voltage at a given clock;
   a card held by its power limit may raise its clock instead, so the voltage is never compared across clocks. Informational
   only: never a step's verdict. Samples are put in 25 MHz clock bins; samples of an idle part of a pulsed load, and below
   BS_VF_MIN_MHZ, are left out by the caller */
#define BS_VF_BINS 160               /* 25 MHz bins: 0 .. 4000 MHz */
#define BS_VF_BIN_MHZ 25
#define BS_VF_MIN_MHZ 500            /* a clock below this is not a loaded card */
#define BS_VF_MIN_SAMPLES 6          /* matched samples (in bins both sides have at least 2) needed for a verdict */
#define BS_VF_MIN_OFFSET_MV 20       /* a smaller offset is within how much the reading varies */
typedef struct { int n[BS_VF_BINS]; double sum[BS_VF_BINS]; int total; } bs_vf;
enum { BS_VF_CANNOT, BS_VF_LOWER, BS_VF_NOT_LOWER, BS_VF_UNCLEAR };
void bs_vf_add(bs_vf *v, double clock_mhz, double mv);   /* one sample under load (outside the range: ignored) */
/* base: the samples at 0 mV (NULL = the search did not begin at 0 mV); step: at offset_mv. Returns BS_VF_*; out gets one
   plain sentence; *diff_mv the measured difference (step - base, at matched clocks) when there is one */
int bs_vf_compare(const bs_vf *base, const bs_vf *step, int offset_mv, double *diff_mv, char *out, size_t n);
const char *bs_vf_word(int r);       /* "lower", "not-lower", "unclear", "cannot-compare" */

/* 4.2.1: the plan's line about the load: "load: steady - ..." or "load: pulsed - 2 s of full load, then 2 s idle, ..." */
void bs_load_text(const bs_cfg *c, char *out, size_t n);

/* ---- a run record (the history): the summary fields of one run record file, read back */
typedef struct {
    char run[64], kind[24], started[32], card[16], name[96];
    int start, stop, step, seconds, steps_done;
    int have_good, last_good, have_suggestion, suggestion, checked;
    int have_partial, partial;      /* the partial suggestion (7.s (d)), not checked */
    char ending[24], failure[24], summary[1024];
    int past_cap;                   /* the run went past the suggested limit (the number was typed at its pause) */
    int last_value;                 /* the last value of the plan (BS_NONE = not given): the range burner history shows */
    int first_fail;                 /* 3.1.0: the value of the step that failed (BS_NONE = none) */
    int pulse_on_s, pulse_off_s;    /* 4.2.1: the run's pulsed load (0/0 = steady; a record from before 4.2.1 = steady) */
} bs_record;
int bs_record_parse(const char *text, bs_record *r);   /* 1 = read */

/* 3.1.0 (the owner's hands-on test, 2026-12-01: a search put back start values that had crashed the card minutes before,
   and the card crashed again). Is this failure one that shows the card is NOT stable at that value - a GPU reset, a hang,
   a lost card, a crash of the test, wrong results? (Not a speed or bandwidth rule, not a "no verdict" ending) */
int bs_failure_unstable(const char *failure);
/* is v on axis as deep / as high as a value bad that failed that way (the voltage offset: v <= bad; the core clock offset
   and the memory clock: v >= bad)? The power limit: never (a lower or equal limit does not make a card unstable) */
int bs_value_unsafe(int axis, int v, int bad);

#endif
