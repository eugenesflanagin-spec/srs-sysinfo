/* co_search_gui.h - the CO Search tab of the Benchmarks & Stress page (SRS 4.0, chain A): the CO values the search will use
 * (the CPU's own, its lowest CO), the fixed loads as text, a time estimate, Start search... / Stop / Skip the wait / Copy report /
 * Guide, one row per core as the runner reports it (co_run.h), the status, the verdict and the result to type into the BIOS.
 * Nothing is chosen on the tab but Start itself: the loads and threads are fixed for the search (owner Q11), and the lowest
 * CO is the administrator's limit (Change... asks the system for the password).
 *
 * Start search... shows, in this order: the CPU agreement (this user's, once: tick + I ACCEPT; the service's own, once:
 * the administrator's pkexec step), then the start dialog (limits, estimate, "tested on one PC", the SMU programs found
 * running with a real choice: [Stop it myself first] / [Carry on anyway], and another benchmark's bench.lock). Every
 * warning is shown and the user decides: the tab never answers a question for him (warn, don't refuse). A search the
 * service refuses with a question (another SMU program, the CPU still holds the last session's test values) asks
 * Continue / Cancel. When the tab opens, the last search's record is shown: a search that ended with the PC going down gets
 * a banner with Resume / Start over / Dismiss, a stopped one too.
 *
 * Threads: every call that waits for the service (its status, the CO read, the SMU programs list, the record) runs in a
 * worker thread and comes back in an idle callback; co_run.h's cor_start / cor_resume / cor_stop / cor_tick never block
 * and are called from the main thread. Stop only asks; the tick collects the end. Quitting SRS (the leave guard, the
 * signal handler, the end of the main loop) stops a search in a thread of its own, so the record says "stopped".
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CO_SEARCH_GUI_H
#define SRS_CO_SEARCH_GUI_H

#include <gtk/gtk.h>
#include <stddef.h>

/* what the main window does for the tab (gui_gtk.c: its own static helpers) */
typedef struct {
    /* before Start / Resume: other loads in this window and the load test terms. 1 = go ahead; 0 = not now, why says it */
    int (*may_start)(GtkWindow *parent, char *why, size_t n);
    /* a search started (1: take bench.lock) or ended (0); the other pages' Start / Run buttons follow */
    void (*changed)(int running);
    /* the name of a load running in this window ("Stress & Burnin", a benchmark, "Core Cycler"), NULL = none */
    const char *(*other_load)(void);
    /* the user guide at the CO Search */
    void (*guide)(void);
    /* text to the clipboard as the window's Copy does it (Options > Redact masking, kept after SRS quits) */
    void (*copy_text)(const char *text);
    /* tests only: Menu > Copy This Tab activated as its click does; 1 = the entry was there */
    int (*menu_copy)(void);
    /* tests only: the window's one-load-at-a-time update (the other pages' Start buttons, bench.lock), run once */
    void (*gates)(void);
} co_search_hooks;

void co_search_tab_hooks(const co_search_hooks *h);
/* the tab's contents (one per window); g_object_get_data(page, "srs-controls") = the box under which the caller may put the
   load test terms notice */
GtkWidget *co_search_tab_build(void);
/* 1 while a search started here is going and no Stop is under way (the leave guard asks) */
int co_search_tab_busy(void);
/* 1 while a search started here is going or its Stop is under way (the quit-signal handler stops it before SRS ends) */
int co_search_tab_running(void);
/* Stop without blocking: the search ends in the runner's thread, the tab says "Stopping..." until its tick collects the end */
void co_search_tab_stop(void);
/* Copy report (also Menu > Copy This Tab on this tab): the report as text to the clipboard */
void co_search_tab_copy(void);
/* the window closed while a search goes and the user chose Stop it: Stop, keep win (insensitive, "putting your values back...") and destroy it only
   when the end is collected and the start values are confirmed back; else it stays, with the red line */
void co_search_tab_close_when_done(GtkWidget *win);
/* after the main loop, or from the quit-signal handler: stop a search still going in a thread of its own and wait for its end,
   so the record is final ("stopped") */
void co_search_tab_shutdown(void);

#endif
