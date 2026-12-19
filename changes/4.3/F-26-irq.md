Where interrupts land (4.3, stream F, Task 26): for every device interrupt, the device, the cores it may run on, the
cores the kernel sends it to now, how many it has had and which core handled most of them; whether irqbalance runs; and
a short note for Core Cycler and the CPU checks when the core under test also handled most of one device's interrupts.
Read-only: SRS never moves an interrupt and never changes irqbalance.

### Added

- **Where interrupts land** (`irq_map.c`; the report item, its GUI table and the "show all" choice come with Task 28).
  - From `/proc/interrupts`: the CPU columns follow its header line (an offline CPU has no column), and only the numbered
    lines are read (device interrupts; never NMI, LOC, RES, CAL, TLB, ERR, MIS or IPI lines). Per line: the counts per
    CPU, the controller (`PCI-MSIX-0000:01:00.0`, `IO-APIC`, `GICv3`; the "IR-" interrupt-remapping prefix is left out)
    and the device name(s).
  - Type from the driver name: `amdgpu` / `nouveau` / `nvidia` GPU, `nvme` NVMe, `xhci_hcd` USB, `enp*` / `eth*` /
    `wlp*` / `iwlwifi` / `mt79*` / `r8169` / `igc` network, `snd_hda*` audio, anything else "other".
  - Per-queue vectors are folded into one row per device: `nvme0q0 .. nvme0qN` -> "nvme0", `enp5s0-TxRx-0 .. N` (and
    `-rx-N` / `-tx-N`) plus the card's own `enp5s0` vector -> "enp5s0". Two controllers with the same driver name (two
    `xhci_hcd`) stay two rows. The allowed and current core lists of a folded row are joined ("0-15").
  - From `/proc/irq/N/smp_affinity_list` (allowed cores) and `effective_affinity_list` (current cores). A kernel without
    `effective_affinity_list` (older kernels) shows "not shown by this kernel".
  - irqbalance: whether an `irqbalance` process runs (`/proc/*/comm`) and what `systemctl is-active
    irqbalance.service` says (fixed arguments, no shell, at most 2 seconds, then stopped). One line:
    "irqbalance is running (process found; service active)." / "irqbalance is not running (service inactive)." ...
  - The table: IRQ, Device, Type, Allowed cores, Current cores, Count, Busiest core (e.g. "core 3 (93%)"). The 10
    busiest by default ("Showing the 10 busiest of 57 device interrupts."), every row with "show all".
- **Per-core interrupt note** for Core Cycler and the CPU checks (functions only here; Task 29 adds the note to their
  results): a sample of /proc/interrupts before and after each step (`irq_snap_take`), and a note when the core under
  test handled at least 1,000 of one device's interrupts per second on average over the step **and** at least half of
  that device's interrupts in that time, e.g. "core 3 also handled most of the NVMe interrupts during this test
  (41,000) - results on this core can be a little lower". Timer and IPI lines never count. Informational, never a
  failure.

### Tests

- `tests/x3d_unit.c` (`make test-x3d`) on the made-up trees in `tests/irq_fixtures/` (written by
  `tests/irq_fixtures/make-fixtures.sh`, committed) and the stand-in `tests/irq_fixtures/fake-systemctl`
  (`SRS_TEST_SYSTEMCTL`, honoured only with `SRS_TESTING=1` and an absolute path under 200 characters; under
  `SRS_TESTING=1` nothing else ever runs, so no test runs this PC's systemctl): `t_irq_parse_16cpu`, `t_irq_parse_offline_cpus` (CPUs 2, 3, 6, 7 offline), `t_irq_group_nvme_queues`,
  `t_irq_kinds` (incl. an arm64 `GICv3 27 Level arch_timer` line), `t_irq_top10_then_all`, `t_irq_no_effective_file`,
  `t_irqbalance_running` / `t_irqbalance_absent` (incl. the 2-second limit), `t_irq_never_real_systemctl` (no, relative
  or too-long roots and stand-ins: nothing runs - a stand-in that leaves a mark proves it - and a valid stand-in does), `t_core_note_rate_and_share` (41,000 NVMe
  interrupts on core 3 in 10 s -> the note; 5,000 -> none; 41,000 over 8 cores -> none; 4,100 per second but 45 % ->
  none; exactly 1,000 per second and exactly half -> the note; GPU on core 5), `t_core_note_ignores_LOC`.
- The link probe (`tests/x3d_probe.c`) now also calls `irq_read`, `irq_group` and `irq_render`, and its
  SRS_TEST_PROC_ROOT is absolute (a relative root counts as none).

### Docs to fold

**CHANGELOG.md** (`## 4.3.0`, Added):

- Where interrupts land: for every device interrupt, the cores it may run on, the cores it is sent to now, its count and
  the core that handled most of it, with NVMe and network queues folded into one row per device; whether irqbalance
  runs. Core Cycler and the CPU checks add a short note when the core under test also handled most of one device's
  interrupts (at least 1,000 per second and at least half of them). Read-only: SRS never moves an interrupt or changes
  irqbalance.

**docs/SECTIONS/** (the file, Contents place and item id are Task 28's choice - `irq` below is a suggestion; same
layout as the other items):

```
## Where Interrupts Land
`irq` - Linux data

**In plain words.** Which cores handle the interrupts of each device (graphics card, NVMe drive, USB, network, audio),
and whether irqbalance is running to spread them out.

**What you see.**
- **irqbalance** - "irqbalance is running (process found; service active)." or "irqbalance is not running (service
  inactive)." The process is looked for in /proc; the service state comes from systemd.
- **IRQ** - the interrupt number. A device with several queues (NVMe, most network cards) is one row; its number is
  the first queue's.
- **Device** - the driver's name for it (amdgpu, nvme0, enp5s0, xhci_hcd ...).
- **Type** - GPU, NVMe, USB, network, audio or other.
- **Allowed cores** - the cores the interrupt may be sent to (smp_affinity_list).
- **Current cores** - the cores the kernel sends it to now (effective_affinity_list); "not shown by this kernel" on
  older kernels that do not offer it.
- **Count** - interrupts since start-up, all cores together.
- **Busiest core** - the core that handled most of them, and its share.
- The 10 busiest are shown; "show all" lists every device interrupt.

**Healthy / typical values.** Each NVMe queue on its own core (Current cores 0-15 for the drive as a whole); a graphics
card's interrupts mostly on one core. With irqbalance running, the busy devices usually sit on different cores.

**Unusual values and what they suggest.**
- One core handling the interrupts of several busy devices: per-core tests on that core can score a little lower;
  Core Cycler and the CPU checks say so when it happens during a test.
- "not shown by this kernel" under Current cores: an older kernel without effective_affinity_list; the Busiest core
  column still shows where the interrupts really went.

**Where Linux gets it.** `/proc/interrupts`, `/proc/irq/N/smp_affinity_list`, `/proc/irq/N/effective_affinity_list`,
`/proc/<pid>/comm`, `systemctl is-active irqbalance.service`. Read only; SRS never moves an interrupt or changes
irqbalance.
```

**docs/USER-GUIDE.md** (7.5 Processors, a paragraph after the X3D V-Cache one; heading "Where interrupts land"):

```
**Where interrupts land** (4.3, item `irq`): for every device interrupt (graphics card, NVMe drive, USB, network,
audio), the cores it may run on, the cores the kernel sends it to now, how many it has had and which core handled most
of them. NVMe and network queues are shown as one row per device. The first line says whether irqbalance is running.
The 10 busiest are listed; choose "show all" for the rest. Read-only: SRS never moves an interrupt or changes
irqbalance.

Core Cycler and the CPU checks look at /proc/interrupts before and after each step. When the core under test handled at
least 1,000 of one device's interrupts per second on average over the step and at least half of that device's
interrupts, the result gets a note such as "core 3 also handled most of the NVMe interrupts during this test (41,000) -
results on this core can be a little lower". The note is information only, never a failure. Timer and IPI interrupts
never count.
```

**docs/USER-GUIDE.md** (Core Cycler and CPU checks chapters, with Task 29): one sentence pointing to the note above.

**CREDITS.md / README.md**: covered by the shared x3d-toggle line of `F-25-x3d.md` ("`src/irq.c`'s per-device
grouping"). Credit for this task: x3d-toggle (GPL-3.0-or-later, <https://github.com/X3D-Toggle/x3d-toggle-main>),
`src/irq.c`'s `irq_status()` per-device grouping by driver name - idea only, no code copied; the current-cores column
and the per-core note are SRS's own.

### Notes for Task 28 (stream A) and Task 29 (stream C)

- `irq_read(m)` then `irq_group(m)`, then `irq_render(o, m, all)`. `irq_map` is about 256 KB: allocate it on the heap.
  `irq_render` writes through the srs_out callbacks only (sets its own tab stops with `o->tabs` when present).
- `irqbalance_running` = an `irqbalance` process was found; `irqbalance_unit` = systemd's answer ("active",
  "inactive", "failed" ...; "" = not asked or no answer within 2 s). The render counts "active" as running too.
- `irq_snap_take(cpu, s)` / `irq_snap_parse(text, cpu, t_ms, s)` return the device-interrupt rows kept (timer lines
  left out); `s->ok` = 1 only when the CPU has a column (an offline CPU has none). `irq_snap` is about 70 KB: heap.
- `irq_core_note(a, b, cpu, out, n)` returns 1 only when a note was written (out = "" otherwise): both snapshots ok,
  of `cpu`, `b` later than `a`. Rate = that device's interrupts on that core in the step / the step's seconds (from
  `t_ms`); share = those / the device's interrupts on all cores in the step; queues of one device count together; the
  device with the most on that core is named (by type, or by its name for "other").
- `cpu` in the snapshot and the note is the logical CPU number of the `CPUn` column; an SMT core is two of them, so the
  caller picks which thread(s) to sample.
- Under SRS_TESTING=1 the real systemctl never runs, whatever the proc root: only SRS_TEST_SYSTEMCTL, when it is
  absolute and under 200 characters; otherwise irqbalance_unit stays "". Whole-report tests that set only
  SRS_TEST_SYSFS_ROOT still read this PC's /proc/interrupts, /proc/irq and /proc/*/comm (read only) once the item is
  wired in; set an absolute SRS_TEST_PROC_ROOT (e.g. tests/irq_fixtures/16cpu) where the output must not depend on
  this PC.
- `irq_render` writes through the srs_out callbacks directly, so it bypasses the so_* redaction; its text holds driver
  names, PCI addresses and CPU lists only (no serials or MAC addresses).
