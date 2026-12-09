The reports of the other loads now say when live CPU settings were in effect (4.0 CPU writes, chain D, Task 16).

- **One line at the end.** When a CPU Tuning session holds changed Curve Optimizer values, PBO limits, boost, EPP or highest
  clocks, the report of the Core Cycler, the Memory Test, the CPU checks, Stress & Burnin, every GPU test, every benchmark and
  an SRS Burner search ends with one line: `live CPU settings in effect: core 3 CO -28, PPT 120 W`. If SRS cannot tell
  (the service does not answer, or the last CPU session's values are not confirmed back), the line says `CPU settings: unknown (...)`.
- **A green verdict says so.** The Core Cycler's "every tested core passed at its present CO", Stress & Burnin's "Pass" and
  the Memory Test's "PASS" then read "... with the live CPU settings".
- **No session, no change.** Without live settings every report is exactly as before. A window that redraws a report
  (the Core Cycler, Stress & Burnin) asks the service only when the run has finished, and once for a finished run.
- **The CO search is not touched:** it never runs beside a live CPU session.
