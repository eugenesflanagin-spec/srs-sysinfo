The CPU Tuning window can now change the PBO limits, boost, EPP and the highest clock live, on its Limits tab (4.0 CPU writes, chain D, Task 13).

- **Live, never saved.** Every change goes through SRS's GPU service (srs-burnerd). The start values come back on **Back to
  BIOS values**, when the window closes, when SRS quits, on SIGTERM, SIGHUP or SIGINT, and after a restart. If the window hangs,
  the service puts them back by itself about 20 seconds later: the window's "still here" message comes from its main loop.
- **The session bar** on the Limits, Curve Optimizer and Profiles tabs says what is changed now: "Live changes: none (BIOS values
  in use)", or "Live changes since 10:02: PPT 120 W, boost off" with **Back to BIOS values**. That button is never greyed for the
  window's own changes. A yellow line shows a value another program or a sleep changed. "Held by another SRS window or command"
  means `sysreport-search cpu-tune` or another window holds them.
- **PBO limits.** PPT, TDC, EDC and Tctl with Start (BIOS), Now and Set to. Each range comes from the service. Tctl only goes
  lower than its start value.
- **Boost & power plan.** Boost on or off, the EPP (greyed with the reason under the `performance` governor), the highest clock of
  all cores or one core.
- **Shown only.** Fmax and the PBO scalar read "not read" and have no input. SRS never sets them.
- **The first Apply asks first:** the CPU agreement (version 2) and the administrator step
  (`pkexec srs-burnerd --setup --accept-cpu-agreement=2`). Then a warning for another SMU program, a kernel-power program,
  and CoolerControl when a limit is raised. Each has **Stop it myself first** and **Carry on anyway**. Beside another SMU program,
  every limit change asks again (it can restart the PC at once). Another program's benchmark is a question. After a
  machine-check error, Apply waits 15 seconds with a countdown, also for an error just before the window opened.
- **Greyed, with the reason,** when the service is missing or older, the CPU is read-only, another SRS load runs ("Change CPU
  settings between tests"), or another window or command holds live changes.
- **After a crash** a red banner says "The PC went down while SRS had set: core 3 CO -28, PPT 120 W, boost off. After a
  restart the BIOS values are back." srs-burnerd writes the same sentence to the system log, so Problems and errors shows it.
  The CO Search report's earlier-boot line now also names the limits and boost values of that session.
- **Each value shows once.** The window's read-only limit and boost rows are hidden where the new controls show them.
