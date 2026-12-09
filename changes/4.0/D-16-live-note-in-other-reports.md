The reports of the other loads now say when live CPU settings were in effect (4.0 CPU writes, chain D, Task 16).

- **One line at the end.** When a CPU Tuning session holds changed Curve Optimizer values, PBO limits, boost, EPP or highest
  clocks, the report of the Core Cycler, the Memory Test, the CPU checks, Stress & Burnin, every GPU test, every benchmark and
  an SRS Burner search ends with one line: `live CPU settings in effect: core 3 CO -28, PPT 120 W`. If SRS cannot tell
  (the service does not answer, or the last CPU session's values are not confirmed back), the line says `CPU settings: unknown (...)`.
- **The run's own note.** The Core Cycler, Stress & Burnin and the CPU checks ask the service while they run (at the start and the end;
  Stress & Burnin also every 10 s), never when a report is drawn, and keep the answer with the run (the Core Cycler's run record too). A
  stock result looked at while a CPU session is live carries no note; a run made with a live session keeps its note after the session ended.
  If the settings changed during the run, the line says what they were at the start and at the end.
- **A green verdict says so, only when it is true.** The Core Cycler's "every tested core passed at its present CO", Stress & Burnin's
  "Pass" and the Memory Test's "PASS" read "... with the live CPU settings" when live settings were in effect. An "unknown" note shows its
  line but never changes the verdict.
- **No session, no change.** Without live settings every report is exactly as before.
- **The CO search is not touched:** it never runs beside a live CPU session.
