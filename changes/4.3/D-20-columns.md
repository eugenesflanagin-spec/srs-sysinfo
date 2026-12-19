### Added

- **vs last and vs best on every benchmark result.** Every benchmark result now ends with a **Compared with earlier runs**
  table: each measured row in the result's own words (for example "Memory read", "AES-128-CTR, AES-NI, all threads",
  "Page fault, 4 KiB page"), this run's value, **vs last** and **vs best** (for example `+4.7 %`, `-2.1 %`, `-` when
  there is nothing to compare with yet). Green is better and red is worse (for times and latencies lower is better); a
  change within normal variation is grey and marked `~`. Under the table the result says in words when the last run was
  marked busy (`(busy)`), when it compared with an **older run** (a Benchmark History line from before 4.3), and which
  settings changed since that run (`settings changed since that run: FCLK, CO - see Boot Check`). A row the run did not
  measure is not in the table. The same table, with the same words, is in the window and in the saved result
  (`~/.cache/srs/bench-<name>.txt`), so `-save=[...]` shows it too.
- **CPU Checks > Efficiency** shows the same two columns on its **Work per joule** row (the old line "Compared with the
  run before" is gone; the window's own run-by-run comparison stays).
- **Benchmark History** lists the newest run of each test with its options (the settings the comparison matches on) and
  the two cells of every row; `sysreport-search '-save=[bench-history:json]'` gives the same as one JSON object with
  `vs_last_pct` and `vs_best_pct` per row.

### Row names, units and directions added by Task 20 (the tests D-19's table leaves to Task 20)

The names below are the saved names: the keys in `~/.cache/srs/bench-rows.tsv`, in the Benchmark History item's view and in
its JSON. The result's table shows each row in the result's own words instead (Task 20 keeps the two apart). Every row is
saved with exactly this name and unit. "Higher" = higher is better (dir 1), "lower" = lower is better
(dir -1). None of these tests has older (legacy) rows: their comparisons start with the first 4.3 run. A row that was not
measured (0) is never saved, and no row of a Stopped run of any test is saved (it is still compared and shown).

| Test (`bench-rows.tsv` test) | Row names | Unit | dir | Saved when |
|---|---|---|---|---|
| `ipi-delay` | `sibling avg`, `cross-core avg` (the history line's averages: pairs that share a core, pairs on different cores) | ns | -1 | a finished run (a stopped one has no result) |
| `latency` (Memory Latency: no history line) | `<N> KiB 4K pages`, `<N> KiB 2M pages` for each block size (N = the block size in KiB) | ns | -1 | every measured size; options `largest=<bytes>` |
| `prime` | `time` | s | -1 | not when the count is WRONG |
| `storage` | `seq read`, `seq write`, `4K queued read`, `4K queued write` (Q32T16; Light profile Q8T4 - the profile is in the options), `4K Q1T1 read`, `4K Q1T1 write` | MB/s (average) | 1 | not after an I/O error or a Stop |
| `storage-slc` | `cache size`, `cache speed`, `after cache speed` | GB; MB/s; MB/s | 1 | only when the drop was found; not after an I/O error or a Stop |
| `net` | `loopback TCP 1 stream`, `loopback TCP streams`, `loopback UDP`, `download 1 stream`, `download streams`, `upload 1 stream`, `upload streams` | Mbit/s | 1 | each test that ran |
| `net` | `loopback TCP round trip`, `loopback UDP round trip`, `connect`, `DNS first lookup` | ms (medians; DNS: the first lookup) | -1 | each test that ran |
| `gpu` | `fp32`, `fp16`, `fp64`, `fp16s` (GFLOPS), `int32` (GIOPS), `read`, `write`, `copy`, `upload`, `download` (GB/s) | as listed | 1 | each test that measured right; nothing when the GPU was lost |
| `gpu` | `latency` | µs | -1 | as above |
| `gpuburn` | `GFLOPS` (the compute load, all its devices together) or `VRAM bandwidth` (the VRAM load's probe) | GFLOPS; GB/s | 1 | a PASS only |
| `gpucompare` | `<column> gemm32`, `<column> fma32`, `<column> fma16`, `<column> gemm16lib`, `<column> gemm16mx`, `<column> gemm16ownmx`, and with large matrices `<column> large gemm32`, `large gemm32lib`, `large gemm16`, `large gemm16lib`, `large gemm16mx`, `large gemm16ownmx` (GFLOPS); `<column> copy` (GB/s) - `<column>` = the column's label (at most 24 characters) | as listed | 1 | each cell that measured right; nothing when the GPU failed |
| `gpucompare` | `<column> latency` | µs | -1 | as above |
| `work-compress` | `<codec>-c <k>`, `<codec>-d <k>` (codec = zlib-1, zlib-6, zlib-9, zstd-1, zstd-3, zstd-19, lz4, xz-1, xz-6; k = `1 thread` or `all threads`) | MB/s | 1 | each cell that ran and was right |
| `work-sort`, `work-hash`, `work-text`, `work-interp` | `<id> 1 thread`, `<id> all threads` (the history line's ids: qsort-u64, radix-u64, qsort-str, mkqs-str, crc32, crc32-s8, crc32c, crc32c-hw, xxh64, fnv1a, ...) | the group's unit: Mkeys/s, GB/s, GB/s, Mops/s | 1 | as above |
| `efficiency` (CPU Checks > Efficiency) | `work per joule`; options `seconds=<S> threads=<N>` | passes per joule | 1 | a check with a score while no other program was busy (its own window) |

Notes on D-19's own rows as the engines save them:

- `cachemem`: read / write / copy are always saved in MB/s (1,000,000 bytes): a run in MiB/s is converted, so the two
  units never mix. A run with a RAM result that is not valid (merged pages, `RAM-NOT-VALID`) shows its four Memory rows
  marked "(not valid)" with `-` and saves none of them; its cache rows are saved as usual.
- `benchmark-*` (CPU Benchmark): only the totals (`total DMIPS`, `total MWIPS`); no per-CPU rows. A Stopped run has no
  rows at all (its totals are partial sums).
- `crypto`, `compute`, `os-latency`, `pi`: as D-19's table; a Stopped run, a WRONG test and a failed self-test are not
  saved. `os-latency` saves every measured row by its key (the median), plus `tick1ms p99`.
- `cachemem` older runs: Benchmark History lines keep the numbers in the run's own unit (MB/s or MiB/s), and lines from
  before 4.3 do not say which. D-19's legacy reading takes them as MB/s.

### Docs to fold

#### docs/USER-GUIDE.md - the "Compared with your last and best run" subsection (D-19's), at its end

Every benchmark result ends with a **Compared with earlier runs** table: **Row**, **This run**, **vs last**, **vs best**.
A grey number marked `~` is within normal variation; `(busy)` after a vs last number means that run was made while other
programs were using the CPU (the line under the table says so in words). When the comparison is with a Benchmark History
line from before SRS 4.3, the result says **older run**. When Boot Check saw a setting change since the compared run, the
result says, for example, `settings changed since that run: FCLK, CO - see Boot Check`. The first run of a test with
given options says "Nothing to compare with yet". Each row is named as in the result's own table; a row the run did not
measure is left out. A run that was stopped part-way, gave a wrong result or failed its
self-test is never kept for later comparisons. CPU Checks > Efficiency shows
the same two columns on its **Work per joule** row; an Efficiency check during which another program was busy is not
kept for later comparisons.

#### docs/USER-GUIDE.md - 9.10 Benchmark History

The page now ends with **Newest run of each test, compared with earlier runs**: each test's newest run, its **Options**
(the settings the comparison matches on: the run's settings without `full=` and `max=`), and every row with its value,
vs last and vs best.

#### docs/CLI-REFERENCE.md - "Load and benchmark commands (make the CPU busy)", the result columns of each benchmark

Each result ends with a "Compared with earlier runs" table (Row, This run, vs last, vs best; `-` = nothing to compare
with). The JSON form is the Benchmark History item's: `sysreport-search '-save=[bench-history:json]'` prints one object
`{"newest_runs": [{"test", "options", "time", "busy", "rows": [{"row", "value", "dir", "vs_last_pct", "vs_best_pct",
"noise_pct", "in_noise_last", "in_noise_best", "last_busy", "older_run", "settings_note"}]}]}` for the newest run of each
test (`vs_last_pct` / `vs_best_pct` are `null` when there is nothing to compare with; numbers always use a `.`). Only the
runs made by a build of the same flavour as the one asked are listed. (A benchmark's own `--json` is not added in 4.3.)

#### docs/SECTIONS/tools.md - "Benchmark History"

Below the history table: **Newest run of each test, compared with earlier runs** (Test, Options, Row, Value, vs last,
vs best), read from `~/.cache/srs/bench-rows.tsv`. `[bench-history:json]` gives the same as JSON (see CLI-REFERENCE).

#### D-19-compare.md - "Row names and units" table (Request to D)

Copy the table "Row names, units and directions added by Task 20" above into D-19's table (it replaces the row
"`ipi-delay`, `prime`, ... | Task 20 picks one fixed name ..."), and add `latency` and `efficiency`, which D-19 does not
list.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
