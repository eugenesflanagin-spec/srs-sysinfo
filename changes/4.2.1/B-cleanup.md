Cleanup from the 4.1.0 and 4.0 reviews (4.2.1 part B): the small findings the release checks left for later. Nothing here
changes what SRS reads or writes on the PC.

### Fixed

- **Saved reports no longer blank a lone `00000001` or `01010101` because of a monitor's filler serial.** Many monitors
  carry a filler numeric serial instead of a real one, such as `0x00000001` or `0x01010101`. SRS treated it as an
  identifier, so every `00000001` / `01010101` that stood alone anywhere in a redacted report became `XXXXXXXX`. Such
  fillers (1, or the same byte four times) are no longer masked. Any other numeric serial still is, small ones such as
  `0x00001234` too. The privacy section of the guide (17) says so.

### Changed

- **No version tags in the program's own text.** 4.1 took "(4.0)" out of check and tool names; the last tags go now:
  `--help` ("(4.1)" at `--matrix-large`, "Problems and errors (3.1)", "(4.0;" at the ROCm flags), the `gpu-compare`
  help ("(4.2)", "(4.1)"), `gpu-burn --mem-limit` ("(3.1;"), the GPU search help ("3.1.0:", "(3.1.0)", and "3.1:" at
  `--limit`, now "Above 100:") and Find best efficiency's start warning ("(3.1.0)"). The CLI reference's copy of `--help`
  matches. The documents keep their own "(X.Y)" marks, which say in which version a feature came.
- **"the author", not "the owner".** Where the changelog (every version), the change notes, the User Guide, the
  Processors section, the CLI reference, the `sysreport-search` man page and `cpu monitor` help, the README files, the
  Flatpak notes, EVIDENCE.md and the 4.2.0 release notes said "the owner" for the person who makes and tests SRS ("the
  owner's PC", "the owner's request", "the owner's OK"), they now say "the author". The owner of a file, a run record, a
  socket or a device is still called its owner.
- The 4.1.0 entry of the AppStream metainfo: its long "Fixed:" sentence is wrapped and split in two.

### Tests

- `tests/msr-decimal-test.sh` (`make test-reports`) now checks the placeholder rule's 12-digit floor: an 8-digit
  zero-padded number such as `00001234` (the size of a monitor's numeric serial) is masked. On made-up EDID files it checks
  that the fillers `0x01010101` and `0x00000001` are not masked and a small real-looking serial `0x00001234` is.
- These redaction checks run on a made-up PC: a test-only switch, `SRS_TEST_REDACT_ROOT` (with `SRS_TESTING=1`), lists
  only the test's own identifiers and the EDID files under that folder, and nothing of the PC the test runs on, so a real
  serial on the test PC cannot change the result. A check proves it: this PC's machine ID is not masked on the made-up PC,
  and is masked without it.
- `tests/cpu-cli-test.sh` (`make cpu-cli`): when a CPU check is refused because the Core Cycler runs, no output line may
  name the check, no table is saved and the run record is unchanged (before, only a line that was exactly the table's
  title would have been caught).

### Checked, already done

- The CPU monitor's per-core columns that no core has a value for (Requested, Power, C0) are hidden, and the clock note
  explains only the clocks shown (4.0.1).
- The machine-check counts fall back to the systemd journal when the kernel log has wrapped; every CPU check says
  "Machine checks: none during the run."; Clock stretch says "best-ranked core first" (all 4.0.1).
- `--help` lists `cputune` among the `--gui-open` words, as the CLI reference does (4.2.0).
