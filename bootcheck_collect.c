/* bootcheck_collect.c - Boot Check's reading of this start-up's snapshot: the root part from srs-root's cache, the user's
 * part, and the wait for both to settle (SRS 4.3). See bootcheck.h. Read only.
 *
 * Task 1 (the shared scaffold): stubs that compile and do nothing useful; stream A fills them in (Task 5).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootcheck.h"

void bc_collect_root(const char *root_cache, bc_snap *s)
{
    (void)root_cache; (void)s;
}

void bc_collect_user(bc_snap *s)
{
    (void)s;
}

int bc_settle(int max_s, char *why, size_t wn)
{
    (void)max_s;
    if (why && wn) snprintf(why, wn, "not built yet");
    return 0;
}
