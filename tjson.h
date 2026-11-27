/* tjson.h - a small JSON reader (tjson.c): keys, array elements, numbers and strings of one JSON text that another
 * program wrote (SRS's GPU service, a GPU Burnin child). Never allocates; NULL / 0 for a missing key or broken JSON.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef TJSON_H
#define TJSON_H

#include <limits.h>
#include <stddef.h>

#define TJ_MAX_ELEMS 4096           /* tj_at gives no element at this index or later: every loop over an array ends (3.0 phase 10 triple check) */
#define TJ_NONE INT_MIN             /* tj_num: null, missing or not a number (the same value as gpu_tune.h's GTN_NONE) */

/* a decimal number at s, the same in every locale: the end of it, or s when there is none */
const char *tj_decimal(const char *s, double *out);
const char *tj_ws(const char *p);
const char *tj_skip_str(const char *p);
/* the end of one value at p; NULL = broken JSON */
const char *tj_skip(const char *p, int depth);
/* the value of key in the object at v; NULL = not an object or no such key */
const char *tj_key(const char *v, const char *key);
/* element i of the array at v; NULL = none (also for i >= TJ_MAX_ELEMS, and when the array is broken before it) */
const char *tj_at(const char *v, int i);
/* a number, rounded to an int (TJ_NONE and 0 for null or anything else; |value| <= 1e9) */
int tj_num(const char *v, int *out);
/* a string value, simple escapes undone (control characters dropped); 0 = not a string */
int tj_text(const char *v, char *out, size_t n);
int tj_true(const char *v);
/* is word one of the strings of the array at v */
int tj_has(const char *v, const char *word);

#endif
