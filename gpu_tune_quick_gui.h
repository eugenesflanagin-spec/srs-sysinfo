/* SPDX-License-Identifier: GPL-3.0-or-later */
/* gpu_tune_quick_gui.h - the SRS Burner (GPU Tuning) tab's "Quick tune" page (SRS 3.0, the owner's request after the
 * RTM build: "an easier to understand setup to test different GPU limits, like Tux Burner"). One screen: the card now,
 * the plan (one row per setting, each with Test... and Find best...), the ticks, the durations, the buttons, the output
 * and the history. It is a FRONT END only: every change goes through Try a setting's Apply path, every test and search
 * through the search pages' own Start (the runner, its argv, its dialogs), the profile and LACT file dialogs are the
 * Profiles page's own. "Apply through LACT..." talks to LACT's daemon (lact_api.c) after SRS's own checks.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef GPU_TUNE_QUICK_GUI_H
#define GPU_TUNE_QUICK_GUI_H

#include <gtk/gtk.h>

/* the page. tool = Try a setting, search[4] = the search pages (burner_search.h BS_AX_* order: undervolt, overclock,
   efficiency, VRAM speed), profiles = the Profiles page: all in the same stack */
GtkWidget *gtune_quick_new(GtkWidget *tool, GtkWidget *const search[4], GtkWidget *profiles);
/* (third Fable check L11) 1 = the page's card is an NVIDIA card (Quick tune is for AMD cards in this version): the tab
   then opens on Try a setting */
int gtune_quick_for_nvidia(GtkWidget *quick);

#endif
