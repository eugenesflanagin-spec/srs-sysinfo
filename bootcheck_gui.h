/* bootcheck_gui.h - srs-gui's Boot Check page and its Overview row (SRS 4.3), and the Boot Check helpers the command line
 * (cli.c's cmd_bootcheck), the [bootcheck] report item (sec_os.c) and the page share, so the three show the same facts with
 * the same words from one copy of the logic. bootcheck.h is the fixed contract between the streams, so these are declared
 * here; the shared part needs no GTK (cli.c and sec_os.c include this file too).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_BOOTCHECK_GUI_H
#define SRS_BOOTCHECK_GUI_H

#include "bootcheck.h"

/* bootcheck_notify_gui.c: srs-gui --boot-check-notify FILE (no window, no display); exit 0 shown, 2 bad FILE, 3 not shown */
int bootcheck_notify_main(const char *pending_path);

/* ---- shared reading and storing (bootcheck_state.c) ------------------------------------------------------------------ */
/* srs-root's hand-over folder, ~/.cache/srs/root ("" without an absolute HOME) */
void bc_root_cache(char *out, size_t n);
/* another process holds <data>/login.lock (a login step settling or watching for late data). Read only (/proc/locks,
   matched by the inode); never takes the lock and never makes a folder. Not readable: 0 */
int  bc_login_running(void);
/* this start-up as it can be read now: srs-root's part (always: bc_update never replaces a stored part), the user's part
   unless it is stored, the ending unless it is stored (srs-root's boot data; when that is not there and live_end, the
   journal as the user, which can take about a minute). Not stored, no folder made. The parts bits are the readers'.
   One reading at a time in a process (the readers keep state of their own): wait 0 = return -1 at once when another
   reading runs; else 0 */
int  bc_read_now(bc_snap *now, const char *id, const char *root_cache, int live_end, int wait);
/* now (as bc_read_now read it) becomes what is stored for its start-up plus the parts read now and not stored (shown, never
   compared): what bc_update gives, without storing anything or making a folder. Returns now->parts (the stored parts) */
int  bc_view(bc_snap *now);
/* "These are my good settings" on now (bc_update's result): refused when nothing of the start-up is stored but its ending
   (2, msg = BCW_ACCEPT_NONE); -1 = the good settings could not be saved; 0 = marked (msg = BCW_MARKED) */
int  bc_accept_say(const bc_snap *now, char *msg, size_t mn);
/* the notes after a reading (bc_update's result; user = the user part could be stored, accept = an accept was done):
   the desktop settings shown as read now / the login step still reading / only part of it marked. again = what the user
   does to mark again ("Run --accept again", "Press \"These are my good settings\" again"). "" = nothing to say */
void bc_parts_notes(const bc_snap *now, int user, int accept, const char *again, char *out, size_t n);
/* "Keep this change" for keys (Boot Check item keys), good = the good settings: one sentence per key, "\n" after each,
   into msg (not readable now / not different / not in this start-up / the good settings lack that part / not stored yet /
   kept). 0 = done (also when nothing was kept), -1 = the good settings could not be saved, -2 = out of memory */
int  bc_keep_say(const bc_snap *now, const bc_snap *good, const char *const *keys, int nkeys, char *msg, size_t mn);

/* ---- shared words (bootcheck_render.c) ------------------------------------------------------------------------------- */
#define BCW_ACCEPT_NONE "nothing of this start-up has been read yet, so there is nothing to mark as good; try again in a minute"
#define BCW_MARKED      "Marked this start-up's settings as your good settings."
#define BCW_NO_GOOD     "No good settings yet, so nothing is reported as changed."
#define BCW_ASK_GOOD    "Mark as my good settings?"
#define BCW_SAME_GOOD   "Nothing changed since your good settings."
#define BCW_SAME_PREV   "Nothing changed since the previous start-up."
#define BCW_NO_PREV     "No earlier start-up is stored yet."
#define BCW_SOFTWARE    "Software updates (kernel, command line, microcode, scheduler, firmware) are listed but never notify on their own."
void bc_item_label(const char *key, char *out, size_t n);          /* "Curve Optimizer core 3"; "cpu.co": "Curve Optimizer" */
void bc_item_words(const bc_item *it, char *out, size_t n);        /* its value as shown (ON / OFF, +5), or why it is not read */
int  bc_diff_group(const bc_diff *d);                              /* 0 settings and measured, 1 identity, 2 software */
int  bc_item_kind(const bc_item *it);                              /* BC_* for the item lists ("cpu.co": a setting) */
const char *bc_kind_head(int kind);                                /* "Settings", "Measured", "Identity", "Software" */
/* one change's cells: its label, the value in the other snapshot ("(none)" when added) and now ("gone" when removed);
   note = "same BIOS version: re-flashed" for a BIOS date change alone, else "" */
void bc_diff_words(const bc_diffs *all, const bc_diff *d, char *lab, size_t ln, char *was, size_t wn, char *now, size_t nn,
                   char *note, size_t notn);
int  bc_worth(const bc_diffs *d, const bc_opts *op);               /* changes worth telling (software only when asked) */
/* the status words: which 0 = this start-up's boot settings, 1 = its login settings, 2 = the good settings (good may be
   NULL); returns 1 when it is stored (shown normally), 0 when not */
int  bc_state_words(const bc_snap *now, const bc_snap *good, int which, char *out, size_t n);
const char *bc_end_source(const be_result *e);                     /* "(from srs-root's boot data)" ...; NULL = not said */
void bc_not_compared_words(int n, char *out, size_t on);           /* "2 items were not compared: ..." ("" for 0) */
/* identifiers hidden like the command's output (srs_redact on): fail closed, not checked = replaced */
void bc_redact(char *s, size_t n);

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
/* the Overview's health-check row, from what is stored only (never a reading, never a folder): text, and the level
   -2 = nothing stored for this start-up (row hidden), -1 unknown, 0 OK, 1 worth a look, 2 a problem */
int bootcheck_overview_row(char *text, size_t n);

#endif
