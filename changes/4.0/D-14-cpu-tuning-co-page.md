The CPU Tuning window's Curve Optimizer tab can now set each core's CO live, and check the values in use (4.0 CPU writes, chain D, Task 14).

- **Set the CO by hand.** One row per core: Start (BIOS), Now, **Set to** and a tick. Set to runs from the session floor (the
  lowest the administrator allows; SRS's service says it) to 0. A value above 0 is refused in the cell: "SRS never sets a CO
  above 0". The core's own start value is always taken: that is its way back. Below the floor the cell says "lowest -30 (the
  administrator's limit)". A refused cell sends nothing. Before a session the values come from SRS's CO read, which is not made
  on its own while another SMU program (such as ZenTune) runs; the page then says so.
- **Apply** sends only the cores that change, those moving toward 0 first, through SRS's GPU service. It asks the same questions
  as the Limits tab, and the session bar says "core 3 CO -12". Back to BIOS values puts the start values back.
- **Greyed, with the reason,** while a CO search or another SRS load runs ("Change CPU settings between tests: ...").
- **Check this CO** runs, on the ticked cores (at first the cores SRS changed) and the values in use, the Checks tab's clock-stretch
  check and then the Core Cycler's Standard set; the Core Cycler part starts as the clock-stretch part ends, and not at all after a
  wrong result or a machine-check error. It needs the load test terms agreed. It writes nothing, and a live session stays open.
  Another program's benchmark is a question. While it runs, Apply is greyed on the Limits and Curve Optimizer tabs and the other
  SRS loads see it (Stress & Burnin's Start is greyed, naming it; a running CPU check now counts as a load in the main window, so
  its other pages wait too).
  **Stop check** ends it. Closing the window during the Core Cycler part asks "Stop it" or "Keep running". Closing the window,
  quitting SRS, Back to BIOS values, SIGTERM, SIGHUP and SIGINT stop it, and its record says "stopped". The verdict of each core
  is on the page.
- **Open CO Search** stays the way to the CO search (Benchmarks & Stress). There is no second search here.
