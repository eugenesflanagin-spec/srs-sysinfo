Cache & Memory (4.3): the result says when RAM write or copy speed is much lower than your usual, which often means memory
interleaving or a memory channel is off in the BIOS.

### Added

- **"Much lower than your usual" on the Cache & Memory result.** When RAM write speed or RAM copy speed is more than 30 %
  below what this PC usually gets at the same memory speed, the result has an orange **Check** line, for example "RAM copy
  speed is much lower than your usual 82 GB/s - check memory interleaving and channels in the BIOS" (one line for write, one
  for copy, or both). It is shown in the window, on the command line and in the saved result file
  (`~/.cache/srs/bench-cachemem.txt`). It is never in the start-up (Boot Check) notification.
  - "Your usual" is the middle value (median) of the last 5 good Cache & Memory runs in the Benchmark History that were
    measured alike: the same memory speed (MT/s), the same MB unit, the same number of threads, the same vector code
    (`--isa`), the same RAM write method (`--mem-write`) and the same RAM block size (`--mem-mib`). How long each test ran
    (`--seconds`) does not matter. A good run: no other program was busy (the orange "another program was busy" rule:
    10 % of the whole CPU, or 50 % of one core by one program), it was not stopped early, it ran every test (not a partial
    run), and none of its RAM results was "not valid". At least 3 good runs are needed, so the first runs on a PC (or with
    new settings) never show the line.
  - The usual is always shown in GB/s (1 GB = 1,000,000,000 bytes), also when the run used `--mib`.
  - A run with a RAM result marked "not valid" (faster than the memory can deliver - merged pages) never shows the line and
    never counts.
  - A run where another program was busy never shows the line (that run is slow for another reason) and never counts towards
    the usual. The line needs the memory speed, which comes from the root data (Tools > Collect root data (srs-root)); without
    it there is no line.
- **Benchmark History: Cache & Memory settings name two more choices, only when they are not the default:** `mw=stream`
  (streaming stores chosen with `--mem-write stream` on a CPU that would use CLZERO) and `mem=<N>MiB` (a `--mem-mib` other
  than the default 1024). A run with the default settings keeps exactly the same settings text as before. A result with a RAM
  value that is "not valid" ends with `RAM-NOT-VALID` (before `STOPPED`, when both).
- **Benchmark History: Cache & Memory fills `mem_mts` and `mb_bytes`.** `mem_mts` is the memory speed in MT/s (for example
  `6000`; `-` when SRS does not know it), `mb_bytes` is how many bytes one "MB" of that run's result is: `1000000` (the
  default) or `1048576` (with `--mib`). Every other benchmark keeps `-` in both.

### Docs to fold

- **docs/USER-GUIDE.md, the Cache & Memory benchmark part**: a short paragraph "Much lower than your usual": what the orange
  Check line means (RAM write or copy is more than 30 % below the median of your last 5 good runs at the same memory speed),
  what to do (enter the BIOS and check memory interleaving and that every memory channel / stick is detected; then run the
  benchmark again), that it compares only runs measured alike (same memory speed, threads, vector code, RAM write method
  and block size; the test length does not matter), that a run where another program was busy, or with a "not valid" RAM
  result, never shows it or counts, that it needs at least 3 good earlier
  runs and the memory speed from the root data, and that the number is in GB/s even with `--mib`.
- **docs/USER-GUIDE.md, "9.10 Benchmark History"** (and **docs/SECTIONS/tools.md, "Benchmark History"**, "Where Linux gets
  it."): `mem_mts` = the memory speed of a Cache & Memory run in MT/s (`-` unknown); `mb_bytes` = the bytes in one "MB" of
  that run's result (`1000000`, or `1048576` with `--mib`); `-` for every other benchmark. Cache & Memory uses them to find
  "your usual". The Cache & Memory settings text gains `mw=stream` / `mem=<N>MiB` only when not the default, and its
  result ends with `RAM-NOT-VALID` when a RAM value was not valid.
- **docs/SECTIONS/** page of the Cache & Memory benchmark (where its result lines are listed): add the Check line above.
- **docs/CLI-REFERENCE.md, `cachemem`**: the result can have a "RAM ... speed is much lower than your usual N GB/s - check
  memory interleaving and channels in the BIOS" line (no change to options or exit codes).
- **CHANGELOG.md, 4.3.0**: "Cache & Memory says when RAM write or copy speed is much lower than your usual (more than 30 %
  below the median of your last 5 good runs at the same memory speed) - often memory interleaving or a channel turned off in
  the BIOS. The Benchmark History now keeps the memory speed (mem_mts) and MB unit (mb_bytes) of each Cache & Memory run."
- **docs/GLOSSARY.md** (if it has a Memory interleaving entry): "SRS's Cache & Memory result warns when RAM bandwidth drops a
  lot against your usual, which is often interleaving turned off."

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
