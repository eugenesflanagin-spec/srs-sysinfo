/* bootcheck_gui.h - srs-gui's Boot Check page and its Overview row (SRS 4.3), and srs-gui's notification step. The
 * helpers the page shares with the command line and the report item are in bootcheck_share.h (no GTK), included here.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_BOOTCHECK_GUI_H
#define SRS_BOOTCHECK_GUI_H

#include "bootcheck_share.h"

/* bootcheck_notify_gui.c: srs-gui --boot-check-notify FILE (no window, no display); exit 0 shown, 2 bad FILE, 3 not shown */
int bootcheck_notify_main(const char *pending_path);

#ifdef GTK_MAJOR_VERSION
/* ---- the page (bootcheck_gui.c; srs-gui only) ------------------------------------------------------------------------ */
/* Operating system > Boot Check (--gui-open=bootcheck): how the last start-up ended, the changes since the good settings
   (Setting | Your good settings | This start-up | Keep), since the previous start-up, every item of this start-up, "These
   are my good settings", "Show older boots...", the two notification options and the boot unit's status line. Opening it
   stores nothing and tells nothing; its readings run in one worker thread at a time. */
GtkWidget *bootcheck_page_new(void);
#endif
/* gui_gtk.c sets it: "Refresh root data at boot" is on (srs-root@USER.service enabled); called in the page's worker */
extern int (*bootcheck_bootroot_on)(void);
/* gui_gtk.c sets it, with SRS_TESTING=1 only: Options > Check each boot and tell me what changed, for the page's test dump
   (SRS_TEST_BOOTCHECK_CLICK=opt:on|off): click 1 / 0 sets the Options entry as a click does, -1 only looks; out (may be
   NULL) = "opt-bootcheck ACTIVE SENSITIVE|LABEL|TOOLTIP". Main thread only */
extern void (*bootcheck_option_test)(int click, char *out, size_t n);
/* the Overview's health-check row, from what is stored only (never a reading, never a folder): text, and the level
   -2 = nothing stored for this start-up (row hidden), -1 unknown, 0 OK, 1 worth a look, 2 a problem */
int bootcheck_overview_row(char *text, size_t n);

#endif
