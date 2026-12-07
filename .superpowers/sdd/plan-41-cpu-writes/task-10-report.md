# Task 10 report: sysreport-search cpu-tune (CO and boost; limits join in Task 12)

Status: DONE_WITH_CONCERNS. Branch 4.0-cpu-write, base 4520934, not pushed.

## What was built
- cli.c: USAGE word `cpu-tune` after `gpu-tune`, dispatch line after the `gpu-tune` line, `cmd_cpu_tune` and helpers (ct_*) before `cmd_gpu_compare`.
  Subcommands: status [--json], agree [--show|--withdraw], set-co, set-boost, set-limits (refused: "limits come with a later step of this build", exit 2),
  profile list/show/compare/save [--from now|start]/apply/rename/delete, check-write co CORE / boost [--core C].
- One session engine (`ct_engine`) for every changing command; single exit path: end session, confirm return, read every value again, compare with start
  (MISMATCH -> 4), then `ctune_write_unlock`, then `ctune_quiet_close`. Order: agreement, `ctune_quiet_open`, `ctune_write_lock` (exit 1), `ctune_write_blocked` (exit 1,
  "change CPU settings between tests"), status/gates, bounds, earlier-boot text (ack), program warnings, `ctune_write_ask` text, YES (or --yes), program answers,
  signal handlers (`cycle_signals`), quiet wait / quiet-unknown question, begin (with the SMU-tool and not-reset questions, each once), body, hold, end.
- Hold loop: heartbeat from the command's own loop (`ppoll` 100 ms steps), overdue heartbeat checked first (SIGSTOP wake -> "the service put the start values back", exit 0).
  Without --for: cap line "...after 1440 minutes (24 h)" printed first. Drift (`ctune_drift`) shown every 30 s, never fought.
- Exit codes: 0 / 1 / 2 / 3 / 4, precedence 4 > 3 > 1 (`ct_worse`). Ctrl+C and SIGTERM end a hold with 0.
- cpu_tune.c/.h (D's section, appended, no A line changed): `ctune_read_now` (read-only CO + boost/EPP/highest clocks through ct_root) and `ctune_cpu_id` (model, codename, cores).
- Test seams (only with SRS_TESTING=1): SRS_TEST_CPUTUNE_MINUTE_S (length of a minute), SRS_TEST_CPUTUNE_HB_MS (heartbeat interval).
- packaging/man/sysreport-search.1: SYNOPSIS word and a cpu-tune entry. Makefile: `cpu-tune-cli` target (+ .PHONY).
- tests/cpu-tune-cli-test.sh (159 checks): help, no-agreement, agree-needs-tty, status-reads-only, usage, set-boost-hold, hold-cap, hold-sigterm/SIGINT/SIGHUP,
  hold-sigkill, hold-sigstop, nohup, lock-held, co-search-refused, bench-ask, set-boost-epp-locked, set-co-positive, set-co-order, pstate-tool-noninteractive,
  SMU-tool warning (flag answers exactly the warning shown), load-running, quiet-wait, quiet-unknown, crash-ack, not-reset (--accept-current-co),
  profile-cycle, profile-other-cpu, limits-in-profile, check-write-co, check-write-boost (performance and powersave governors), safety-stop-exit, return-fails-exit, read-only-cpu.

## Tests
- RED first: with no implementation `make cpu-tune-cli` gave 126 FAIL lines ("invalid choice: 'cpu-tune'"); saved at scratchpad red-keep.txt.
- GREEN: `make cpu-tune-cli`: ALL OK (159 ok, 0 FAIL). First green run had 1 test typo (limit key is ppt_w) and 1 missing hint (not-reset words did not name the flag); both fixed.
- make native: 0 warnings. test-cpu-write, test-burnerd, test-co-search, co-search-cli, test-cycler, test-load-gate: see the last section.

## Decisions and concerns
1. Exit 3 vs 4: the task text describes A's pattern "exit 3 when the start values are not confirmed back"; the Task 10 brief says 3 = safety stop with values back and 4 = NOT back. The brief is followed (4).
2. Quiet gate "unknown" (log cannot be watched): the brief names no flag. Terminal: typed CARRY ON; no terminal: exit 2 with the warning. --yes never answers it.
3. Flag for the not-reset questions: `--accept-current-co` (same name as A) answers both the CO question (CTUNE_ASK_CURRENT) and the boost one (boost_ask: end session, begin again with accept_current). Typed CONTINUE in a terminal.
4. `ppoll` is declared by hand in cli.c (the file is not built with _GNU_SOURCE).
5. `profile compare` shows "-" in the BIOS column: start values exist only inside a session; `profile save --from start` begins a session only to read them (no write, no hold) and goes through the engine's gates.
6. `ct_programs` -1 (cannot look) prints a warning and goes on; the service itself asks again on the call (pstate-tool-*).
7. A SMU-tool/pstate-tool carried on is written in the final "Report: carried on with ..." line; exit stays 0 (not a failure).
8. set-limits and limit steps in a profile are refused until Task 12. Profile files take [Limits] keys ppt_w, tdc_a, edc_a, tctl_c.
9. Paperwork not done here (Task 17): README, CLI reference, guide.

## Final suite results (all rc 0 on the committed tree)
make native (0 warnings), test-cpu-write, test-burnerd, test-co-search, co-search-cli, test-cycler, test-load-gate, cpu-tune-cli (ALL OK, 159 checks).

## Fix round 1 (review task-10-review.md)
RED evidence: with C-1, I-1 and I-2 reverted in one mutant (cli.c restored byte-identical afterwards), `make cpu-tune-cli` failed exactly the new tests for them
(second program's warning missing; boost written when it starts off; profile apply refused with exit 1). The I-3 / I-4 / I-5 tests need flags and behaviour that
did not exist before (`--no-mce-watch-ok`, `--accept-current-boost`, flags on `save --from start`), so they are red by construction; they were not run against the old binary.
- C-1: no standing answer. `ctune_set` / `ctune_boost_set` always send ignore 0 first. After a refusal: if the programs now running (ctune_tools / ctune_programs)
  are all in the per-session set of answered names, ignore 1 is re-sent without asking; otherwise THIS refusal's warning is shown and answered (flag or typed CARRY ON),
  and the names are added to the set and to the Report line. Tests: a RyzenAdj that appears after the first set-co answer shows its own warning; a `tuned` that appears
  after the pre-scan answer shows its own warning (test seam SRS_TEST_CPUTUNE_STEP_MS, SRS_TESTING=1 only, pauses between steps). Note: the service checks kernel-power programs
  only at the first boost request, so the realistic window is between the pre-scan and that request.
- I-1: check-write boost skips the boost step and the highest-clock step when boost starts off (said in words); EPP steps one word toward `power` only and is skipped
  (with the reason) when already `power`; read-back lines name the chosen core. Tests for all of them (also `--core 3`).
- I-2: profile apply refuses for a locked EPP only when a CPW_STEP_EPP is planned. Test under the performance governor.
- I-3: `profile save --from start` parses CTO_COMMON | CTO_FROM and passes the user's flags to the engine; yes is not forced (YES / bench.lock asked like everywhere else).
  Tests: exit 2 without YES, --yes, bench.lock question, --ignore-smu-tool honoured, no write, lock released.
- I-4: `--no-mce-watch-ok` answers only the unknown machine-check watch; named in the refusal, help and man page; Report line "an unwatched kernel log". Tests: no terminal with / without the flag, and the typed CARRY ON in a terminal.
- I-5 (R-2): `--accept-current-co` answers only the CO question; `--accept-current-boost` answers only cpu-boost-not-reset. When the CO question is asked and the earlier boot's boost record is
  pending (sv.prev_set.boost >= 0) the boost text is shown too and both answers are required before the one accept_current is sent. Tests: each flag alone, both flags.
- I-6: the end before the re-begin is checked; an unconfirmed end, or a refused re-begin that leaves the session held, goes through `ct_finish` (exit 4 if never confirmed) before the lock is released.
  No RED test: the fake service cannot make an end fail at that point; verified by reading only.
- Minors done: M-1 (declined begin questions exit 2), M-2b (Report says the CPU's present values were kept as start), M-3 (no further steps after Ctrl+C), M-6 (EPP in the final compare; no "Done" when
  the values could not be read again), M-8 (nanosleep, no hand-declared ppoll), M-10, M-11 (dead code), M-12a (precedence 4 > 3 in one run).
- Minors left: M-2a (earlier-boot text shows the CO only), M-4 (quiet gate re-check before each step), M-5 (questions mid-session block the heartbeat), M-7 (hold ended early by the service
  exits 0; LOST wording), M-9 (profile compare BIOS column), M-12b/c/e/f (vacuous timing check, profile-cycle "from start" and plan order, flags ignored on status/list), `ct_profile_cpu` wrapper: all need larger changes or an integrator ruling.

## Fix round 2
- C-1 hole: the answered-program matching moved to `ctune_names_covered` / `ctune_names_add` (cpu_tune.c/.h). It splits both lists on ", " and compares whole names exactly ("tuned" is not
  "tuned-ppd"); any name starting with "unknown" is never covered and never remembered, so an unknown pre-scan answer cannot cover a later refusal (it is asked again).
  Tests: `namescov` command in tests/cpu_tune_harness.c, six cases in tests/cpu-write-test.sh (exact names, tuned vs tuned-ppd both ways, unknown never covered, unknown part, all answered).
- M-7 (Important): when the service ends the hold (heartbeat over) and the start values are back, the exit is now 3 (`ct_worse(*ret, 3)`), the line says "The hold ended early: <why>; the service put
  the start values back (your start values are back)", and the final line is "The hold ended early (the service ended it); your start values are back." (never "Done"). Not confirmed back stays 4.
  The hold-sigstop test now expects exit 3 and "ended early" and no "Done" line (it expected 0 before, so it was RED against the old code by construction).
- M-4 note: profile apply with more than one step prints that the quiet gate was checked once, before the first step.
- Suites: make native 0 warnings; cpu-tune-cli, test-cpu-write, test-burnerd, test-co-search, co-search-cli: see the commit message / handback.
