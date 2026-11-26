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
/* end the page's tuning session with "keep" (the card keeps its values), before a search begins one of its own (SRS's
   GPU service holds one session at a time). Nothing happens while a change of the page is still running. 1 = a session
   was open and is ended now (the card keeps the values tried on the page), 0 = there was none */
int  gtune_tool_end_session(GtkWidget *page);

/* stage a profile's values on the page (pci = its card; v[4]: voltage offset, core clock offset, highest memory clock,
   power limit, GTN_NONE = not set) with "Apply this value" ticked, every other staged change dropped; open_apply = 1
   then opens the page's own Apply... dialog (the warnings, typed confirmations; nothing is sent before Apply there).
   prof: NULL, or the profile the values come from: when it is CHECKED the Apply dialog says how it was checked instead
   of "not checked" - but only while the values sent are exactly these (a slider moved afterwards makes them unchecked
   values again) AND, 3.0 phase 8 triple check, only while the card's other values are those its search had ("checked
   with", bpf_checked_for, tested when the dialog opens): else the dialog says plainly that this apply is NOT checked,
   and why. 0 = staged; -1 = not (why: another card, no agreement, a value outside what the page allows, a change running) */
int  gtune_tool_stage(GtkWidget *page, const char *pci, const int v[4], int open_apply, const void *prof, char *why, size_t n);

/* the tab's "Profiles" page (gpu_tune_profile_gui.c): the profiles, Apply... (staged on Try a setting, whose Apply
   dialog then asks), Save current values as..., Import a search result..., Rename..., the tier, Delete..., Save for
   LACT..., Use at start-up... / Stop using at start-up, Import from Tux Burner...; tool = the Try a setting page */
GtkWidget *gtune_profiles_new(GtkWidget *tool);

/* the tab's "Find a safe undervolt" page (3.0 phase 6, gpu_tune_search_gui.c): it runs the search runner as its own
   process and follows its event log; tool = the Try a setting page beside it (its session ends before a search) */
GtkWidget *gtune_search_new(GtkWidget *tool, int axis);   /* axis: burner_search.h BS_AX_* - one page per search (3.0 phase 8) */

/* 3.0: the tab's live strip under every page (gpu_tune_live_gui.c): the card's live values and "limited by" once a second
   while the tab is on screen, and a fold with the voltage / clock chart, sample sets to compare and the CSV export. Read
   only */
GtkWidget *gtune_live_new(void);
#endif
