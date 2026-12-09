The CPU Tuning window's Profiles tab can now save, compare and apply CPU profiles (4.0 CPU writes, chain D, Task 15).

- **Saved profiles.** The list shows each profile, whether it fits this CPU, and when it was saved. The files are the same ones
  `sysreport-search cpu-tune profile` uses (`~/.config/srs/cpu-profiles/`).
- **Save current...** saves the values in effect now. **Save BIOS values...** saves the start values (with no live change, the
  values now). A CO above 0 is saved as "not set", with a note in the file and on the page. Saving writes a file only. Save BIOS
  values is greyed after the PC went down while SRS had values set; both Save buttons are greyed while a change is applied.
- **Show / compare** shows the command line's table (Setting, Profile, BIOS, Now) and the steps Apply would run, in order.
- **Apply** shows the comparison and the steps first, then asks the same questions as a manual Apply. It sends one step at a time,
  safe steps first: CO toward 0, limits lowered, CO away from 0, limits raised, then boost, EPP and the highest clocks. It stops at
  the first refusal or safety stop and names the step. The steps before it stay live until Back to BIOS values; the note says
  "Nothing more was sent". If the steps are no longer the ones you confirmed, nothing is sent: "The plan changed since you
  confirmed it - check it again". CoolerControl is asked about once per Apply.
- **Apply is greyed, with the reason,** for a profile made on another CPU, a value outside the range SRS's service allows (Tctl only
  lower than its start value), limits that cannot be changed now, and the other tabs' reasons.
- **Rename...** and **Delete...** change the file only. **Load into the tables** fills the Limits and Curve Optimizer tabs' Set to
  cells and sends nothing.
- **Nothing is applied at start-up.** Profiles are applied only when you press Apply. For values every start, type them into the BIOS.
- The old line "Saved profiles arrive with CPU writes (4.0)." is gone; the list "Values in effect now" stays.
