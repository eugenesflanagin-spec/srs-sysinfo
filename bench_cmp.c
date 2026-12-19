/* bench_cmp.c - "vs last" and "vs best" for every benchmark result (SRS 4.3). See bench_cmp.h.
 *
 * Task 1 (the shared scaffold): stubs that compile and do nothing (no comparison); stream D fills them in (Task 19).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "bench_cmp.h"

#include <string.h>

void bcmp_save(const char *test, const char *options, const bcmp_row *rows, int n)
{
    (void)test; (void)options; (void)rows; (void)n;
}

int bcmp_compare(const char *test, const char *options, const bcmp_row *row, bcmp_cmp *c)
{
    (void)test; (void)options; (void)row;
    if (c) memset(c, 0, sizeof *c);
    return 0;
}

void bcmp_cells(const bcmp_cmp *c, char *last, size_t ln, char *best, size_t bn)
{
    (void)c;
    if (last && ln) snprintf(last, ln, "-");
    if (best && bn) snprintf(best, bn, "-");
}

const char *bcmp_flavour(void)
{
    return "";
}

void bcmp_options_key(const char *test, const char *params, char *out, size_t n)
{
    (void)test; (void)params;
    if (out && n) out[0] = 0;
}

int bcmp_legacy_rows(const char *test, const char *result, bcmp_row *rows, int max)
{
    (void)test; (void)result; (void)rows; (void)max;
    return 0;
}

void bcmp_set_hooks(const bcmp_hooks *h)
{
    (void)h;
}
