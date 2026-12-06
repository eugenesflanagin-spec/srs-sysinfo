/* memtest_gui.h - the Memory Test tab of the Benchmarks & Stress page (SRS 4.0): the profile drop-down, the four boxes
 * (Processor, Memory, Tests, Status), the log, Details, Copy / Save report and the verdict. When the tab opens, the last
 * run's record is shown: a run that ended in a crash (or SRS ended without Stop) gets a banner with Resume / Start over /
 * Dismiss; a damaged record can be discarded (with its reason); another PC's or user's record is never touched.
 *
 * Stop never blocks the window: mtest_stop runs in a thread of its own and the tab says "Stopping..." until the engine
 * has really gone (usually 1 to 3 s, at most about 6.5 s). Quitting SRS or closing the window while a run is going stops
 * it the same way (memtest_tab_stop from the leave guard, memtest_tab_shutdown after the main loop or from gui_gtk.c's
 * SIGTERM / SIGHUP / SIGINT handler), so the record says "stopped", not "probably a crash".
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_MEMTEST_GUI_H
#define SRS_MEMTEST_GUI_H

#include <gtk/gtk.h>
#include <stddef.h>

/* what the main window does for the tab (gui_gtk.c: its own static helpers) */
typedef struct {
    /* before Start / Resume: other loads in this window, the load test terms, and lg_ask(LG_MEMTEST) (another SRS's
       bench.lock: one question names the benchmark). 1 = go ahead; 0 = not now, why says it as a sentence */
    int (*may_start)(GtkWindow *parent, char *why, size_t n);
    /* a run started (1: take bench.lock "Memory Test") or ended (0); the other pages' Start / Run buttons follow */
    void (*changed)(int running);
    /* the name of a load running in this window ("Stress & Burnin", a benchmark, "Core Cycler", "Memory Test"), NULL = none */
    const char *(*other_load)(void);
    /* the user guide at the Memory Test */
    void (*guide)(void);
    /* text to the clipboard as the window's Copy does it (Options > Redact masking, kept after SRS quits) */
    void (*copy_text)(const char *text);
    /* tests only: Menu > Copy This Tab activated as its click does; 1 = the entry was there */
    int (*menu_copy)(void);
    /* the window's SRSDEF.ini written again (the [Memory Test] section is saved with it: memtest_settings_save) */
    void (*save_settings)(void);
    /* a masked copy (malloc) of the text, as Options > Redact masks saved reports (never NULL: a plain copy when nothing matched or
       Redact is off); Save report and Copy report both go through the window's setting */
    char *(*redacted)(const char *text);
} memtest_hooks;

void memtest_tab_hooks(const memtest_hooks *h);
/* SRSDEF.ini [Memory Test]: Profile, Recent TM5 1 .. Recent TM5 10 (gui_gtk.c's settings load / save call these) */
void memtest_settings_load(GKeyFile *kf);
void memtest_settings_save(GKeyFile *kf);
/* the tab's contents (one per window) */
GtkWidget *memtest_tab_build(void);
/* 1 while a run started here is going and no Stop is under way (the leave guard asks) */
int memtest_tab_busy(void);
/* 1 while a run started here is going or its Stop is under way (the quit-signal handler stops it before SRS ends) */
int memtest_tab_running(void);
/* Stop without blocking: the run ends in a thread, the tab shows "Stopping..." (nothing to do when no run is going) */
void memtest_tab_stop(void);
/* Copy report (also Menu > Copy This Tab on this tab): the report as text to the clipboard */
void memtest_tab_copy(void);
/* after the main loop: wait for a Stop under way (or stop a run still going), so the record is final */
void memtest_tab_shutdown(void);

#endif
