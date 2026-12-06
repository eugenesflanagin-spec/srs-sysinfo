Small fixes from the 3.2.0 release check (the "3.2.1 list"), first in the 3.3 line.

- **Core Cycler: "SRS could not tell whether the PC restarted"** (a record with no core running, then Resume) now counts
  as a run cut short without Stop, as the code comment always said, not as "the PC went down". The pass stays orange.
- **Core Cycler: a long reason on the CO line is no longer cut off.** The CO line, the note that the CO changed and the
  "At Resume" line keep up to 300 / 300 / 320 characters (they had 200 / 240 / 220, with 11 characters to spare for the
  restart hint).
- **`sysreport-search cycle`** says why the CO could not be read once (on the CO line), not twice.
- Documentation: the three lists of what makes a pass less certain (section reference, CLI reference, man page) now also
  name a skipped core, a Resume after a crash or a stop, and Stop; the user guide's command-line paragraph says that a
  signal `cycle` was started with ignored stays ignored (`nohup`).
- Tests: the SIGHUP-ignored test now proves the run was still going after the signal and then ended BY SIGTERM (exit 130,
  record stopped), so a run that finished first fails it; the Core Cycler shell tests use `tests/dflsig LIST cmd...`
  instead of GNU `env --default-signal`. New unit cases `t_cc_unsure_no_core` and `t_cc_co_line_long`.

