Run conditions on every benchmark result and in the Benchmark History (4.3, stream C, Task 36; spec §14 G1). Every
benchmark result now says which software settings it ran under, warns when one of them lowers results, and the history
keeps them. Uses stream F's `runcond.c` (Task 34: `rc_capture`, `rc_last`, `rc_line`, `rc_warning`, `rc_encode`,
`rc_decode`, `rc_diff`) and stream D's conditions note (`bcmp_cmp.cond_note`, Task 35). Idea credited to archmode (see
G-34-conditions.md: idea only, no code). Never a refusal: lines and notes only.

### Added

- **The "Run conditions" line on every result.** Under the title (and under the "another program was busy" line when
  there is one), in the window / terminal and in the saved file (`~/.cache/srs/bench-<name>.txt`):
  `Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range 426-5053 MHz, tuned
  cachyos-gaming, scheduler scx_lavd, THP always` (a storage run adds `, I/O scheduler adios`). The conditions are read
  once when the run starts (`busy_begin` keeps the copy), so they describe the run, not the moment the result is shown.
  Conditions that cannot be read: no line.
- **The warning.** When a condition lowers results, an orange line under it, one of:
  `Warning: Boost was off during this run - results are lower than this CPU can do.`
  `Warning: The CPU governor was powersave during this run - results are lower than this CPU can do.` (only where no
  EPP is in use)
  `Warning: The highest CPU clock was capped at 3000 of 5053 MHz during this run - results are lower than this CPU can do.`
  A lowest clock raised to the highest (the clock pinned at full speed) is not a warning.
- **The warning when the run starts (command line).** `sysreport-search` prints the same `Warning: ...` line on standard
  error as a benchmark starts, so it is seen before a long run, not only at the end. The window shows it in the result.
- **"Changed during the run".** The conditions are read again when the result is made; when they differ from the start,
  an orange line `Run conditions changed during the run: tuned profile cachyos-gaming → none` (each change, "then → now").
- **"Conditions differed" under the comparison.** When the run that vs last / vs best compares with (the same run the
  "settings changed since that run" note is about) ran under other conditions, a line under the "Compared with earlier
  runs" table: `conditions differed: tuned profile powersave → throughput-performance; boost off → on` (a long one ends
  "; ..."). It is a note: it never colours a cell and never changes which runs are compared. Shown like the settings
  note, after it when both are there.
- **History.** `~/.cache/srs/bench-history.tsv` has an 11th column, `conditions`: the conditions as one token
  (`gov=performance;epp=performance;boost=1;min=426;max=5053;hwmax=5053;tuned=cachyos-gaming;sched=scx_lavd;thp=always;io=-`),
  `-` when not known. A file from before 4.3 (5 columns) or from before this change (10) is appended to as it is and still
  reads (a missing column is `-`). The Benchmark History item shows the conditions where they change: a line
  (`    Run conditions: EPP performance, boost off, CPU clock range 426-4200 MHz, ...`) under the newest run and under each
  run whose conditions differ from the run before it (a run without its own line ran under those of the nearest line
  below it), and the warning under every run that one lowered; runs without conditions have no line. Its "Newest run of each test" part shows each test's
  "conditions differed" note, named (`prime: conditions differed: ...`).
- **JSON** (`sysreport-search '-save=[bench-history:json]'`): each newest run has `"conditions"` (the token, `null` when
  not known) and each row `"cond_note"` (`""` = none), next to `"settings_note"`.
- **CPU checks, Efficiency** (it saves a vs last / vs best row) takes its own run conditions when it starts
  (`busy_cond_capture`, busy.c, declared in cpu_checks.h), so its row never carries a benchmark's earlier copy, and its
  comparison text shows the "conditions differed" line after the settings note.
- **Storage runs** record the tested drive's I/O scheduler: the Storage benchmark and the SLC cache test pass the drive
  (`nvme0n1`) when the folder's file system is on one known drive; on several drives (btrfs, md or dm over more than one)
  none is recorded rather than a guess.

### Changed

- `busy_begin` (busy.c) also takes the run conditions (`rc_capture(NULL)`); every engine calls the new
  `busy_cond_begin(o, drive)` (busy.c, declared in bench.h) right after it: the drive for a storage run, the stderr
  warning for a command-line run (an output with `gui` 0; the window passes none). `busy_cond_now` reads them again for
  "changed during the run". busy.c still calls nothing of bench.c, `so_*` or `plat_*` (runcond.c is in T43LIB).
- `bench_cmp` (bench.h) has `cond_note`; `bench_cmp_run` fills it from the first compared row that has one and
  `bench_cmp_show` prints it after the settings note. `bench_cmp_row_now` gives the conditions note too (`cnote`).
- The Benchmark History item reads `bench-rows.tsv` lines with 9 columns or (Task 35) 10 (the newest runs were missing
  from its comparison part and JSON since Task 35 added the `cond` column).
- The Benchmark History item also reads a bench-history.tsv from 4.3 before this change (10 names, 10 columns) and
  `bench-rows.tsv` from before Task 35 (9 columns).
- Tests: under `SRS_TESTING=1` the conditions are read only from a made-up tree (`SRS_TEST_SYSFS_ROOT`, runcond.c's own
  rule); without one nothing is captured or read (no line, `-` in the history), so a test never sees the PC's settings.

### Tests

- `tests/busy-bench-test.sh` (`make test-busy`): the busy prime run on the made-up `boost-off` tree - "Run conditions:
  ..., boost off, ..." and the boost warning right under the busy line, in the output and in bench-prime.txt, each once;
  the warning on standard error; the history header has 11 names, the row 11 columns, `boost=0` in the conditions; the
  rows file's `cond` equals the history's. The quiet run on `normal`: the line, no warning anywhere (output, file,
  stderr), `boost=1`. The history view: a conditions line per run, the boost-off run's warning under it. Two more prime
  runs on `normal` then `no-tuned`: no note after the first, `conditions differed: tuned profile cachyos-gaming → none`
  under the second's comparison (output and file), still compared with the run before; JSON has the run's `conditions`
  and the row's `cond_note` right after `settings_note`; the text view names it. One SLC cache run on a made-up speed
  trace (nothing written to any drive) with the made-up drive `nvme0n1` on the `storage` tree: `io=adios` in the
  history, "I/O scheduler adios" in the result. A source check: every `busy_begin` is followed by `busy_cond_begin(o,
  ...)`, the storage ones with `cond_drive(...)`.
- `tests/bench-history-cpu-test.sh` (`make test-reports`): the old 5-column file still gets one 11-column row, the six
  newer columns `-`; an empty result still 11 columns; in the test program - nothing captured under `SRS_TESTING=1`
  without a tree; the stderr warning for a command-line output on `boost-off` (boost) and `max-capped` / `pinned-low`
  (capped at 3000 of 5053 MHz), none on `normal` / `min-locked`, none for the window or no output; a storage capture
  with `nvme0n1` writes `io=adios`; the tree changed between the start and the render gives `Run conditions changed
  during the run: tuned profile cachyos-gaming → none`.

- Fix round 1: `tests/cpu_checks_unit.c` (`make test-cpu-see`): a benchmark's capture on the made-up `normal` tree
  first, then Efficiency on the test's own tree: its saved row's `cond` is its own tree's token, never `normal`'s.
  `tests/busy-bench-test.sh`: after four prime runs the view has conditions lines under runs 4, 2 and 1 only (run 3 is the
  same as run 2), the warning under run 1; a 9-column `bench-rows.tsv` still reads (newest run compared, conditions
  null). `tests/bench-history-cpu-test.sh`: a 10-column history file keeps its header and row, gets an 11-column row,
  and the view reads it.

### Docs to fold

- **docs/USER-GUIDE.md, the benchmarks chapter's shared part (where the "another program was busy" warning is
  described, 4.3 Task 16):** add after it: "**Run conditions.** Every result has a line `Run conditions: ...` under its
  title: the CPU driver and governor, the EPP and on how many CPUs, boost, the CPU clock range, the tuned profile (while
  tuned runs), the sched_ext scheduler, THP and, for a storage run, the drive's I/O scheduler. They are read when the run
  starts. When one of them lowers results, an orange warning follows: boost off; the governor powersave where no EPP is
  in use; the highest CPU clock capped below what the CPU can reach. Turn boost back on or raise the clock limit and run
  it again before you compare. If they changed while the run was going, a line `Run conditions changed during the run:
  ...` says what changed (then → now)."
- **docs/USER-GUIDE.md, "Compared with earlier runs" (4.3 Task 20, next to the "settings changed since that run" note):**
  "**conditions differed: ...** - the run it is compared with ran under other run conditions (for example `tuned profile
  powersave → throughput-performance; boost off → on`). It is a note: the cells keep their colours and the same runs are
  compared. A long list ends with `; ...`."
- **docs/USER-GUIDE.md, "Benchmark History":** "The run conditions are shown where they change: on a line under the
  newest run and under each run whose conditions differ from the run before it; a run without its own line ran under
  those of the nearest line below it (none for runs before SRS 4.3). A run whose result a setting lowered has the
  warning under it. bench-history.tsv has an 11th column, `conditions`, one
  token such as `gov=performance;epp=performance;boost=1;min=426;max=5053;hwmax=5053;tuned=cachyos-gaming;sched=scx_lavd;thp=always;io=-`
  (`-` = not known). In JSON each newest run has `conditions` and each row `cond_note`."
- **docs/CLI-REFERENCE.md, the benchmark commands' shared notes (prime, pi, crypto, bench, cachemem, storage, ...):**
  "When a run condition lowers results (boost off, the powersave governor without EPP, the highest CPU clock capped), the
  command prints `Warning: <what> during this run - results are lower than this CPU can do.` on standard error as the run
  starts; the result repeats it under `Run conditions: ...`. The run still goes ahead." And, in the `-save=[bench-history:json]`
  entry: the `conditions` and `cond_note` fields.
- **docs/CLI-REFERENCE.md / the man page, files:** bench-history.tsv's columns gain `conditions` (11th).
- **CHANGELOG.md, 4.3 "Added":** "Benchmarks: every result shows its run conditions (CPU driver, governor, EPP, boost,
  clock range, tuned, sched_ext scheduler, THP; the I/O scheduler for storage) and warns when boost is off, the governor
  is powersave or the CPU clock is capped (the command line warns as the run starts); a note when the run it is compared
  with ran under other conditions, and when they changed during the run; the Benchmark History keeps them (a new
  `conditions` column) and shows them under each run."

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
