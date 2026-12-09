/* live_note.h - the one-line note "live CPU settings in effect: ..." for the reports of the other loads (4.0 chain D, Task 16).
 *
 * cpu_tune.c's ctune_live_note() asks the service. A program or test that does not link cpu_tune.c has no such function: the symbol is
 * weak here, so it is NULL there and srs_live_note() says "" (no note, nothing changes). On Windows there is no service: always "".
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_LIVE_NOTE_H
#define SRS_LIVE_NOTE_H

#include <stdio.h>
#include <string.h>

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

/* the note t (a run's own, from its status) as the last line of a text report written to f (a blank line, then the note); nothing when it is empty */
static inline void srs_live_note_file(FILE *f, const char *t)
{
    if (t && t[0]) fprintf(f, "\n%s\n", t);
}

/* what a note says: 1 = live settings were in effect, 0 = none (empty), -1 = unknown ("CPU settings: unknown (...)"). Only 1 earns SRS_LIVE_WITH */
static inline int srs_live_kind(const char *t)
{
    if (!t || !t[0]) return 0;
    return !strncmp(t, "live CPU settings", 17) ? 1 : -1;
}

/* the note of a run from what it said at its start (a) and at its end (b); either may be "". The same -> that. Neither live -> the unknown one, if any.
   Otherwise the settings changed during the run, and the text says what each end was */
static inline void srs_live_merge(char *out, size_t n, const char *a, const char *b)
{
    char x[700];
    static const char pre[] = "live CPU settings in effect: ";
    const char *pa = !strncmp(a, pre, sizeof pre - 1) ? a + sizeof pre - 1 : a, *pb = !strncmp(b, pre, sizeof pre - 1) ? b + sizeof pre - 1 : b;
    if (!strcmp(a, b)) snprintf(x, sizeof x, "%s", a);
    else if (srs_live_kind(a) < 1 && srs_live_kind(b) < 1) snprintf(x, sizeof x, "%s", b[0] ? b : a);
    else snprintf(x, sizeof x, "live CPU settings changed during the run: at the start %s; at the end %s", a[0] ? pa : "none", b[0] ? pb : "none");
    snprintf(out, n, "%s", x);
}

/* what a green verdict adds when the note is not empty */
#define SRS_LIVE_WITH " with the live CPU settings"

#endif
