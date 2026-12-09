/* live_note.h - the one-line note "live CPU settings in effect: ..." for the reports of the other loads (4.0 chain D, Task 16).
 *
 * cpu_tune.c's ctune_live_note() asks the service. A program or test that does not link cpu_tune.c has no such function: the symbol is
 * weak here, so it is NULL there and srs_live_note() says "" (no note, nothing changes). On Windows there is no service: always "".
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_LIVE_NOTE_H
#define SRS_LIVE_NOTE_H

#include <stdio.h>

#if defined(__linux__)
const char *ctune_live_note(void) __attribute__((weak));
static inline const char *srs_live_note(void)
{
    const char *t = ctune_live_note ? ctune_live_note() : NULL;
    return t ? t : "";
}
#else
static inline const char *srs_live_note(void) { return ""; }
#endif

/* the note as the last line of a text report written to f (a blank line, then the note); nothing when no live CPU settings are in effect */
static inline void srs_live_note_file(FILE *f)
{
    const char *t = srs_live_note();
    if (t[0]) fprintf(f, "\n%s\n", t);
}

/* what a green verdict adds when the note is not empty */
#define SRS_LIVE_WITH " with the live CPU settings"

#endif
