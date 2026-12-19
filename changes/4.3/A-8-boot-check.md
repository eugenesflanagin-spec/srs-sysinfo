Boot Check: the command line, the report item and the words (4.3 part A, Task 8; with Task 7's notification mode for
srs-gui and Task 4's memory interleaving row). Read only on the hardware.

### CHANGELOG (for `## 4.3.0`)

- **New: Boot Check - what changed since your good settings.** After a BIOS update, a CMOS reset or a restart you did
  not expect, SRS tells you which settings are not what they were: memory speed, timings, FCLK, EXPO, Curve Optimizer,
  PBO limits, boost, energy preference, the GPU's offsets and power limit, and the BIOS, board, AGESA, CPU, memory
  modules and VBIOS themselves. Mark your settings as good once (`sysreport-search boot-check --accept`), and from then
  on every start-up is compared with them and with the start-up before. It also says how the last start-up ended. It only
  reads: no setting is ever changed.
- **`sysreport-search boot-check`** prints the page (`--json` as one JSON object), `--accept` marks this start-up's
  settings as good, `--keep KEY,...` keeps just some changes (such as a new BIOS), and `--notify` is the login check.
  Exit status 0 nothing to report, 1 something changed or the last start-up did not end normally, 2 an error, 3 the
  notification could not be shown.
- **One notification per login, each change told once.** "Changed since your good settings: memory interleaving OFF (was
  ON), Curve Optimizer core 3 +5 (was -15). BIOS 1817 re-flashed (same version, new date)." Settings first, then the
  BIOS and other identity changes, at most six, then "and N more". After a start-up that did not end normally the title
  is "The last start-up did not end normally" and the text starts with how it ended. Kernel, command line, microcode,
  scheduler, Mesa and firmware changes are shown on the page but told only when you turn that on. srs-gui shows it
  (`srs-gui --boot-check-notify FILE`, no window) with the buttons **Open Boot Check** and **Keep this change**.
  When the notification cannot be shown, the text is printed and the next login tries again.
- **When srs-root's data comes late** (the boot unit still running at login), a small helper waits for it at idle
  priority, checks every 30 seconds for up to 15 minutes, and then tells only what it adds.
- **Report item `[bootcheck]`** (Operating system page): the same page, read only. It stores nothing and sends nothing;
  what is not stored yet is read and shown, with a note.
- **Memory interleaving is shown as "not readable here".** On these CPUs it can only be read by writing to the chip, and
  SRS never does that. If it is off, the Cache & Memory benchmark's "much lower than usual" note is the sign to check.
- Identifiers (such as the disk UUID in the kernel command line) are masked like a saved report unless `--no-redact` is
  given. Boot IDs are never shown. Everything stays in `~/.cache/srs/boot-check` and `~/.local/share/srs/boot-check`.

### Docs (folded in this task)

- docs/CLI-REFERENCE.md: `boot-check` in the command list, the summary and its own section (options, what it reads and
  stores, the login step, an example on the test's made-up PC, keys, exit status).
- packaging/man/sysreport-search.1: `boot-check` in the synopsis and its own entry.
- docs/SECTIONS/linux-os.md: "Boot Check" (contents entry and the full section).
- docs/USER-GUIDE.md: 6.19 "Boot Check: what changed since my good settings? (4.3)", and the Operating system row in 6.1.
  The Boot Check page and Overview row (Task 9), the Options switch (Task 10) and part B's "How the last start-up ended"
  text are still to fold into 6.19.

### Notes for the release notes

- Tested on made-up hardware only (a fake /sys, a made-up PM table, a stand-in srs-gui). The Curve Optimizer row needs
  SRS's GPU service; the BIOS, memory and ending rows need srs-root's data from this start-up (the boot unit or Run as
  root). On other boards and BIOS versions some rows may read "not readable here" or show values worth a bug report.
