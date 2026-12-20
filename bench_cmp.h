/* bench_cmp.h - "vs last" and "vs best" for every benchmark result (SRS 4.3): each run's rows are kept in
 * $HOME/.cache/srs/bench-rows.tsv (the folder of bench-history.tsv; /tmp/.cache/srs when HOME is unset; not
 * $XDG_CACHE_HOME), and a new result is compared with the last and the best earlier run of the same test, options and
 * build flavour; inside the noise band it says so, it notes the settings that changed since that run (from Boot Check's
 * snapshots) and the run conditions that differed (runcond.h). Writes only that file; reads it, bench-history.tsv and
 * (for the run conditions) world-readable files under /sys and /etc; nothing on the hardware.
 *
 * bench-rows.tsv: one tab-separated line per row of a run, append-only, "-" for an empty field, 10 columns since Task 35:
 *   time     "YYYY-MM-DD HH:MM:SS.mmm" (local time), the same on every line of one run
 *   test     the bench_history_add name ("crypto", "benchmark-ac", ...)
 *   options  bcmp_options_key of the run's params
 *   flavour  bcmp_flavour() of the build that ran it
 *   boot_id  this boot's ID (Boot Check), for the settings note
 *   busy     1 = another program was busy during the run, else 0
 *   row      the row name (the "Row names in bench-rows.tsv" table in docs/SECTIONS/tools.md)
 *   value    the number (C numeric locale, '.')
 *   dir      1 higher is better, -1 lower is better, 0 neither
 *   cond     the run conditions: rc_encode's token ("gov=...;epp=...;...;io=-"), "-" when not known
 * The header line names the columns ("time\ttest\t...\tdir\tcond"). A file made before 4.3's Task 35 keeps its 9-column
 * header and lines (the file is never rewritten); a 9-column line reads as cond "-". Any other number of columns is a
 * malformed line and is skipped.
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
    char cond_note[200];              /* "conditions differed: tuned profile powersave → throughput-performance" or "";
                                         about the same run as settings_note (the last, else the best) */
} bcmp_cmp;
/* one run's rows into $HOME/.cache/srs/bench-rows.tsv (after busy_end; after rc_capture at the run's start, whose copy
   rc_last gives the cond column; without one, rc_read now) */
void bcmp_save(const char *test, const char *options, const bcmp_row *rows, int n);
/* the same with the caller's own busy mark instead of busy_last's (1 = another program was busy during the run, 0 = not):
   for a run that has a busy window of its own and never goes through busy_begin / busy_end (the Efficiency check), so a
   benchmark that ended in the last minute never lends it its mark. bcmp_save = this with busy_last's mark */
void bcmp_save_busy(const char *test, const char *options, const bcmp_row *rows, int n, int busy);
/* the same once more, giving back the time stamp written on the run's lines ("" = nothing was written: no row was a
   result, or the file could not be written); busy < 0 = busy_last's mark. Hand the stamp to bcmp_compare_at */
void bcmp_save_at(const char *test, const char *options, const bcmp_row *rows, int n, int busy, char time[24]);
/* the comparison of one row of the run just measured (reads the file; excludes the run itself) */
int  bcmp_compare(const char *test, const char *options, const bcmp_row *row, bcmp_cmp *c);
/* the same for a run that bcmp_save did or did not write: saved 0 (a Stopped run, a busy Efficiency check) drops nothing
   as "the run itself", so a last run of exactly the same value stays its last. bcmp_compare = saved 1 */
int  bcmp_compare_run(const char *test, const char *options, const bcmp_row *row, int saved, bcmp_cmp *c);
/* the same for a run whose own lines are known by their time stamp (bcmp_save_at's; the History item has it from the
   file): exactly the lines with that stamp are the run itself, whatever was appended after them (another SRS process
   may save the same test between this run's save and its compare). time NULL or "" = the run is not in the file
   (bcmp_compare_run's saved 0). The engines use this one; bcmp_compare is for a caller that has no stamp */
int  bcmp_compare_at(const char *test, const char *options, const bcmp_row *row, const char *time, bcmp_cmp *c);
void bcmp_cells(const bcmp_cmp *c, char *last, size_t ln, char *best, size_t bn);   /* "+4.7 %", "-2.1 %", "-" */
const char *bcmp_flavour(void);       /* "x86-64-v4" ... from bench_build_tag() */
void bcmp_options_key(const char *test, const char *params, char *out, size_t n);   /* params minus run-to-run noise (full=, max=) */
int  bcmp_legacy_rows(const char *test, const char *result, bcmp_row *rows, int max);   /* old bench-history.tsv results */
typedef struct { int (*boot_id)(char id[33]); int (*snap_for_boot)(const char *id, bc_snap *s);
                 int (*setting_changes)(const bc_snap *then, const bc_snap *now, char *out, size_t n); } bcmp_hooks;
void bcmp_set_hooks(const bcmp_hooks *h);   /* tests only; NULL = bc_boot_id / bc_snap_for_boot / bc_setting_changes */

#endif
