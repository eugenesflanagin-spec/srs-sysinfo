"Run on" in the window and on the command line (4.3 part A, Task 33; spec F4). Stream C's Task 31 made the CPU Benchmark
and Cache & Memory able to run on one CCD of a two-CCD AMD chip; this task adds the choice: a **Run on** drop-down on both
pages and `--run-on all|ccd0|ccd1` on `bench` and `cachemem`. It also carries stream C's requests for A's files.
Uses F's helpers (`x3d_read`, `x3d_run_choices`, `x3d_run_parse`, Task 30) and C's (`bench_run_cfg`, `cm_cfg.ccd`,
`bench_ccd_cpus`, Task 31). Idea credited to x3d-toggle (see F-30-run-on.md: idea only, no code).

### Added

- **Command line** (`cli.c`, Linux only like every benchmark command): `--run-on all|ccd0|ccd1` on `bench` (the CPU
  Benchmark modes; not on `ipi` / `latency`, which still call it an unknown option) and on `cachemem`.
  - `all` = the whole CPU, the default; accepted on every CPU and reads nothing (nothing is pinned).
  - Any other word: exit 2, `unknown --run-on value 'X' (valid: all, ccd0, ccd1)`.
  - `ccd0` / `ccd1` where Run on is not offered (`x3d_run_parse` -1; only AMD CPUs with exactly two CCDs): exit 2 and a
    sentence that fits the CPU, chosen from the CCD count `x3d_read` found:
    one L3 cache (one-CCD AMD chips, and Intel chips with one L3 too) - `this CPU has one CCD: --run-on is for two-CCD
    chips`; two L3 caches but not AMD (or /proc/cpuinfo unread) - `this CPU is not an AMD chip (or /proc/cpuinfo could
    not be read): --run-on is for two-CCD AMD chips`; three or more - `this CPU has N CCDs: --run-on is for two-CCD
    chips`; no L3 cache readable - `this CPU's CCDs (its L3 caches) could not be read: --run-on is for two-CCD chips`.
    The command name comes first (`bench: ...`), on standard error.
  - Before the question, a CCD run calls `bench_ccd_cpus`: when SRS may not use any CPU of that CCD (taskset, a cgroup)
    it prints the engine's sentence and exits 1, as the run itself would.
  - The question counts the CCD: the CPU Benchmark's text from `bench_ask_text` is changed by `srs_runon_ask_fix`
    (cli.c, shared with the window): "on 8 CPU threads of CCD 1, ..." and, for the one-CPU-at-a-time modes, the time for
    that many CPUs. Cache & Memory says "it loads 8 CPU threads of CCD 0 (V-Cache) and the memory bus".
  - Exit codes kept as C asked: Cache & Memory's 2 (not started: Run on refused, the sentence already printed) exits 1
    without "could not allocate" (that is for a negative return only); the CPU Benchmark's refusal (-1, like the E-core
    one) exits 1.
  - Usage lines, `bench --help`, `cachemem --help` and the main help name the option.
- **Window** (`gui_gtk.c`): a **Run on** drop-down beside the other controls of the CPU Benchmark and Cache & Memory
  pages, with `x3d_run_choices`' labels ("whole CPU", "CCD 0 (V-Cache)", "CCD 1"). The CPU is read once, when the page is
  built (`x3d_read`: small kernel-file reads of /sys, plus /proc/cpuinfo on chips with two L3 caches, on the GTK
  thread; nothing more then); pressing Run with a CCD chosen calls `bench_ccd_cpus` on the GTK thread (the same small
  reads, and the process's CPU affinity); a CCD SRS may not use (taskset, a cgroup) is refused when Run
  is pressed. Shown only when `x3d_run_choices` > 0; a hidden choice always runs on the whole CPU, whatever SRSDEF.ini
  says (a file copied from another PC cannot block every run).
  - Kept per page in SRSDEF.ini: `Benchmark Run On` / `Cache Memory Run On` = `all` / `ccd0` / `ccd1`. Changing it
    writes only that key (as Boot Check's login default does: a full `settings_save` would also store choices nobody made
    yet, such as the Theme); `settings_save` writes the keys only once chosen. Opening a page writes nothing (the
    handler is connected after the saved choice is set).
  - Run: a CCD run calls `bench_ccd_cpus` first; refused -> "Not started: <the engine's sentence>" in the status line,
    nothing starts. The CPU Benchmark's question counts that CCD's threads (`srs_runon_ask_fix`); Cache & Memory's says
    "the chosen CPU threads of CCD 1 (at most its 8)".
  - Worker: the CPU Benchmark runs `bench_run_cfg` with the choice (-1 on a CCD run = not started, "Not started: <why>";
    -1 on a whole-CPU run stays as before, the E-core case); Cache & Memory passes `cm_cfg.ccd`, and its 2 = "Not
    started: <why>".
- **C's merge condition** (status-C.md, Task 17): `cmd_cpu_checks` keeps the last warning in `lastw[sizeof st.warn]`
  (was 200 bytes), so a joined warning of 200+ characters is no longer printed again every 100 ms.

### Tests

- `tests/run-on-cli-test.sh SYSREPORT-SEARCH` (new; run under the GPU-hiding wrapper; Task 23 adds it to a Makefile
  target and to GATES): made-up CPUs from `tests/x3d_fixtures` through `SRS_TEST_SYSFS_ROOT` with `SRS_TESTING=1`, a quiet
  made-up /proc for the busy figures, a scratch HOME and all four XDG folders, a private runtime folder, the GPU service
  socket pointing nowhere, `SRS_TEST_BENCH_CCD` unset (so `--run-on` alone sets the CCD). Help texts; `ipi` / `latency`
  refuse the option; bad values (bogus, ccd2, CCD1, empty, missing) exit 2 on the one- and two-CCD trees; `ccd0` /
  `ccd1` refused with exit 2 and the fitting sentence on the 7800X3D, Intel, two-socket Xeon and empty trees, with
  nothing run (no result, no history line, no pinned thread); `--run-on all` runs on the one-CCD tree (no "Ran on", no
  `ccd=`); on the 9950X3D tree the question counts CCD 1's threads, and one short Cache & Memory run and one short CPU
  Benchmark run (stopped after one CPU) say "Ran on: CCD 1", end their settings in ` ccd=1`, and every pinned thread is
  on CPU 8 or 9 (skipped with a message when the runner may not use CPUs 8 and 9); a source check for `lastw[sizeof
  st.warn]` (a run that makes a 200+ character warning needs C's CPU-check hooks in a combination no test sets up; the
  check pins the line instead).
- `tests/bootcheck-gui-test.sh` (`make test-bootcheck`): the CPU Benchmark and Cache & Memory tabs on the one-CCD and
  Intel trees (no Run on; with a saved `ccd1` from another PC too) and on the two-CCD tree (whole CPU | CCD 0 (V-Cache) |
  CCD 1, whole CPU chosen, SRSDEF.ini untouched); `SRS_TEST_RUNON_PICK=2` (SRS_TESTING=1 only) picks CCD 1 through the
  drop-down: only its key is written (Theme kept, no key of a full save), and it comes back at the next opening. (Run
  is pressed in the fix-round-1 cases below.) The
  tab dump (`SRS_TEST_TAB_DUMP`) has a `runon=` line on these two pages only.
- Fix round 1: `tests/bootcheck-gui-test.sh` presses Run on Cache & Memory (the existing `SRS_TEST_BENCH_AUTO` hook, 0.2 s,
  1 thread) with `Cache Memory Run On=ccd1` saved on the two-CCD tree: under `taskset -c 0-3` the status line and the
  `SRS-TEST: bench run-on not started` line say "Not started: SRS may not use the CPUs of CCD 1 ..." and nothing runs;
  unrestricted it finishes with "Ran on: CCD 1", ` ccd=1` in the history and every pinned thread on CCD 1.
  `tests/run-on-cli-test.sh`: `taskset -c 0-7 ... --run-on ccd1 --yes` for bench and cachemem (exit 1, the sentence, no
  "could not allocate", no result, no history line); the stopped CPU Benchmark run's exit 1 asserted; question-only
  checks for modes pc and dd (count and time follow CCD 1), so a change in bench_ask_text's wording fails a test.

### Notes

- Untested on a real two-CCD chip: the author's PC has one CCD (a Ryzen 7 7800X3D), so the choice is hidden there; it was
  tested on made-up two-CCD CPUs with this PC's CPUs 8 and 9. Reports from two-CCD owners are welcome (release notes).
- The question's thread count for the CPU Benchmark's physical / logical-core modes on one CCD assumes both CCDs have the
  same CPUs (true of every two-CCD Ryzen); a request to C asks for `bench_ask_text` to count the CCD itself.

### Docs (folded here)

- docs/CLI-REFERENCE.md: `bench` and `cachemem` (synopsis, a Run on note, the option row, exit codes) and a new
  "Run on one CCD (`--run-on`)" part with the refusal sentences; the quick list.
- packaging/man/sysreport-search.1: both synopses and a `--run-on` paragraph.
- docs/USER-GUIDE.md: 9.2 and 9.11 - a **Run on** paragraph each (from C-31-run-on.md's and F-30-run-on.md's Docs to
  fold).
- Still for Task 23: CHANGELOG.md 4.3.0 and the release notes (C-31's and F-30's lines; F-30's "(Helpers in this task; the
  pages and the CLI option with stream C.)" can now say "the pages and `--run-on` with Task 33").

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
