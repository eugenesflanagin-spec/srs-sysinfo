Cleanup from the 4.1.0 and 4.0 reviews (4.2.1 part B): the small findings the release checks left for later. Nothing here
changes what SRS reads or writes on the PC.

### Fixed

- **Saved reports no longer blank a lone `00000001` or `01010101` because of a monitor's filler serial.** Many monitors
  carry a filler numeric serial instead of a real one, such as `0x00000001` or `0x01010101`. SRS listed it as an
  identifier, so every `00000001` / `01010101` that stood alone anywhere in a redacted report became `XXXXXXXX`. Such
  fillers (1, or the same byte four times) are no longer listed. Any other numeric serial is still masked, small ones such
  as `0x00001234` too. The privacy section of the guide (17) says so.
- **Older changelog entries say "the author's PC".** The changelog of 4.0.0 (and of 3.0, 4.0.1, 4.1.0 and 4.2.0), the 4.0.1 and
  4.2 change notes, the Processors section and the Flatpak submission notes said "the owner's PC"; they now say "the
  author's PC", as the rest of the documents do.

### Tests

- `tests/msr-decimal-test.sh` (`make test-reports`) now checks the placeholder rule's 12-digit floor: an 8-digit
  zero-padded number such as `00001234` (the size of a monitor's numeric serial) is masked. It also reads made-up EDID files
  (a test-only switch, `SRS_TEST_REDACT_DRM`, with `SRS_TESTING=1`) and checks that the fillers `0x01010101` and
  `0x00000001` are not masked and a small real-looking serial `0x00001234` is.
- `tests/cpu-cli-test.sh` (`make cpu-cli`): when a CPU check is refused because the Core Cycler runs, no output line may
  name the check, no table is saved and the run record is unchanged (before, only a line that was exactly the table's
  title would have been caught).

### Checked, already done

- The CPU monitor's per-core columns that no core has a value for (Requested, Power, C0) are hidden, and the clock note
  explains only the clocks shown (4.0.1).
- The machine-check counts fall back to the systemd journal when the kernel log has wrapped; every CPU check says
  "Machine checks: none during the run."; Clock stretch says "best-ranked core first" (all 4.0.1).
- `--help` lists `cputune` among the `--gui-open` words, as the CLI reference does (4.2.0).
