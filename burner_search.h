/* burner_search.h - SRS Burner's searches, the part that decides (no I/O, no globals, no allocation): the axis a
 * search changes, the values it tests, how a finished step is judged, the value it suggests, and the event lines the
 * search runner writes and the window reads back. The runner that does the work is gpu_tune_run.c.
 *
 * One engine, several axes (design 4.6). SRS 3.0 phase 6 builds one axis: the voltage offset ("Find a safe
 * undervolt"). An axis is a row of bs_axes[]: which value it changes, which way, its step, its margin, how its steps
 * are judged and which way the suggestion steps back. The later axes add a row each and, where they need one, a
 * judge of their own: the core clock ("Find a safe overclock") adds BSJ_SPEED_DROP (a step that is slower than the one
 * before fails), the memory clock ("Find best VRAM speed") adds BSJ_BANDWIDTH (no wrong values but falling bandwidth
 * fails: GDDR re-sends silently, see design 4.6) and suggests one step below the best. Nothing else changes.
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
enum { BSJ_ERRORS = 1 };            /* wrong results, resets, hangs, a lost card */

enum { BS_AX_VOLTAGE, BS_AX_N };
typedef struct {
    const char *id;                 /* the command line's word: "undervolt" */
    const char *title;              /* "Find a safe undervolt" */
    const char *key;                /* the value's JSON name (as srs-burnerd's): "voltage_offset_mv" */
    const char *what, *unit;        /* "voltage offset", "mV" */
    int sign;                       /* shown with + / - */
    int dir;                        /* -1: every step is lower than the one before */
    int def_step, min_step, max_step;
    int def_margin, min_margin, max_margin;
    int neutral;                    /* the suggestion never goes past it the other way (0 mV: no overvolt) */
    int judge;                      /* BSJ_* */
} bs_axis;
extern const bs_axis bs_axes[BS_AX_N];
int bs_axis_find(const char *id);   /* -1 = no such axis */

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
} bs_cfg;

/* what the card, the service and earlier searches allow */
typedef struct {
    int driver_lo, driver_hi;       /* the driver's own range (OD_RANGE) */
    int floor;                      /* SRS's GPU service's undervolt floor (its limits file; default -110 mV) */
    int suggest_floor;              /* the deepest value SRS suggests (-110 mV) */
    int crash;                      /* a step that never finished in an earlier search (BS_NONE = none; BS_UNKNOWN = at a
                                       value SRS cannot read: no search until it is forgotten) */
    int now;                        /* the card's value now (BS_NONE = not known) */
} bs_bounds;

void bs_cfg_default(bs_cfg *c, int axis);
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
    int stopped;                    /* the user stopped the search */
    int session_lost;               /* SRS's GPU service ended the search's tuning session (it then returns by itself) */
    int card_unknown;               /* SRS could not read the card's folder under /sys (not ENOENT: no file descriptor left,
                                       ...), so it cannot tell whether the card stayed: no verdict (3.0 triple check) */
    const char *unconfirmed;        /* NULL, or why the runner could not confirm after the test that the session was still
                                       open and the card on the tested value: a pass then has no verdict (3.0 triple check) */
    const char *json;               /* the step test's last JSON line (gpu-burn --json), NULL = none */
} bs_step_in;
typedef struct {
    int verdict;                    /* BSV_* */
    const char *failure;            /* a short word ("" = passed): compute-errors, kernel-reset, service-reset, no-answer,
                                       device-lost, runtime-error, timeout, crash, card-gone, temperature-limit, stopped,
                                       not-started, setup-error, session-ended, refused, apply-failed, other-card-reset,
                                       unknown-card-reset, service-restarted, service-gone, stuck, card-unreadable,
                                       session-unconfirmed, files-unwritable */
    char detail[300];               /* plain words */
    long errors, iterations;
    double seconds, gflops;         /* the step test's own numbers (-1 = not given) */
    int hot_c, power_w, clock_mhz;  /* hottest / highest during the step (BS_NONE = not given) */
} bs_step_out;
void bs_judge(const bs_step_in *in, bs_step_out *out);
/* the label of a failure word, for tables ("wrong results", "GPU reset", ...) */
const char *bs_failure_words(const char *failure);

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
   margin stepped back, never past the suggested floor or the neutral value); 0 = none (why says why) */
int bs_suggest(const bs_cfg *c, const bs_bounds *b, int have_good, int last_good, int *out, char *why, size_t n);

/* the warning shown before every search, the same in the window and on the command line (design 4.4: one warning for
   the whole search): paragraph i, *head its bold lead-in; NULL after the last */
const char *bs_warning_par(int i, const char **head);

/* ---- the event stream: one JSON object per line, written by the runner (stdout with --events, and its run's event
   log), read by the window. Each line has "event"; bs_event_parse reads the fields the window shows. */
enum { BSE_UNKNOWN, BSE_START, BSE_STEP, BSE_SAMPLE, BSE_RESULT, BSE_WAIT, BSE_BACK, BSE_FINAL, BSE_FINAL_RESULT,
       BSE_NOTE, BSE_END, BSE_SESSION_END };
typedef struct {
    int kind;                       /* BSE_* */
    int value, index, total;        /* step value, its number (1 ..) and the planned count */
    int seconds;                    /* planned seconds of this step / final check */
    double t_s;                     /* seconds since the search began */
    double step_t_s, gflops;        /* sample: seconds into the step, speed now */
    int hot_c, power_w, clock_mhz;
    long errors;
    int verdict;                    /* BSV_*, -1 = none */
    char failure[24], detail[300], text[300];
    int suggestion, have_suggestion, checked, last_good, have_good;
    int returned;                   /* search_end: the card is confirmed back on its start values (1), not confirmed (0) */
    char ending[24];                /* search_end: completed, failure, limit, no-verdict, not-started ("" = not given) */
    int service_gone;               /* search_end: SRS's GPU service stopped running: nothing can put the card back */
    int ok;                         /* step_back, session_end: it worked */
    int partial, have_partial;      /* search_end: the partial suggestion after Stop or the temperature limit (7.s (d)):
                                       NOT checked by the final check, and not a suggestion (have_suggestion stays 0) */
    int start_value, end_value;     /* search_end: what the card read at the start and at the end (BS_NONE = not known) */
    char card_session[16];          /* search_end (3.0 triple check): does SRS's GPU service still hold a session for the
                                       card at the end: "none" (nothing puts it back by itself), "held" (it is still being
                                       put back / given up), "unknown" (SRS could not read it); "" = an older runner */
    char run[64], card[16];
} bs_event;
/* one line -> e. 1 = an event SRS knows; 0 = not one (broken, too long, unknown) */
int bs_event_parse(const char *line, bs_event *e);

/* ---- a run record (the history): the summary fields of one run record file, read back */
typedef struct {
    char run[64], kind[24], started[32], card[16], name[96];
    int start, stop, step, seconds, steps_done;
    int have_good, last_good, have_suggestion, suggestion, checked;
    int have_partial, partial;      /* the partial suggestion (7.s (d)), not checked */
    char ending[24], failure[24], summary[300];
} bs_record;
int bs_record_parse(const char *text, bs_record *r);   /* 1 = read */

#endif
