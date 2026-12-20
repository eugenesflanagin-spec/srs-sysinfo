"Run on" one CCD for the CPU Benchmark and Cache & Memory (4.3, stream C, Task 31; spec F4). On a two-CCD AMD chip a
benchmark can run on the whole CPU (the default, exactly as before) or on one CCD. This task is the engines' part: the
option in the engines' settings, the check before a run, the pinning, the "Ran on" line and the history record. The
window's choice and the command-line option `--run-on` come with stream A's Task 33 (until then only the test hook below
sets it). Uses F's helpers (`x3d_read`, `x3d_run_parse`, `x3d_run_cpus`, `x3d_run_label`, Task 30). Idea credited to
x3d-toggle (see F-30-run-on.md: idea only, no code).

### Added

- **The option.** `cm_cfg.ccd` (Cache & Memory, `bench_cachemem.h`) and the new `bench_cpu_cfg.ccd` (CPU Benchmark,
  `bench.h`; `bench_run_cfg(mode, seconds, &cfg, o)` - `bench_run` is it with the defaults). `X3D_RUN_ALL` (-1) = the
  whole CPU, the default (`cm_cfg_default`, `bench_cpu_cfg_default`); 0 / 1 = that CCD.
- **On one CCD:** only that CCD's online CPUs that SRS may use (taskset / a cgroup) run the benchmark, one worker thread
  per CPU, so the thread count is at most that CCD's (Cache & Memory: `--threads` / Threads is cut to it). Each worker
  thread pins itself to one of those CPUs (`sched_setaffinity` of the calling thread, as the engines always did per CPU):
  never another program, nothing system-wide, nothing to undo when the run ends. Cache & Memory also measures its clock
  and runs its one-thread Latency tests on that CCD's first CPU, and sizes its test blocks by **that CPU's** caches (a
  CCD 1 run on a 9950X3D uses its own 32 MB L3, not CCD 0's 96 MB; the "Cache sizes" line shows them). Whole CPU still
  reads cpu0's caches, as before.
- **The result says where it ran:** a line `Ran on: CCD 0 (V-Cache)` (or `Ran on: CCD 1`) - in the CPU Benchmark under
  the Run line, in Cache & Memory under "Threads / code" - in both the window / terminal and the saved file
  (`~/.cache/srs/bench-<name>.txt`). A whole-CPU run has no such line.
- **The history record:** the settings field of `bench-history.tsv` and the options of the vs last / vs best rows file
  (`bench-rows.tsv`) end in ` ccd=0` / ` ccd=1` - always the last word, after Cache & Memory's ` mw=stream`,
  ` mem=<N>MiB` and ` partial`, e.g. `threads=8 seconds=1.0 code=AVX-512 ccd=1`; CPU Benchmark
  `mode=benchmark-ac seconds=1 cpus=16 ccd=0`. Whole-CPU settings are unchanged byte for byte, so they keep matching
  older rows. A CCD run is compared only with runs on the same CCD (stream D's rule for `ccd=`, Task 32: never with a
  whole-CPU run, the other CCD or a line from before 4.3), and Cache & Memory's "your usual" RAM speed (the "much lower
  than your usual" check) now also needs the same `ccd=` (missing = whole CPU) - a CCD run never counts for, or is
  judged against, whole-CPU runs.
- **Refused before it starts:** a CCD the CPU does not have - settings copied from another PC, or any CCD on a CPU that
  is not a two-CCD AMD chip (one CCD such as the author's 7800X3D, Intel, Arm, Threadripper / EPYC) - starts nothing
  (no busy sampler, no worker, no result, no history or rows line) and says:
  `CCD 1 is not on this CPU - running on one CCD is only for AMD CPUs with two CCDs (the setting may come from another
  PC). Run it on the whole CPU.` When SRS may not use any of that CCD's CPUs (taskset, a cgroup): `SRS may not use the
  CPUs of CCD 1 (taskset or a cgroup keeps it off them). Run it on the whole CPU.` Return values: CPU Benchmark -1 (as
  its "no efficiency cores" refusal; the CLI exits 1); Cache & Memory 2 = not started (new; the CLI exits 1 and does not
  say "could not allocate"). `bench_ccd_cpus(ccd, ...)` gives the same check and sentence to a caller (the window)
  before it starts a run.
- **Test hooks** (only with `SRS_TESTING=1`): `SRS_TEST_BENCH_CCD=<n>` sets the CCD of a CPU Benchmark / Cache & Memory
  run that chose none (stands for the CLI's choice until Task 33's `--run-on`); `SRS_TEST_BENCH_AFFINITY_DUMP=<file>`:
  each pinned thread appends its own `Cpus_allowed_list` line (`/proc/thread-self/status`) to the file.

### Changed

- Nothing for a whole-CPU run: the same CPUs, threads, pinning, cache sizes (cpu0's), settings string, result and
  history line as before.

### Tests

- `tests/busy_unit.c` (`make test-busy`): `t_bench_ccd_params` (ccd 1 / 0 -> the settings end in " ccd=1" / " ccd=0";
  whole CPU -> unchanged; Cache & Memory's ccd= comes after mw= / mem= / partial; no room -> unchanged, never a cut
  word), `t_bench_ccd_cpus` (on tests/x3d_fixtures: 2ccd-9950x3d CCD 0 -> "CCD 0 (V-Cache)" and only CPUs of 0-7,16-23;
  CCD 1 -> "CCD 1", CPUs 8.. of 8-15,24-30, max honoured (skipped with a message on a runner with fewer than 16 CPUs);
  CCD 2 and -7 refused; 1ccd-7800x3d CCD 1 and CCD 0 -> "CCD 1 / 0 is not on this CPU"; whole CPU -> 0, nothing pinned;
  Intel refused), `t_bench_test_ccd` (the hook: only with SRS_TESTING=1, only digits, never over a chosen CCD),
  `t_mem_usual_ccd` (a CCD 1 run's usual comes from CCD 1 rows only; a whole-CPU run's never from CCD rows; CCD 0 never
  from CCD 1's).
- `tests/busy-bench-test.sh` (`make test-busy`): ONE short Cache & Memory run on CCD 1 of the made-up 2ccd-9950x3d tree
  (`--only l1 --seconds 0.1 --threads 2 --mem-mib 1 --yes`, a quiet made-up /proc, throw-away HOME): exit 0, "Ran on:
  CCD 1" in the output and in bench-cachemem.txt, the history's settings end in " ccd=1", the rows file's options are
  the same string, every pinned thread's Cpus_allowed_list is one CPU of CCD 1 (8 and 9); skipped with a message when
  the runner has no CPUs 8 and 9. Then the one-CCD 7800X3D tree: Cache & Memory on CCD 1 and on CCD 0, and the CPU
  Benchmark on CCD 1 - each refused with the sentence, exit 1, no result, no worker, no history or rows line (the CPU
  Benchmark case runs with `SRS_TEST_BENCH_STOP_ROWS=1` as a safety net only). The script never runs a benchmark when
  the binary lacks the hook. A source check: both engines call `bench_ccd_cpus` before `busy_begin`.

### Docs to fold

- **docs/USER-GUIDE.md, "9.2 Benchmark (Dhrystone and Whetstone)"** and **"9.11 Cache & Memory"**, after the Controls
  paragraph of each (the window's control itself comes with Task 33; fold this text then, or now with the CLI note
  below): add a **Run on** paragraph (F-30-run-on.md has the shared text; for these two pages add):
  "**Run on** (only on AMD CPUs with two CCDs, such as a Ryzen 9 7950X3D or 9950X): **whole CPU** (the default) or
  **CCD 0** / **CCD 1** - the group of cores that shares one L3 cache; on X3D chips the CCD with the stacked cache is
  marked \"(V-Cache)\". On one CCD the benchmark runs only on that CCD's CPU threads (at most that many threads), and each
  of its threads is kept on one of them while it runs; nothing else on the PC is moved or changed. The result says
  \"Ran on: CCD 0 (V-Cache)\", and Benchmark History records `ccd=0` at the end of the settings. A CCD run is compared
  (vs last, vs best, Cache & Memory's \"your usual\" RAM speed) only with earlier runs on the same CCD - never with a
  whole-CPU run or the other CCD. Cache & Memory sizes its cache tests by that CCD's own caches (on a 9950X3D: 96 MB of
  L3 on CCD 0, 32 MB on CCD 1). If the setting names a CCD this CPU does not have (for example settings copied from
  another PC, or any CCD on a one-CCD CPU), the benchmark does not start and says \"CCD 1 is not on this CPU - ... Run
  it on the whole CPU.\" Untested on the author's PC (one CCD): reports welcome."
- **docs/CLI-REFERENCE.md, `bench` - Dhrystone and Whetstone** and **`cachemem` - Cache & Memory Benchmark**: a note
  "Run on one CCD (two-CCD AMD chips): the option `--run-on all|ccd0|ccd1` comes with Task 33. A run on one CCD prints
  `Ran on: CCD 1`, ends its Benchmark History settings with ` ccd=1`, and a CCD the CPU does not have is refused before
  the run (exit status 1, the sentence on the output)."
- **CHANGELOG.md**, `## 4.3.0`, Added (with F's "Run on" line from F-30-run-on.md, replacing its "(Helpers in this
  task; the pages and the CLI option with stream C.)"):
  "- The CPU Benchmark and Cache & Memory can run on one CCD of a two-CCD AMD chip: only the benchmark's own threads
  are kept on that CCD while it runs, the result says \"Ran on: CCD 0 (V-Cache)\", Benchmark History records `ccd=0`, and
  a CCD run is only compared with runs on the same CCD. A CCD the CPU does not have is refused before the run starts."
- **packaging/release-notes** (4.3.0, untested hardware): as F-30-run-on.md - Run on is untested on a real two-CCD chip
  (the author's CPU has one CCD; tested on made-up /sys trees with this PC's CPUs 8 and 9); reports welcome.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
