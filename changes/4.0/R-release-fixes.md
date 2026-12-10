Release fixes (4.0): found by the hands-on test on a Ryzen 7 7800X3D and by the independent release check.

### Fixed

- **PPT, TDC and EDC limits under the BIOS "Motherboard" setting.** The SMU stores those 1000 W / 1000 A limits as 1000.00006 (the float word `0x447A0001`, one step above 1000), and SRS took that as out of range: `cpu-tune status` said "PPT not read, TDC not read, EDC not read", the CPU monitor said "out of range", and a CPU session had no limits part ("limits-unreadable"). A limit row now accepts up to 0.01 above its top (every view rounds to whole watts and amperes); 1000.5 stays out of range.

### Changed

- **Lowering a limit from its start value is always allowed.** PPT, TDC and EDC may now be set up to the administrator's maximum or up to the session's start value, whichever is higher (Tctl keeps its rule: only lower than its start value). Before, with the BIOS limits at "Motherboard" (1000 A) and the default maximum of 500 A, every TDC or EDC from 501 to 999 A was refused although it was a lowering, so `cpu-tune check-write limits` stopped at TDC. The service's begin answer (`max`), `srs-burnerd --limits`, `cpu-tune status` and the Limits tab's ranges say the same.
