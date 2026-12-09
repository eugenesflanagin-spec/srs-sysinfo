The PBO limits on the command line: `sysreport-search cpu-tune set-limits` and `check-write limits` (4.0 CPU writes, chain D, Task 12).

- **`set-limits [--ppt W] [--tdc A] [--edc A] [--tctl C]`.** It holds the limits in the foreground like `set-co` and
  `set-boost`. Ctrl+C, SIGTERM or `--for` puts the start values back. The limits asked go in one request. The service
  writes them in the order PPT, TDC, EDC, Tctl and reads all four back after each one.
- **Tctl only goes down.** SRS reads no fused maximum (Tjmax) on this CPU. `status` says "Tctl: only lower than its start
  value". Fmax and the PBO scalar show "not read".
- **`status` shows the limits:** the values now (the PM table as you read it, at most once a second), the open session's
  start values, and the highest and lowest values the service allows. `status --json` has them under `cpu.limits`.
- **`check-write limits`** is a small first check. Each limit goes one small step down, one at a time: PPT -10 W, TDC -5 A,
  EDC -5 A, Tctl -1 C. All four are read back after each step, and the raw words are printed. Then it waits
  2 s and puts all four back. It never raises a limit. A step that would go below a limit's lowest value is skipped.
- **Asked before every limit change.** When the session began beside another SMU program (ZenTune, for example), each
  limit change asks again: "A limit change while it runs can restart the PC at once. Stop it first, or carry on?" In a
  terminal you type CARRY ON. Without a terminal, `--ignore-smu-tool` answers it.
- **CoolerControl.** Raising a limit above its start value while CoolerControl runs or is enabled shows a warning: check
  that its CPU fan curve follows the CPU temperature. Type CARRY ON, or pass `--ignore-cooler`. Lowering needs nothing.
- **Profiles carry the limits.** `profile save` writes them, and `profile compare` shows them now and at an open session's
  start. `profile apply` sets them in the safe order: CO toward 0, then limits lowered, then CO away from 0, then limits
  raised.
- **Limits left on after a restart.** When a limit still reads the last session's test value (after a kexec, for
  example), the command asks. Restart the PC, or pass `--accept-current-limits` to keep the values the CPU has now as
  the start values. That answer is the limits' own, also to the service (`accept_current_limits`): the CO and boost
  answers never accept the limits.
- **No limits, no request.** An older SRS service (without `cpu-limits-tune-v1`), a PM table it cannot read, or a CPU
  whose limits are read only: the command says "limits are not available" and sends nothing (exit 2).
- **A request cut short says what was done.** The limits applied before the refusal are printed; they go back with the
  session's return.
- **Waits that fit real hardware.** Each limit takes about 2 s to read back on a real PC. The command waits up to 119 s
  for a change of one limit and 164 s for four, because a safety stop puts every value back before it answers. The end
  waits up to 89 s when a limit was changed.
- **A slow answer keeps the session.** While a question is asked in the middle of a session, the heartbeat goes on.
  Declining it sends nothing, and the start values go back.
- **The raw words.** `check-write limits` prints, after each step and after a failure, the PM table's four limits not
  rounded (with each float's 32-bit word) and the service's whole answer. When every limit had to be skipped it exits 2.
- **Drift:** while a hold runs, a limit that another program changes is named (never changed back).
