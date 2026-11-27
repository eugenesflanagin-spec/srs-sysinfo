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

/* 3.0: the tab's expert pages (gpu_tune_expert_gui.c; design 4.9), READ ONLY: adds the pages "vrm" (Power stages, detection
   only), "clock-limits" (Exact clock floor / ceiling) and "power-details" (Driver power details) to the tab's stack - by name,
   without a title, so the first row shows no button for them - and returns the second tab row "Expert pages", shown only
   while Options > Show expert GPU pages is on. The VRM page shows its large warning (OK only) every time it comes on
   screen, before its content; closed without OK, the tab goes back to the page it was on */
GtkWidget *gtune_expert_new(GtkWidget *stack);
int  gtune_expert_on(void);                     /* Options > Show expert GPU pages is on */
int  gtune_expert_enable(GtkWindow *parent);    /* the agreement again with one more paragraph and I ACCEPT; 1 = on now */
void gtune_expert_disable(void);
/* the menu's and --gui-open's way in: the SRS Burner tab just raised goes to page ("vrm", "clock-limits", "power-details"):
   in window win the tab its notebook shows (else that window's newest); win NULL: the one on screen, else the newest. The
   VRM page's warning then comes as on every visit. 0 = done, -1 = the expert pages are off (nothing happens) */
int  gtune_expert_go_in(GtkWidget *win, const char *page);
int  gtune_expert_go(const char *page);   /* = gtune_expert_go_in(NULL, page) */
/* the first row's switcher: the expert pages' empty buttons are hidden (call after gtk_stack_switcher_set_stack) */
void gtune_expert_switcher(GtkWidget *switcher);
/* tests: the window's menu handler, so a test script can activate the menu entry "gputune-vrm" exactly as the menu does */
void gtune_expert_menu_hook(void (*fn)(const char *tool));
/* w (a menu entry) is shown only while the expert pages are on */
void gtune_expert_track(GtkWidget *w);
#endif
