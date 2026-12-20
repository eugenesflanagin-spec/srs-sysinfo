Core Cycler and CPU checks (4.3, stream C, Task 29): a short note under a core's result when that core also handled most
of one device's interrupts while it was tested. Informational only: it never changes a pass or fail, a verdict, a colour, a
score or the run record.

### Added

- **Core Cycler: "Interrupts: ..." under a core's row.** Each step reads `/proc/interrupts` for the CPU(s) it loads once just
  before the load starts and once just after it ends (never during the step). When the loaded CPU handled at least 1,000 of
  one device's interrupts per second on average over the step **and** at least half of that device's interrupts in that
  time (F's `irq_core_note`, Task 26), the report shows under that core's row, for example:
  `Interrupts: core 3 also handled most of the NVMe interrupts during this test (41,000) - results on this core can be a
  little lower`. When the CPU is not the core's own number (a core's second thread, or cores numbered differently from
  their CPUs), it says `core 1 (CPU 3) also handled ...`. A core keeps the first note it gets in a run. The note is in the
  report (`sysreport-search cycle`, **Copy report**, the saved summary `~/.cache/srs/core-cycler-*.txt`); it is kept for
  this SRS's own run only: it is not written to the run record, so a record read back later (another window, after a
  restart, Resume, Boot Check) has none. The tab's table does not show it yet (its rows come from `cycler_gui.c`, which
  needs a row field from `cycler.h`: Requests filed); the verdict line under the table is unchanged.
- **CPU checks: the same note under a core's line** for the checks that load one core alone: **Clock stretch & frequency**
  (every core) and the **V/F picture**'s one-core steps. Boost by core count and Efficiency load several cores at once and
  get no note. The note is printed as `Interrupts: ...` under the core's lines in the report (`sysreport-search cpu checks`,
  **Copy result**, **Save result**), and is added at the end of the core's **Details** cell (and its tooltip) in the
  Checks tab. Never in the warning line, the status line, the result in plain words or the exit status.

### Changed

- Nothing else: the Core Cycler's rows, verdict and colours, the CPU checks' verdicts, result words, exit status and
  `cpu-check-run.json`, and Boot Check are exactly as before. Under `SRS_TESTING=1` without `SRS_TEST_PROC_ROOT` no
  snapshot is taken at all, so the tests never read this PC's `/proc/interrupts`.

### Docs to fold

- **docs/USER-GUIDE.md, "9.24 Core Cycler"**, after the paragraph that starts "**Verdict**, for example ..." (the result
  table): add:
  "**An interrupt note under a core (4.3).** Devices such as an NVMe drive, the network card or the graphics card send
  the CPU *interrupts* - short messages that stop whatever a core is doing for a moment. Linux sends each one to a chosen
  core. When the core under test also handled most of one device's interrupts during its turn (at least 1,000 a second,
  and at least half of that device's), a line under its row in the report (**Copy report**, the saved summary,
  `sysreport-search cycle`) says so, for example \"Interrupts: core 3 also handled
  most of the NVMe interrupts during this test (41,000) - results on this core can be a little lower\". It is not an
  error and changes nothing: the core still passed or failed on its own. It means that core was interrupted often, so it
  spent a little less time under the load (and a disk or network job was running during the test). What to do: usually
  nothing. For a strict test, run it again with the PC idle (no copying, downloads, updates or games). **NVMe drives**
  have one interrupt queue per core, and the kernel itself fixes which core each queue uses (irqbalance leaves them
  alone and they cannot be moved by hand): an NVMe note means disk work was going on during that core's turn, so the cure
  is an idle PC. For **other devices** (network card, USB, graphics card, sound), if the same core is named every time,
  that device's interrupts are fixed to it: **irqbalance** (a small service many distributions run) spreads them over
  the cores; or set the device's allowed cores yourself in `/proc/irq/N/smp_affinity_list` (as root; see *Where
  interrupts land* for the device's IRQ numbers and its current cores). SRS only reads this: it never moves an interrupt
  or changes irqbalance. The note is for the run in this window only; it is not kept in the run record."
- **docs/USER-GUIDE.md, "9.27.3 Checks"**, after the paragraph that ends "... **Copy result** copies the table (masked by
  Options > Redact).": add:
  "Clock stretch & frequency and the V/F picture's one-core steps also look at the core's interrupts (4.3): when the
  loaded core handled most of one device's interrupts during its step (at least 1,000 a second and at least half of
  them), the report shows \"Interrupts: core 3 also handled most of the NVMe interrupts during this test (41,000) -
  results on this core can be a little lower\" under that core, and the Checks tab adds it at the end of the core's
  Details. Its clock and verdict may then read a little low: run the check again with the PC idle (for an NVMe drive that
  is the only cure: the kernel fixes its queues to the cores), or, for other devices, spread their interrupts over the
  cores (irqbalance, or `/proc/irq/N/smp_affinity_list` as root - see the Core Cycler's interrupt note in 9.24). It never
  changes the result, its colour or the exit status."
- **docs/CLI-REFERENCE.md, `cycle`** and **`cpu checks`**: the report can carry a line "Interrupts: core N also handled
  most of the <device> interrupts during this test (<count>) - results on this core can be a little lower" under a core
  (`cycle`: under the core's row; `cpu checks`: Clock stretch and V/F, under the core's lines). No change to options or
  exit codes.
- **docs/SECTIONS/tools.md, Core Cycler** (and the CPU Tuning Checks entry, if it lists the report lines): one line - "A
  grey \"Interrupts: ...\" line under a core: that core also handled most of one device's interrupts during its turn;
  informational, see the User Guide 9.24."
- **CHANGELOG.md, 4.3.0** (Added): "Core Cycler and the CPU checks (Clock stretch, V/F) say when the core under test also
  handled most of one device's interrupts during its turn (\"core 3 also handled most of the NVMe interrupts during this
  test\"): a note under that core, never a failure."

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
