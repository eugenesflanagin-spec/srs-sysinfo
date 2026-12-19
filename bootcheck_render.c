/* bootcheck_render.c - Boot Check's words: the notification text, the report item and the JSON (SRS 4.3). See bootcheck.h.
 *
 * Task 1 (the shared scaffold): stubs that compile and do nothing useful; stream A fills them in (Task 8).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootcheck.h"

void bc_notify_text(const bc_snap *now, const bc_diffs *due, int end, char *title, size_t tn, char *body, size_t bn)
{
    (void)now; (void)due; (void)end;
    if (title && tn) title[0] = 0;
    if (body && bn) body[0] = 0;
}

void bc_render(struct srs_out *o, const bc_snap *now, const bc_snap *good, const bc_snap *prev, const bc_opts *op)
{
    (void)o; (void)now; (void)good; (void)prev; (void)op;
}

void bc_json(FILE *f, const bc_snap *now, const bc_snap *good, const bc_snap *prev)
{
    (void)f; (void)now; (void)good; (void)prev;
}
