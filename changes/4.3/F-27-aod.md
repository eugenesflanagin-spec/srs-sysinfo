AMD's overclocking interface (AOD) detection (4.3, stream F, Task 27): whether the board has it, whether Linux has a driver
for it, and (once a driver shows settings) their names. Read-only.

### Added

- **AMD's overclocking interface (AOD) line** (`aod.c`; the line's place on the CPU Tuning page comes with Task 28).
  Looks for the board's WMI device with AMD's GUID (any letter case, optional `-N` suffix) in /sys/bus/wmi/devices, reads
  where its `driver` link points, and lists the device's settings by name only. A setting's file is never opened (some
  may be write-only). Nothing is written, no module is loaded, nothing is bound. One plain line:
  - not on the board: nothing is shown;
  - on the board, no driver: "AMD's overclocking interface is present on this board; Linux has no driver for it yet (one
    was proposed upstream in October 2026). When it arrives, SRS can show settings that apply at the next start-up.";
  - driver bound: "AMD's overclocking interface: driver <name> loaded: N settings readable".
  The code records, in a comment block, the guard pattern a later "apply at the next start-up" option must follow (not in
  4.3, and no write code exists). Untested on a board whose kernel has such a driver (none is released): made-up /sys only.

### Tests

- `tests/x3d_unit.c` (`make test-x3d`) with made-up trees in `tests/aod_fixtures/`: `t_aod_absent` (another WMI device
  only; no tree), `t_aod_present_no_driver` (the exact sentence), `t_aod_guid_case` (lower-case GUID without suffix),
  `t_aod_driver_attrs` (three attribute files set to mode 0200; an inotify watch proves none is opened; N = 3, sorted
  names, the `driver` / `subsystem` links and `power/` skipped), `t_aod_caps_and_truncation` (32 names at most, names cut
  to 47 characters).

### Docs to fold

**CHANGELOG.md** (`## 4.3.0`, Added):

- AMD's overclocking interface (AOD) detection: one line on the CPU Tuning page says whether the board has AMD's WMI
  overclocking interface and whether Linux has a driver for it (none yet). Read-only: the settings a future driver shows
  are listed by name and never opened.

**docs/USER-GUIDE.md** (CPU Tuning page; plan ruling #20: this page only, no report item):

- Under the CPU Tuning page, one plain line: "AMD's overclocking interface is present on this board; Linux has no driver
  for it yet (one was proposed upstream in October 2026). When it arrives, SRS can show settings that apply at the next
  start-up." Once a driver exists it reads "AMD's overclocking interface: driver <name> loaded: N settings readable". On a
  board without the interface nothing is shown. SRS only looks; it changes nothing.

**CREDITS.md / README credits**:

- x3d-toggle (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): the guard pattern of its `src/aod.c`
  (`aod_probe_knob_bounds`, `aod_validate_guarded_knob`, `aod_apply_limits`), recorded as a comment for a later option.
  Idea and pattern only, no code copied.
