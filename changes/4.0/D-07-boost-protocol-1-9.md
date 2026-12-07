The CPU session's boost side: return order, earlier boot, status, protocol 1.9 (4.0 CPU writes, chain D, Task 7).

- **Protocol 1.9, `cpu-boost-tune-v1`.** `cpu_boost_set` (boost, EPP, each core's highest clock) joins the CPU CO session. `status`
  "cpu" gains `boost` (write ok / read-only and why, the start and current values, whether EPP is locked and why) and
  `agreement_needed`; `earlier_boot` gains `boost`. A client that sees `cpu-boost-tune-v1` may offer boost; an older service (1.7)
  answers `cpu_boost_set` with "unknown method".
- **Return order (owner M2): the CO first, then the limits (a later step), then the clocks** (highest clock, EPP, boost, a wait
  until the kernel has raised the clocks again, then every highest clock still off its start once more). It needs no request
  from the window: the watchdog (no heartbeat), the safety stops, a service restart in the same boot and the retries all run it.
  `last_return.kinds` says how each kind went; a kind that could not be confirmed back is said loudly ("restart the PC to get
  the BIOS values back") and the other kinds still return.
- **An earlier boot** that had changed boost, EPP or a highest clock is shown in `earlier_boot.boost`. Nothing is written at
  start (the kernel's values come back with the boot); the next session checks that the kernel no longer shows the test values.
- **No boot apply:** `tests/never-list-test.sh` checks that no CPU request name speaks of boot and that `make install-system`
  installs no CPU unit and no autostart file.
- Fixed with it: the settle after SRS's own boost return fails closed when the CPU's nominal clock cannot be read (that try is not
  clean and the next one decides from a read); a value that could not be read now always shows as "differs" in a mismatch report.
- The unknown-method sentence names `cpu_limits_set` and `cpu_boost_set`.
