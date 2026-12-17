/* sensor_log_gui.h - SRS 4.2.1: the Sensors tab's "Log to file" button and its status line (the CSV sensor log, sensor_log.h).
 * One log at a time per SRS window; it goes on in the background while other tabs are shown, and ends (with its summary
 * written) on Stop, at the end of its duration, or when SRS closes.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_SENSOR_LOG_GUI_H
#define SRS_SENSOR_LOG_GUI_H

#include <gtk/gtk.h>

/* the Start / Stop button for a tab's button row */
GtkWidget *slog_gui_button(void);
/* the status line under the button row ("Logging 23 sensors every 1 s to sensors.csv, 4:12 so far"); hidden while no log ran */
GtkWidget *slog_gui_status(void);
/* end a running log as Stop does and wait for its summary (SRS closing; a no-op without a log) */
void slog_gui_shutdown(void);

#endif
