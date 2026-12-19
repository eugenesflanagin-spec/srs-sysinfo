/* bench_cmp.h - "vs last" and "vs best" for every benchmark result (SRS 4.3): each run's rows are kept in
 * $XDG_CACHE_HOME/srs/bench-rows.tsv, and a new result is compared with the last and the best earlier run of the same test,
 * options and build flavour; inside the noise band it says so, and it notes the settings that changed since that run
 * (from Boot Check's snapshots). Reads and writes only that file; nothing on the hardware.
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef SRS_BENCH_CMP_H
#define SRS_BENCH_CMP_H

#include <stddef.h>
#include "bootcheck.h"
#define BCMP_NOISE_DEFAULT_PCT 3.0
#define BCMP_NOISE_MIN_RUNS 5
enum { BCMP_HIGHER_BETTER = 1, BCMP_LOWER_BETTER = -1, BCMP_NO_DIRECTION = 0 };
typedef struct { char row[48]; double v; int dir; } bcmp_row;
typedef struct {
    int have_last, have_best, last_busy, legacy, in_noise_last, in_noise_best;
    double vs_last_pct, vs_best_pct, noise_pct;
    char settings_note[120];          /* "settings changed since that run: FCLK, CO" or "" */
} bcmp_cmp;
/* one run's rows into $XDG_CACHE_HOME/srs/bench-rows.tsv (after busy_end) */
void bcmp_save(const char *test, const char *options, const bcmp_row *rows, int n);
/* the comparison of one row of the run just measured (reads the file; excludes the run itself) */
int  bcmp_compare(const char *test, const char *options, const bcmp_row *row, bcmp_cmp *c);
void bcmp_cells(const bcmp_cmp *c, char *last, size_t ln, char *best, size_t bn);   /* "+4.7 %", "-2.1 %", "-" */
const char *bcmp_flavour(void);       /* "x86-64-v4" ... from bench_build_tag() */
void bcmp_options_key(const char *test, const char *params, char *out, size_t n);   /* params minus run-to-run noise (full=, max=) */
int  bcmp_legacy_rows(const char *test, const char *result, bcmp_row *rows, int max);   /* old bench-history.tsv results */
typedef struct { int (*boot_id)(char id[33]); int (*snap_for_boot)(const char *id, bc_snap *s);
                 int (*setting_changes)(const bc_snap *then, const bc_snap *now, char *out, size_t n); } bcmp_hooks;
void bcmp_set_hooks(const bcmp_hooks *h);   /* tests only; NULL = bc_boot_id / bc_snap_for_boot / bc_setting_changes */

#endif
