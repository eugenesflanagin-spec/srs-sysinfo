The client's side of the CPU writes: boost requests, scans, drift, the quiet wait, the live note, the session lock and the load gate (4.0 CPU writes, chain D, Task 8).

- **`ctune_boost_set`** sends boost, EPP and a highest clock (one core or all) in one request and reads the whole state back; the begin answer's boost
  block (start values, whether EPP is locked, and the question `cpu-boost-not-reset`) is read. SRS never answers that question for you: you end
  the session and begin again with "keep the current values" if you want boost changes. An older service says so ("replaced at its next start").
- **Program scans** (read only): kernel-power programs (power-profiles-daemon, tuned, TLP ...) and CoolerControl, running or enabled at boot.
  "Could not look" is said, never shown as "none found".
- **Drift:** what another program or a sleep changed since SRS set it is listed; SRS never fights it.
- **Machine-check quiet wait** (window or command, before D's writes and manual CO only): the watch opens when the window or command starts, and the
  kept kernel log is read once, so a machine check just before the first Apply counts. A log that cannot be read is "unknown", never "quiet": SRS
  warns and you decide.
- **Live note** ("live CPU settings in effect: ...") for other reports; **`cpu-write.lock`** held for the live session (a second window or command
  says so); the load gate refuses a live write while another heavy load runs and asks when a benchmark runs.
- The kernel-power program table now lives in `cpu_pstate.c` (one table for the service and the client).
