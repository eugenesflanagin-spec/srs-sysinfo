/* bootcheck_il.c - Boot Check's memory interleaving read: the decode of srs-root's df.txt (SRS 4.3). See bootcheck.h.
 * Read only.
 *
 * Task 1 (the shared scaffold): a stub that compiles and says "unknown"; stream A fills it in (Task 4).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootcheck.h"

int bc_il_decode(const char *df_txt, int family, int model, int *checked, char *why, size_t wn)
{
    (void)df_txt; (void)family; (void)model;
    if (checked) *checked = 0;
    if (why && wn) snprintf(why, wn, "not built yet");
    return BC_IL_UNKNOWN;
}
