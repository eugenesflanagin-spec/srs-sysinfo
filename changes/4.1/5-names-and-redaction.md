Names and redaction (4.1): the last changes before the release, after the author's hands-on test and the release check.

### Changed

- **Check and tool names no longer carry a "(4.0)" version tag.** The tag was on the CPU Tuning window's title and its
  Tools-page button, the CO Search and Memory Test reports, the CO Search question, the CPU checks' titles and status
  lines, the notes on the MSR, UMC and EC pages, the help of `co-search`, `memtest`, `cpu` and `--allow-rocm-rdna4`, and
  the GPU service's status line. The docs drop it where they quote the program; where they mark when a feature came
  ("(4.0)" next to a heading or option, like "(3.0)" and "(4.1)" elsewhere), it stays as history.

### Fixed

- **Saved reports no longer blank out long zero-padded placeholder serials.** Some USB chips report a "serial number" such
  as `0000000000000001` (a VIA Labs billboard device on the test PC) or `000000001537`. A saved report hides every serial
  number wherever it appears, so such a value also turned unrelated text into `XXXX…`, for example a register value in the
  MSR table. A serial that is all digits, at least 12 long, at least half leading zeros, with at most 4 digits after them
  now counts as a placeholder, like "Default string". The 12-digit floor keeps a monitor's 8-digit numeric EDID serial
  (`00001234`) masked. Tests: `SRS_TEST_REDACT_IDS` (with `SRS_TESTING=1` only) adds made-up identifiers;
  `tests/msr-decimal-test.sh` checks a placeholder is left alone and a real-looking value is masked.
- **A monitor's numeric serial number is now hidden in saved reports too.** The Monitors item shows each monitor's EDID
  serial as text and as a number (`(numeric 0x1A2B3C4D)`). The number stayed in clear because the `x` of the `0x` in
  front of it counted as part of a longer word; a `0x` / `0X` prefix now counts as a boundary. This was so in earlier
  versions too (found by the 4.1.0 release check). `tests/msr-decimal-test.sh` checks an identifier right after `0x`.
