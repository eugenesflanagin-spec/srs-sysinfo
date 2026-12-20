/* cycler_gui.h - the Core Cycler tab of the Benchmarks & Stress page (SRS 3.2): the time (Quick / Standard / Overnight /
 * Custom minutes per core) with a live estimate, the loads, the Threads choice, Start / Stop / Skip the wait, one row per
 * core as the engine reports it (cycler.h), the status and the verdict, Copy report. When the tab opens, the last run's
 * record is shown: a run that ended in a crash (or SRS ended without Stop) gets a banner with Resume / Start over /
 * Dismiss; a finished or stopped run shows its table.
 *
 * Stop never blocks the window: cc_stop runs in a thread of its own and the tab says "Stopping..." until it is done.
 * Quitting SRS or closing the window while a run is going stops it the same way (cycler_tab_stop from the leave guard,
 * cycler_tab_shutdown after the main loop, or from gui_gtk.c's SIGTERM / SIGHUP / SIGINT handler: a shutdown or a
 * logout), so the record says "stopped", not "SRS stopped without Stop" (or, after a restart, "probably a crash").
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_CYCLER_GUI_H
#define SRS_CYCLER_GUI_H

#include <gtk/gtk.h>
#include <stddef.h>

/* what the main window does for the tab (gui_gtk.c: its own static helpers) */
typedef struct {
    /* before Start / Resume: other loads in this window, the load test terms, another SRS's bench.lock.
       1 = go ahead; 0 = not now, why says it as a sentence */
    int (*may_start)(GtkWindow *parent, char *why, size_t n);
    /* a run started (1: take bench.lock) or ended (0); the other pages' Start / Run buttons follow */
    void (*changed)(int running);
    /* the name of a load running in this window ("Stress & Burnin", a benchmark, "Core Cycler"), NULL = none */
    const char *(*other_load)(void);
    /* the user guide at the Core Cycler */
    void (*guide)(void);
    /* text to the clipboard as the window's Copy does it (Options > Redact masking, kept after SRS quits) */
    void (*copy_text)(const char *text);
    /* tests only: Menu > Copy This Tab activated as its click does; 1 = the entry was there */
    int (*menu_copy)(void);
    /* 1 = Options > Redact is on: the summary file a run saves hides identifiers, as Copy report does (NULL = off) */
    int (*redact)(void);
} cycler_hooks;

void cycler_tab_hooks(const cycler_hooks *h);
/* the tab's contents (one per window); g_object_get_data(page, "srs-controls") = the box under which the caller may put
   the load test terms notice */
GtkWidget *cycler_tab_build(void);
/* 1 while a run started here is going and no Stop is under way (the leave guard asks) */
int cycler_tab_busy(void);
/* 1 while a run started here is going or its Stop is under way (the quit-signal handler stops it before SRS ends) */
int cycler_tab_running(void);
/* Stop without blocking: the run ends in a thread, the tab shows "Stopping..." (nothing to do when no run is going) */
void cycler_tab_stop(void);
/* Copy report (also Menu > Copy This Tab on this tab): the report as text to the clipboard */
void cycler_tab_copy(void);
/* after the main loop: wait for a Stop under way (or stop a run still going), so the record is final */
void cycler_tab_shutdown(void);

#endif
