/* gpu_tune_gui.h - the SRS Burner (GPU Tuning) tab's "Try a setting" page (SRS 3.0 phase 4): the "Modified from stock"
 * badge, the one-time agreement (Unlock GPU tuning...), one staged row per setting, Show what would change, Cancel
 * changes, Apply... with a warning for every change and typed confirmations past the rated limits, and the three "go
 * back" buttons. It never writes to a graphics card: a change is ONE request to SRS's GPU service (gpu_tune.c
 * gtune_send), sent only after the user confirmed the warning dialog. The tab's read-only report stays beside it.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_TUNE_GUI_H
#define GPU_TUNE_GUI_H

#include <gtk/gtk.h>

/* the page. changed (may be NULL) is called after every re-read of the card, with modified = 1 when the card is not at
   factory settings ("Modified from stock"), 0 at factory settings, -1 not known; the tab redraws its report and its
   label's orange dot from it */
GtkWidget *gtune_tool_new(void (*changed)(int modified, gpointer data), gpointer data);
/* read the card, the service and LACT again (the tab's Refresh) */
void gtune_tool_refresh(GtkWidget *page);

#endif
