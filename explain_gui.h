/* SPDX-License-Identifier: GPL-3.0-or-later */
/* explain_gui.h - the Operating system page's "Problems and errors" tab (SRS 3.1): the PC's warnings and errors on the
 * left (level, count, first and last time, where from, the line), the explanation of the chosen line on the right in the
 * design's order (plain words, does it matter, detail, what you can do, which device, words used, sources), filters on
 * top, and an "Explain a line" box below for lines from anywhere. Read only; the logs are read in a worker thread.
 * "Copy for a bug report" always removes identifiers (SRS's redaction plus IP addresses and the user's name).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef EXPLAIN_GUI_H
#define EXPLAIN_GUI_H

#include <gtk/gtk.h>

/* the page. open_item = the main window's "show this item's page" (Open device page uses it) */
GtkWidget *explain_page_new(void (*open_item)(const char *id));
/* 3.1 (design 2.3, the menus' "Explain an error..."): PAGE (explain_page_new's widget, shown in its tab) - its stack
   shows it, and the keyboard goes to the Explain a line box */
void explain_page_focus_line(GtkWidget *page);

#endif
