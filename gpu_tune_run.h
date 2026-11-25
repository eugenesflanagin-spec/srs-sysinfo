/* gpu_tune_run.h - SRS Burner's axis runner (3.0 phase 6): the process that runs a search ("Find a safe undervolt"),
 * started as "sysreport-search burner search undervolt ..." (or by the SRS window, as its own program in command-line
 * mode, so the window can be closed and opened again while it runs). It decides with burner_search.c and changes the
 * card ONLY through SRS's GPU service (gpu_tune.c gtune_send, inside one tuning session): every step goes through the
 * service's planner and all its checks. It never writes to /sys itself and has NO GPU context of its own: each step's
 * load is a separate process, "sysreport-search gpu-burn --json-live --yes --watch-kernel --pci ADDR" (SRS GPU
 * Burnin), the only process that loads the GPU (design 2.5: the process most likely to die in a reset decides nothing).
 *
 * How a step is judged as failed (every source that a normal user can read, design 4.6 and the owner's rule that the
 * service's reset watch is NOT the only detector):
 *   1. the step test's own verdict and exit code: wrong results (11, or errors > 0 with exit 0), the GPU stopped
 *      answering / device lost / a runtime error (13), a GPU reset or ring timeout in the kernel log (14: the step
 *      test reads /dev/kmsg itself with --watch-kernel), and exit 0 only counts with a JSON result that says "pass";
 *   2. the step test ended by a signal (it crashed);
 *   3. the step deadline: the planned seconds + 5 s kernel-log tail + a 30 s grace; then it is ended (a hang);
 *   4. the card disappearing: its folder under /sys/class/drm checked every second (the driver lost it);
 *   5. the runner's OWN read of the kernel log (/dev/kmsg, kmsg_watch.c): ring timeouts, resets and device-lost lines
 *      that name this card (or no card) during the step, counted without a cap. /dev/kmsg is readable by a normal user
 *      only when kernel.dmesg_restrict = 0; otherwise the search says so plainly and 1 (exit 14) and 5 are not available;
 *   6. SRS's GPU service's reset watch (the kernel's WEDGED device events, srs-burnerd), every 2 s: a new reset of this
 *      card or a lost event (gpu_reset_events says which card). Only another card's reset, or one SRS cannot pin on a
 *      card, gives the step no verdict (design 7.s (c)) - on a PC with one graphics card a reset SRS cannot pin is this
 *      card's; a restart of the service (another start id, or a count lower than before) gives no verdict too. It is
 *      also the source of the quiet wait;
 *   7. the service ending the search's tuning session (no verdict: it then returns to the start values by itself), or
 *      no longer answering at all: noticed within about 15 s (3 heartbeats), then the step test gets up to 15 s to end,
 *      so the search ends within about 30 s (no verdict: nothing can put the card back then, which is said plainly);
 *   8. a step test that does not end even after SIGKILL (stuck in the graphics driver): a failure ("stuck").
 * Not used: the system journal (needs a group the user may not be in, and a library), debugfs (root only).
 * A pass counts only when, after the step test ended, a heartbeat of the session is answered "open", the service's
 * reset watch was read and the card reads the tested value (3.0 triple check: else no verdict, session-unconfirmed).
 * No value is ever sent without the session: once the service has ended it, nothing more is sent. A search does not
 * start when the service's reset watch does not listen (unless without_watch), when the service could not keep the
 * session on its disk, or when one of its folders cannot take a file; a file that cannot be written during the
 * search ends it without a verdict (files-unwritable).
 *
 * After a failure nothing is written until both reset watches were quiet for 15 s; then the card is stepped back to
 * the last value that passed (through the session), the final check runs at the suggestion, and the session ends with
 * "restore start": the card ends on the values it had when the search began. Stop skips the quiet wait, the step back
 * and the final check: the session's return puts the start values back at once (the service itself waits for quiet
 * after a reset). A runner that dies leaves that to the service's automatic return. Before every step a marker is
 * written to disk (fsync) and removed only when the card is confirmed off that value (it passed, the step back
 * worked, or the start values are confirmed back): a step that never finished (a hard lock-up, a restart, a killed
 * runner, also in the wait after a failure) is remembered per card, and every later search stops one step above it
 * until the user forgets it. A marker SRS cannot read is a step at an unknown value: no search until it is forgotten.
 * The run record is written when the session opens and after every step ("ending":"unfinished"), then at the end.
 *
 * One search at a time (a lock in the user's state folder; SRS's GPU service also keeps one tuning session at a time
 * for every user). A card whose tuning session would have no automatic return is not searched.
 *
 * Files: ~/.local/state/srs/burner-runs/RUN.json (the run record: the history), RUN.jsonl (the event log the window
 * follows), RUN.log (the step tests' messages); ~/.local/share/srs/burner-results/RUN.json (the result record, written
 * only when the search found a suggestion: the card, the value, how it was checked; the profiles of SRS 3.0 phase 7
 * import it); ~/.local/state/srs/burner-step-*.json (the marker) and burner-crash-*.json (a step that never finished).
 *
 * Tests: with SRS_TESTING=1 only, SRS_TEST_STEP_CMD=PROGRAM runs a stand-in instead of the step test (it gets the same
 * arguments, and SRS_BURNER_STEP=VALUE in its environment), SRS_TEST_STEP_NO_PCI=1 leaves --pci out (lavapipe has no
 * PCI address), SRS_TEST_SEARCH_QUIET_MS and SRS_TEST_SEARCH_GRACE_S shorten the quiet wait and the grace,
 * SRS_TEST_STEP_STUCK_S=N takes a step test the runner killed with SIGKILL for stuck in the driver for N s,
 * SRS_TEST_GONE_BEFORE=V makes the card count as gone just before the step at V, SRS_TEST_CARD_UNREADABLE=V as unreadable
 * from the step at V on, SRS_TEST_STEP_NOPIPE=1 as if no pipe for the step test could be made. In a test the
 * real step test runs only with SRS_GPU_SOFTWARE_ONLY=1 and SRS_TEST_KMSG set (a software renderer and a made-up
 * kernel log), and the runner reads the kernel log only from SRS_TEST_KMSG.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_TUNE_RUN_H
#define GPU_TUNE_RUN_H

#include "burner_search.h"

#include <stdio.h>

typedef struct {
    bs_cfg c;
    char pci[16];                   /* "" = the default card */
    char backend[16];               /* the step test's back end: vulkan (default), hip, cuda, opencl */
    int limit_c;                    /* the step test's temperature limit */
    int override_lact;              /* "test anyway" while LACT runs (only when the administrator allows it) */
    int deep_ok;                    /* the user typed the last value of a search past the suggested floor */
    int events;                     /* JSON event lines on standard output instead of plain text */
    int plan_only;                  /* show what the search would do; change nothing */
    int without_watch;              /* --without-service-watch: search although SRS's GPU service's reset watch does not
                                       listen (less safe, said plainly; the window never offers it; 3.0 triple check) */
    char run_id[64];                /* "" = made from the date (the window names its run so it can follow it) */
} gtr_opts;

void gtr_opts_default(gtr_opts *o, int axis);
/* run one search (plan_only: changes nothing, makes no file or folder, works while a search runs). 0 = it found a
   suggestion (checked or not) and the card is back on its start values; 1 = it ended without one (or with only a
   partial one), or the card is not confirmed back; 2 = it did not start (nothing was changed): why on standard error */
int  gtr_search(const gtr_opts *o);
/* is a search of this user running? 1 = yes (*pid, run id); 0 = no */
int  gtr_running(int *pid, char *run, size_t rn);
/* ask the running search to stop (it ends its step at once; its session puts the start values back). 0 = asked; -1 = none runs */
int  gtr_stop(void);
/* a step that never finished in an earlier search of this card: 1 = there is one (*value, when it began; *value =
   BS_UNKNOWN when its note cannot be read or names a value outside +-2000; *ended, may be NULL: GTR_ENDED_*, how that
   search ended). forget: takes the search lock first and removes the note and the marker only while it holds it (never
   while a search runs), and clears the lock file's text */
enum { GTR_ENDED_LOCKUP,            /* it never finished: the PC locked up or restarted, or the search was killed */
       GTR_ENDED_STOPPED,           /* the search was stopped, and the card was not confirmed back on its start values */
       GTR_ENDED_UNCONFIRMED };     /* the search ended, but the card was not confirmed back (the service gone, the card gone) */
int  gtr_crash_get(const char *pci, int axis, int *value, char *when, size_t wn, int *ended);
/* one plain sentence: how a step that never finished ended (GTR_ENDED_*) */
const char *gtr_ended_words(int ended);
int  gtr_crash_forget(const char *pci, int axis);   /* 0 = forgotten (or there was none); -2 = a search runs (nothing removed); -1 = failed */
/* the folders (made when missing, mode 0700) */
const char *gtr_runs_dir(char *b, size_t n);
const char *gtr_results_dir(char *b, size_t n);
/* the history: the newest run records first. Returns the count */
int  gtr_history_list(bs_record *out, int max);
/* "burner history" as text or JSON (a list of the records' summaries). 0 = shown */
int  gtr_history(FILE *f, int json);
/* the event log of a run (its path), for the window to follow */
const char *gtr_events_path(const char *run, char *b, size_t n);

#endif
