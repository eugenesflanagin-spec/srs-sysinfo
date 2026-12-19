### Added

- **Compared with your last and best run (the engine).** SRS now keeps every measured row of a benchmark run in a new
  file, `~/.cache/srs/bench-rows.tsv`, next to the Benchmark History. A new result can then be compared with the **last**
  and the **best** earlier run of the same test, with the same options and the same build flavour (such as `x86-64-v4`).
  A change that is inside the row's normal run-to-run spread is called "within normal variation". A run where another
  program was busy is never counted as the best run, and is marked when it is the last run. When Boot Check has a
  snapshot for the boot of the compared run and for this boot, and a setting changed in between (not software), the
  comparison carries a short note such as "settings changed since that run: FCLK, CO". When nothing newer matches, SRS
  compares with the Benchmark History lines from before 4.3: those match on the test, the row, the settings recorded
  on the line and the build it was made with (when the line has them), and the comparison says "older run". This part is only the engine: the columns appear in the results in a later
  part of 4.3.

### Docs to fold

#### docs/USER-GUIDE.md - Benchmarks, new subsection "Compared with your last and best run" (after 9.10 Benchmark History)

Every benchmark result row gets two extra columns, **vs last** and **vs best**, for example `+4.7 %` and `-2.1 %`.
They compare this run with earlier runs of the same test that used the same options (the same number of threads, the
same seconds per measurement, and so on) and the same build flavour of SRS (`x86-64-v4`, `x86-64-v3`, ...; a build
without optimisation adds `-O0`). The percentage is (this run - that run) / that run x 100, so `+4.7 %` means this run's
number is 4.7 % higher. Whether higher is better depends on the row: more MB/s is better, fewer nanoseconds is better.

- **vs last** is the newest earlier run. If another program was busy during that run, it is marked.
- **vs best** is the best earlier run where no other program was busy. A row with no "better" direction has no best.
- **Within normal variation.** Every row has its own normal spread from run to run. Until a row has 5 earlier runs
  (where no other program was busy) the band is +/- 3 %; from then on SRS works it out from the last 20 of those runs
  (the median absolute deviation x 1.4826, as a percentage of the median). A change inside the band is greyed and
  called "within normal variation".
- **Settings changed since that run: FCLK, CO.** When Boot Check has a snapshot of the settings for the boot the
  compared run was made in and for the current boot, and a setting differs (not software such as the kernel), the
  comparison says which. No snapshot, no note.
- **Older run.** Results saved before SRS 4.3 are only in the Benchmark History. When there is no newer run to compare
  with, SRS uses those older lines of the same test and row, and says so. A line is used only when its settings are the
  same as this run's and it was made by the same build flavour (from its **Build** column); a very old line that has no
  settings, or a Build text SRS does not know, is matched on what it does have. Lines of a run that was stopped, or
  whose self-test failed, are never used.
- The run you just made is never compared with itself. Old runs are never deleted.
- Where the numbers are kept: `~/.cache/srs/bench-rows.tsv`, one line per row of a run: time (to the millisecond),
  test, options, build flavour, boot ID, busy (1 = another program was busy), row, value and direction (1 = higher is
  better, -1 = lower is better, 0 = neither). An empty field is written as `-`. A few hundred bytes per run.

#### docs/CLI-REFERENCE.md - "Load and benchmark commands (make the CPU busy)", the result columns of each benchmark

Each result table gains **vs last** and **vs best** (text: `+4.7 %`, `-2.1 %`, or `-` when there is nothing to compare
with). In JSON each row gets the numbers: `vs_last_pct`, `vs_best_pct`, `noise_pct`, whether each is within normal
variation, whether the last run was busy, whether the comparison is with an older run whose options are unknown, and
the settings note (exact key names: from Task 20). The comparison reads `~/.cache/srs/bench-rows.tsv` and
`~/.cache/srs/bench-history.tsv`; it changes nothing on the hardware.

#### docs/SECTIONS/tools.md - "Benchmark History"

Since 4.3 each run also adds its rows to `~/.cache/srs/bench-rows.tsv` (time, test, options, flavour, boot_id, busy,
row, value, dir), which the "vs last" / "vs best" columns read. The options are the run's settings minus `full=` and
`max=` (they change from run to run on their own), with a decimal comma read as a point (the window writes numbers the
way your language does, the command line always with a point). The file is only ever added to. Old `bench-history.tsv`
lines stay as they are and are used as "older run" when no newer run matches: they match on the test, the row, their
settings (the same way) and the build flavour from their Build column.

### CHANGELOG line (suggested)

- Every benchmark result can now be compared with your last and your best run of the same test, options and build
  (vs last / vs best, with a "within normal variation" band, busy runs never counted as best, and a note when a BIOS
  setting changed since that run). New file: `~/.cache/srs/bench-rows.tsv`.

### Contract for Task 20 (row names, call order)

**Call order, per run:** `busy_end()` -> `bcmp_save(test, params, rows, n)` -> for each row `bcmp_compare(test, params,
&row, &c)` and `bcmp_cells(&c, ...)` -> `bench_history_add(test, params, result)`. `bcmp_save` must come **before**
`bench_history_add`: the older-run fallback reads only `bench-history.tsv` lines dated strictly before the first line of
`bench-rows.tsv`, so a run's own history line never counts. Pass the same raw params string to `bcmp_save` and
`bcmp_compare`, and it must be the **same params string the engine gives `bench_history_add`**: older lines are matched
on `bcmp_options_key(test, their settings column)`. `bcmp_options_key` drops `full=` and `max=`, keeps everything else
(including `ccd=`), and turns a `,` with a digit on both sides into `.` (srs-gui formats params in the user's locale).

**What comes back (`bcmp_cmp`):**

- `bcmp_compare` returns 1 when there is a last or a best run, 0 when there is nothing to compare with, -1 for a NULL
  test, row or result struct. It reads the files only.
- A row whose value is 0 or not a number (not measured) is never saved, and `bcmp_compare` returns 0 for it (no
  comparison, cells `-`), so an engine may call it for every row it shows.
- **Worse** is not a field: a comparison is worse when `pct * row.dir < 0`. A row with `dir` 0 has no best and is never
  coloured. Percent = (this - that) / that x 100.
- `in_noise_last` / `in_noise_best`: |pct| <= `noise_pct`. `noise_pct`: the median absolute deviation of the last 20
  (at most) earlier non-busy values of the row x 1.4826 / their median x 100, once there are at least 5; before that
  3.0. A row with 5 identical earlier values has a band of 0. Older-run (`legacy`) comparisons always use 3.0.
- `last_busy`: the last run was busy (mark it). A busy run is never the best. Busy = `busy_last()` (read inside
  `bcmp_save`, so after `busy_end`) returned a result with `warn != 0`.
- `legacy` = 1: the comparison is with old `bench-history.tsv` lines; show "older run" (no text field for it in
  `bcmp_cmp`; Task 20 renders it). Older lines have no boot ID, so never a settings note. **Matching rule for older
  lines** (controller ruling, replaces "test + row only"): the test and the row always; the options key of the line's
  `settings` column when that column is there (not empty, not `-`); the flavour of its `build` column when that is one
  of `bench_build_tag`'s texts (`x86-64-v4 (AVX-512)` -> `x86-64-v4`, `x86-64-v3 (AVX2)` -> `x86-64-v3`, `x86-64-v2
  (SSE4.2)` -> `x86-64-v2`, `x86-64 baseline` -> `x86-64`, `i686`, `aarch64`, `generic`, plus `-O0` when it says
  `not optimised`). A line without one of the two matches on the other. The time cut-off (above) and the skipped lines (below the table) are unchanged.
- `settings_note`: "settings changed since that run: FCLK, CO", or "". It is about the last run when there is one,
  otherwise the best. A long list is cut at a name and ends in ", ...".
- **The run itself is left out by reading the file alone** (no state kept in the process, so a fresh process making the
  JSON gets the same answer): among the matching lines of the row, the newest group (the lines with the newest one's
  time stamp) is dropped when it holds this row with this value (relative difference <= 1e-9). Values are written with
  the shortest of `%.15g` / `%.17g` that reads back as the same double, in the C numeric locale.
- `bcmp_cells`: `+4.7 %` / `-2.1 %` (`%+.1f %%`), `0.0 %` when it rounds to zero, `-` when there is no comparison.
  The cells use the program's locale (the GUI's decimal comma, like its other numbers); the files never do.

**Row names and units.** Each engine must save its rows with exactly these names and in exactly these units, or a row
does not line up with its older runs. Names are at most 47 characters, with no tab or newline.

| Test (`bench_history_add` name) | Row names | Unit of the value | dir | Older (legacy) rows read from bench-history.tsv |
|---|---|---|---|---|
| `crypto` | `aes-hw 1 thread`, `aes-hw all threads`, and the same for `aes-c`, `sha-hw`, `sha-c` | MB/s | 1 | `aes-hw 5000/100000 ...` pairs; `-` cells skipped |
| `compute` | `<id> 1 thread`, `<id> all threads` for `sgemm`, `dgemm`, `fma-sp`, `fma-dp`, `fft-sp`, `fft-dp`, `nbody`, `mandelbrot`, `raytrace` | GFLOPS (`mandelbrot`, `raytrace`: Mpixels/s) | 1 | `sgemm 100.0/2000.0 ...` pairs; `-` and `WRONG` cells skipped |
| `cachemem` | `mem read`, `mem write`, `mem copy`, `mem latency`, and the same for `L1`, `L2`, `L3` | read / write / copy: MB/s; latency: ns | read / write / copy 1, latency -1 | `mem R W C 80.5ns \| L1 ...`; a 0 (not run) skipped |
| `benchmark-ac`, `-as`, `-dd`, `-dw`, `-ec`, `-ep`, `-lc`, `-lp`, `-pc`, `-pp` | `total DMIPS`, `total MWIPS` (per-CPU rows, if Task 20 adds them, have no older rows) | DMIPS, MWIPS | 1 | the totals before the first `;`; a `(partial)` line is a stopped run and is skipped |
| `pi` | `time` | s | -1 | `12.345 s checked-ok` / `partly-checked`; a `WRONG` line is skipped |
| `os-latency` | `getpid`, `sw-thr-same`, `sw-thr-diff`, `thread`, `fork`, `spawn`, `futex-diff`, `tick1ms p99`, `fault4k`, `fault2m`, `create` (the engine's row keys) | ns: the median; `tick1ms p99`: the 99th percentile | -1 | `getpid 45 ns, switch same-CPU 1.20 µs, ...`; ns / µs / us / ms / s converted to ns |
| `ipi-delay`, `prime`, `storage`, `storage-slc`, `net`, `gpu`, `gpuburn`, `gpucompare`, the Everyday Work tests | Task 20 picks one fixed name and unit per row and adds them to this table | fixed per row | declared per row | none: no older rows (comparisons start with the first 4.3 run) |

Older lines that hold `STOPPED` or `SELFTEST-FAILED` anywhere in the result are skipped whole. A `,` decimal (written
by the GUI in a locale that uses one) is read as a `.`.

**A run on one CCD is compared only with runs on the same CCD (Task 32).** `ccd=` stays in the options key, so `threads=16
ccd=0`, `threads=16 ccd=1` and `threads=16` never match each other. On top of that, when this run's options hold a `ccd=`
token (at the start of the options or after a space; `xccd=1` is not one), no old `bench-history.tsv` line is ever a
candidate: CCD runs are new in 4.3, and an old line with no settings (matched on test + row only) would otherwise be
compared with it. The comparison starts with the second run on that CCD.

### Docs to fold
"A benchmark run limited to one CCD is compared only with earlier runs on the same CCD. Runs from before 4.3 are never
used for it, so its first comparison appears with the second run on that CCD."

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
