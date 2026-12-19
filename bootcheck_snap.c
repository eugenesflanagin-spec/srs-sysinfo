/* bootcheck_snap.c - Boot Check's items, snapshot file and comparison (SRS 4.3). See bootcheck.h.
 *
 * Task 1 (the shared scaffold): stubs that compile and do nothing useful; stream A fills them in (Task 2).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bootcheck.h"

#include <string.h>

int bc_kind_of(const char *key)
{
    (void)key;
    return -1;
}

double bc_tol_of(const char *key)
{
    (void)key;
    return 0;
}

void bc_label(const char *key, char *out, size_t n)
{
    if (out && n) snprintf(out, n, "%s", key ? key : "");
}

int bc_snap_set(bc_snap *s, const char *key, int part, int ok, const char *val)
{
    (void)s; (void)key; (void)part; (void)ok; (void)val;
    return -1;
}

const bc_item *bc_snap_get(const bc_snap *s, const char *key)
{
    (void)s; (void)key;
    return NULL;
}

int bc_snap_write(const char *path, const bc_snap *s)
{
    (void)path; (void)s;
    return -1;
}

int bc_snap_read(const char *path, bc_snap *s)
{
    (void)path; (void)s;
    return -1;
}

int bc_same(const bc_item *a, const bc_item *b)
{
    (void)a; (void)b;
    return 0;
}

int bc_compare(const bc_snap *base, const bc_snap *now, bc_diffs *out)
{
    (void)base; (void)now;
    if (out) memset(out, 0, sizeof *out);
    return 0;
}
