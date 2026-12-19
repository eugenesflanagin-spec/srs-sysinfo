CPU checks (4.3): a check also warns when one other program kept a core busy, not only when other programs used 10 % of the
whole CPU together.

### Added

- **A one-program warning on the CPU checks** (Boost by core count, Clock stretch & frequency, V/F picture, Efficiency): when the
  other programs together stayed under 10 % of the whole CPU but one of them kept 50 % or more of one core busy over the whole
  check, the check's warning says so in the same words a benchmark uses, for example "Warning: another program was busy during
  this run: amiberry used 58 % of one core (4 % of the whole CPU): results will be lower". It comes when the check ends (it is
  measured from the check's start to the end of its last load), in the window, on the command line and in the saved result
  file (`~/.cache/srs/cpu-check-*.txt`). It never stops a check.
- **The Checks tab's result in plain words** gains a sentence for it: "amiberry kept one core 58 % busy during this check, so
  these numbers are lower than they should be. Run it again when the PC is idle."

### Changed

- When other programs together use 10 % or more of the CPU, the CPU checks keep their own warning, "another program is using
  N % CPU: results will be lower", exactly as before; the one-program warning is not added then.
- The check's warning line is no longer cut short when several warnings come together (for example machine checks not watched
  and another program busy): every part is kept whole, joined with "; ".

### Docs to fold

- **docs/USER-GUIDE.md, "9.27.3 Checks"**, the paragraph that starts "**Start** is greyed, with the reason, ...": after the
  sentence about "another program is using N % CPU: results will be lower" (and its 5-reading median), add: "When the programs
  together stay under 10 % but one program keeps half a core or more busy for the whole check (a game, an emulator, a build
  using one thread), the warning names it instead, in the same words as a benchmark: \"another program was busy during this
  run: amiberry used 58 % of one core (4 % of the whole CPU): results will be lower\". It is measured from the check's start to
  the end of its last load, so it comes when the check ends; the result in plain words then says \"amiberry kept one core
  58 % busy during this check, so these numbers are lower than they should be. Run it again when the PC is idle.\" SRS's own
  programs and the kernel's own threads never count." If the 4.3 part "Another program was busy" (from C-16) is folded into
  chapter 9, link it here ("the same rule as the benchmarks").
- **docs/CLI-REFERENCE.md, `cpu checks`**: the run can print "Warning: another program was busy during this run: <program>
  used N % of one core (M % of the whole CPU): results will be lower" when the check ends (besides "another program is using
  N % CPU" during it); no change to options or exit codes.
- **CHANGELOG.md, 4.3.0**: "The CPU checks also warn when one other program kept a core half busy or more during the check
  (the same words as the benchmarks), and their warning line is no longer cut short when several warnings come together."

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
