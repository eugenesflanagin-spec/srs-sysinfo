System Power Policy report item: a PCIe power-saving summary line (4.3, stream A, Task 38). Idea from archmode (idea only, no code adapted).

### Added

- **PCIe power-saving line in the "Power policy" item** (`power-policy`, "System Power Policy"; `sec_os.c`). One grey line right
  after the `PCIe ASPM policy` row, the same text the Power Usage page shows (`pcie_pm_line`, written by stream G in `pcie_pm.c`):
  "PCIe devices allowed to power down when idle: 29 of 56 (runtime power management); kernel ASPM policy: default. The links
  show no ASPM files, which usually means the BIOS kept ASPM control."
  - Runtime power management (a PCI device the kernel may power down when idle) and ASPM (the PCIe link naps) are two
    different savers; the line names them apart. Where the kernel shows per-link ASPM files, it also counts the links on L1.
  - Nothing is added when the PC lists no PCI devices or `/sys/bus/pci/devices` cannot be opened. Read only.
  - The item's source text now also names `/sys/bus/pci/devices/*/power/control` and `link/*aspm`.
  - `sec_os.c` is not part of the Windows build (WINSRC is gui.c, plat_win32.c, core.c, cli.c), so nothing changes there.

### Tests

- `tests/bootcheck-cli-test.sh`: `-save=[power-policy]=STDOUT` on a made-up `/sys` built in the test's scratch folder (4 PCI
  devices, 3 `auto`, policy `[default]`, empty `link/` folder) prints the exact line "PCIe devices allowed to power down when
  idle: 3 of 4 (runtime power management); kernel ASPM policy: default. The links show no ASPM files, which usually means the
  BIOS kept ASPM control." A root with no PCI devices prints no such line. The tree is built at run time because git keeps no
  empty folders.

### Docs to fold

- **CHANGELOG.md**, `## 4.3.0 - 2026-12-XX`, Added: "Power policy report item: a PCIe power-saving line after the ASPM policy
  row - how many PCI devices the kernel may power down when idle (runtime power management), the kernel's ASPM policy, and
  where shown, which links use ASPM L1. Read-only. (Idea from archmode.)"
- **CREDITS.md** and **README.md** credits (Task 23): the archmode entry is already in G-34-conditions.md; this task uses the
  same idea ("the PCIe runtime power-management count"): "archmode by the ArchMode Contributors (theofficalnoodles), MIT
  licence, https://github.com/theofficalnoodles/ArchMode: idea only, no code adapted".
