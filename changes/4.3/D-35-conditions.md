### Added

- **"Conditions differed" in vs last / vs best (Task 35).** Each benchmark row SRS keeps in `~/.cache/srs/bench-rows.tsv`
  now also records the run conditions it ran under (governor, EPP, boost, CPU clock range, tuned profile, sched_ext
  scheduler, THP mode; for a storage run, the drive's I/O scheduler), in a new 10th column, `cond`. When the run a
  result is compared with (the last run, or the best when there is no last) ran under different conditions, the
  comparison carries a short note such as "conditions differed: tuned profile powersave → throughput-performance".
  - This is about software settings. Boot Check's note ("settings changed since that run: FCLK, CO") stays for BIOS
    settings, and both can appear together.
  - Conditions never change which runs are compared: a run under another tuned profile is still the "last" or "best"
    run. They only add the note.
  - No note when either run's conditions are unknown: runs saved before this change (their lines have 9 columns), runs
    compared with the old Benchmark History ("older run"), or a run where SRS could not read anything.
  - Existing `bench-rows.tsv` files are not rewritten. They keep their 9-column header. New lines are added with 10
    columns, and SRS reads both kinds.
  - Engine only: the note appears in the results once Task 36 (stream C) shows it.

### Tests

- `tests/bench_cmp_unit.c` (`make test-bench-cmp`, 316 checks):
  - `t_cond_note`: the exact note "conditions differed: tuned profile powersave → throughput-performance". It also
    covers these cases:
    - when this run's own saved line has no conditions, there is no note (even if conditions were captured in the
      process);
    - when the run is not in the file, its conditions come from the run-start copy, or else are read now.
  - `t_cond_note_long`: when many conditions differ, the note fits its 200-byte field and keeps only whole parts
    ("governor powersave → performance"). When parts do not fit, they are left out and the note ends with "; ...",
    like the settings note's ", ...". A note that fits whole has no mark.
  - `t_cond_old_rows`: a 9-column file gives no note and no error, and the numbers are unchanged.
  - `t_cond_same`: no note when the conditions are the same. A `cond` that does not decode, `-`, or a token too long to
    keep whole counts as unknown: the run still counts, but there is no note.
  - `t_cond_does_not_split_matches`: last, best and the normal-variation band all use runs made under different
    conditions.
  - `t_cond_save_roundtrip`: `bcmp_save` writes the 10th column, in this order of preference:
    - the run-start copy (`rc_capture` → `rc_last`), even if the settings changed before the save;
    - otherwise, what is set at the time of the save;
    - otherwise `-`.

    The next compare reads the column back and gives the note.
  - `t_cond_mixed_file`: an old file with a 9-column header and lines, to which 10-column lines are added. The header
    stays (there is only one), both kinds of line are read, and a note appears only when the compared line has
    conditions.
  - `rows-malformed.tsv`: its "too many fields" line now has 11 fields, because 10 is now a valid line.
- The run conditions are read only from made-up trees under the scratch folder. The test sets `SRS_TESTING=1` and
  points `SRS_TEST_SYSFS_ROOT` at an empty folder or at a tree with `etc/tuned/active_profile`, `run/tuned/tuned.pid`
  and `sys/kernel/sched_ext`. `SRS_TEST_THP_DIR` is set only for one case. Nothing reads this PC's `/sys` or
  `/etc/tuned`.
- New fixtures: `rows-cond.tsv` and `rows-mixed.tsv`.

### Docs to fold

#### docs/USER-GUIDE.md - Benchmarks, "Compared with your last and best run" (the subsection D-19 adds after 9.10 Benchmark History)

Add this bullet after "Settings changed since that run":

- **Conditions differed: tuned profile powersave → throughput-performance.** Every run also records the software
  conditions it ran under: the CPU governor, EPP, boost, the CPU clock range, the tuned profile, the sched_ext
  scheduler and the THP mode, and for a storage test the drive's I/O scheduler. When the compared run's conditions
  differ from this run's, the comparison says which ones and how. Runs made under other conditions are still compared.
  The note only tells you why the numbers may differ. There is no note when either run's conditions are unknown, for
  example runs saved before SRS 4.3 had this, or an "older run" from the Benchmark History.

In the "Where the numbers are kept" bullet, add a 10th item to the list of fields, after direction: "and the run
conditions (a short token such as `gov=performance;epp=performance;boost=1;...`, `-` when not known). A file started
before this change keeps its first line and is only added to."

#### docs/SECTIONS/tools.md - "Benchmark History"

In the column list for `~/.cache/srs/bench-rows.tsv`, change "(time, test, options, flavour, boot_id, busy, row, value,
dir)" to "(time, test, options, flavour, boot_id, busy, row, value, dir, cond)". Add this sentence: "`cond` is the run
conditions the run was made under (governor, EPP, boost, clock range, tuned profile, sched_ext scheduler, THP, I/O
scheduler), `-` when not known. Lines written before 4.3 added it have 9 columns and are still read. The "vs last" /
"vs best" comparison uses `cond` only for its "conditions differed" note, never to decide which runs match."

#### docs/CLI-REFERENCE.md - "Load and benchmark commands (make the CPU busy)", the result columns of each benchmark

After the sentence about the settings note, add: "and the conditions note ("conditions differed: tuned profile
powersave → throughput-performance", or empty). Task 36 sets the exact key names."

### CHANGELOG line (suggested)

- vs last / vs best now says when the compared run had different run conditions, for example "conditions differed:
  tuned profile powersave → throughput-performance". Each row in `~/.cache/srs/bench-rows.tsv` gains a `cond` column.
  Older files keep working.

### Contract for Task 36

- **How `cond` is captured.** `bcmp_save` writes `rc_encode(rc_last())`, so the engine must call `rc_capture(blockdev)`
  (inside `busy_begin`, at the start of the run) **before** `bcmp_save`. The full order per run is:
  1. `busy_begin` → `rc_capture`;
  2. the run;
  3. `busy_end`;
  4. `bcmp_save`;
  5. `bcmp_compare` for each row.

  Pass the drive (`"nvme0n1"`) to `rc_capture` for a storage run so the I/O scheduler is recorded. A save without a
  copy, or with one older than 6 hours, records `rc_read(NULL)` at the time of the save, which has no I/O scheduler.
  When nothing can be read, it records `-`.
- **Where `cond_note` comes from.** `bcmp_cmp.cond_note[200]` holds "conditions differed: " followed by
  `rc_diff(then, now)`, or is empty.
  - `then` is the compared run: the same run `settings_note` is about (the last run, else the best).
  - `now` is this run's `cond` from its own saved line, which is the line the self-exclusion drops, and is used even
    when that is `-`. Only when the run is not in the file does `now` fall back to `rc_last()`, then to `rc_read(NULL)`.
  - The note is empty in each of these cases:
    - either side is `-` or does not decode;
    - the comparison is `legacy`;
    - nothing differs.
  - A long text keeps whole parts only, so nothing is cut inside the "→". When parts were left out, it ends with
    "; ...", like `settings_note`'s ", ...", and still fits the 200 bytes.
- **How to show it.** Show it like `settings_note`: one plain line under the row's comparison when it is not empty, in
  the GUI, in the text output and in the report. When both notes are set, show both. It is a note and never colours a
  cell. In JSON, put it next to the settings note.
- `bench_cmp.c` calls only `rc_last`, `rc_read`, `rc_encode`, `rc_decode` and `rc_diff` from `runcond.c` (all in
  `T43LIB`). It still calls nothing from `bench.c`, `so_*` or `plat_*`.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
