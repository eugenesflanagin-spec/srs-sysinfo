Cache & Memory (4.3): the result says when RAM write or copy speed is much lower than your usual, which often means memory
interleaving or a memory channel is off in the BIOS.

### Added

- **"Much lower than your usual" on the Cache & Memory result.** When RAM write speed or RAM copy speed is more than 30 %
  below what this PC usually gets at the same memory speed, the result has an orange **Check** line, for example "RAM copy
  speed is much lower than your usual 82 GB/s - check memory interleaving and channels in the BIOS" (one line for write, one
  for copy, or both). It is shown in the window, on the command line and in the saved result file
  (`~/.cache/srs/bench-cachemem.txt`). It is never in the start-up (Boot Check) notification.
  - "Your usual" is the middle value (median) of the last 5 good Cache & Memory runs in the Benchmark History at the same
    memory speed (MT/s) and with the same MB unit. A good run: no other program was busy (the orange "another program was
    busy" rule: 10 % of the whole CPU, or 50 % of one core by one program), it was not stopped early, and it ran every test
    (not a partial run). At least 3 good runs are needed, so the first runs on a PC never show the line.
  - The usual is always shown in GB/s (1 GB = 1,000,000,000 bytes), also when the run used `--mib`.
  - A run where another program was busy never shows the line (that run is slow for another reason) and never counts towards
    the usual. The line needs the memory speed, which comes from the root data (Tools > Collect root data (srs-root)); without
    it there is no line.
- **Benchmark History: Cache & Memory fills `mem_mts` and `mb_bytes`.** `mem_mts` is the memory speed in MT/s (for example
  `6000`; `-` when SRS does not know it), `mb_bytes` is how many bytes one "MB" of that run's result is: `1000000` (the
  default) or `1048576` (with `--mib`). Every other benchmark keeps `-` in both.

### Docs to fold

- **docs/USER-GUIDE.md, the Cache & Memory benchmark part**: a short paragraph "Much lower than your usual": what the orange
  Check line means (RAM write or copy is more than 30 % below the median of your last 5 good runs at the same memory speed),
  what to do (enter the BIOS and check memory interleaving and that every memory channel / stick is detected; then run the
  benchmark again), that a run where another program was busy never shows it or counts, that it needs at least 3 good earlier
  runs and the memory speed from the root data, and that the number is in GB/s even with `--mib`.
- **docs/USER-GUIDE.md, "9.10 Benchmark History"** (and **docs/SECTIONS/tools.md, "Benchmark History"**, "Where Linux gets
  it."): `mem_mts` = the memory speed of a Cache & Memory run in MT/s (`-` unknown); `mb_bytes` = the bytes in one "MB" of
  that run's result (`1000000`, or `1048576` with `--mib`); `-` for every other benchmark. Cache & Memory uses them to find
  "your usual".
- **docs/SECTIONS/** page of the Cache & Memory benchmark (where its result lines are listed): add the Check line above.
- **docs/CLI-REFERENCE.md, `cachemem`**: the result can have a "RAM ... speed is much lower than your usual N GB/s - check
  memory interleaving and channels in the BIOS" line (no change to options or exit codes).
- **CHANGELOG.md, 4.3.0**: "Cache & Memory says when RAM write or copy speed is much lower than your usual (more than 30 %
  below the median of your last 5 good runs at the same memory speed) - often memory interleaving or a channel turned off in
  the BIOS. The Benchmark History now keeps the memory speed (mem_mts) and MB unit (mb_bytes) of each Cache & Memory run."
- **docs/GLOSSARY.md** (if it has a Memory interleaving entry): "SRS's Cache & Memory result warns when RAM bandwidth drops a
  lot against your usual, which is often interleaving turned off."

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
