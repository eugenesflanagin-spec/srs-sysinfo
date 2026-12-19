/* bootcheck_gui.h - srs-gui's Boot Check page and its Overview row (SRS 4.3).
 *
 * Task 1 (the shared scaffold): empty; stream A adds the page (Tasks 9 and 10).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_BOOTCHECK_GUI_H
#define SRS_BOOTCHECK_GUI_H

#include "bootcheck.h"

/* bootcheck_notify_gui.c: srs-gui --boot-check-notify FILE (no window, no display); exit 0 shown, 2 bad FILE, 3 not shown */
int bootcheck_notify_main(const char *pending_path);

#endif
