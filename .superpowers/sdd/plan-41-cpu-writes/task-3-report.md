# D Task 3 report: PBO limit set messages (Raphael PPT / TDC / EDC / Tctl)

Status: NEEDS_CONTEXT. Work is in the worktree, NOT committed (see "Blocker").

## Blocker: A's test line contradicts the central list (RQ-D3, request to A / integrator)
- tests/cpu_smu_unit.c:521 (A's t_msg_tables) asserts `!cs_op_find(20, 0x56u)` ("nothing else is listed").
- The plan and A's own header (cpu_smu_msgs.h, "Chain D: append its limit opcodes here as CS_K_WRITE rows") require D's four
  opcodes in the central list cs_ops, or they are never sent. A's unit links the same cpu_smu_msgs.c, so both cannot hold.
- Effect: make test-co-search and make test-cycler each show 354 checks, 1 failed (line 521). Nothing else of A's fails
  (test-burnerd result below).
- Request RQ-D3: A (in its own commit) or an integrator ruling that D may change that one clause: replace
  `&& !cs_op_find(20, 0x56u)` by an opcode that stays unlisted, for example `0x55u`. I did NOT edit A's test.
- Per the plan (one commit per task, gates green on the exact commit) I did not commit. Re-run after RQ-D3 and commit.

## What is in the worktree (5 modified, 3 new; `git diff --numstat`: 0 deleted lines in A's files)
- cpu_smu_msgs.h (+11): CS_MSG_SET_PPT/TDC/EDC/TCTL 0x56..0x59, `enum { CS_W_SET_PPT = CS_W_SET_CO + 1, ...}`,
  `enum { CS_G_LIM = CS_G_CO + 1 }` (a new line AFTER A's enums; A's enum lines untouched).
- cpu_smu_msgs.c (+8): four central rows at the end of cs_ops (CS_K_WRITE, CS_G_LIM, CS_V_WHOLE, mask != 0, CS_T_WHOLE_CPU;
  PPT/TDC/EDC 10000..1000000 mW/mA mask 0xFFFFF; Tctl 30..115 mask 0x7F); one never-list row 0x70 (Fmax / boost override).
- cpu_smu.h (+21), cpu_smu.c (+124): CS_LIM_*, cs_lim_msgs[] (the 9-field cs_msg_row, each with its public source, row arg_ok
  = in range and whole thousand for W/A), cs_lim_arg, cs_lim_ok, cs_lim_gate, cs_smu_lim_set, cs_lim_match; ONE appended
  `case CS_G_LIM:` in A's cs_builtin_gate (allowed by interface-diff #13; "ask in A's status" still to do). D block marker
  `==== chain D: PBO limit messages ====`.
- Makefile (+11): chain D block: cpw-limits-unit, test-cpu-write, .PHONY.
- tests/fake_hw_d.c: fake_hw_d_open / fake_hw_d_write (raw syscalls, no read interposer), limit commands, faults
  smu-lim-ignore / -clamp:WHICH:MAX / -wrong-field / -busy (each with -once, -after-N) and smu-foreign-args-after-N:WORD
  (also -once), FORBIDDEN for a write-open of .../msr and hwmon/*/pwm*.
- tests/cpw_limits_unit.c: 10 test functions, 82 checks (t_lim_arg_raphael, t_lim_rules, t_lim_set_logged, t_lim_not_sent,
  t_lim_not_raphael, t_lim_busy, t_lim_faults, t_lim_foreign_args, t_lim_whitelist, t_never_list_disjoint, t_smu_mutex_lim).
- tests/never-list-test.sh: runtime (t_lim_set_logged log has the set lines and no FORBIDDEN/BLOCKED) + 4 static checks.

## Real names used (win over the brief; say so in the commit message)
cs_msg_row 9 fields; limits only in cs_ops with cs_op_class(..., gate, vtype, lo, hi, mask, target); cs_builtin_gate;
cs_smu_send 3-valued (cs_smu_lim_set returns 0 / CS_NOT_SENT -1 / CS_SENT_UNKNOWN -2, so busy 0xFC = -2, not -1);
fake_hw_d_open / fake_hw_d_write (path, kind); tool locks are the CALLER's (as cs_smu_set); no cooperative lock file of D's own.

## Deviations and notes
- Tests live in a NEW tests/cpw_limits_unit.c (it includes A's unit under other names: main -> a_unit_main, its hook ->
  a_hook_unused), not appended to cpu_smu_unit.c: A's unit defines fake_hw_d_write itself and its t_fake_d_hook_absent needs
  NO fake_hw_d_open, so tests/fake_hw_d.c cannot be linked into it. A's unit is unchanged and still runs in test-cycler/test-co-search.
- RED shown was a build failure (missing tests/fake_hw_d.c), not a failing assertion.
- Range rule: every limit value is range-checked in cs_lim_arg (long long, no overflow), by the central rule, and by the row.
  Values read from cpu.conf: Task 5 must call cs_lim_arg (D's range) on them; not done here (no cpu.conf code in this task).
  Ranges follow research A.10 (10 W/10 A .. 1000 W/1000 A, Tctl 30..115; TDC/EDC 1000 A per integrator ruling IR-17).
- 0xCB (SetSlowLimit) is in research A.10's never-list but not added (interface-diff #16: only Fmax/boost-override IDs). It can
  only refuse more; append if wanted.
- The limit gate is the CO set's layout gate (gate_static: one CCD, 8 cores, desktop Raphael), so a 6-core or 2-CCD Raphael
  gets no limit write either (tested for 6 cores).
- Concern for A (second request): the made-up SMU's INTERLEAVED flag (fake_sysfs.c pend_args) is cleared only by a command the
  library itself runs. After a command fake_hw_d ran, another thread's next smu_args write gets a false "INTERLEAVED". The
  D mutex test checks the order from the log itself instead. Task 11's service tests will need either a one-line fix in
  fake_sysfs.c d_write (clear pend_args when the hook handled an rsmu_cmd write) or the same log-order check.
- M7 (rewriting the PM-table float at Task 2's index) is Task 11, not done.

## Test results (TMPDIR short, VK_LOADER_DRIVERS_DISABLE unset; fake SMU only, no real SMU, no sudo)
- make native: 0 warnings.
- make test-cpu-write: 82 checks, 0 failed; never-list-test.sh ALL OK.
- make test-co-search: 354 checks, 1 failed (A line 521, the blocker). make test-cycler: same unit, same single failure.
- make test-burnerd (includes burnerd-co-write-test.sh unedited): see below.
- make test-burnerd: exit 0, all ok (A's burnerd-co-write-test.sh unedited, inside burnerd-write-test.sh; made-up SMU shared tables now include D's rows without effect on A's service tests).

## UPDATE after integrator rulings (final)
Status DONE. RQ-D3 applied (one clause, cpu_smu_unit.c:521, 0x56 -> 0x55; 0x55 is in no table). 0xCB added to the never-list with a
test row. Final tree: make native 0 warnings; test-cpu-write 82/0 + never-list ALL OK; test-co-search 354/0; test-cycler 354/0;
test-burnerd exit 0. Notes written to status-D.md and interface-diff-D.md (#41).
