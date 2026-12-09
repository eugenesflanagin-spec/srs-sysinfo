The CPU session's limits side: `cpu_limits_set` (4.0 CPU writes, chain D, Task 11).

- **`cpu-limits-tune-v1`.** `cpu_limits_set` changes the PBO limits - PPT (watts), TDC and EDC (amperes) and Tctl (degrees C) -
  in the same CPU session as the CO and boost. Raphael (Ryzen 7000) only. The protocol stays 1.9, so a client checks this word.
- **Start values from the PM table.** When a session begins, srs-burnerd reads the four limits once from the SMU's PM table. It
  uses SRS's own table reader. A table version SRS does not know is not read at all, and the limits stay read-only.
- **Every change is read back.** After each limit message srs-burnerd reads all four limits again. Only fresh tables count: the
  table is read at most once a second, so on a real PC each limit takes about two seconds. Any difference - in any of the four,
  a firmware clamp too - stops the session and puts every start value back at once.
- **Tctl only goes down.** This CPU's PM table has no fused maximum that SRS reads, so Tctl can only be set lower than its value
  at the start of the session (or back to it).
- **Asked again each time.** When the session began beside another SMU program that still runs, each limit change is refused
  until the user says to carry on for that change: "a limit change while it runs can restart the PC at once".
- **Return order: the CO first, then the limits, then the clocks.** The return writes back every limit that reads differently
  from its start value, also one SRS did not ask for. `last_return.kinds` gains `lim` between `co` and `boost`.
- **The record** gains the limits as a tier of their own (`lim_start`, `lim_cur`, `lim_touched`, `lim_write`). A record from an
  older build has none: its limits count as not touched, and nothing is written for them.
- **Limits do not need boost.** A session whose boost part is missing (no boost switch, for example) can still change limits.
- **After a restart that did not reset the CPU** (such as kexec), the limits may still hold the last session's test values. When
  even one of them still does, the next session says `cpu-limits-not-reset` and does not change limits. Restart the PC, or begin with "accept current limits" (`accept_current_limits`) to keep
  the values the CPU has now as the start values. That answer is the limits' own: "accept current" (`accept_current`), the answer
  for the CO and boost, does not accept the limits and does not clear their record (Task 12 fix round 1). The CO and boost parts still work.
- **A request cut short says what was already done.** When one limit was set and the next is refused, the answer lists the limits
  as they are now ("applied") and says "nothing more was sent".
- **Status and earlier boot.** `status` "cpu" gains `limits` (can they be changed, the highest and lowest values, the start and
  current values). `earlier_boot` gains `limits`. Neither reads the PM table, and neither does `srs-burnerd --limits`.
- No SMU "get" message is ever sent for the limits.
