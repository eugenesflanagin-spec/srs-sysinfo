/* co_run.h - the CO search runner (4.0 chain A, Task 10): it steps each core's Curve Optimizer (CO) value through srs-burnerd's
 * CPU session (cpu_tune.h, the only way to it) and tests each value with the Core Cycler's test step (core_test.h). The
 * decisions are co_search.c's (csr_*); this file does them, in order, and stops when anything is not as it should be.
 *
 * Threads. cor_start (the caller's thread: the CLI's main thread, the GTK main thread) takes the run lock co-search.lock and
 * runs the load gate (lg_blocked(LG_CO_SEARCH): Stress & Burnin or a GPU test in this process, an SRS Burner search, a Core
 * Cycler run, Memory Test, a CPU check, chain D's live CPU session; load_gate.h), then starts ONE controller thread. Every
 * blocking request to the service happens there, never on the caller's thread (cpu_tune.h): the session's begin too. A begin
 * the service refuses with a question (another SMU program running, a CPU that still holds the last session's test values, a
 * damaged earlier record) ends the run at once with cor_status.not_started = 1 and cor_status.ask = CTUNE_ASK_*; the caller asks
 * the user and calls cor_start again with the answer in cor_cfg (ignore_smu_tool, accept_current), or cor_cancel_ask on
 * Cancel. The runner never answers a question itself and never retries with ignore or accept on its own: every cpu_co_set it
 * sends has ignore_smu_tool = 0 (a program that starts during the search stops it; cor_cfg.ignore_smu_tool answers only the
 * begin). A heartbeat thread beats the session every 5 s, but only while the controller made progress (a test tick, a
 * completed write request, a late-wait tick, a CO read) within the last 15 s: a controller stuck in a write or a test stops
 * beating, and the service puts the start values back 20 s later (35 s at worst). Heartbeat and set never run together
 * (one mutex around every ctune_* call). cor_* calls come from one caller thread at a time.
 *
 * bench.lock is NOT taken here: the front ends take it (3.2's pattern; the CLI's cmd_co_search and the tab's changed(1)) and
 * call lg_ask(LG_CO_SEARCH) first (another process's bench.lock: ask; cor_start itself does not refuse for it).
 *
 * The loop (csr_next until CSR_ACT_DONE). For a test:
 *   1. csr_begin; then each core whose value goes BACK to its start value is written first, as its own step (in-flight
 *      "returning"; in PH_CORES that is the core whose turn just ended; FINAL and LATE keep every found value, so there is
 *      no such step there except a core the final run moved back to its BIOS value), then every other core whose value
 *      differs from want (in-flight "applying", with the value before as prev). The record is synced before every write
 *      request and names the core being written.
 *   2. In-flight "testing" (the test core, its value), synced.
 *   3. Every core read (gtune_cpu_co) and compared with what it must hold (want for a searched core, the start value for the
 *      others). Not the same, or not readable: a SAFETY stop "CO changed ..." (the step is not believed).
 *   4. Each fixed load through ctest_run for cc_step_seconds of the Quick or Standard preset. A machine-check error tied to the
 *      test core fails the step; one tied to another searched core goes to csr_late_error; shared ones and ones on cores not
 *      searched are counted apart (never green).
 *   5. Every core read again, as 3. A mismatch: SAFETY stop "CO changed during the test (another SMU program, or the PC
 *      slept)".
 *   6. csr_result (only CTEST_PASS of every load is a pass; Stop and a lost session give no verdict; a step that could not run
 *      - a CPU not available, out of memory - ends the search, neither pass nor fail), then in-flight "idle".
 * For the late wait: want as in the final run (every found value applied), in-flight "late_wait", min(check_interval, 300) s
 * (cor_skip_late_wait ends it after at least 1 s), the kernel log flushed before its csr_result.
 *
 * Every outcome of a write request (ctune_set) has a rule:
 *   0 ok             the read-back is what the cores hold now; core 0 "not confirmed" (an echo reads 0 too) is counted
 *                    (cor_status.unconfirmed: never green)
 *   1 refused        outside-limits / no-such-core: a bug in SRS -> SAFETY stop. returning (cpu-session-returning): the service
 *                    is putting the values back -> STOPPED. smu-tool-new (ask SMU tool): STOPPED, the words name the program,
 *                    Resume asks the user (Task 11). smu-tool-locked (ask retry), state-unwritable and every other refusal:
 *                    STOPPED (resumable) with the service's words.
 *   2 not sent       STOPPED with the words (nothing reached the service).
 *   3 safety stop    SAFETY with the service's words; nothing recorded for the step.
 *   4 no answer      SAFETY: what the write did is not known.
 *   5 lost           STOPPED: the service has no such session (it already put the values back, or is doing so).
 * A heartbeat that says the session is over (CTUNE_HB_OVER) stops the search the same way (STOPPED), at once: the load in
 * progress is ended and its verdict dropped. Before a write request is sent the runner checks it itself (a searched core of
 * the session, a value in CS_CO_MIN .. 0 or the core's own start value, a start value <= 0): else SAFETY, nothing sent.
 *
 * The end (every way): the heartbeat thread is stopped and joined, then ctune_end (again while the service still holds the
 * session; a return still running is polled with ctune_return_check, bounded). cor_status.returned = 1 only when the service
 * confirmed the start values back; else back_why says why, and the verdict is never green. Then the record ("done",
 * "stopped" or "safety") and the run lock let go.
 *
 * Record kinds (the record's "state"): DONE; STOPPED (Stop, a signal through the front end, a refusal that passes: resumable,
 * owner Q7); SAFETY (a read-back mismatch, a CO that changed, the record that could not be written, outside-limits, a write
 * with no answer: never resumed). The record itself (~/.local/state/srs/co-search-run.json) is written by cor_rec_write before
 * each write request and each test; one that cannot be written ends the search as a SAFETY stop with the start values back.
 *
 * Test hooks (SRS_TESTING=1 only): SRS_TEST_CO_LOADS=id[,id..] (cpu_loads.h cl_id: narrows the fixed loads),
 * SRS_TEST_CO_UNSTABLE="CORE:VALUE[,..]" (a test on CORE fails "wrong result" when the CO READ for it before the test is
 * <= VALUE), SRS_TEST_CO_HANG_WRITE=1 (the controller stops before its first write request - outside the session's lock,
 * with no progress - until Stop), SRS_TEST_CO_HB_MS (the heartbeat, 50 .. 60000 ms), SRS_TEST_CO_PROGRESS_MS (the progress
 * window, 100 .. 600000 ms), SRS_TEST_CO_REC_LOG=FILE (each record write appends one line "STATE PHASE CORE VALUE PREV MS" (MS: CLOCK_MONOTONIC) to
 * FILE, for the tests' order checks), and the Core Cycler's SRS_TEST_SYSFS_ROOT, SRS_TEST_CYCLER_SECS,
 * SRS_TEST_CYCLER_KMSG, SRS_TEST_CYCLER_WATCHDOG, SRS_TEST_CYCLER_BOOT. Fix round 1: SRS_TEST_CO_BAD_WANT="CORE:VALUE" (the next
 * write to CORE asks VALUE instead: the runner's own guard must refuse it), SRS_TEST_CO_PAUSE_APPLY="CORE:VALUE:MS" (a pause of MS
 * after the record of that write, before the kernel log is polled and the request sent), SRS_TEST_CO_KEEP_SESSION=1 (the end leaves
 * the session held, as an end the service never answered would). Fix round 2: SRS_TEST_CO_BAD_WANT="CORE:VALUE:TARGET" sends that
 * write to core TARGET instead; SRS_TEST_CO_PAUSE_TEST="CORE:VALUE:MS" pauses after that test's CO read, before
 * its kernel-log poll (polling the log meanwhile, as a tick would).
 *
 * Fix round 1 / 2: a begin refused because an earlier session of this window is still held ("session-open" / "session-held") ends
 * that session first (ctune_end, ctune_return_check) and begins once more ONLY when the service confirmed it back (the retry sends
 * no answers: ignore_smu_tool and accept_current 0; never after Stop); else not started, red, with the service's words (such as
 * "check the CO values ... restart the PC"). The user's next Start is the answer: it shows that note (cor_status.earlier) before
 * the session begins, and its result is never green. An action that becomes void (a late machine-check error, co_search.h) is never carried on: no deeper value is
 * written and no load runs at it; the next action follows. The end first syncs the record with in-flight "ending" (core -1).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CO_RUN_H
#define SRS_CO_RUN_H

#include <stddef.h>
#include "cpu_topo.h"
#include "co_search.h"

typedef struct {
    unsigned loads;                 /* 1 << CL_*: every checked load this CPU can run (fixed for a search, owner Q11) */
    int threads;                    /* CC_T_ONE (fixed: one thread, its sibling idle) */
    int ncores;                     /* 0 = every core of the session, in order */
    int cores[CT_MAX_CORES];        /* "Core N" in the order to search them */
    int co_floor;                   /* the user's own tighter floor (-50 .. -1), 0 = the service's floor */
    int ignore_smu_tool;            /* the user's Continue on "another SMU program is running" - for this start's begin only */
    int accept_current;             /* the user's Continue on CTUNE_ASK_CURRENT - for this start's begin only (never kept). Only right
                                       after a start that ended not_started with that question (ask == CTUNE_ASK_CURRENT): on any other
                                       start cor_start REFUSES it (-1, why says so) - never dropped silently. Tasks 12 / 13: a
                                       --accept-current-co given up front needs one start without it first, then the question */
} cor_cfg;

/* every checked load this CPU can run, one thread, every core (fixed for a search: owner Q11); no answers */
void cor_cfg_default(cor_cfg *c);

typedef struct {
    int core, cpus_n, cpus[CT_MAX_SMT];   /* "Core N" and its CPUs (cpus[0] is the one loaded) */
    int bios, now_testing, set, best, found, state;   /* state = CSR_*; now_testing / best / found: CS_CO_NONE = none; set: CSR_QUICK
                                       / CSR_STANDARD while it is tested, -1 otherwise */
    char why[96];
    int mce, top_mhz, max_temp_c;   /* machine-check errors tied to it; top clock of its loaded CPU (0 = none); max temp (-1 = none) */
    int note;                       /* CSR_NOTE_* */
} cor_row;

typedef struct {
    int running, phase, final_round, nrows; cor_row row[CT_MAX_CORES];   /* phase = CSR_PH_* */
    int shared_mce, errors_checked, log_lost; char errors_why[160];
    char status[240], end_why[400], tools[160], co_changed[300], table[1200];
    int safety_stop, stopped, rec_kind, rec_own;
    int crashes_untied;             /* times the PC went down with no core tied to it (late wait), Task 11 */
    int not_confirmed;              /* Task 11: two untied crashes - the result is orange, exit 1 */
    char crash_text[300];           /* "The search stopped: core 3 at CO -28 crashed the PC. Core 3 is marked failed at -28." */
    /* ---- (Task 10) beyond the plan's struct ---- */
    int not_started;                /* the session never began (end_why says why; ask may name a question): nothing was written */
    int ask;                        /* CTUNE_ASK_* of a begin refused with a question (Continue = cor_start again with the answer) */
    int other_mce;                  /* machine-check errors on cores not in this search */
    int late_unjudged;              /* errors tied to a searched core that came after the search had ended (never green) */
    int late_skipped;               /* the wait for late errors was cut short */
    int unconfirmed;                /* 1 = a write of core 0 BY THIS SEARCH read back 0, which cannot be told from an unanswered read (V3) */
    int returned;                   /* 1 = the service confirmed every core back at its start value at the end */
    char back_why[400];             /* returned == 0 after the session began: why it is not confirmed */
    int cur_core, cur_load, cur_set;   /* the core under test ("Core N"), its load (CL_*), CSR_QUICK / STANDARD; -1 = none */
    char earlier[400];              /* an earlier CO session of this window whose start values were NOT confirmed back: set by cor_start
                                       (shown before the session begins) and kept on this run's result, never green */
    int began;                      /* the session began (the begin was answered OK). Until then phase is -1, nothing is written, and a
                                       front end must not report the search as started (CLI line, log, bench.lock note) */
    double step_left_s, late_left_s;
} cor_status;

/* what a search record says (cor_status.rec_kind; cor_record_get is Task 11's) */
enum { COR_REC_NONE, COR_REC_DONE, COR_REC_STOPPED, COR_REC_SAFETY, COR_REC_LIVE, COR_REC_CRASH, COR_REC_ABORTED, COR_REC_UNSURE };

/* 0 = started (the controller begins the session: a refused begin shows as not_started / ask in cor_tick); -1 + a plain
   sentence: the configuration (no load, an unknown core), another search running (the run lock), another load (the gate) */
int  cor_start(const cor_cfg *c, char *why, size_t n);
/* the user's Cancel on a question (forgets a kept Continue on SMU programs: ctune_cancel). Not while running */
void cor_cancel_ask(void);
/* Stop: asks the controller to end the search and RETURNS AT ONCE (safe on the GTK main thread). The controller ends the load, then the
   session (up to ~2 minutes with a slow service), writes the record "stopped" and lets go of the run lock; cor_tick says running 0
   (and collects the thread) once that is done, with returned / back_why saying whether the start values are back */
void cor_stop(void);
void cor_stop_wait(void);          /* the same, then waits for the end (the command line, the tests; never the GTK main thread) */
void cor_skip_late_wait(void);
int  cor_tick(cor_status *st);     /* copies the status; 1 while running */
int  cor_active(void);
int  cor_running_anywhere(void);   /* = rr_lock_busy("co-search.lock") || cor_active() */
struct srs_out;
void cor_render(struct srs_out *o, const cor_status *st, const cor_cfg *c);
int  cor_verdict_color(const cor_status *st);      /* green only for a finished search nothing makes less certain */
int  cor_save_summary(const cor_status *st, const cor_cfg *c, char *path, size_t n);   /* ~/.cache/srs/co-search-YYYYMMDD-HHMMSS.txt */

#endif
