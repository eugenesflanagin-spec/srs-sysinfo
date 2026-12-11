/* agree_dialog.h - the "tick + type the words" agreement dialog, without any page state (4.0 chain A, Task 13, F12). It was
 * GPU tuning's Unlock dialog (gpu_tune_gui.c on_unlock); now GPU tuning and the CO Search tab both call it, so the two
 * agreements look and behave the same: a modal dialog with the agreement's heading and paragraphs, a tick box ("I have
 * read this and I accept the risk."), a field for the words (exact, capital letters), Cancel (the default) and the OK
 * button, which stays greyed until the tick is set and the words match. Enter in the field never cancels: it accepts when
 * the tick and words are right, else it says what is missing. (4.0.1) The heading and the paragraphs scroll when the screen
 * is too low for them (the monitor the parent window is on); the tick box, the field and the buttons stay below them, always
 * on screen. The CPU Tuning window uses it too (the CPU agreement).
 *
 * It only shows the dialog and says whether the user accepted: saving the acceptance, and anything that follows it, is the
 * caller's (the GPU's conflicting services switch-off, the CPU's administrator step).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_AGREE_DIALOG_H
#define SRS_AGREE_DIALOG_H

#include <gtk/gtk.h>
#include <stdio.h>

typedef const char *(*srs_agree_par_fn)(int i, const char **head);

/* title: the dialog's title, and the OK button's label ("_" + title: Unlock GPU tuning). words: what is typed (I ACCEPT).
   par(i, &head): paragraph i of the agreement (a bold lead-in in *head, may be ""; NULL at the end). hold (may be NULL): the
   caller's own counter, raised while the dialog runs (gpu_tune_gui_dlg.h gtd_run). cur (may be NULL): points at the dialog
   while it runs (the test scripts read it). 1 = accepted (the tick and the words), 0 = Cancel, Escape or the dialog went away.
   The heading is the title. */
int srs_agreement_dialog(GtkWindow *parent, const char *title, const char *words, srs_agree_par_fn par, int *hold, GtkWidget **cur);

/* the same with its own heading (the agreement's title, shown above the paragraphs) and an optional widget between the
   paragraphs and the tick box (GPU tuning's list of conflicting programs; NULL = none) */
int srs_agreement_dialog_ex(GtkWindow *parent, const char *title, const char *heading, const char *words, srs_agree_par_fn par,
                            int *hold, GtkWidget **cur, GtkWidget *extra);

/* tests: a log for the dialog's "Enter in the field - not yet" line (the line the script of gpu_tune_gui.c looks for);
   NULL = none */
void srs_agreement_dialog_log(FILE *f);

#endif
