/* cpu_tuning_gui.h - the CPU Tuning window (SRS 4.0 "see everything", chain C, task 13): one toplevel window with six tabs
 * (Monitor, Per core, Checks, Limits, Curve Optimizer, Profiles), opened from the Tools page button "CPU Tuning...".
 *
 *   cpu_tuning_gui.c      the window: tab bar, bottom row (Guide, Copy report), the sampler thread, the exit offer
 *   cpu_tuning_mon_gui.c  the Monitor and Per core pages (limits band, power / clock chart, machine-check strip, core table)
 *
 * Sampling: ONE thread, only while the window is shown (it pauses when the window is hidden or closed, never reads while hidden).
 * Every second it reads a cpm_sample (cpu_mon.h: the PM table through the PLATYPUS limiter, cpufreq, CPPC rank, Tctl) and the
 * machine-check counts (mce_monitor.h), and hands them to the GTK thread. Nothing that can block runs on the GTK thread: the
 * hardware reads (the service's bounded chr_* calls included) are in the sampler, the CO read (gtune_cpu_co) has a thread of
 * its own, at most once a minute.
 *
 * Never shown as clean: a PM table that was not read (no driver, not allowed, test mode), a provisional row (it says "not read
 * (waits for a check on a real CPU)"), a field not checked on a real CPU yet (grey), the PM clock basis (decided at C-1: 100 MHz, scaled by eCLK), a kernel log that was not read, lost or wrapped (the strip says so).
 *
 * The exit offer (ctw_exit_offer): when SRS closes and srs-root's ec_sys marker names the instance SRS loaded (chr_ec_loaded_by_srs),
 * SRS asks "Unload the EC reader (ec_sys) that SRS loaded?"; only a Yes runs `pkexec srs-root --ec-sys unload`.
 *
 * Chain D builds its pages on this (request IR-15 (b)): ctw_tab_box(tab) is the content box of a tab; the weak symbol
 * ctw_install_pages is the ONE build hook. C never defines it. Chain D defines `void ctw_install_pages(void)` once, in its own
 * file; it packs D's controls into ctw_tab_box(CTW_TAB_LIMITS / _CO / _PROFILES). ctw_open() calls it exactly once per window
 * build, right after the six tabs and their C bodies exist, and only when it is defined (&ctw_install_pages != NULL); presenting
 * a window that is already open never calls it again. No call line for it goes into C's files. Linux GUI only, like the window.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CPU_TUNING_GUI_H
#define SRS_CPU_TUNING_GUI_H

#include <gtk/gtk.h>
#include <stdio.h>

#include "cpu_mon.h"
#include "mce_monitor.h"

enum { CTW_TAB_MONITOR, CTW_TAB_PERCORE, CTW_TAB_CHECKS, CTW_TAB_LIMITS, CTW_TAB_CO, CTW_TAB_PROFILES, CTW_TAB_N };

/* create the window or present it (one instance); parent may be NULL */
void       ctw_open(GtkWindow *parent);
/* stop the sampler (called where cycler_tab_shutdown is: after the main loop). Waits at most about 1.5 s for a read in progress */
void       ctw_shutdown(void);
/* the content box of a tab; NULL when the window is not open. CTW_TAB_LIMITS, CTW_TAB_CO and CTW_TAB_PROFILES: chain D packs its
   controls here */
GtkWidget *ctw_tab_box(int tab);
/* the newest sample (GUI thread only), NULL = none yet */
const cpm_sample *ctw_last_sample(void);
/* the one documented build hook for chain D's pages (a weak symbol: C never defines it) */
void       ctw_install_pages(void) __attribute__((weak));
/* the one place the window's text goes to the clipboard: gui_gtk.c gives it clip_redacted (Options > Redact, kept after SRS quits), as
   the Core Cycler's Copy report does. Without a hook the window copies the text as it is */
void       ctw_set_copy_hook(int (*f)(const char *text));   /* f: 0 = copied, -1 = nothing copied (the window then says "Copy failed") */
/* hide (1) or show (0) C's read-only rows and its "with CPU writes" line on CTW_TAB_LIMITS / CTW_TAB_PROFILES; 0 = done, -1 = other tab. The choice is
   remembered: a call made before the window exists (or after it closed) returns 0 and is applied when the tab is built; nothing clears it on close */
int        ctw_ro_hide(int tab, int hide);
/* the Limits, Curve Optimizer and Profiles tabs show the newest values (called after every sample and CO answer; GUI thread only) */
void       ctw_ro_refresh(void);
/* the one place "Open CO Search" goes to open Benchmarks & Stress at the CO search: gui_gtk.c gives it open_item (the button is shown only when
   srs_section_find("co-search") finds the item, so it never shows before chain A's tab is merged) */
void       ctw_set_open_item_hook(void (*f)(const char *id));
/* the Checks tab (cpu_tuning_checks_gui.c, task 15). ctw_checks_busy: 1 while a CPU check runs. ctw_checks_stop: asks the running check to stop
   and waits (at most 15 s) until it has ended and let go of its run lock, its record saying "stopped": SRS closing, SIGTERM / SIGHUP / SIGINT
   (gui_gtk.c's signal hook). Does nothing when no check runs */
int        ctw_checks_busy(void);
void       ctw_checks_stop(void);
/* the exit question for an ec_sys SRS loaded (gui_gtk.c's exit path, after the main loop). Nothing happens without SRS's marker */
void       ctw_exit_offer(void);

/* ---- used by cpu_tuning_mon_gui.c only (the two files of one window) ---- */
/* pause (1) or go on (0) the sampler: the Monitor's Pause button (the chart and the numbers stand still; the sampler reads nothing) */
void       ctw_sampler_pause(int paused);
/* the sampler was paused (1) or let go on (0): the Monitor stops showing its numbers as live (grey, "Paused at ...", the strip "not watching") */
void       ctwm_paused(int paused);
/* a worker thread SRS joins at exit (the same list as the sampler): ctw_worker_start runs f(arg) in a thread (NULL = could not start). *slot (when given) is set to the thread's record BEFORE the thread can run, so f may read it at once (store it in arg's struct); f's very
   last call is ctw_worker_done(its ctw_thr, "name"), after which it touches nothing shared. ctw_shutdown waits at most CTW_JOIN_MS for them */
typedef struct ctw_thr ctw_thr;
ctw_thr   *ctw_worker_start(const char *name, GThreadFunc f, gpointer arg, ctw_thr **slot);
void       ctw_worker_done(ctw_thr *t, const char *what);
/* the window and its one copy path (the Checks tab copies its result through it: Options > Redact, fail closed without the hook) */
GtkWidget *ctw_window(void);
int ctw_own_toplevel(gpointer w);   /* 1 = a normal window SRS built (not a tooltip, menu, popup or tray plug): what the test quit loops may destroy */
int        ctw_copy_text(const char *text);   /* 0 = copied; -1 = NOTHING copied and the window said "Copy failed" (redaction ran out of memory) */
/* the Checks tab (cpu_tuning_checks_gui.c): its body, the tab was shown (look at the gate now), the window closed, the window's close button
   (1 = stay: a check runs and the user chose Keep running) */
GtkWidget *ctwc_checks_page(void);
void       ctwc_shown(void);
void       ctwc_closed(void);
int        ctwc_close_guard(void);
/* SRS's main window closes, hides to the tray or quits while a check runs: asks "Stop it and <where>, or keep it running and stay here?" (honours
   SRS_TEST_LEAVE_ANSWER = stop|keep in a test); Yes calls cpk_stop(). 1 = keep running, stay */
int        ctwc_ask_stop(const char *where);
/* tests: the Checks tab's lines in the dump, its script commands (1 = handled), and ckwait (1 = still waiting) */
void       ctwc_dump(FILE *f);
int        ctwc_script(const char *cmd, const char *arg);
int        ctwc_script_waiting(void);
/* the Monitor / Per core pages' bodies; each is one box */
GtkWidget *ctwm_monitor_page(void);
GtkWidget *ctwm_percore_page(void);
/* a new sample (GUI thread): s, the machine-check counts k (have_k = 0: not read yet), the cores of the sample's topology */
void       ctwm_update(const cpm_sample *s, const mcm_counts *k, int have_k, const int (*cpus)[CT_MAX_SMT], const int *ncpus);
/* the Per core page asks for one CO read now (the page was shown): in a thread, at most once a minute */
void       ctwm_co_wanted(void);
/* the Limits and Profiles tabs' words for the same readings the Monitor shows: the limit with its use ("55.5 W of 140 W (40 %)", or why it
   is not read), the limit alone ("140 W"); the CO sentence (cs_line) and one core's CO cell; the CO answer is cpu_tuning_mon_gui.c's */
void       ctwm_limit_text(const cpm_sample *s, int i, char *b, size_t n);
void       ctwm_limit_value_text(const cpm_sample *s, int i, char *b, size_t n);
void       ctwm_co_line(char *b, size_t n);
int        ctwm_co_cell(int core, char *b, size_t n);
/* the report as text ([cpu-monitor] and [machine-checks] of the newest sample, no host name); g_free it */
char      *ctwm_report_text(void);
/* the window closed: forget the pages' widgets and the chart's history */
void       ctwm_closed(void);
/* tests: what the two pages show, one "key: text" line each */
void       ctwm_dump(FILE *f);

#endif
