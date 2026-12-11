CPU writes (4.0): the CPU Tuning window's Limits, Curve Optimizer and Profiles tabs and the new command `sysreport-search cpu-tune` change the CPU **live**: the PBO limits, boost, the energy preference (EPP), a core's highest clock and each core's Curve Optimizer. Every change goes through SRS's GPU service (`srs-burnerd`), is read back, and is always returned to the start values. Nothing is applied at start-up and nothing is kept.

### Added

- **Limits tab (4.0).** PPT (watts), TDC and EDC (amperes) and Tctl (degrees C) with Start (BIOS), Now and Set to, each range from the service. Every limit is read back from the CPU's PM table after each message; a difference in any of the four (a firmware clamp too) is a safety stop that puts every start value back. Tctl only goes lower than its start value: SRS reads no fused maximum (Tjmax) on this CPU. Fmax and the PBO scalar are shown as "not read" and are never set.
- **Boost & power plan (4.0).** Boost on or off, the EPP (greyed with the reason under the `performance` governor, or when SRS cannot put the start EPP back) and the highest clock of all cores or one core, through the kernel's own power files (new `ReadWritePaths=` block in the unit: 33 cpufreq files, no capability). Refused in the kernel's "passive" mode, and the highest clock on a core whose boost was off at the start (its start cannot be put back exactly).
- **Curve Optimizer tab (4.0).** Each core's CO by hand: Start (BIOS), Now, Set to, the cores moving toward 0 first. Never above 0: a positive value is refused in the cell and a core's own positive start value is just kept (never written). **Check this CO** runs the clock-stretch check and then the Core Cycler's Standard set on the values in use, holds the benchmark lock for the whole run, stops at a wrong result or a machine-check error in the first part, and needs the load test terms. SRS starts the two checks itself (the Checks and Core Cycler tabs' own front ends are not used), so the results show on the CO page.
- **Profiles tab (4.0).** Save current, Save BIOS values, Show / compare, Apply, Rename, Delete and Load into the tables, in `~/.config/srs/cpu-profiles/NAME.srscpu`. A profile is applied only when you press Apply, never at start-up, never on another CPU. Apply runs the safe steps first (CO toward 0, limits lowered, CO away from 0, limits raised, then boost, EPP, highest clocks) and stops at the first refusal, saying what was applied and "Nothing more was sent". The plan you confirm is the plan that runs: if it changed, nothing is sent ("The plan changed since you confirmed it - check it again").
- **The session bar** on the three tabs ("Live changes: none (BIOS values in use)", "Live changes since 10:02: PPT 120 W, boost off") with **Back to BIOS values**, drift in yellow ("Changed since SRS set it: ..."), and after a crash a red banner ("The PC went down while SRS had set: ... After a restart the BIOS values are back."); the service writes the same sentence to the system log.
- **`sysreport-search cpu-tune`** (`status`, `agree`, `set-co`, `set-limits`, `set-boost`, `profile`, `check-write`): holds in the foreground, asks first, and exits 3 for a safety stop and 4 when the start values are not confirmed back. `check-write` goes only in the safe direction.
- **The CPU agreement, version 2.** It covers manual CO values, the four limits, boost, EPP, the highest clock and profiles. An acceptance of version 1 no longer unlocks any CPU change (CO Search included): you and an administrator accept the new text (`pkexec /usr/lib/srs/srs-burnerd --setup --accept-cpu-agreement=2`).
- **Bounds in `cpu.conf`:** `cpu_ppt_max`, `cpu_tdc_max`, `cpu_edc_max`, `cpu_tctl_max` (`srs-burnerd --set-limit cpu-ppt-max=W` and the others). Defaults 1000 W, 500 A, 500 A; a higher maximum needs `--i-accept-the-risk`; floors are fixed (40 W, 30 A, 40 A, 60 C).
- **Service:** protocol 1.9 with `cpu_boost_set` (`cpu-boost-tune-v1`) and `cpu_limits_set` (`cpu-limits-tune-v1`) in the same CPU session as the CO. Return order: the CO first, then the limits, then the clocks. Limits are their own part of the session: they need neither boost nor the CO part.
- **Warnings, never refusals:** another SMU program (for a limit change: "a limit change while it runs can restart the PC at once", asked before every limit change), a kernel-power program (power-profiles-daemon, tuned, TLP ...), CoolerControl when a limit is raised, another program's benchmark. After a machine-check error Apply waits 15 seconds (also for an error just before the window opened); a kernel log that cannot be read is "unknown", never "quiet". The wait runs in SRS's window and command, not in the service.
- **After a restart that did not reset the CPU** (kexec, a warm reboot) the next session asks, once for each of the CO, the boost settings and the limits (`cpu-limits-not-reset`, `--accept-current-limits`); each answer covers only its own part.
- **Live-settings note (4.0).** The reports of the Core Cycler, Memory Test, CPU checks, Stress & Burnin, the GPU tests, the benchmarks and an SRS Burner search end with one line, "live CPU settings in effect: core 3 CO -28, PPT 120 W". The Core Cycler, Stress & Burnin, the CPU checks and the Memory Test sample it during the run; the benchmarks and GPU tests take it when the report is saved; the SRS Burner search reads it once, and the line appears in the plain command-line output only (not in the event stream, the run record or the window). A green verdict says "with the live CPU settings" only when live settings were in effect, never for an "unknown" note.
- **Documents:** user guide 9.27.4 to 9.27.6 and the new 9.27.8 (the agreement, the bounds, what SRS never does), chapters 14, 16 and 18, the CLI reference's `cpu-tune`, the glossary, the man pages of `sysreport-search`, `srs-gui` and `srs-burnerd`, the README.

### Changed

- The CPU Tuning window's Limits, Curve Optimizer and Profiles tabs are no longer read only; C's lines "Fmax and the PBO scalar are shown with CPU writes (4.0)" and "Saved profiles arrive with CPU writes (4.0)." are hidden on these pages (the strings stay in C's code). Each value shows once: the window's read-only limit and boost rows are hidden where the new controls show them.
- The CPU agreement text is version 2 (see Added); `srs-burnerd --limits` says "you accepted an older text" for a version 1 acceptance.
- In the window, Apply is greyed while another SRS load blocks it ("Change CPU settings between tests"), and SRS asks when another process holds the benchmark lock (Yes goes on, No changes nothing). On the command line the change is refused, or asked when you are at a terminal. End, Back to BIOS values and every return are never refused.
- A running CPU check now counts as a load in the main window, so its other pages wait (see Fixed).

### Fixed

- A running CPU check (Checks tab) now counts as a load in the main window, so the benchmark lock is no longer dropped while it runs.
- The user guide, README and man pages no longer call the CPU Tuning window read only.
- `check-write limits` no longer prints an earlier step's raw service answer under a step that got no answer.
- After a crash of the PC in a session that changed only limits or boost, the warning (`cpu-tune`, `co-search status`) names what was set instead of "Core -1 was at CO -1".
- `cpu-tune` exit code 3 now covers both "a safety stop" and "the start values are NOT confirmed back" (as `co-search` always did); the printed words say which. The separate code 4 is gone.
- A boost record the service cannot read gets its own question (`--accept-current-boost`); the CO question's answer no longer clears it. An answer given while the power files cannot be compared clears nothing.
- A limit that the service refuses before any message goes to the SMU (`limit-not-sent`) leaves the session open; only a limit that was sent and then read back wrong, or failed, is a safety stop.
- Quitting SRS while the start values are being put back shows a small "Putting the start values back..." window instead of freezing for a few minutes.
- If the CPU model cannot be read when the service restarts inside a session, each try of the limits return reads it again instead of failing for good.

### Known limits

- **Tested on one PC:** the automated tests use a made-up SMU, PM table and cpufreq tree; on a real CPU the live changes were checked on one Ryzen 7 7800X3D (see Checked on real hardware). Not checked on a real CPU: the EPP (locked there by the `performance` governor), raising a limit, the Profiles tab and **Back to BIOS values** in the window, and the automatic returns after a hung window (no heartbeat), a stop of the service, `srs-burnerd --remove`, a crash or restart in the middle of a session, and a kexec - those ran on made-up hardware only. Another CPU, board or firmware may behave differently.
- The four limit set messages (RSMU 0x56 to 0x59) come from one lineage of sources (ZenStates-Core, ZenSMU, Universal x86 Tuning Utility); no second independent source shows them. That is why each one is read back and a difference puts the start values back. No SMU "get" message exists.
- The EPP is locked under the `performance` governor (and where the start EPP cannot be put back).
- A firmware clamp counts as a mismatch: the start values go back.
- The machine-check quiet wait needs a readable kernel log; it runs in SRS's window and command, not in the service.
- Writes only on one-CCD desktop Zen 4 Raphael with all 8 cores in the CCD; everything else (Dragon Range, fewer than 8 cores, two CCDs, other families) stays read only with the reason shown.
- Fmax, the PBO scalar and a fused Tjmax are "not read" because this CPU's PM table has no field for them; Tctl can only be lowered from its start value.
- A limit takes about 2 seconds to read back (the PM table is read at most once a second); a four-limit change can take 10 seconds or more.
- Check this CO uses SRS's own start for the two checks (IR-6 and IR-14 were not provided), so quitting SRS from its main window during the run does not ask first: the run is stopped and recorded.

### Credits

- Message IDs, units and kernel-file behaviour are facts read in ZenStates-Core (Ivan Rusanov), ZenSMU (Braulio Oliveira, MIT; its notice is in CREDITS.md), Universal x86 Tuning Utility, RyzenAdj, zenthusiast, the Linux kernel's cpufreq / amd-pstate source and documentation, and the power programs SRS warns about. No code was copied. ZenTune (the tabbed layout) and OCTool (the idea list) are ideas only.

### Checked on real hardware

Checked on one Ryzen 7 7800X3D (ASUS TUF X870-PRO, BIOS limits at "Motherboard"), by the owner on the 4.0 pre-release builds (3.99.8 and 3.99.9); every step was read back and every start value came back at the end of its session:

- **Manual CO:** `cpu-tune check-write co 7` moved core 7 from -25 to -24 and back; only core 7 moved, 0 machine-check errors. Several cores' CO set by hand at once on the Curve Optimizer tab: the session held them, and its end put the start values back.
- **Limits:** `cpu-tune check-write limits` lowered each limit one step - PPT 1000 to 990 W, TDC 1000 to 995 A, EDC 1000 to 995 A, Tctl 89 to 88 C - each read back on all four, then all back to the BIOS values (1000 / 1000 / 1000 / 89), 0 machine-check errors. Reading the four limits from the PM table was checked too.
- **Boost and highest clock:** boost off and on again, read back; core 7's highest clock from 5053 to 4953 MHz and back.
- **Profiles:** `cpu-tune profile save`, `compare` and `apply --for 1` with a one-step plan (PPT 990 W), read back, the start values back at the end.
- **Check this CO:** core 7 in the window passed (the owner watching); the same two checks (clock stretch, then the Core Cycler's Standard set) from the command line on cores 1, 4 and 5 passed.
- **Checks:** Boost by core count, Clock stretch & frequency, V/F picture and Efficiency all ran on 3.99.9, 0 machine-check errors.
- **The service's return** at the normal end of a session (every step above), and the CPU agreement version 2 accepted by the user and the administrator.
- **Not checked on real hardware:** the EPP (the `performance` governor locks it), raising a limit, the Profiles tab's buttons and **Back to BIOS values** in the window, and the returns after a hung window, a stop of the service, `--remove`, a crash or restart mid-session and a kexec. The CO read and the CO Search's own first write are in the CO Search's entry; a full CO Search to a result was not run.
