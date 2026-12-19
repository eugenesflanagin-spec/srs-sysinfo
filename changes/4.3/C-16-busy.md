Every benchmark (4.3): the result says when another program was busy during the run, and the Benchmark History keeps the figures.

### Added

- **A warning line on every benchmark result** when another program was busy while the benchmark ran: for example
  "Warning: another program was busy during this run: amiberry used 58 % of one core (4 % of the whole CPU): results will be
  lower", or "Warning: another program is using 12 % CPU (firefox 40 % of one core): results will be lower". It is orange and
  comes right under the result's title, before the figures, in the window, on the command line and in the saved result file (`~/.cache/srs/bench-<name>.txt`). A run on a quiet PC has no such line.
  The rule: other programs together used 10 % or more of the whole CPU, or one program used 50 % or more of one core (the same
  rule and the same way of measuring as the CPU checks). SRS's own programs and the kernel's own threads never count as
  "another program".
  Every benchmark does this: CPU Benchmark (every mode), CPU IPI Delay, Memory Latency, Cache & Memory, CPU Compute, Crypto,
  Prime Sieve, SRS Pi, OS Latency, Everyday Work, Storage, Storage SLC cache, Network, GPU Benchmark, GPU Burnin and GPU Compute
  comparison. For the CPU and memory benchmarks the share of the whole CPU comes from the CPU's own busy time (twice a second);
  for the storage, network and GPU tests it is added up from what each program used.
- **Benchmark History: five more columns** after `build`: `other_cpu_pct` (the other programs' share of the whole CPU, a whole
  number; `0` on a quiet PC; `-` when it was not measured), `busiest` (the busiest other program's name, `-` when none used any
  CPU), `busiest_core_pct` (its share of one core, `-` when none; both shares are rounded down, so a stored 10 or 50 always means the
  result had the warning line), `mem_mts` and `mb_bytes` (Cache & Memory only, added later in
  4.3; `-` until then). No field is ever empty.
- **The Benchmark History view** has a new **Other programs** column, for example "6 % of the CPU, amiberry 58 % of one core".
  A run where another program was busy starts with **BUSY:** (in orange); runs from before 4.3 show `-`. A note under the table
  says what the column means.

### Changed

- No field of a history line is ever empty any more: an empty result (for example CPU Compute with every test skipped) is
  written as `-`, and a tab or line break inside a field as `?`, so the columns never shift.
- A history file written before 4.3 (five columns) keeps working: SRS goes on adding lines to it as it is (its first line is
  not rewritten), and the view shows `-` in Other programs for the old lines. A new file starts with all ten column names.

### Docs to fold

- **docs/USER-GUIDE.md, chapter 9 Tools, before or after "9.10 Benchmark History" - a new short part "Another program was
  busy"** (plain words): what the orange "Warning: another program ..." line under a benchmark result means, the rule (10 % of
  the whole CPU together, or 50 % of one core by one program), that SRS's own programs and kernel threads never count, that it
  is in the window, on the command line and in the saved result, and the advice: close the other program and run the benchmark
  again before comparing results. Name the benchmarks it covers (the list above). Mention that it is the same rule as the CPU
  checks use.
- **docs/USER-GUIDE.md, "9.10 Benchmark History"**: the file's columns become "time, test, settings, result, build,
  other_cpu_pct, busiest, busiest_core_pct, mem_mts, mb_bytes"; describe the five new ones (as under Added) and the
  **Other programs** column of the view with its **BUSY:** mark; an older five-column file keeps working, old lines show `-`.
- **docs/SECTIONS/tools.md, "Benchmark History"**: "What you see." gains "Other programs (how much of the whole CPU other
  programs used during the run, and the busiest one; BUSY: when another program was busy enough to lower the result)"; "Where
  Linux gets it." names the ten columns and says an older five-column file is still read (missing columns = `-`).
- **docs/CLI-REFERENCE.md**, at each benchmark command (or once, where the benchmark commands are introduced): the result can
  end with an orange "Warning: another program ..." line when another program was busy during the run (no change to options
  or exit codes).
- **CHANGELOG.md, 4.3.0**: "Every benchmark result now says when another program was busy during the run (10 % of the whole
  CPU, or 50 % of one core by one program), and the Benchmark History keeps how busy the PC was and the busiest other program
  (new columns; older history files keep working)."
- **docs/GLOSSARY.md** (if it has a Benchmark History or a "busy" entry): "Other programs (busy PC)" - the share of the whole
  CPU that programs other than SRS used during a run.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
