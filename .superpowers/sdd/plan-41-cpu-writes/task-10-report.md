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
