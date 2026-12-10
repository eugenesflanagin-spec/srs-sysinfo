/* load_terms_gui.h - the load test terms (gui_gtk.c owns them): the one text and the one "agreed?" answer, so a page of another file
 * (chain D's Check this CO, cpw_co_gui.c) shows the same words and reads the same SRSDEF.ini key ("Accepted Load Test Terms") without a copy.
 * Read-only: only gui_gtk.c's terms dialog ever writes the key.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_LOAD_TERMS_GUI_H
#define SRS_LOAD_TERMS_GUI_H

const char *srs_load_terms_head(void);   /* the dialog's heading */
const char *srs_load_terms_text(void);   /* the terms' words (the plain-English summary), without the closing question */
int srs_load_terms_ok(void);             /* 1 = the current version was agreed (the same test as before any Start / Run) */

#endif
