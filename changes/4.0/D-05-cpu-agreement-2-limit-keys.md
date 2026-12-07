CPU agreement version 2 and the PBO limit keys (4.0 CPU writes, chain D, Task 5).

- **The CPU agreement is now version 2.** The text is widened to manual Curve Optimizer values, the power / current /
  temperature limits, boost on or off, the energy preference, the highest clock and profiles. It says that lower limits
  slow the CPU and higher ones make more heat, that SRS never raises a voltage, a boost clock or the scalar, that
  everything is back after a restart and when the session ends, that a profile is applied only when you press Apply,
  and that this was tested on one PC (Ryzen 7 7800X3D). A `cpu.conf` holding an older `cpu_agreement` no longer unlocks any
  CPU change: an administrator accepts the new text (`pkexec srs-burnerd --setup --accept-cpu-agreement=V`, V from `srs-burnerd --cpu-agreement-version`).
  `srs-burnerd --limits` says "you accepted an older text". The text stays a DRAFT until the owner approves it.
- **Four new `cpu.conf` keys**: `cpu_ppt_max`, `cpu_tdc_max`, `cpu_edc_max`, `cpu_tctl_max`, set with
  `srs-burnerd --set-limit cpu-ppt-max=W` (and `cpu-tdc-max`, `cpu-edc-max`, `cpu-tctl-max`). Defaults 1000 W / 500 A /
  500 A; above the default needs `--i-accept-the-risk`, lower needs nothing. Floors fixed in the program (40 W / 30 A /
  40 A / 60 C): a lower value is refused. Tctl is bounded 60 .. 115 and never above the CPU's fused maximum, which the
  service reads when a CPU session begins. They send nothing to the SMU.
- `--limits` lists the four keys with their sources and "co-ceiling 0 (fixed)"; `--remove` keeps the four lines.
- Man page, CLI reference, glossary and README updated. Tests: unit, `burnerd-test.sh` and the fuzz corpus (`d-conf-*`).
