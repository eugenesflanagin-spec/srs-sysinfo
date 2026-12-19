Small extras (4.3, stream G2, Task 37): archmode's background loops in the "other power programs" list, a PCIe
power-saving summary on the Power Usage page, and the kernel's standard battery charge limits in the battery list. All
read-only. Ideas from archmode (idea only, no code adapted).

### Added

- **archmode in the other-programs list** (`cpu_pstate.c`'s `cpw_pstate_programs`, shared by srs-burnerd and the client's
  `ctune_programs`). archmode is a bash script. Three of its sub-commands start loops that rewrite the CPU governor or
  mode every few seconds: `scaling` (every 5 s), `automode` (every 10 s), `charger` (every 2 s). While one of them runs,
  CPU Tuning's warning names "archmode" next to power-profiles-daemon, tuned and the others.
  - Matched by the script's name and the next word of its command line (`bash /usr/bin/archmode scaling …`), through the
    interpreter check that already finds tuned and TLP.
  - `archmode status`, any other one-off sub-command, or archmode without a sub-command is not a conflict and is not
    named. archmode is never matched by its process name alone: a script started through its `#!` line has the
    process name `archmode` whatever it runs.
  - `archmode.service` enabled at boot is not named either: it is a one-off `restore-state` at start-up, not a loop.
- **PCIe power-saving summary** (`pcie_pm.c`, `pcie_pm.h`, new; shown on the Performance tab's Power Usage page, under
  its notes). One line, for example (the author's PC):
  "PCIe devices allowed to power down when idle: 29 of 56 (runtime power management); kernel ASPM policy: default. The
  links show no ASPM files, which usually means the BIOS kept ASPM control."
  - Runtime power management (a device the kernel may power down when idle, `power/control` = `auto`) and ASPM (the
    PCIe link naps) are two different savers; the line names them apart.
  - The ASPM policy is the word in brackets in `/sys/module/pcie_aspm/parameters/policy`. Left out when the file is
    missing (a kernel without ASPM support).
  - Where the kernel shows per-link ASPM files (`<device>/link/l1_aspm` and the others), the line ends with "Links using
    ASPM L1 power saving: 2 of the 4 that show their ASPM state." Where every `link/` folder is empty, it says the BIOS
    probably kept ASPM control. Without any `link/` folder, nothing is said about links.
  - Read when the Power Usage row is selected and at most once a minute while the page shows; never on every update.
  - `pcie_pm_read` / `pcie_pm_line` link from `$(T43LIB)` alone, so stream A's Task 38 can call them from `sec_os.c`.
- **Battery charge limits** (`sec_sensors.c`, the `[battery]` item and the power-supply list of `[power]` and
  `[ups-export]`). Three of the kernel's standard files, shown only when the driver has them:
  - `charge_control_start_threshold` as "Charging starts below: 75 %";
  - `charge_control_end_threshold` as "Charging stops at: 80 %";
  - `charge_behaviour` as "Charging behaviour: auto" (the kernel lists the choices with the one in use in brackets;
    only that one is shown).

  Vendor-specific older names (`charge_start_threshold`, `charge_stop_threshold`) are not read.

### Changed

- The power-supply list (`[battery]`, `[power]`, `[ups-export]`) now honours a test's made-up root (`SRS_TESTING=1` and
  `SRS_TEST_SYSFS_ROOT`, as `plat_test_root`). Before, a test on a made-up root still listed the real PC's
  `/sys/class/power_supply`. Normal runs are unchanged.

### Tests

- `tests/cpu_tune_harness.c`: `cpu-tune-harness archmode` (an argument; `make test-x3d` runs it, 8 checks). On a
  made-up `/proc` in a scratch folder, `cpw_pstate_programs` and `ctune_programs` both name "archmode" for
  `bash\0/usr/bin/archmode\0scaling\0`, `/usr/bin/bash /usr/local/bin/archmode automode` and
  `/bin/bash -e /usr/bin/archmode charger start AC`, and neither names it for `archmode status`, archmode with no
  sub-command, `archmode aspm status`, a different script given `scaling`, or an enabled `archmode.service` (each
  with process name `archmode`). The scripts that drive the harness on standard input are unchanged.
- `tests/x3d_unit.c` (`make test-x3d`):
  - `t_pcie_counts` (56 devices, 29 `auto`, policy default, empty `link/` folders: the exact line),
    `t_pcie_link_files` (per-link L1 counted: 5 `link/` folders, 4 with ASPM files, 2 with L1 on; an empty folder and
    a `clkpm`-only folder), `t_pcie_no_policy` (no policy file: the policy is left out; a device without
    `power/control`), `t_pcie_no_root` (-1, nothing shown).
  - `t_battery_charge_limits` and `t_battery_desktop`: the `[battery]` item rendered through the report engine
    (`srs_section_find` + `srs_section_render`). A made-up laptop `BAT0` shows the three lines with their plain
    labels and values; a made-up desktop (a mouse battery only) shows none; a root with no power supplies says "No
    batteries or UPS reported".
- New made-up trees, written by `tests/pcie_fixtures/make-fixtures.sh` (`desktop`, `links`, `no-policy`) and
  `tests/battery_fixtures/make-fixtures.sh` (`laptop`, `desktop`), committed. Git keeps no empty folders, so the test
  makes the empty `link/` folders itself and removes them afterwards.
- The link probe (`tests/x3d_probe.c`) also calls `pcie_pm_read` and `pcie_pm_line`, linked from `$(T43LIB)` alone.
  `pcie_pm.c` joined `SECS` and `T43LIB`.

### Docs to fold

- **CHANGELOG.md**, `## 4.3.0 - 2026-12-XX`, Added:
  - "CPU Tuning's warning about other power programs also names archmode while one of its background loops (scaling,
    automode, charger) runs. Running `archmode status` by hand is not a conflict and is not named. (Idea from archmode.)"
  - "Power Usage page: a PCIe power-saving line - how many PCI devices the kernel may power down when idle (runtime
    power management), the kernel's ASPM policy, and which PCIe links use ASPM L1 where the kernel shows it. Read-only.
    (Idea from archmode.)"
  - "Battery list: the kernel's charge limits (charging starts below / stops at, in %) and charging behaviour, when the
    laptop's driver provides them."
- **docs/USER-GUIDE.md**, 6.14.2 Performance, the **Power Usage** bullet, after "…a note: the rest of the PC (board,
  drives, RAM, fans, PSU losses) is not measured.":
  "Under the figures, one line sums up PCIe power saving (4.3), for example: PCIe devices allowed to power down when
  idle: 29 of 56 (runtime power management); kernel ASPM policy: default. The links show no ASPM files, which usually
  means the BIOS kept ASPM control. Runtime power management lets the kernel power a device down when it is idle; ASPM
  lets the PCIe link between devices nap. They are two different savers, and either can explain idle power. Where the
  kernel shows each link's ASPM state, the line also says how many links use L1 (the deeper link nap). SRS only reads
  these settings, when you open the page and at most once a minute after that."
- **docs/USER-GUIDE.md**, the CPU Tuning warnings paragraph ("A program that changes the kernel's power settings
  (power-profiles-daemon, tuned, TLP)."): add archmode to the list: "(power-profiles-daemon, tuned, TLP, archmode's
  background loops)".
- **docs/SECTIONS/sensors.md**, `## Battery`, the field table: add three rows after `charge_now / charge_full /
  charge_full_design`:
  - "| Charging starts below | The charge limit's start: below this %, charging begins (`charge_control_start_threshold`) |"
  - "| Charging stops at | The charge limit's end: above this %, charging stops (`charge_control_end_threshold`) |"
  - "| Charging behaviour | `auto` (charges normally), `inhibit-charge` (charging paused while plugged in) or
    `force-discharge` (runs on the battery while plugged in) (`charge_behaviour`) |"

  And under the table: "The three charge-limit rows appear only when the laptop's driver provides them (4.3)."
- **docs/SECTIONS/sensors.md**, `## Power status`: its power-supply list shows the same three rows when present.
- **docs/GLOSSARY.md**: add
  - A: "**ASPM (Active State Power Management)** - lets a PCIe link nap (L0s, L1) when no data flows. The kernel's
    policy and, where shown, each link's state appear on the Power Usage page (4.3). Not the same as runtime power
    management. *See: User Guide, Performance, Power Usage.*"
  - R: "**Runtime power management (PCIe)** - lets the kernel power a device down when it is idle
    (`power/control` = `auto`; `on` keeps it powered). Not the same as ASPM. *See: User Guide, Performance, Power
    Usage.*"
- **CREDITS.md** and **README.md** credits: the archmode line is already in G-34-conditions.md (one entry for both
  tasks): "archmode by the ArchMode Contributors (theofficalnoodles), MIT licence,
  https://github.com/theofficalnoodles/ArchMode: idea only (recording run conditions with benchmark results; the PCIe
  runtime power-management count)". Task 37 also took the idea of naming its loops in the other-programs warning and
  of the battery charge-limit line; if the entry lists ideas one by one, extend it: "…; the PCIe runtime
  power-management count; naming its background loops; the battery charge-limit line)".
- **Release notes**: "Battery charge limits are untested on the author's desktop; reports welcome." Also: "The PCIe
  per-link ASPM count (L1 on some links) was tested on made-up /sys trees only: on the author's PC the BIOS keeps ASPM
  control."
