# Tools  (SRS Section Reference)

[Back to the section index](README.md) - [Glossary](../GLOSSARY.md)

**Where to find these items (SRS 2.2).** In the main window they are on two pages. **Benchmarks & Stress** (Alt+=) has (2.3.1) one tab per tool - Stress & Burnin (CPU and GPU), (2.6, 3.0) the SRS Burner (GPU Tuning) tab, (3.2) the Core Cycler tab, (4.0) the CO Search tab, the Memory Test tab, CPU Benchmarks, Cache & Memory, Storage, OS latency, CPU compute, Everyday work, Network, GPU Benchmark, GPU Compare, SRS Pi, Crypto, Prime Sieve, IPI delay and Memory latency - with its controls and live results, compact sections at the top that jump to them, and the benchmark history tab. **Tools** (Alt+Backspace) has buttons for Device ID Lookup, Find in a system report, Save Report, Run as root, the Classic view, (2.4) Update hardware lists and ACPI method evaluation (User Guide 9.21 and 9.22), and (2.5) **The Big Top**, the live window for the whole PC and each graphics card (also Ctrl+G; it is a window, not a report item: see [User Guide 6.13](../USER-GUIDE.md#613-the-big-top-live-pc-and-gpu-activity) and [6.14](../USER-GUIDE.md#614-the-performance-tab-a-task-manager)); its **All N items** lists the other items of this group. Since 2.5 the pages with a **Threads** setting (SRS Pi, Prime Sieve, CPU Compute, Everyday Work, Cache & Memory, Crypto) and Stress & Burnin have an **All Cores (Max)** toggle (Alt+X): every logical CPU for this run, without changing a saved setting ([User Guide 9.0](../USER-GUIDE.md#90-use-at-your-own-risk)). In the main window **Ctrl+F** is the search box and **Ctrl+Shift+F** opens Find. You can also type an item's name or id into the search box (Ctrl+F). The rest of this introduction describes the classic view (Menu -> Classic View), with its Menu and panel buttons.

This group holds the things you *do* with SRS rather than the things it simply reads: CPU benchmarks,
the Stress & Burnin load test (CPU and GPU), a core-to-core delay test, a memory latency test, and the
look-up and search tools (device ID lookup, report search, configuration search, ping). Open the
items from **Menu -> Tools -> item** (each entry shows as "Title [id]"). The live tool windows are
in **Menu -> Benchmarks & Stress**: Stress & Burnin (CPU / GPU)..., Benchmark..., IPI Delay...,
Latency..., SRS Pi..., Crypto Benchmark..., Prime Sieve..., Cache & Memory..., Storage Benchmark...,
OS Latency..., CPU Compute..., Everyday Work..., Network Benchmark..., GPU Benchmark... and
GPU Comparison (Vulkan, HIP, CUDA, OpenCL)...; Device ID Lookup... and Find in
Report... are at the top of the Menu itself. The Processors window also has CPU Stress and CPU Burnin buttons (both open
Stress & Burnin) and a Benchmark button, and the keys Ctrl+F (Find), Ctrl+L (Device ID Lookup) and Ctrl+D (ALL Devices)
work in every window. None of these items needs root data (srs-root): everything here works as a
normal user. Load tests and benchmarks never start by themselves, and every benchmark asks before
it starts: what it runs, about how long, how many CPU threads it keeps busy (and, for SRS Pi, the
memory it needs). Saving a report (`-save`) only shows the last stored result.

## Contents
- [CPU Benchmarks](#cpu-benchmarks) `benchmark`
- [Benchmark: all CPUs concurrent](#benchmark-all-cpus-concurrent) `benchmark-ac`
- [Benchmark: all CPUs sequential](#benchmark-all-cpus-sequential) `benchmark-as`
- [Benchmark: D+D then W+W](#benchmark-dd-then-ww) `benchmark-dd`
- [Benchmark: D+W then W+D](#benchmark-dw-then-wd) `benchmark-dw`
- [Benchmark: E-cores concurrent](#benchmark-e-cores-concurrent) `benchmark-ec`
- [Benchmark: E-cores one at a time](#benchmark-e-cores-one-at-a-time) `benchmark-ep`
- [Benchmark: logical threads concurrent](#benchmark-logical-threads-concurrent) `benchmark-lc`
- [Benchmark: logical threads one at a time](#benchmark-logical-threads-one-at-a-time) `benchmark-lp`
- [Benchmark: physical cores concurrent](#benchmark-physical-cores-concurrent) `benchmark-pc`
- [Benchmark: physical cores one at a time](#benchmark-physical-cores-one-at-a-time) `benchmark-pp`
- [BOINC status](#boinc-status) `boinc`
- [BOINC RPC info](#boinc-rpc-info) `boinc-rpc`
- [ClearCase](#clearcase) `clear-case`
- [ClearQuest](#clearquest) `clear-quest`
- [ClearQuest e-mail](#clearquest-e-mail) `cq-mail`
- [CPU IPI Delay](#cpu-ipi-delay) `ipi-delay`
- [IPI Dump](#ipi-dump) `ipi-dmp`
- [IPI Plots](#ipi-plots) `ipi-plots`
- [Memory Latency](#memory-latency) `latency`
- [Cache & Memory Benchmark](#cache--memory-benchmark) `cache-memory`
- [Storage Benchmark](#storage-benchmark) `storage-bench`
- [OS Latency Benchmark](#os-latency-benchmark) `os-latency`
- [CPU Compute Benchmark](#cpu-compute-benchmark) `cpu-compute`
- [Everyday Work Benchmark](#everyday-work-benchmark) `everyday-work`
- [Network Benchmark](#network-benchmark) `net-bench`
- [GPU Benchmark](#gpu-benchmark) `gpu-bench`
- [GPU Burnin](#gpu-burnin) `gpu-burnin`
- [GPU Tuning](#srs-burner-gpu-tuning) `gpu-tuning`
- [GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL](#gpu-compute-vulkan-vs-hip-vs-cuda-vs-opencl) `gpu-compare`
- [SRS Pi](#srs-pi) `srs-pi`
- [Crypto Benchmark](#crypto-benchmark) `crypto-bench`
- [Prime Sieve](#prime-sieve) `prime-sieve`
- [Benchmark History](#benchmark-history) `bench-history`
- [Lookup](#lookup) `lookup`
- [Ping](#ping) `ping`
- [Configuration Find](#configuration-find) `reg-find`
- [Device ID Lookup](#device-id-lookup) `id-lookup`
- [Find](#find) `find`
- [ALL Devices](#all-devices) `all-dev`
- [Stress & Burnin (CPU and GPU)](#stress--burnin-cpu-and-gpu) `burnin`
- [Core Cycler](#core-cycler) `core-cycler`
- [CO Search](#co-search) `co-search`
- [Memory Test](#memory-test) `memory-test`
- [CPU Stress](#cpu-stress) `cpu-stress`

---
## CPU Benchmarks  
`benchmark` - Linux data

**In plain words.** A summary table of the ten benchmark modes. It shows the last total score of
each mode, or "not run". It does not run anything. In the Benchmark window, **Run asks first**: the
mode, about how long it takes and how many CPU threads are busy; the modes that load many threads
at once (`ac`, `pc`, `lc`) warn about unstable overclocks and default to **No**. On the command
line `sysreport-search bench MODE` asks the same; `--yes` starts at once.

**What you see.**

| Column | Meaning | Why it matters |
|---|---|---|
| Mode | Two-letter mode code (ac, as, dd, dw, ec, ep, lc, lp, pc, pp). | The same code is used on the command line: `srs-gui bench ac`. |
| Description | What the mode does (which CPUs run, and in what order). | Tells you what the score is measuring. |
| Last result | The `Total` line of that mode's last run: total DMIPS and total MWIPS, or `not run`. | A quick side-by-side view of all modes. |

The two scores:
- **DMIPS** (Dhrystone MIPS) - from the Dhrystone 2.1 test, which does whole-number (integer) work:
  string copies, record and pointer handling, small function calls. 1 DMIPS = 1757 Dhrystone loops
  per second, the speed of a 1978 DEC VAX 11/780. So "125000 DMIPS" means one thread works about
  125,000 times faster than that machine on this test.
- **MWIPS** (Million Whetstone Instructions Per Second) - from the Whetstone test, which does
  floating-point (decimal) maths: arithmetic, sine/cosine/arctangent, square root, log and exp.

**Healthy / typical values.** On the author's Ryzen 7 7800X3D (8 cores, 16 threads):

| Mode | Total DMIPS | Total MWIPS |
|---|---|---|
| ac | 1644837 | 200303 |
| as | 2024492 | 236824 |
| dd | 1789518 | 218525 |
| dw | 1888968 | 230582 |
| lc | 983919 | 116411 |
| lp | 1023750 | 120536 |
| pc | 987836 | 116316 |
| pp | 1024949 | 120486 |

ec and ep show `not run` on any non-hybrid CPU.

**Unusual values and what they suggest.**
- The results are stored separately and can be from different days, kernels or BIOS settings. Open
  the single mode item and check its `Run` line before you compare two modes.
- A total far below an earlier run of the same mode: the CPU was hot and throttling, a background
  job was busy, or a power plan / BIOS setting changed.

**Where Linux gets it.** Built-in Dhrystone 2.1 and Whetstone code in SRS. Results are kept in
`~/.cache/srs/bench-<mode>.txt`. SMT sibling pairs come from
`/sys/devices/system/cpu/cpuN/topology/thread_siblings_list`.

**Background.** Dhrystone and Whetstone are classic, very small tests. They fit inside the L1 cache,
so they measure the core itself (clock speed, pipeline, compiler), not memory or disks. Scores
depend a lot on the compiler, so compare SRS with SRS, not with other programs.

For a step-by-step reading of all the modes on one PC (what SMT adds, why all-core runs score a
little lower, why mixed work shares a core better), see the User Guide, section 9.2.1
[What hyperthreading (SMT) really does - a worked example](../USER-GUIDE.md#921-what-hyperthreading-smt-really-does---a-worked-example).

---
## Benchmark: all CPUs concurrent  
`benchmark-ac` - Linux data

**Where to find it (2.5).** The ten "Benchmark: <mode>" items are not listed in the window any more: pick the mode
in the **CPU Benchmarks** tab's Mode list, which runs it and shows the last result of every mode. sysreport-search and
saved reports still have these items.

**In plain words.** Every logical CPU runs Dhrystone at the same time, then every logical CPU runs
Whetstone at the same time. This is the "whole chip, fully loaded" score.

**What you see.** The layout below is the same for every benchmark mode item.

| Field | Meaning | Why it matters |
|---|---|---|
| Header | "CPU Benchmark [ac] on \\\\host - distro kernel". | Shows which kernel the run used. |
| Mode | The mode description. | What was measured. |
| Run | Date and time of the run, then "N s per measurement". | How old the result is, and how long each test ran. Longer runs are steadier. |
| Note | Only shown when the run has a remark. | Extra information about the run. |
| CPU | `CPU-n`, the logical CPU the test thread was pinned to. | Lets you spot one weak CPU. |
| Dhrystone | That CPU's score in DMIPS, or `-` if not measured. | Integer speed. |
| Whetstone | That CPU's score in MWIPS, or `-` if not measured. | Floating-point speed. |
| Total | Sum of the column. | The overall score for the mode. |
| Footer | Board maker, model and BIOS version. | Ties the result to a BIOS version. |

If a mode has never been run, the item instead shows `Status Not run yet`, `Run it` (Benchmarks & Stress >
Benchmark, then Run), `Command line` (for example `srs-gui bench ac`) and the note "Benchmarks are
never started by -save; this section shows the last result."

**Healthy / typical values.** On the author's 7800X3D (5 s per measurement): each CPU scored about
101000-104000 DMIPS and 12300-12700 MWIPS. Total 1644837 DMIPS and 200303 MWIPS. A spread of 2-3 %
between CPUs is normal.

**Unusual values and what they suggest.**
- One CPU 10 % or more below the rest: something else was running on it, or that core is clocked
  lower (core parking, a per-core undervolt or Curve Optimizer value that is too aggressive and
  makes the core stretch its clock).
- Scores fall during a long run: heat. Check the cooler and the CPU temperature in Sensors.

**Where Linux gets it.** Built-in tests. Each thread is pinned to its CPU with CPU affinity
(`pthread_setaffinity_np`).

**Background.** With all 16 threads busy, the two threads of each core share one core. That is why
each CPU scores lower here than in the "one at a time" modes. The total is still higher, because
SMT (simultaneous multithreading) lets a core do more work with two threads than with one.

---
## Benchmark: all CPUs sequential  
`benchmark-as` - Linux data

**In plain words.** The test runs on one logical CPU at a time, CPU-0 to the last one. Each CPU runs
Dhrystone and then Whetstone while all the other CPUs are idle.

**What you see.** The same layout as [all CPUs concurrent](#benchmark-all-cpus-concurrent).

**Healthy / typical values.** On the author's 7800X3D (0.1 s per measurement): about 125000-129000
DMIPS and 14400-15100 MWIPS per CPU. Total 2024492 DMIPS.

**Unusual values and what they suggest.**
- The total here is a sum of single-thread scores. The chip can never reach it in real use, because
  two threads on one core share it. Compare it with `ac` to see the SMT effect: on the author's PC,
  1644837 / 2024492 = 0.81. With all threads busy, each thread keeps 81 % of its solo speed, so one
  core with two threads does about 1.6 times the work of one thread.
- One or two CPUs clearly faster than the rest: those are the "preferred" (best-binned) cores that
  boost highest when only one core is busy. That is normal on Ryzen and Intel Turbo Boost Max 3.0.
- Very short runs (0.1 s) are noisy. Use 1 s or more for a fair comparison.

**Where Linux gets it.** Built-in tests, one pinned thread at a time.

---
## Benchmark: D+D then W+W  
`benchmark-dd` - Linux data

**In plain words.** The test goes core by core. Both threads of one core run Dhrystone together,
then both run Whetstone together. Then it moves to the next core.

**What you see.** The same layout as [all CPUs concurrent](#benchmark-all-cpus-concurrent). The rows
come in sibling pairs: CPU-0, CPU-8, CPU-1, CPU-9 and so on. CPU-0 and CPU-8 are the two threads of
core 0.

**Healthy / typical values.** On the author's 7800X3D: about 109000-114000 DMIPS and 13400-13900
MWIPS per thread. Total 1789518 DMIPS and 218525 MWIPS. Both threads of a pair score almost the
same.

**Unusual values and what they suggest.**
- The two threads of a pair score very differently: something else was running on one of them.
- One whole pair is lower than the others: that core is slower (a lower boost or a Curve Optimizer
  offset), or it is hotter.

**Where Linux gets it.** Built-in tests. Sibling pairs come from `thread_siblings_list`.

**Background.** Two threads doing the *same* kind of work fight over the same execution units, so
each one slows down.

---
## Benchmark: D+W then W+D  
`benchmark-dw` - Linux data

**In plain words.** Core by core, one thread runs Dhrystone while its sibling runs Whetstone at the
same time. Then they swap. Each thread ends up with one Dhrystone and one Whetstone score.

**What you see.** The same layout and pair order as [D+D then W+W](#benchmark-dd-then-ww).

**Healthy / typical values.** On the author's 7800X3D: total 1888968 DMIPS and 230582 MWIPS, about
5 % higher than `dd`.

**Unusual values and what they suggest.** If `dw` is *not* higher than `dd`, the core's integer and
floating-point sides are not working in parallel well. This can happen with SMT disabled in the
BIOS, or when the scheduler moved threads around during the run.

**Where Linux gets it.** Built-in tests, sibling pairs from sysfs.

**Background.** Dhrystone uses the integer units and Whetstone uses the floating-point units. Mixed
work shares a core better than identical work. That is the main reason SMT helps real programs.

---
## Benchmark: E-cores concurrent  
`benchmark-ec` - Not present on most PCs

**In plain words.** Meant for hybrid CPUs (for example Intel 12th generation and newer) that mix
big Performance cores (P-cores) with small Efficiency cores (E-cores). It would run the test on all
E-cores at once.

**What you see.** On a CPU without E-cores: `Mode Efficiency cores concurrently`, `Status No
efficiency cores detected on this CPU` and `Checked /sys/devices/cpu_atom/cpus (Intel hybrid CPUs)`.
On an Intel hybrid CPU the mode runs like the other modes, on the E-cores listed in that file.

**Healthy / typical values.** On the author's Ryzen 7 7800X3D, and on any CPU where all cores are
the same type, "No efficiency cores detected" is the normal and correct answer. AMD CPUs that mix
Zen 5 and Zen 5c cores are not told apart yet.

---
## Benchmark: E-cores one at a time  
`benchmark-ep` - Not present on most PCs

**In plain words.** The same idea as [E-cores concurrent](#benchmark-e-cores-concurrent), but on one
E-core at a time.

**What you see.** On a CPU without E-cores: `Mode Efficiency cores one at a time` and `Status No
efficiency cores detected on this CPU`; on an Intel hybrid CPU, one result per E-core.

---
## Benchmark: logical threads concurrent  
`benchmark-lc` - Linux data

**In plain words.** Only the *second* thread of each core runs (CPU-8 to CPU-15 on the author's
PC), all at the same time. The first threads stay idle.

**What you see.** The same layout as [all CPUs concurrent](#benchmark-all-cpus-concurrent). Only
the second-sibling CPUs are listed.

**Healthy / typical values.** On the author's 7800X3D: about 121500-123500 DMIPS per thread, total
983919 DMIPS and 116411 MWIPS. That is almost the same as `pc` (987836), which runs the first
threads.

**Unusual values and what they suggest.** If `lc` is much lower than `pc`, the "second" threads are
not on their own cores. The topology may be reported wrongly, or another task was using the first
threads.

**Where Linux gets it.** Built-in tests. A CPU counts as the "second" thread when its sibling has a
lower number in `thread_siblings_list`.

**Background.** A logical CPU (logical thread) is what Linux calls each hardware thread. With SMT,
one physical core shows up as two logical CPUs. Neither one is "real" or "fake": when its partner
is idle, either one gets the whole core.

---
## Benchmark: logical threads one at a time  
`benchmark-lp` - Linux data

**In plain words.** The second thread of each core runs alone, one after another.

**What you see.** The same layout as [all CPUs concurrent](#benchmark-all-cpus-concurrent).

**Healthy / typical values.** On the author's 7800X3D: about 124500-130000 DMIPS per thread, total
1023750 DMIPS. Almost the same as `pp` (1024949).

**Unusual values and what they suggest.** A clear gap between `lp` and `pp` for the same core means
one of the two threads was disturbed during its run. Run it again.

**Where Linux gets it.** Built-in tests.

---
## Benchmark: physical cores concurrent  
`benchmark-pc` - Linux data

**In plain words.** One thread per physical core (the first sibling), all cores at the same time.
This is the all-core score without SMT.

**What you see.** The same layout as [all CPUs concurrent](#benchmark-all-cpus-concurrent). On the
author's PC: CPU-0 to CPU-7.

**Healthy / typical values.** On the author's 7800X3D: about 122000-124000 DMIPS per core, total
987836 DMIPS and 116316 MWIPS.

**Unusual values and what they suggest.** Compare with `ac`. On the author's PC, 1644837 / 987836 =
1.67, so the second threads add about 67 % on this test. A ratio near 1.0 means SMT is off or not
working.

**Where Linux gets it.** Built-in tests, first sibling of each core.

---
## Benchmark: physical cores one at a time  
`benchmark-pp` - Linux data

**In plain words.** One thread per physical core, one core after another, with the rest of the chip
idle. This is the single-core score of each core.

**What you see.** The same layout as [all CPUs concurrent](#benchmark-all-cpus-concurrent).

**Healthy / typical values.** On the author's 7800X3D: about 125800-129700 DMIPS per core, total
1024949 DMIPS and 120486 MWIPS.

**Unusual values and what they suggest.** The ranking of cores here matches the CPU's "preferred
core" order. One core well below the others in this mode (with the chip otherwise idle) points to a
per-core limit: a Curve Optimizer value that is too negative, or a core that cannot boost.

**Where Linux gets it.** Built-in tests.

**Background.** Single-core speed matters most for games and older programs that use one main
thread. All-core speed matters for compiling, rendering and encoding.

---
## BOINC status  
`boinc` - Not present on most PCs

**In plain words.** BOINC (Berkeley Open Infrastructure for Network Computing) is a volunteer
computing client (SETI@home, Rosetta@home and others). SIV can show the state of a running BOINC
client.

**What you see.** `Status Not present on this system` and `Checked n/a (boinc not installed)`.

**What "not present" means.** No BOINC client data is shown. If you do not run BOINC, there is
nothing to do.

---
## BOINC RPC info  
`boinc-rpc` - Not present on most PCs

**In plain words.** BOINC clients take commands over a small network control channel, RPC (Remote
Procedure Call). In SIV this item shows the details of that connection.

**What you see.** `Status Not present on this system` and `Checked n/a (boinc not installed)`.

---
## ClearCase  
`clear-case` - Not present on most PCs

**In plain words.** IBM Rational ClearCase is a version-control system used in large companies.
SIV can report on an installed ClearCase client.

**What you see.** `Status Not present on this system` and `Checked n/a (not installed)`.

---
## ClearQuest  
`clear-quest` - Not present on most PCs

**In plain words.** IBM Rational ClearQuest is a bug- and change-tracking system that goes with
ClearCase.

**What you see.** `Status Not present on this system` and `Checked n/a (not installed)`.

---
## ClearQuest e-mail  
`cq-mail` - Not present on most PCs

**In plain words.** The e-mail notification settings of a ClearQuest client.

**What you see.** `Status Not present on this system` and `Checked n/a (ClearQuest not installed)`.

---
## CPU IPI Delay  
`ipi-delay` - Linux data

**In plain words.** It measures how long it takes one CPU to pass a message to another CPU through
the cache. Every pair of CPUs is tested, and the result is a table in nanoseconds.

**What you see.**

| Field | Meaning | Why it matters |
|---|---|---|
| Header | "CPU IPI Delay (core-to-core cache-line round trip / 2, ns)". | The number is the one-way time: a full there-and-back trip divided by 2. |
| Rounds per pair | How many there-and-back trips were timed for each pair (GUI default 20000, range 1000-1000000). | More rounds give a steadier average. |
| From\To | Row = sending CPU, column = receiving CPU. | Find any pair at the crossing point. |
| `-` | The diagonal (a CPU to itself). Not measured. | |
| Numbers | One-way delay in ns. Shown in green below 40 ns, normal colour from 40 to 99 ns, orange at 100 ns or more. | Low = the two CPUs are close together on the chip. |
| Footer | Board and BIOS. | |

Each pair is measured once, so the table is a mirror: the CPU-3 -> CPU-5 cell always equals
CPU-5 -> CPU-3. If it has never been run, the item shows `Status Not run yet`, `Run it` (Benchmarks &
stress > IPI Delay, then Run) and `Command line srs-gui ipi [--cpus N] [--rounds R]`.

The GUI window (Menu -> Benchmarks & Stress -> IPI Delay...) has a CPUs box (test only the first N CPUs), a Rounds per pair
box, a Run button (it asks first: two CPU threads busy at a time, about a second at the defaults;
`sysreport-search ipi` asks the same, `--yes` starts at once), and a heat map under the text. With
CPUs = 1 (or a one-CPU system) there is no pair to measure: nothing runs, the window says "Not
started" (`ipi --cpus 1` exits with 2) and the last result is kept. The heat map is coloured from green (fastest) to
red (slowest), scaled to the largest value.

**Healthy / typical values.** On the author's 7800X3D (one CCD, 8 cores, 50000 rounds):
- Sibling pairs (CPU-0 and CPU-8, CPU-1 and CPU-9, ...): 24-25 ns. They share one core and its L1
  and L2 caches.
- All other pairs: about 28-39 ns. They meet in the shared L3 cache.
- The table is flat apart from the sibling diagonal, because all 8 cores sit on the same CCD.

**Unusual values and what they suggest.**
- A block of the table much higher than the rest (often 70-150 ns): the CPU has more than one
  CCD (core complex die), for example a Ryzen 9 7950X, or more than one socket or NUMA node. Pairs on
  different dies must go through the Infinity Fabric (or the ring/mesh between tiles) and are much
  slower. Games and audio work run better when their threads stay on one die.
- One CPU slow to every other CPU: it was busy with other work during the test, or it was in a deep
  sleep state. Close other programs and run again.
- Siblings no faster than other pairs: SMT may be off, or the CPU numbering is not what you expect.

**Where Linux gets it.** Built-in test. Two threads are pinned to the two CPUs and bounce one shared
cache line (a flag in memory) back and forth with atomic loads and stores. The first third of the
rounds is an untimed warm-up. Timing uses `CLOCK_MONOTONIC`. The result is stored in
`~/.cache/srs/bench-ipi-delay.txt`.

**Background.** "IPI" stands for Inter-Processor Interrupt, a signal one CPU sends to another. SRS
keeps SIV's name, but it does not send real interrupts. It measures the core-to-core cache-line
delay, which is the cost every program pays when threads on two cores share data (locks, queues,
game engine job systems).

For a step-by-step reading of one real 16-CPU result (partner threads, the shared L3, what a two-CCD
CPU looks like, and what the table is useful for), see the User Guide, section 9.2.2
[Reading the CPU IPI Delay table - a worked example](../USER-GUIDE.md#922-reading-the-cpu-ipi-delay-table---a-worked-example).

---
## IPI Dump  
`ipi-dmp` - Linux data

**In plain words.** In SIV this is the raw dump of the IPI measurements. In SRS it prints exactly the
same table as [CPU IPI Delay](#cpu-ipi-delay).

**What you see.** The same `Rounds per pair` line and From\To matrix, from the last stored run. See
[CPU IPI Delay](#cpu-ipi-delay) for what every number means.

**Where Linux gets it.** `~/.cache/srs/bench-ipi-delay.txt` (the last IPI run).

---
## IPI Plots  
`ipi-plots` - Linux data

**In plain words.** In SIV this shows the IPI results as graphs. In a saved report SRS prints the same
table as [CPU IPI Delay](#cpu-ipi-delay). The picture version is the heat map in the GUI IPI Delay
window.

**What you see.** In a report: the same matrix as CPU IPI Delay. In the GUI: a square grid with one
cell per CPU pair, green for the fastest pairs and red for the slowest. The heat map appears after a
run in the open program. After a restart you see the stored table but an empty map until you press
Run again.

**Healthy / typical values.** On the author's single-CCD 7800X3D the map is almost one colour, with
a darker green diagonal line for the sibling pairs. A dual-CCD CPU shows four clear squares: two
fast (inside each die) and two slow (between the dies).

**Where Linux gets it.** Same test as [CPU IPI Delay](#cpu-ipi-delay).

---
## Memory Latency  
`latency` - Linux data

**In plain words.** It measures how long the CPU waits for one piece of data, using blocks of memory
that get bigger and bigger. Small blocks fit in the fast caches. Big blocks have to come from RAM.
The jumps in the result show where each cache ends. Since 4.2 every block is measured twice: on
ordinary 4 KiB memory pages and on 2 MiB pages. The difference shows what small pages cost: the
CPU's address look-ups (the TLB, see below) and scattered pages that do not all fit in the cache.

**What you see.**

| Column | Meaning | Why it matters |
|---|---|---|
| Block | Size of the memory block tested: 4KB, 8KB, 16KB, ... doubling up to the largest size (default 256MB; 1-4096 MB in the GUI and on the command line). | Each size lands in a different cache level. |
| 4 KiB pages | Average time for one load on ordinary 4 KiB memory pages, in nanoseconds. Best of 5 passes of 2 million loads. Since 4.2 always 4 KiB pages (SRS asks Linux not to use huge pages here). | Lower is faster. 4 KiB is the ordinary page size. |
| 2 MiB pages | The same blocks on 2 MiB pages (transparent huge pages), measured after the 4 KiB pass. "not run" when transparent huge pages are switched off, when SRS could not read whether they are on, when SRS could not get the memory for this pass, or for blocks a Stop left out. | The gap to the 4 KiB column is what the small pages cost. |
| Level | L1, L2, L3 or DRAM - a rough label for where a block of that size usually lives. With ", TLB-bound (page walks)" added ("L3, TLB-bound (page walks)") when the block is larger than the L2 cache, fits in L3 and is much slower on 4 KiB pages (rule below). | Helps you read the table. |

Notes under the table, in this order:
- **2 MiB pages: H of B 2 MiB blocks of the X buffer were huge pages** (AnonHugePages in
  `/proc/self/smaps`). Or "not run", with the reason: transparent huge pages switched off
  (`enabled=never`; SRS changes no setting), the setting could not be read, SRS could not get the
  memory for the 2 MiB pass, or the run was stopped first. When the pass ran but `/proc/self/smaps`
  could not be read, the note says SRS could not tell how much was on huge pages, and no block is
  called TLB-bound.
- When fewer than 90 % were huge pages: the 2 MiB column ran partly or wholly on 4 KiB pages too, and no
  block is called TLB-bound. When fewer than a quarter were, the likely reason follows, in the same
  words as [OS Latency](#os-latency-benchmark) (for example "Few 2 MiB blocks were truly free").
- When a block is TLB-bound: what that means - the block is larger than the L2 cache and fits in L3, but on 4 KiB pages the
  CPU must look up many page addresses it cannot all keep in its address cache (the TLB), and the
  scattered small pages may not all fit in the cache at once; on 2 MiB pages both go away. The extra
  time comes from the small pages, not a slow cache.
- The cache sizes used for the Level column (below).

**The TLB-bound rule.** A block is TLB-bound when it is larger than the L2 cache and fits in L3, at
least 90 % of the 2 MiB pass's memory was on huge pages, the 4 KiB time is at least 1.3 times the
2 MiB time, and at least 1.0 ns longer. Blocks that fit in L1 or L2 get no label, whatever the two
columns say: in so small a block the scattered 4 KiB pages crowding each other in the cache can
matter as much as the TLB, so those rows just show both columns. When SRS cannot read the L2 size,
no block is labelled. A block in RAM (DRAM) is never labelled: there, page walks and RAM waits mix.
The label names the TLB because that is the usual cause; for a block about the size of L3, part of
the gap can also be scattered 4 KiB pages crowding each other in the cache.

The last line names the cache sizes used for the Level column, read from
`/sys/devices/system/cpu/cpu0/cache` (for example "L1d 32KB, L2 1MB, L3 96MB"): a block is labelled
with the smallest cache it fits in, and DRAM above the last level. Labels are indicative; the jumps
in the latency columns are the real boundaries (compare [Cache Levels](processors.md#cache-levels), `cache`). If never run, the item
shows `Status Not run yet` and `Command line srs-gui latency [--max MB]`.

The GUI window (Menu -> Benchmarks & Stress -> Latency...) has a "Largest block (MB)" box, a Run button (it asks first: one
CPU thread and that much memory at a time, rounded up to whole 2 MiB; about 6 seconds at 256 MB, because
the walk runs twice; `sysreport-search latency` asks the same, `--yes` starts at once) and a line graph
of latency against block size: blue for 4 KiB pages, orange for 2 MiB pages.

**Healthy / typical values.** On the author's 7800X3D (L1 data 32K, L2 1024K, L3 96 MB "3D V-Cache"),
run up to 64MB:
- 4KB-32KB: about 1-4 ns (L1). The 4KB result, 0.94 ns, is about 4-5 clock cycles at 5 GHz.
- 64KB-1MB: about 3.0-3.3 ns (L2), roughly 14 cycles.
- 2MB-64MB: about 8.6-11 ns (L3). 64MB still reads as L3 because the X3D's L3 is 96 MB.
- Larger blocks (128MB, 256MB) would show the DRAM step. On a typical DDR5 system that is around
  60-90 ns.

Small blocks can jump around a little (8KB was 3.74 ns in the same run). That is timing noise: the
whole 4-32 KB range is still L1.

These figures are from a run before 4.2, which had one column. When transparent huge pages are set
to `always`, that one column could already use 2 MiB pages, so such older figures compare best with
the 2 MiB pages column; the 4 KiB pages column can be higher for the larger blocks.

**Unusual values and what they suggest.**
- The L2 to L3 step happens at a smaller block than your L2 size: something else is using the cache,
  or the run was disturbed.
- DRAM latency well above about 100 ns on DDR5 (or about 80 ns on a tuned DDR4 system): loose memory
  timings, EXPO/XMP not enabled, or the memory controller running at a lower ratio (for example
  UCLK at half the memory clock on AM5).
- L3 latency much higher than expected on a multi-die CPU: on most Ryzen chips each CCD has its own
  L3. A block bigger than one CCD's L3 goes to DRAM, not to the other die's cache.
- A Level cell says **TLB-bound (page walks)**: that block is larger than the L2 cache and fits in L3, but
  on 4 KiB pages it is much slower than on 2 MiB pages. The cache is not slow; the time goes on
  the small pages (address look-ups, and scattered pages that do not all fit in the cache). Programs on huge pages (some databases and virtual machines ask for them; with
  transparent huge pages set to `always`, any program can get them) avoid most of it.
- The note says few 2 MiB blocks were huge pages: free memory was in small pieces at that moment
  (see its reason). Not a fault. The 2 MiB column then shows little or no gain.

**Where Linux gets it.** Built-in "pointer chase": a buffer is filled with links in random order, and
each load needs the address from the load before. That defeats prefetching, so every step pays the
full delay. Lines are 64 bytes. A 200 ms busy spin first brings the core to full clock. Since 4.2 the
walk runs twice, one buffer at a time, on whole 2 MiB blocks of memory: first with
`madvise(MADV_NOHUGEPAGE)` (4 KiB pages only); after that buffer is freed, with
`madvise(MADV_HUGEPAGE)`, and one byte of every 2 MiB block is written first so each gets its page.
How much of it got 2 MiB pages comes from `AnonHugePages` in `/proc/self/smaps`; the settings and the
free 2 MiB blocks come from `/sys/kernel/mm/transparent_hugepage/` and `/proc/buddyinfo`. SRS only
reads these settings. Stored in `~/.cache/srs/bench-latency.txt`.

**Background.** A cache level is a small, fast memory between the core and RAM. L1 is the smallest
and fastest (tens of KB per core), L2 is bigger (about 1-2 MB per core), and L3 is shared by many
cores (tens of MB). Data the CPU uses often stays close. Latency (waiting time) matters most for
programs that jump around in memory, such as games and databases. Every read also needs its page's
address in RAM. The CPU keeps recent ones in the TLB (translation lookaside buffer): a small fast
part and a bigger, slower one, together a few thousand pages - some MB of memory on 4 KiB pages,
some GB on 2 MiB pages. Each step out of the fast part costs time, and a read whose page is in
neither part first waits for a page walk (a look-up in the page tables in memory). Small pages also
lie scattered in RAM, and the cache files data by its place in RAM, so some 4 KiB pages compete for
the same spots in the cache; a 2 MiB page is one unbroken piece.

---
## Cache & Memory Benchmark  
`cache-memory` - Linux data

**In plain words.** How fast the RAM and each cache level (L1, L2, L3) can **read**, **write** and
**copy** data, and how long each takes to answer one request (**latency**). It shows whether the
memory runs as fast as it should after a BIOS, EXPO/XMP or memory-timing change, and what each
cache level gives you.

**What you see.** A table: rows Memory (RAM), L1 cache, L2 cache, L3 cache; columns Read, Write,
Copy (MB/s for the RAM, GB/s for the caches; 1 MB = 1,000,000 bytes) and Latency (ns). Below it:
threads and vector code used (AVX-512, AVX2 or SSE2), how the RAM write was measured, the processor,
the measured clock during the run, the **base clock** (measured, so a board running 105 MHz shows
105), the multiplier, the **Infinity Fabric clock** (AMD Ryzen 7000 desktop with the `ryzen_smu`
driver), the memory type, speed and channels (from root data), the memory clock as a multiple of
the base clock, and the cache sizes.

| Value | How it is measured |
|---|---|
| Read / Write / Copy | One thread pinned to every chosen logical CPU, each in its own block sized to stay inside that cache level (half of its share of L1 / L2 / L3), or for the RAM a block of at least 4 x L3 (at least 256 MB, default 1 GB). Best of repeated 40-80 ms trials over the measuring time (default 1 s per value). **Copy counts the bytes read plus the bytes written.** |
| RAM Write on AMD | With CLZERO (whole zeroed cache lines written to memory), one thread per core, in 4 KB turns, over 256 MB or 2.5 x L3 - what the memory itself absorbs. Ordinary streaming stores stop at the core-to-memory link's write limit; `--mem-write stream` shows that figure. Other CPUs use streaming stores. |
| Latency | One thread, a random chain through every 64-byte line of a block. Caches on ordinary 4 KB pages (L1: half of L1d, L2: half of L2, L3: 8 x L2); the RAM on 2 MB pages over 8 x L3 (at least 256 MB, at most half of free RAM), so page-table walks and L3 hits do not distort it. |

**Healthy / typical values.** Ryzen 7 7800X3D, 2 x 16 GB DDR5-6000, FCLK 2000-2133, all 16 threads:
RAM about 63,700 MB/s read, 93,800 MB/s write (CLZERO), 63,600 MB/s copy, 80-82 ns; L1 about
2,300 GB/s read and 0.8 ns; L2 about 1,200 GB/s and 3.7 ns; L3 about 700 GB/s and 11-12 ns. Results
vary by a few % from run to run.

**Unusual values and what they suggest.**
- RAM read far below the kit's rating (DDR5-6000 dual channel: roughly 60,000+ MB/s): EXPO/XMP off,
  one stick in the wrong slot (single channel), or the memory controller at a lower ratio.
- RAM latency well over 90 ns on DDR5: loose timings, or UCLK at half the memory clock.
- Everything 10-50% low or jumping between runs: other programs are busy. Close them and run again;
  **never run another benchmark (or a second copy of SRS) at the same time** - both results are
  spoiled. Since 4.3 the result says so in an orange line under its title ("Warning: another program was busy during
  this run: ...").
- An orange **Check** line "RAM write speed is much lower than your usual N GB/s - check memory interleaving and
  channels in the BIOS" (or "RAM copy speed ...", 4.3): RAM write or copy is more than 30 % below the median of your last
  5 good runs measured alike (the same memory speed, MB unit, threads, vector code, RAM write method, RAM block size and
  CCD; at least 3 such runs, and the memory speed from the root data). Often memory interleaving or a memory channel
  turned off in the BIOS. A run where another program was busy, or with a "not valid" RAM result, never shows it or
  counts. It catches a sudden drop, not a lasting one: after about three low runs in a row the low speed is your usual.

**"not valid" and KSM (2.5).** Linux can merge memory pages that hold identical bytes into one
copy (KSM, kernel same-page merging), and tools such as ksmtuned turn that on for every program. A
buffer that is all alike can then be read from one cached page, and the RAM figure comes out
impossibly high (over 1,000,000 MB/s on DDR5 in a 60 s run). Since 2.5 the buffers hold different
data on every page and are marked not to be merged, every benchmark takes SRS out of process-wide
merging before it starts, and Cache & Memory switches merging off and splits any merged pages again
before **every** test. A RAM result faster than the installed memory can deliver (speed x 8 bytes x
channels, from the srs-root data; without it, a read far above the copy speed) is shown as **not
valid** in red, with a **Check** line saying why and "run it again".

**Where Linux gets it.** Built in. The measuring engine comes unchanged from Linux System Audit
(LSA) 0.2.0, the same author's project, now part of SRS. x86-64 CPUs only (it uses x86-64 vector
code). The base clock is the TSC rate x 100 / the CPU's ACPI CPPC nominal frequency; the Infinity
Fabric clock is read (read-only) from the `ryzen_smu` driver's PM table, layout 0x540104 only; the
memory sticks come from the root DMI data (Tools > Collect root data). Stored in
`~/.cache/srs/bench-cachemem.txt`; each run is added to the [Benchmark History](#benchmark-history).
It asks before it starts, and only one benchmark runs at a time in SRS.

---
## Storage Benchmark  
`storage-bench` - Linux data

**In plain words.** How fast the drive that holds a folder you choose can read and write: big
files in one go (sequential), lots of small 4 KB pieces at once (like a busy system), and one small
piece at a time (how snappy the PC feels). It works on its **own temporary test file only** - your
files are never opened, changed or deleted.

**What you see.** Six rows - Sequential 1 MiB (Q8T1), 4K random (Q32T16; Q8T4 in the Light
profile) and 4K random (Q1T1), each Read and Write - with **Average** (the whole test), **Peak**
(the best quarter second) and **IOPS** (requests per second) for the 4K rows. Then the response
time of single 4K reads and writes (mean, median, 95% and 99% under, slowest), the drive model and
connection (NVMe, SATA, USB; **never the serial number**), the folder and file system, the test
file size and I/O mode, and the drive temperature before and after (when the drive has a sensor).
Q = requests in flight per thread, T = threads; Q x T requests are in flight at once.

| Setting | Choices |
|---|---|
| Folder | Any folder you can write to on the drive you want to test (default: your home folder) |
| Test (4.2) | **Read / write speed** (default) or **SLC cache size (one long write)** (below). With SLC cache size chosen, Test file, Seconds per test and Profile are greyed out (they belong to the speed test), and the page shows the last result of the chosen test |
| Test file | 256 MB, 1 GB (default), 4 GB, 16 GB |
| Seconds per test | 1-60 (default 5) |
| Profile | Standard (4K random Q32T16 = 16 threads) or Light (Q8T4 = at most 4 threads) |
| Allow USB drives | Off by default |

**Safety.**
- The test file is created new (it can never be one of your files) and is **unlinked at once**: it
  has no name while the test runs and its space is freed the moment the test ends - also after
  Stop, a crash or a forced kill. Nothing is ever left behind.
- Refused: folders in RAM (tmpfs - `/tmp` on many systems), network and FUSE file systems, read-only
  media, and anything with less than twice the test size free (+0.5 GB). USB drives only when you
  tick **Allow USB drives** (some USB enclosures drop off under heavy load). Hard disks get a
  warning.
- It asks before it starts, showing the drive, the folder and how much it writes.
- Writes count only once they are on the drive (`fdatasync` is inside the timing).

**Healthy / typical values.** Samsung 980 PRO 1 TB (PCIe 4.0 x4 NVMe), btrfs, 64 MB file, 1 s per
test, Light profile: sequential read about 6,500 MB/s, write about 3,200 MB/s; 4K Q8T4 read about
1,400 MB/s (350,000 IOPS); 4K Q1T1 read about 51 MB/s (median 72 us), write about 150 MB/s. A SATA
SSD tops out near 550 MB/s sequential; a hard disk manages about 150-250 MB/s sequential and
around 1 MB/s (100-200 IOPS) at 4K Q1T1.

**Unusual values and what they suggest.**
- NVMe sequential read far below its rating: the drive sits in a slower M.2 slot or PCIe lanes
  are shared (see the PCI pages for the link speed and width), or it is hot and throttling (watch
  the temperature line).
- Write much lower on a longer test than a short one: the drive's fast SLC write cache filled up;
  that is normal for consumer SSDs. The **SLC cache size** test below measures how much fits.
- Small test files (256 MB) can fit in the drive's own cache and read very fast; use 1 GB or more
  for figures to compare.
- "buffered I/O" in the Test file line: the file system refused direct I/O; the page cache was
  dropped before each read test, but results can still be a little high.

**Where Linux gets it.** Built in: `O_DIRECT` I/O with Linux native asynchronous I/O (`io_submit`)
for real queue depths, incompressible random data; the drive is found through
`/proc/self/mountinfo` and `/sys/block` (device-mapper and RAID followed to the first member); the
temperature from the drive's hwmon sensor. Drive health (SMART) is on the Storage page. Stored in
`~/.cache/srs/bench-storage.txt`; each run is added to the [Benchmark History](#benchmark-history).

**SLC cache size (4.2).** Most SSDs first write into a fast part of their flash used as SLC (one bit
per cell: the *SLC cache*), then slow down to the speed they can write straight to the flash. This
test writes one long new file until the speed drops and says how much the drive wrote at full speed.
In the window: **Test** -> **SLC cache size (one long write)**, then **Run** (it asks first).
Command line: `sysreport-search storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]`.

*What you see.* **Today's cache size** ("about N GB written before the speed dropped (at X % full)",
or "no drop found in N GB written", then no size), **Speed in the cache**, **Speed after it** (writing
straight to the flash), **Less certain** (only for a drop seen at the end of a run, below); with no drop, **Speed in the
cache** is the best 5-second average and **Speed at the end** the last 5 s (orange, "slower than in the
cache, but not for long enough to count as the drop", below 60 % of it; after an I/O error only orange), **File system full at start**, **Written** (GB, seconds, and the free space SRS
kept, rounded down), **Stopped because**, **Drive memory (DRAM)** (below), **Drives under this folder** (only when the file system spans two or more
drives, such as a btrfs file system on two SSDs: their models and kernel names, never a serial
number; the result may mix them), the drive, connection, folder, test file and temperature (before
and highest), a **Written | Speed** table (each row = the average speed since the row before: every
5 s or more, just before the drop and the second of the drop; a last part shorter than 2 s joins the row
before, never across the drop) and a note. The drop is found when the speed stays **below 60 % of the cache speed for 15 s** (cache speed = the best 5-second average so far; each second is
judged on the last 3 seconds). When the run ends first (the most SRS may write, Stop, the free-space
margin) after the speed has already stayed below that line for at least 5 s (judged the same way), the drop is
reported from where it began, with "Less certain: the slowdown was seen for only N s because the test ..."
(N = the seconds judged below, 5 to 14).

| Setting | Choices |
|---|---|
| `--slc` | Run the SLC cache size test instead of the speed test (no `--size`, `--seconds` or `--profile`) |
| `--slc-max-gb N` | The most it may write, 4-512 GB (default: only the automatic limits below) |
| `--allow-usb` | Off by default |

*Safety.*
- A real write load: tens of GB written once mean a little SSD wear. It always asks first (No is the
  default), naming the folder, the drive, the most it writes and the free space it keeps.
- It keeps **5 % of the file system's size free, at least 20 GB and at most 50 GB**, and writes at
  most the free space minus that, never more than **512 GB** (or `--slc-max-gb`). Less than 4 GB to
  write: not started.
- Free space is read again every second; if another program fills the drive, it writes only up to the
  margin ("the most SRS may write here", with the GB written) and stops when free space falls below it
  ("free space fell to ..."). A second in which SRS waited to keep the margin is no speed sample.
- One new file, unlinked at once: no name while it runs, its space comes back at the end, also after a
  crash or a kill (Ctrl+C). Your files are never opened.
- **Stop** (in the window; the command line has none, Ctrl+C there ends the run and saves no result)
  ends the run in a moment (the drive first finishes the writes already sent): the result so far is
  shown and saved ("Stopped because: you pressed Stop"), the history line is marked ` STOPPED` (then the
  drive memory part), and the file's space comes back at once. The status says "Stopped - the result so far is
  shown". Closing the Storage tab, switching tabs or quitting SRS while it runs first asks **Keep running**
  (the default) or **Stop it**; Stop it stops the run the same way (when quitting, the result may not be
  saved). Other endings: "Finished", "Finished with an error: <why>", "Not started: <why>".
- Direct I/O (O_DIRECT) is required (no buffered fallback). On btrfs the file must take the NOCOW flag
  (`chattr +C`), or it is refused: compression or copy-on-write would fake the result. The data is
  random (a new seed each run), so nothing can be compressed.
- The speed test's refusals apply (RAM, network, FUSE, read-only folders; USB only when allowed); a hard
  disk gets a warning.

*Drive memory (DRAM).* An SSD works fastest when the map of where its data sits is in a RAM chip on the
drive (its DRAM). A **DRAM-less** NVMe drive borrows a small part of the PC's RAM instead (the Host Memory
Buffer, HMB; size = HMPRE x 4 KiB, so HMPRE 16384 = 64 MiB), and it is often slower once its cache is full.
HMPRE = 0: "doesn't use system memory as a cache (HMB); likely has its own DRAM" (a drive that asks for no
host memory almost always has a DRAM chip, but it does not say so directly). HMPRE above 0: "DRAM-less: borrows N MiB of the PC's RAM". SRS reads
HMPRE only from the Run as root cache (`nvme-idctrl-<dev>.txt`, from the read-only `nvme id-ctrl`; it
reads only the `hmpre` line, never the serial number in the file), else the kernel log's "allocated N MiB host
memory buffer" line, else it says "unknown (needs root ...)": if the cache is from before 4.2, run Run as
root once more. A drive that is not NVMe: "not checked". The question before the test shows the line too.

*Unusual values and what they suggest.*
- "no drop found": today's cache is larger than what SRS may write there (free space, 512 GB, your
  limit), or the drive writes at one speed at this fill level. A **Speed at the end** well below the
  speed in the cache: the slowdown at the end was too short to count (under 5 s judged below the line); more room to
  write shows it.
- "Less certain": the run reached its end (usually the most SRS may write here) a few seconds into the
  slowdown. The size is where the slowdown began; a run with more free space (or a higher
  `--slc-max-gb`) confirms it.
- A smaller cache than last time: the drive is fuller. A dynamic SLC cache shrinks as the drive fills,
  so the result is **today's size**, not a fixed figure of the drive.
- A drop while the temperature climbs to the drive's limit: heat, not the cache; let it cool and run again.
- Let the drive rest a few minutes before other write tests: it empties its cache in the background.
- A smaller cache on a second run soon after the first: until the next TRIM the drive still counts the
  deleted test file as used. A file system mounted with `discard` trims as it goes; otherwise Linux
  usually trims once a week (`fstrim.timer`), or run `sudo fstrim -v MOUNT-POINT` yourself (SRS never runs it).

*Where Linux gets it.* Built in: `O_DIRECT` writes with Linux native AIO (8 x 1 MiB in flight),
`statvfs` for the size and free space (read again every second), the btrfs flag through the
`FS_IOC_SETFLAGS` ioctl (`FS_NOCOW_FL`), the drives under a btrfs file system from
`/sys/fs/btrfs/<id>/devices`, under device-mapper / RAID from `/sys/class/block/<dev>/slaves`. Stored in
`~/.cache/srs/bench-storage-slc.txt`; each run is added to the Benchmark History as `storage-slc`
(result `cache N GB, A -> B MB/s` (with `, slowdown seen only N s` for a drop seen only at the end) or `no drop in N GB, best A MB/s, end B MB/s` (fewer than 5 whole seconds: `no drop in N GB, A MB/s`), then ` ERROR`, ` LOW SPACE` or ` STOPPED` when
the run ended that way, then `, DRAM likely`, `, DRAM no (HMB 64 MiB)`, `, DRAM unknown` or `, DRAM not checked`). This item shows the last speed result and then the last SLC
result.

---
## OS Latency Benchmark  
`os-latency` - Linux data

**In plain words.** How quickly the operating system answers a program: how long a basic request
to the kernel takes, how fast it switches between two programs, how long it takes to start a
thread or a program, how soon a sleeping program wakes up, and what a new page of memory or a
small file costs. Lower is better. Steady numbers (95% and 99% close to the median) mean a smooth,
responsive desktop.

**What you see.** One row per test with **Median** (typical), **95%** and **99%** (19 in 20 and 99
in 100 samples were this fast or faster), **Worst**, **Best**, the number of samples and how it was
measured. The groups are System calls, Context switches, Starting threads and processes, Wake-up
latency, Timers, Memory mapping and page faults, and File metadata. Below the table: the CPU
scheduler that is running (for example scx_lavd under sched_ext, BORE or EEVDF), the preemption
mode, the timer tick (CONFIG_HZ), the clock source, the timer slack, transparent huge pages, the
CPUs used and the file system of the test folder with its mount point (a mount inside your home
folder is shown as "your home folder", so no user name lands in the result). Times are in ns, µs or ms.

When transparent huge pages are on, four more lines follow the **Transparent huge pages** line and tell
you what the memory looked like around the 2 MiB row (4.2): **Huge pages (2 MiB row)** (the
`enabled` and `defrag` settings), **Free memory at the row's start** (MemFree and MemAvailable in
MB; MemAvailable also counts file cache Linux can drop), **Free 2 MiB blocks then** (from
`/proc/buddyinfo`) and **Huge-page faults in the row** (how much `thp_fault_alloc` and
`thp_fault_fallback` in `/proc/vmstat` grew; it counts the whole PC). When few huge pages were
had, one sentence says why in plain words. When the worst time is 2 ms or more and `defrag` is `always`, `madvise` or `defer+madvise`, a **Hint** line
explains it. SRS only reads these; it changes no setting.

| Group (`--only` word) | Rows |
|---|---|
| System calls (`syscall`) | getpid() as a real system call; clock_gettime through the vDSO and as a system call; read() of 1 byte from /dev/zero; sched_yield() (each sample is a batch of 32, divided) |
| Context switches (`switch`) | Pipe ping-pong between 2 threads and between 2 processes, on the same CPU and on two cores; the figure is half a round trip |
| Starting threads and processes (`spawn`) | Thread create + join; fork() + wait (with the program's RAM use, which fork cost grows with); posix_spawn of /bin/true + wait |
| Wake-up latency (`wake`) | Futex wake on two cores and not pinned; condition-variable signal on two cores; from the wake call until the sleeper runs |
| Timers (`timer`) | How late a 50 µs and a 1 ms sleep end; how late a periodic 1 ms tick fires, with missed ticks counted |
| Memory (`memory`) | First-write page fault on a 4 KiB page and on a 2 MiB transparent huge page (skipped when THP is `never`); mmap and munmap of 64 KiB |
| File metadata (`files`) | Create a small file (open + 100-byte write + close), stat it, delete it |

| Setting | Choices |
|---|---|
| Samples | 1,000-200,000 in the window (command line 100-1,000,000), default 20,000 |
| Tick test | 1-60 s in the window (command line 0.1-60), default 3 |

**Safety.** It asks before it starts. It only reads system settings: no root, and no scheduler,
priority or timer change. At most two CPUs are busy at a time, for about 6 seconds at the
defaults. CPU affinity follows the limits you set (taskset, cpusets). The file test works in its
own temporary folder in `~/.cache/srs`, which is removed at the end, after Stop, and (for a
killed run) on the next run; a folder that holds anything not made by SRS is left alone.

**Healthy / typical values.** Ryzen 7 7800X3D, Linux 7.3 with scx_lavd (medians): system call
35 ns, vDSO clock read 16 ns, pipe switch 1.1 µs on one CPU and 2.0 µs between two cores, thread
start 10 µs, fork 59 µs, program start 142 µs, futex wake 1.9 µs, 4 KiB page fault 0.4 µs, 2 MiB
page fault 19 µs, small file create 1.8 µs (tmpfs). Sleeps and the 1 ms tick run about 50 µs late,
which is Linux's default timer slack.

**Unusual values and what they suggest.**
- Wake-ups, the 99% column or Worst in the hundreds of µs, or missed ticks: deep CPU power-saving
  states (C-states), heavy background work or a busy scheduler. Outliers like this on idle cores
  are real wake-up costs, not a fault in SRS.
- Sleeps late by much more than 50 µs: a larger timer slack (some power-saving tools raise it).
- A slow fork: a large program; the row shows its RAM use.
- 2 MiB faults much slower than usual: the kernel had to compact memory to find a huge page; the
  row says how many faults really got one.
- Few huge pages and a small free 2 MiB count = fragmentation (free memory is in small pieces, or it
  is file cache), not a problem with the PC. A big MemAvailable does not change that.

**Where Linux gets it.** Built in: system calls, pipes, futexes and clocks timed with
`clock_gettime`; the scheduler from `/sys/kernel/sched_ext` (sched_ext ops such as scx_lavd),
`/proc/sys/kernel/sched_bore`, the kernel config or the kernel version; preemption from `uname`
and the kernel command line; CONFIG_HZ from `/boot/config-<release>` or the kernel headers' `.config`
(not from `/proc/config.gz`); the clock source from `/sys/devices/system/clocksource`; THP from
`/sys/kernel/mm/transparent_hugepage`. Stored in `~/.cache/srs/bench-os-latency.txt`; each run is
added to the [Benchmark History](#benchmark-history); the line shows the 2 MiB row as `2M fault <median> (<got>/<tried> huge)`. Only one benchmark runs at a time in SRS.

---
## CPU Compute Benchmark  
`cpu-compute` - Linux data

**In plain words.** How fast the processor does floating-point number crunching, the maths in 3D,
video, science and AI programs. Higher is better. Every answer is checked: a wrong answer is shown
as **WRONG** instead of a score.

**What you see.** One row per test with the result on **1 thread** and on **N threads** (default
all logical CPUs, one pinned thread per CPU, each with its own copy of the work), the unit, the
code path used (**Code**) and the check. Below: the self-test, the threads and the measuring time.

| Test (`--tests` word) | What it does | Unit |
|---|---|---|
| Matrix multiply, single / double (`sgemm`, `dgemm`) | 288 x 288 matrices, register-blocked | GFLOPS (2 n³ per multiply) |
| Peak multiply-add, single / double (`fma-sp`, `fma-dp`) | 12 independent chains of multiply-adds | GFLOPS (a fused multiply-add counts 2) |
| FFT, single / double (`fft-sp`, `fft-dp`) | 4096-point complex radix-2 transform | GFLOPS (5 N log2 N per transform) |
| N-body (`nbody`) | gravity between 1,024 bodies, double precision | GFLOPS (20 per pair) |
| Mandelbrot (`mandelbrot`) | 640 x 480, up to 255 steps, double precision | Mpixels/s |
| Ray tracer (`raytrace`) | 320 x 240, 4 balls on a floor, shadows, 2 reflections, single precision | Mpixels/s |

| Setting | Choices |
|---|---|
| Threads | 1 to all logical CPUs (default all) |
| Seconds per test | 0.1-60, default 0.5 |
| Code | best available (default), plain C, SSE2, AVX2 + FMA, AVX-512; a path the CPU lacks falls back to the best it has |
| 1 thread only | skip the N-thread column |

**How the answers are checked.** Matrix multiply uses inputs whose products and sums are exact, so
the result must match an integer reference exactly on every code path. Multiply-add returns every
value to its start exactly. The FFT is compared with a direct transform and an energy check
(Parseval). N-body is compared with a separate double-precision reference. The Mandelbrot vector
code must give the same picture as plain C. The ray tracer's single-precision picture is compared
with a double-precision one. Every timed repeat must give the same output as the first. A failed
check shows the row as WRONG (red), the history line says WRONG and the exit code is 1.

**Safety.** It asks before it starts. With N threads every CPU is 100% busy and gets hot, and
AVX-512 draws a lot of power: an unstable overclock or undervolt may crash the PC. **1 thread
only** keeps it light. It does not start while Stress & Burnin runs.

**Healthy / typical values.** Ryzen 7 7800X3D, AVX-512, 2 threads, 0.1 s (a short test run, not
a full result): SGEMM about 145 GFLOPS on 1 thread, DGEMM about 77, peak multiply-add single about
160, FFT single about 8, N-body about 29 GFLOPS, Mandelbrot about 44 Mpixels/s, ray tracer about
28 Mpixels/s; the 2-thread column is about double. Plain C SGEMM on the same CPU is about 7 GFLOPS,
SSE2 about 47, AVX2 about 121.

**Unusual values and what they suggest.**
- **WRONG** in any row: the CPU gave a wrong answer - an unstable overclock, undervolt or memory
  setting. Go back to stock settings and run it again.
- The N-thread column far below threads x the 1-thread figure: thermal or power limits, or other
  programs are busy.
- AVX-512 not much faster than AVX2: normal on CPUs that run AVX-512 at half width (Zen 4) or
  lower their clock under AVX-512 load.

**Where Linux gets it.** Built in: SRS's own code with Intel intrinsics, the code path chosen at
run time with `__builtin_cpu_supports`, so a generic x86-64 package still uses AVX-512. On ARM
(aarch64) only plain C runs. Stored in `~/.cache/srs/bench-compute.txt`; each run is added to the
[Benchmark History](#benchmark-history). Only one benchmark runs at a time in SRS.

---
## Everyday Work Benchmark  
`everyday-work` - Linux data

**In plain words.** How fast the PC does the work it does all day long: compressing and
unpacking files, sorting, checksums and hashes, searching and checking text, and running a small
program in an interpreter. Higher is better. Every result is checked, so a wrong answer is
reported instead of a fast number.

**What you see.** One row per test with the result on **1 thread** and on **N threads** (default
all logical CPUs; one pinned thread per CPU, each with its own copy of the data) and the check.
Compression rows also show the **ratio** on text-like, record-like and random data. Below: the
library versions found, the self-test, the data size and the threads.

| Group (`--only` word) | Rows | Unit | How each result is checked |
|---|---|---|---|
| Compression (`compress`) | zlib -1 / -6 / -9, zstd -1 / -3 / -19, lz4, xz -1 / -6; compress and decompress | MB/s of original data | full round trip: length and every byte equal the original |
| Sorting (`sort`) | 64-bit integers: C library qsort, radix sort; strings: qsort, multikey quicksort | Mkeys/s | in order, and a sum / hash of the keys shows nothing was lost or doubled |
| Checksums and hashes (`hash`) | CRC32 (byte table, slicing-by-8), CRC32C (table, and the CPU's SSE4.2 instruction in the 64-bit x86 build; the i686 and aarch64 builds show that row as "not built into this image"), xxHash64, FNV-1a | GB/s | known-answer self-test, then every pass equals a value from the simple version |
| Text processing (`text`) | substring search (memmem, Boyer-Moore-Horspool), JSON check, UTF-8 check | GB/s | match count, JSON token count and code point count equal what the generator wrote |
| Bytecode interpreter (`interp`) | switch dispatch, threaded dispatch | Mops/s | prime count and hash equal a plain C reference |

| Setting | Choices |
|---|---|
| Threads | 1 to all logical CPUs (default all) |
| Seconds per test | 0.1-60, default 0.5 |
| Test groups / libraries | tick boxes (command line `--only`, `--libs`) |
| 1 thread only | skip the N-thread column |
| Data size | 1024 KB of each kind per thread (command line `--part-kib`, 64-16384); Stop is checked between passes, so at 16384 one xz -6 pass can keep "Stopping..." for 10-20 s |

**Libraries.** The compression libraries are the system's own - `libz.so.1`, `libzstd.so.1`,
`liblz4.so.1`, `liblzma.so.5` - loaded when the test runs; SRS needs none of them to start. A
missing one shows "not installed" and its rows are skipped.

**Safety.** It asks before it starts, with the expected time (about half a minute at the
defaults; the estimate is rough). The data is generated by SRS from fixed seeds, so every run and
every PC does the same work; your files are never read or written. With N threads every CPU is
100% busy; xz -6 and zstd -19 use about 100 MB of memory per thread, and fewer threads are used
(with a note) when free memory is short. It does not start while Stress & Burnin runs.

**Healthy / typical values.** Depend strongly on the CPU and the library versions; compare runs
on the same PC and SRS build. Ryzen 7 7800X3D, one thread, generic package build (a short run):
lz4 about 1,000 MB/s compress and 7,400 MB/s unpack; zstd -1 about 650 / 2,200 MB/s; zlib -6
about 74 / 1,800 MB/s; zstd -19 and xz -6 about 6-7 MB/s compress; radix sort about 110 Mkeys/s
against 17 for qsort; CRC32C with the CPU instruction about 14 GB/s, xxHash64 about 15 GB/s,
CRC32 slicing-by-8 about 3 GB/s; the interpreter about 1,250-1,500 Mops/s. Random data does not
shrink (ratio about 1.0); text and records shrink about 1.8-4.8 times.

**Unusual values and what they suggest.**
- A row marked as failed: a wrong result - an unstable overclock, undervolt or memory setting.
- "not installed": the library is missing; install it (`zstd`, `lz4`, `xz` / `liblzma` packages)
  to get those rows.
- N-thread figures far below threads x the 1-thread figure: memory bandwidth, thermal or power
  limits, or other programs are busy.

**Where Linux gets it.** Built in: SRS's own sorting, checksum, text and interpreter code; the
compression libraries through `dlopen`; threads pinned with `sched_setaffinity`. Stored in
`~/.cache/srs/bench-work.txt`; each test group adds a line (`work-compress`, `work-sort`,
`work-hash`, `work-text`, `work-interp`) to the [Benchmark History](#benchmark-history). Only one
benchmark runs at a time in SRS.

---
## Network Benchmark  
`net-bench` - Linux data

**In plain words.** Two separate tests. **On this computer** (loopback, 127.0.0.1) sends data
between two programs on this PC: how fast Linux and the CPU move network data, and how long a
message takes to go there and back. Nothing leaves the computer and no network card is used.
**Internet** (optional, asks separately) measures the real connection against Cloudflare's public
speed test (speed.cloudflare.com): name lookup (DNS), connect and HTTPS times, and download and
upload speed with 1 and N connections.

**What you see.**

| Row | How | Unit |
|---|---|---|
| TCP, 1 stream (loopback) | one connection, 128 KiB writes | Mbit/s average and peak |
| TCP, N streams (loopback) | N connections at once (default 4) | Mbit/s |
| UDP, 1472-byte packets (loopback) | one sender, one receiver; lost packets counted | Mbit/s received, % lost |
| TCP / UDP round trip (loopback) | 8-byte ping-pong (TCP_NODELAY; UDP with sequence numbers) | median, best, 99% under, jitter |
| DNS lookup (internet) | first lookup of the server name, repeated (median of 5, usually cached), one made-up name under the server's domain (not cached) | ms |
| HTTPS request (internet) | 3 new connections: TCP connect, TLS handshake, server reply (medians) | ms |
| Connect time (internet) | 10 plain TCP connects to port 443 of each host | median, best, 99%, jitter, lost |
| Download / upload, 1 and N streams (internet) | `GET /__down?bytes=25000000` / `POST /__up` with 25 MB of random data per request, repeated until the time is up | Mbit/s average and peak |

Below: the connection (kind such as wired, Wi-Fi, VPN; link speed, duplex, MTU, Wi-Fi signal),
the IP version used, the libcurl version and whether a proxy variable is set (only its name).

| Setting | Choices |
|---|---|
| Parts | On this computer (default on), Internet speed test (default off; asks separately) |
| Streams | 1-32 (default 4) |
| Seconds per test | 1-60 in the window (command line 0.1-60), default 5; round trip tests use at most 1 s |
| IP version | IPv4 or IPv6 (default), IPv4 only, IPv6 only |
| Data cap per transfer test | 250 MB (command line `--max-mb`, 0 = no cap) |

**Safety and privacy.**
- The loopback test asks before it starts; the internet test **asks separately** (No is the
  default) and states the server, the hosts, the tests, the time and the data use - up to about
  1000 MB with the defaults (4 x 250 MB; about 250 MB on a 100 Mbit/s line). It also says the
  server sees your public IP address. It never runs without that Yes. Avoid metered or mobile
  connections.
- Nothing private is shown or saved: no IP address (local or public), MAC address, Wi-Fi network
  name (SSID), host name or proxy address. Interface names that contain a MAC address
  (`enx...`, `wlx...`) are shortened. Requests carry a plain `srs-sysinfo` user agent and no
  cookies; https only, certificates checked. Extra connect-time hosts (`--hosts`) are shown by
  name; one typed as a numeric address is shown as "host N (a numeric address)". A server URL with
  a port (`https://host:8443`) has its connect time measured on that port.
- Stop ends the current test within about 0.2 s (loopback) or at libcurl's next progress check
  (internet); a DNS lookup in progress finishes first (bounded by the system's resolver timeout).

**Healthy / typical values.** Loopback on a Ryzen 7 7800X3D (Linux 7.3, 0.3 s tests): TCP about
110 Gbit/s on 1 stream and 205 Gbit/s on 2, UDP about 8 Gbit/s with 0-1% loss, TCP and UDP round
trip about 7 µs. Internet results depend on your plan: a result close to the speed you pay for is
healthy; Wi-Fi is often half of it or less.

**Unusual values and what they suggest.**
- Loopback far below these figures: a busy CPU, power saving, or firewall / traffic-shaping rules
  that also apply to loopback.
- Internet download far below your plan: Wi-Fi, other traffic in the house, a VPN, or a busy
  server; run it again at another time and compare with https://speed.cloudflare.com in a browser.
- High jitter or lost connects: an overloaded router or Wi-Fi interference.
- Speed rows say "the server did not answer 200 OK": the public endpoints changed or are rate
  limited (they are not a documented API); DNS and connect times still work.

**Where Linux gets it.** Built in: plain sockets for loopback; `getaddrinfo` for DNS; libcurl
(loaded at run time with `dlopen`, optional) for HTTPS and the transfers; the default route from
`/proc/net/route` and `/proc/net/ipv6_route`; the interface from `/sys/class/net` and Wi-Fi signal
from `/proc/net/wireless`. Setups with only policy routing (some VPNs) are reported as "no network
connection". Stored in `~/.cache/srs/bench-net.txt`; each run is added to the
[Benchmark History](#benchmark-history). Only one benchmark runs at a time in SRS.

---
## GPU Benchmark  
`gpu-bench` - Linux data

**In plain words.** How fast the graphics card (GPU) computes and moves data, measured through
Vulkan, the graphics and compute interface every modern Linux GPU driver offers. It runs short
pieces of work on the GPU and checks every answer: a wrong answer is shown as WRONG, never as a
speed. **Higher is better**, except for the latency row.

**What you see.**

| Row | What it measures | Unit |
|---|---|---|
| FP32 multiply-add | single-precision (32-bit) floating-point maths, the kind games and most GPU programs use | GFLOPS |
| FP16 multiply-add (packed pairs) | half precision (16-bit), used by AI and some game effects, two values per instruction - the FP16 test SRS has always had (4.1: only the name is new); "not supported" when the GPU or driver lacks it. A note under the result says that on Radeon RX 7000 / 9000 about the FP32 speed is expected, not a fault (measured on a Radeon RX 9070 XT: about 1.04x; FP16 is faster mainly through the matrix units) | GFLOPS |
| FP16 multiply-add (one value at a time) (4.1) | the same FP16 work, one value per instruction (`--only fp16s`): next to the packed row it shows what pairs gain | GFLOPS |
| FP64 multiply-add | double precision (64-bit), used by science programs; most gaming GPUs do it at a small fraction of FP32 speed | GFLOPS |
| INT32 multiply-add | 32-bit whole-number maths | GIOPS |
| Video memory read / write / copy | how fast the GPU reads and writes its own memory (copy counts the bytes read plus the bytes written) | GB/s |
| Upload / Download | data moving from system memory to the GPU and back, over PCIe on a graphics card | GB/s |
| Dispatch latency | the round trip of an empty piece of GPU work: how quickly the GPU answers | µs (median, best, 95% under) |

Below: the device and its type (discrete GPU, integrated GPU, software renderer), the driver and
its version, the Vulkan version, the device memory, the subgroup (wave / warp) size, the buffer
size of the memory tests, how it was timed (GPU timestamps, else the host clock) and the
**Build** line. GFLOPS = billions of floating-point operations per second (a fused multiply-add
counts as 2); GIOPS the same for whole numbers; 1 GB = 1,000,000,000 bytes; µs = millionths of a
second.

| Setting | Choices |
|---|---|
| GPU | Default (the first discrete GPU, else the first device) or a device from the list; the list is read when you open it (through Vulkan, like `vulkaninfo`: the GPUs are named, no work is sent before Yes) |
| Seconds per test | 0.1-60, default 1 |
| Memory test size | 0 = auto (256 MiB, less on small cards), up to 4096 MiB; a size above a quarter of the video memory or of the PC's memory is lowered to that, and the result says so |

**Safety.** It asks before it starts, naming the GPU, the time (about 18 seconds at the defaults)
and that the GPU works at full load; an unstable GPU overclock or undervolt can crash the PC or
the display driver under that load. The work is cut into pieces of about 25 ms of GPU time, one at
a time, each waited for with a 5 s watchdog, so the desktop stays usable. A lost or stuck GPU ends
the run cleanly with the results so far. Stop ends it at once. This benchmark never changes clocks, voltages
or fans. Vulkan overlay layers (such as MangoHud) are kept out of the run.

**Healthy / typical values.** Not measured by SRS on a real GPU yet (only on the software
renderer); as a rough guide from the makers' published figures, a current graphics card: FP32 in the tens of thousands of GFLOPS,
video memory several hundred GB/s, upload and download 10-25 GB/s on PCIe 4.0 x16 (about half on
PCIe 3.0), dispatch latency 5-30 µs. An integrated GPU: FP32 a few hundred to a few thousand
GFLOPS, and the memory rows measure the system RAM it shares. The software renderer (lavapipe,
which runs on the CPU) is far slower; it is there for testing.

**Unusual values and what they suggest.**
- FP64 at 1/16 to 1/64 of FP32: normal for gaming GPUs; workstation and data-centre cards are faster.
- Upload / download far below the card's link: the card is in a slot with fewer PCIe lanes or a
  lower PCIe generation, or the link has dropped to a slower speed (see the PCI items).
- Much lower numbers than last time: heat (the GPU slows down when hot), a power-saving profile,
  another program using the GPU, or a driver change. Compare only results from matching SRS builds
  and the same driver version.
- WRONG RESULT: the GPU computed something wrong - usually too much overclock or undervolt, too
  much heat or a faulty card. Run GPU Burnin to check.

**Where Linux gets it.** Built in: the Vulkan loader (`libvulkan.so.1`) is opened at run time with
`dlopen`, so SRS does not need Vulkan to build or start; without it, or without a Vulkan driver,
the window says "not available". The compute programs (shaders) are pre-compiled into SRS.
Stored in `~/.cache/srs/bench-gpu.txt`; each run is added to the
[Benchmark History](#benchmark-history). Only one benchmark runs at a time in SRS, and none runs
while Stress & Burnin runs.

---
## GPU Burnin  
`gpu-burnin` - Linux data

**In plain words.** Since 2.3.1 run from [Stress & Burnin](#stress--burnin-cpu-and-gpu) (tick **GPU Burnin
(built-in)**; untick CPU load for the GPU alone), where it runs as its own process. A stress test for
the graphics card, the GPU counterpart of the CPU load. It
keeps the GPU fully busy with large matrix multiplications for as long as you choose and checks
every result: the first multiplication is the reference and every later one must match it
exactly. **0 errors = PASS.** Use it to check a GPU overclock or undervolt, the cooling and the
power supply. Inspired by gpu-burn (Ville Timonen); the code is SRS's own.

**Back ends.** The same test can run through four ways of talking to the GPU:

| Back end | What it is |
|---|---|
| Vulkan | the graphics and compute interface every modern GPU driver on Linux offers (AMD, Intel, NVIDIA); the default |
| ROCm / HIP | AMD's compute platform (needs ROCm installed) |
| CUDA | NVIDIA's compute platform (needs the NVIDIA driver); "CUDA (ZLUDA)" when the CUDA library is really ZLUDA running on an AMD GPU |
| OpenCL | the older cross-vendor compute interface; each installed OpenCL driver (ROCm, Mesa Rusticl, NVIDIA, PoCL ...) is its own entry |
| Auto | Vulkan when it has a GPU, else the first back end that has one |

All four are loaded at run time: a back end that is not installed says "not installed" with a
one-line hint, and the others still work. CUDA's own kernels are built into SRS (pre-compiled to
PTX, NVIDIA's portable GPU code, since 2.3), so CUDA needs only its driver library - also with ZLUDA,
which has no runtime compiler; NVRTC (the NVIDIA CUDA toolkit's runtime compiler) is used only if the
driver refuses the built-in kernels. HIP needs its runtime compiler (hipRTC) for both the own-kernel
and the matrix-library (hipBLAS) rows, because every result is checked with one of SRS's own kernels;
without it those rows say so. OpenCL needs only its driver (the matrix library is CLBlast).

**The matrix multiply (2.4).** GPU Burnin uses a register-blocked kernel on every back end: each group
of threads works on a 64 x 64 tile and each thread on 4 x 4 results, with the same summation order as
before, so the results are checked the same way. ROCm's compilers turned the older 16 x 16 tiled
kernel into code that reached only about 3.4 TFLOPS FP32 on a Radeon RX 9070 XT; with the new one ROCm /
HIP reached about 13.0 and OpenCL about 13.4 TFLOPS on that card, 0 errors - the card is loaded much
harder. If the new kernel cannot be used, GPU Burnin falls back to the older one (on HIP then to
hipBLAS). The result's **Kernel** line says which ran. `SRS_GPUBURN_SIMPLE=1` forces the older kernel,
for comparing. The GPU Compute comparison keeps the older kernel on every back end, so its numbers stay
comparable with 2.3.

**VRAM pattern (checked), 3.0.** A second load, for the graphics card's memory: `sysreport-search gpu-burn --load
vram` (Vulkan only; in the window it is the test each step of SRS Burner's *Find best VRAM speed* runs). Most of the
free video memory is filled with changing patterns (an address hash, its inverse, a checkerboard, a walking one). How
much: on a graphics card 70 % of what the driver reports free; half of the video memory when the driver gives no
such figure; on an integrated GPU at most 512 MiB (its "video memory" is the PC's RAM); on a software renderer 32 MiB.
A driver that says nothing is free: the run does not start. On a graphics card less than 512 MiB to fill does not
start either (exit 12: a smaller fill can sit in the GPU's cache); from 512 MiB to 1 GiB it runs and the result says
that only part of the video memory was tested (*partial fill*, JSON `partial_fill`). The first fill is one GPU submission per part. Part by
part, every value is read back and compared with what was written there the pass before, and the part gets the next
pattern. **It stops at the first wrong value: FAIL.** Before the end every part is read back once more without a new
pattern (the *closing check*). **PASS = 0 wrong values after at least one whole pass and the closing check**; a run
too short for that ends early without a verdict. Then a **bandwidth probe** times seven runs of copies of a 256 MiB
buffer inside video memory (the last copy of each run compared with its source, outside the timed part) and reports
the median in GB/s. Graphics memory re-sends data that arrived wrong without an error message, so memory clocked too
fast can pass with 0 wrong values and only get slower: compare the bandwidth between memory clocks (on the same SRS
build and driver). The temperature limit also watches the memory's own sensor when the card has one. It needs the
memory it fills: other programs that use video memory meanwhile, the desktop too, can become slow, stutter or fail.
Its report shows the fill, the wrong values, the passes (and whether the closing check ran), the pattern speed and
the bandwidth.

The optional NVIDIA CUDA toolkit: **Options -> NVIDIA CUDA toolkit for GPU tests...** or
`sysreport-search cuda-toolkit` (see the User Guide, 9.20).

**What you see.** While it runs, per GPU: the time, the **errors** (green 0, red otherwise),
GFLOPS now and on average, multiplications per second and the matrix size, the **edge**,
**hotspot / junction** and **memory temperatures**, **power**, **GPU clock** and **fan speed**
with the highest values ("not available" when the card or driver does not report one). At the
end: PASS / FAIL / Stopped / Ended early, errors found, multiplications, average speed, the
highest temperatures, power, clock and fan, the back end, driver / runtime, matrix size and
precision.

| Setting | Choices |
|---|---|
| Back end | Auto (Vulkan), Vulkan, ROCm / HIP, CUDA, OpenCL (those not installed say so) |
| GPU | The first GPU, All GPUs, or one from the list (read through Vulkan when you open it, like `vulkaninfo`; no runtime is started and no work is sent. For HIP, CUDA and OpenCL the runtime starts after Yes and finds the picked GPU by its PCI address) |
| Precision | FP32 (default) or FP64 |
| Seconds | 1 to 86,400 (24 hours), default 60 |
| Stop at °C | 50-100, default 100; up to 110 after a one-time risk question (2.4; command line: `--accept-high-limit`) |

**Safety.**
- It asks before it starts (No is the default answer), saying that the GPU draws a lot of power
  and gets hot, that a bad overclock or undervolt can crash the PC or the display driver, and that
  a weak power supply or poor cooling can make the PC shut down.
- It **ends by itself** when the GPU reaches the temperature limit (hotspot / junction when the
  card reports one, else edge), on any driver error, when the GPU stops answering ("device
  lost"), or when one piece of work takes more than 2 s (each piece should take about 20 ms).
  Stop works at any time. The work is cut into small pieces so the desktop stays usable.
- It **never changes clocks, voltages or fans**.
- It does not start while Stress & Burnin or another benchmark runs, and Stress & Burnin does not
  start while it runs.
- It never burns a software renderer (llvmpipe, PoCL on the CPU) as if it were a GPU: Auto, The
  first GPU and All GPUs skip them, and picking one is refused.
- A card that reports no temperature to SRS cannot be stopped at the limit: the live readout and
  the result say "no temperature sensor: limit not active".
- A driver call that never comes back (a hung driver) is waited for 15 s after the end; then the
  run ends with "the GPU driver did not come back", the GPU is left alone, and SRS must be restarted
  before the next GPU test. With All GPUs, a GPU that cannot start is marked and the others go on.

**Healthy / typical values.** 0 errors, always. Temperatures: most graphics cards slow down by
themselves before their limit (AMD hotspot about 100-110 °C, NVIDIA about 83-90 °C edge); a
card that sits at its limit needs better cooling or airflow. Speeds depend on the card; compare
only with your own earlier runs on the same driver.

**Unusual values and what they suggest.**
- Any errors: too much overclock or undervolt, too high a temperature, a weak or overloaded power
  supply, or a faulty card or video memory. Undo the overclock / undervolt and run again.
- "COULD NOT START" (All GPUs): that card could not open or cannot do the precision; the other
  cards ran and their result stands.
- A message "a GPU call did not return earlier; restart SRS": a driver call hung in an earlier run;
  restart SRS (or the PC) before the next GPU test.
- Ended early on a driver error or "device lost": the GPU crashed or was reset by the driver -
  usually an unstable overclock or undervolt, or the power supply.
- GFLOPS that fall over a run while the temperature rises: the card slows down when hot.
- "not available" sensors: the driver does not report them (NVIDIA's own driver reports no
  temperature to Linux's hwmon, for example), or a software renderer.

**Where Linux gets it.** Built in: Vulkan (`libvulkan.so.1`), ROCm / HIP (`libamdhip64`,
`libhiprtc`, `libhipblas`), CUDA (`libcuda.so.1`, `libcublas`; `libnvrtc` only as a fallback for
the built-in PTX kernels) and OpenCL
(`libOpenCL.so.1`, `libclblast`) are opened at run time with `dlopen`. The sensors come from
the card's hwmon folder in `/sys/bus/pci/devices/<address>/hwmon` (amdgpu: all of them; i915, xe
and nouveau: what they offer). Stored in `~/.cache/srs/bench-gpuburn.txt`; each run is added to
the [Benchmark History](#benchmark-history).

---
## SRS Burner (GPU Tuning)  
`gpu-tuning` - Linux data

**In plain words.** This page shows what your graphics card is **set to right now**: how much voltage is
taken off (the *undervolt*), how much speed is added (the *overclock*), the top memory speed and the most
watts the card may draw. It also shows the limits, whether **SRS's own GPU service** (`srs-burnerd`) is set
up, whether **LACT** (another program that can change these settings) is running, and whether the card is
**Modified from stock**. **This report only shows.** (New in 2.6. In 3.0 the tab grows into **SRS Burner**, SRS's
own GPU tuning: its **Try a setting** page, beside this report, changes a card's settings through SRS's GPU service
`srs-burnerd` after a one-time agreement and a warning for every change - see the
[User Guide, 9.23](../USER-GUIDE.md#923-srs-burner-gpu-tuning). SRS's window never writes to a graphics card itself.
Its first page, **Quick tune** (3.0), puts the card now and one plan on one screen - a row each for the voltage
offset, core clock offset, VRAM speed and power limit, with **Test...** and **Find best...** - and uses the other pages
for every change, test and search (the same warnings and limits); **Apply through LACT...** hands the plan to LACT,
which keeps it (LACT applies all four values again, so SRS checks the voltage, clock and memory clock among them and keeps LACT's own power limit as it is - with a tick of its own when that raises the card above factory; confirmed only on your click; tested only
against a stand-in that follows LACT 0.10.1's source).
Its **Find a safe undervolt** page (3.0; `sysreport-search burner search undervolt`) tests one voltage offset
after another with GPU Burnin through that service and suggests the deepest value that passed plus a 20 mV margin -
it can crash the PC or the graphics driver, so save your work first. (4.2.1) Its *Pulsed load* option switches every
load of the search on and off (2 s full load, 2 s idle, again and again), because some cards fail on a sudden change
from idle to full load rather than under a steady load; and when the search begins at 0 mV it compares the card's
measured core voltage at each step with that first step, at the same core clock, and says whether the undervolt
really took effect - the driver's file shows the value either way. (4.2.1) SRS's GPU service writes a power limit
before the OverDrive commit, never after it: on Linux before 7.3.9 a power limit written after the commit could
silently drop the undervolt. On those kernels every upload puts unstaged values back to factory, so every voltage,
clock, memory clock or power-limit change stages the card's other OverDrive values again, at the values they show (a
power-limit change then also commits values another program staged and did not commit; they are among the writes the answer lists). The fan
changes (fan curve, zero RPM, fans back to automatic) and the line-by-line factory reset do not yet: on those kernels
they can put the undervolt, clock offset and memory clock back to factory while the file still shows them, so set
them again after (the answer says so). Its **Find a safe overclock** page (3.0; tab
*Overclock*; `burner search overclock`) does the same upward on the core clock offset: only the clock is
changed (never the power limit, never the voltage), a step that is slower than the one before ends it, and before
the first value above +500 MHz it pauses until you type a number - it can crash the PC too, and overclocking can
void a card's warranty. Its **Find best efficiency** page (3.0; tab *Efficiency*; `burner search efficiency`)
tests a few lower power limits - never one above the limit the card has or its factory limit (a start limit above
factory is only put back at the end) - and suggests the one with the most work per watt; a row whose power readings
do not fit its limit has no verdict. Its **Find best VRAM speed** page (3.0; tab *VRAM speed*; `burner search vram`)
raises the highest memory clock step by step (25 MHz; above 2500 MHz 1 % of it, rounded up to 5 MHz; a Step field
under Options) with GPU Burnin's VRAM pattern load (every value read back from video
memory is compared) and a bandwidth probe at every step; it ends at the first wrong value or when the bandwidth is not
more than 0.5 % higher than at the best step before, or a quarter of the memory clock's rise if that is more
(graphics memory re-sends data silently, so too fast memory often only gets slower), and suggests one step below the
best; it never starts above the memory clock the card has now - only the memory clock is changed (never the power limit, the
voltage or the core clock), and it can crash the PC too. The report does not show searches; `burner history` lists them. Its **Profiles** page (3.0; `burner profile ...`, `burner startup ...`) keeps named sets of
values, applies one through Try a setting's warnings, saves one for LACT as a new file of SRS's own (never LACT's
file), imports Tux Burner's saved AMD profiles, and can choose one checked profile to be applied once after each
login (a profile from a search is checked only with the other values the card had during that search, *checked
with*; applied on top of other values it counts as not checked, and then it cannot be a start-up profile) - the start-up profile, off by default; this report shows it - and shows the text for a game's launch options
(`burner launch-options NAME`: the profile on the card while the game runs, then back; SRS only shows the text and
never edits Steam's or a launcher's files). **Try a setting** also has a **Fan** box (3.0; `burner fan ...`): the
card's OverDrive fan curve and zero RPM, set only inside SRS's fan rules (every point at least 15 %, on or above a
line rising to 100 % at 85 C, the first point at 40 C or lower, the last point 100 % at 85 C or lower - from there up
the curve asks for full speed; a zero-RPM stop temperature of 50 C or lower, and no curve while zero RPM is on above
it), with a large warning and the typed full-speed temperature, and **never while LACT or CoolerControl runs or is
set to start**. How a real card's firmware follows a curve between and above its points has not been checked on a
real card yet (tested on a made-up card only). Under every page a **live strip** (3.0, read only; `burner live`)
shows the chosen card's clock, voltage, temperatures, power, fan and what limits it now (*limited by*: power,
current, temperature, other, nothing, or not reported) - only that card's sensors, and a card that may sleep only
every few seconds so that it can - with a voltage / clock chart, kept sample sets to compare, and a CSV export
(`burner csv RUN` for a search's steps).)

**NVIDIA cards (3.0, untested: no NVIDIA card was ever used - tested only against a stand-in library; please report
what you see).** On an NVIDIA card the page shows what SRS's GPU service reads through NVIDIA's own library (NVML):
the core and memory clock offsets, the power limit, the clock lock SRS set (NVML cannot read a lock back) and what
limits the card now, and SRS's NVIDIA limits: core clock offset at most +300 MHz (the number typed above +150 MHz),
memory clock offset at most +1000 MHz, the power limit never above factory. Try a setting changes those values and
the lock, and shows the voltage / clock curve read only. The searches, the fan, profiles, the start-up profile and
*Save for LACT* are for AMD cards only in this version. For tuning, SRS's window and command line never load NVML:
they ask the service. (The Big Top's GPU tabs and `gpu-top` read an NVIDIA card through NVML themselves, read only.)

**Expert pages (3.0, read only; off until Options -> Show expert GPU pages in SRS Burner).** A second row on the
SRS Burner tab: **Power stages (VRM)** - detection only, after a large warning with one button, OK (greyed for its
first 2 seconds), **every** time it is opened (`burner vrm` prints the same warning first): the card's GPU firmware
version and file date, the firmware's I2C buses by name, the regulators' temperatures, the board's sensors labelled
VRM (a sensor chip on an I2C bus or on USB is not read at all), and the public facts about the RX 9070 series' GPU firmware
being reported to close the path to the regulator chips in late 2025; it never opens an I2C device, sends no I2C or
SMBus traffic and loads no module. **Exact clock floor / ceiling** says whether the kernel has fpsflow's
`debugfs.patch` (two debug files, by name only). **Driver power details** shows what limits the card now, its power
limits, temperatures with the driver's marks and the full `gpu_metrics`. None of them is part of this report. See the
[User Guide, 9.23](../USER-GUIDE.md#923-srs-burner-gpu-tuning), *Expert pages*.

Open it: **Benchmarks & Stress -> SRS Burner (GPU Tuning) -> Report** (the tab right after Stress & Burnin; it opens
on Try a setting), Menu -> Benchmarks & Stress -> **SRS Burner (GPU Tuning)...**, `srs-gui --gui-open=gputune`, or on
the command line `sysreport-search burner status` (or `gpu-tune status`). The page is read once when it opens; press **Refresh** (F5) to read it
again. It does not refresh by itself, so that it never keeps a graphics card awake.

**What you see.** One block per graphics card, headed by the card's name.

| Line | Meaning |
|---|---|
| **Card** | The kernel's name for the card (`card0`), its PCI address and its driver |
| **Modified From Stock** | (3.0) *MODIFIED FROM STOCK: voltage -110 mV, clock +300 MHz, power 374 W (factory 304 W)*, in orange, whenever the card's voltage offset, core clock offset or power limit differs from the driver's defaults - whoever set it; *(set by LACT)* when LACT's saved values are on the card. *no - factory settings* otherwise. Read from the card, so it is right after a crash; it cannot be switched off. The factory memory clock is not known to SRS, so it is not judged. The same line is in the GPU Information item and on the Try a setting page (an orange bar, and an orange dot on the tab) |
| **GPU Service** | SRS's GPU service (`srs-burnerd`): *not installed* / *installed, not set up (or not running)* / *srs-burnerd 4.3.3 running (changes allowed, inside its limits)* / *... (changes locked: the agreement is not accepted)* / *... (changes locked: its limits file cannot be used)* / *running, but it does not serve this user* / *running, but not set up for any user* / a version this SRS cannot use |
| **LACT** | Running or not; when it runs and a profile is selected, the profile's name |
| **Settings Back End** | *SRS's GPU service (srs-burnerd), AMD OverDrive* when the service knows this AMD card (with *, changes locked* while its changes are locked); *SRS's GPU service (srs-burnerd), NVIDIA NVML* when the service read this NVIDIA card through NVML (untested on real cards). Missing otherwise |
| **NVIDIA Support** | (NVIDIA cards only, orange) *UNTESTED - no NVIDIA card was ever used to build or test it (only a stand-in library). Please report what you see* |

**Now On The Card**

| Line | Meaning |
|---|---|
| **Voltage Offset** | Millivolts taken off the GPU's core voltage at every speed. `-110 mV` = 0.110 V less than the factory set. `0 mV` = factory voltage |
| **Core Clock Offset** | MHz added to (or taken off) the GPU's top speed. `+300 MHz` = an overclock of 300 MHz (RDNA 4 cards) |
| **Core Clock (Highest)** | RDNA 3 cards have no offset: their table gives the highest core clock in MHz instead |
| **Memory Clock (Highest)** | The top speed of the video memory in MHz (AMD) |
| **Core Clock Offset** (NVIDIA) | MHz added to (or taken off) the card's core clock at every voltage, as NVML reads it (P-state 0). Untested on real cards |
| **Memory Clock Offset** (NVIDIA) | MHz added to (or taken off) the video memory's speed, in NVML's own unit (other tools may show another number for the same setting; not checked on a real card) |
| **Core Clock Lock** (NVIDIA) | *A .. B MHz (set by SRS since the PC started; NVML cannot read a lock back)*, or *none set by SRS (NVML cannot say whether another program set one)* |
| **Limited By** (NVIDIA) | What holds the card's clock back now (NVML's clock event reasons), or *nothing right now* |
| **Power Limit** | The most watts the card is allowed to draw |
| **Set By** | Shown when LACT runs: either "LACT profile "name" (the card is at LACT's saved values)", or in orange that the card is **not** at LACT's saved values right now |

**Readings Right Now** - edge and hotspot temperature, power draw, core clock, core voltage and fan speed at the
moment the page was read (from the card's sensors; missing lines mean the card does not report them).

**Limits**

| Line | Meaning |
|---|---|
| **Lowest Allowed Voltage Offset** | SRS Burner's *floor*: the deepest undervolt its service will ever write (default -110 mV; an administrator can move it with `srs-burnerd --set-limit`, past the default only with a strong warning). Shown when the GPU service runs and serves you; without it the line says "kept by SRS's GPU service (not known without it)" - SRS does not guess it |
| **Deepest Suggested Voltage Offset** | The deepest undervolt a search will *suggest*, and the deepest a start-up profile may hold (default -110 mV). It follows the floor when the administrator moved the floor deeper (3.0; the GPU service works it out from its limits); with the default floor it stays -110 mV. Deeper values may still be tried by hand later, with a warning |
| **Highest Allowed Core Clock Offset** | The *ceiling*: the highest clock offset the service will ever write (default +1000 MHz) |
| **Suggested Core Clock Offset Cap** | Past this (default +500 MHz) a change needs your typed confirmation; the service refuses a request that does not say you gave it |
| **Driver Range, Voltage Offset / Core Clock Offset / Memory Clock / Power Limit** | The lowest and highest value the card's driver itself accepts, and for the power limit the factory setting. **This is what the driver accepts, not what is safe**: a card can hang far inside this range |

**Limits (NVIDIA, untested)** - on an NVIDIA card, instead of the block above:

| Line | Meaning |
|---|---|
| **Highest Allowed Core Clock Offset** | *+300 MHz (SRS's NVIDIA ceiling)*: fixed in this version; a lower clock ceiling in the limits file lowers it, nothing raises it |
| **Suggested Core Clock Offset Cap** | *+150 MHz (going past it asks you to type the number)* |
| **Highest Allowed Memory Clock Offset** | *+1000 MHz* |
| **Highest Allowed Power Limit** | *N W: the factory limit (SRS never sets more on an NVIDIA card)*. Whole watts, rounded down from NVML's milliwatts |
| **Voltage / Clock Curve** | *shown only (sysreport-search burner curve); SRS does not change it* |
| **NVML Range, Core Clock Offset / Memory Clock Offset** | The lowest and highest offset NVML says the card accepts. What the driver accepts, not what is safe |
| **Supported Core Clocks (lock)** | The lowest and highest core clock NVML lists as supported: a clock lock stays inside them |
| **NVML Range, Power Limit** | The lowest and highest power limit NVML accepts, and the factory setting |

**LACT's Saved Values** - shown when LACT's settings file has values for this card: the voltage offset, core
clock offset, highest memory clock and power limit of LACT's **active profile** (or of its base settings when
no profile is selected). A value the card is not at is orange, and a line says "The card is not at these
values right now". When LACT runs, an orange line reminds you that **LACT owns this card's settings** and that
SRS will not change what LACT has saved.

**Changing Settings** - whether something can be changed now, in plain words: **The GPU Service** (*can change this
card, inside its limits*, or why not), **Your Agreement** (*accepted* - without the date, as the report may be saved and shared - or how to accept it: Unlock GPU
tuning... on the Try a setting page, or `sysreport-search burner agree`), and what to do about anything missing.
The agreement step also names the programs that conflict with GPU tuning (Tux Burner's service, CoreCtrl's helper,
GreenWithEnvy / nvidia-settings with an NVIDIA card) and, only after I ACCEPT, switches Tux Burner's service off with one
`pkexec systemctl disable --now` (files kept; CoreCtrl and GreenWithEnvy are only named - quit them yourself); while one is still enabled or running, Try a setting shows an orange line
with **Switch them off...** (3.0).
With the GPU service running (3.0) more lines, as the service reports them (and the two search lines):

| Line | Meaning |
|---|---|
| **How It Was** | The card's values right before SRS's first change since the PC started (what *Go back to how it was* puts back), or "SRS has not changed this card since the PC started". The GPU service keeps them until the PC restarts |
| **Tuning Session** | *none open*, or *open (this user's / another user's, N s)*: a window or a search is changing this card; if it stops answering for 20 s the service tries to put back what the driver's table showed when the session began, after a 15 s quiet wait, through all its checks. In red *open ... WITHOUT an automatic return*: the user typed NO RETURN (the reason follows). *given up ...*: that is about to happen; *... could not be put back yet (...)*: it waits for a reason that passes (asleep, LACT, a reset) and tries again after each quiet wait, at most 1 hour; *... its return is postponed: it waits for 15 s without a GPU reset of this card*: the kernel keeps reporting resets - after 1 hour (counted from the first postponement) it gives up, writes nothing and leaves the card as it is |
| **Automatic Return** | Whether a tuning session begun now could have its automatic return: *possible*; *only for a session begun with "test anyway"* (LACT runs); orange *NOT possible now*, with the reason (for example LACT's undervolt below SRS's floor in the card's table) - the window then asks you to type NO RETURN before the first change |
| **Last Automatic Return** | The outcome of the last time the service put a session's start values back: in green when it worked, in red *FAILED, CHECK THE CARD* when its checks refused it or it failed - the card was then left as it was. Look at the card and use one of the ways back |
| **GPU Reset** | Orange: the kernel reported a reset of this card a moment ago; the service changes nothing on it for 15 s |
| **Reset Watch** | *on*, with how many GPU resets the kernel reported since the service started; orange *not available* with the reason (the service still waits 15 s before an automatic return, but it does not see a reset) |
| **Start-Up Profile** | *none (nothing is applied when the PC starts)*; orange *"NAME": applied once after each start of the PC, after login (skipped while LACT runs or is set to start)* (with the last outcome); red *"NAME" is TURNED OFF* with the reason (a GPU reset the kernel reported after it was applied, an apply that never finished or failed, another card) - nothing is applied until it is turned on again on the Profiles page |
| **Unclean Shutdown** | Orange: when SRS's GPU service started, it found that the PC went down without shutting down after SRS had changed a graphics card (a start-up profile that is on is skipped once, in this start, and stays on; the last outcome on the *Start-Up Profile* line says so) |
| **Search** | Orange *running (RUN, process N)*: a search (Find a safe undervolt, Find a safe overclock, Find best efficiency or Find best VRAM speed) holds the card until it ends |
| **Last Overclock Search**, **Last Efficiency Search**, **Last VRAM Search** | As *Last Search* below, for the other three searches: each keeps its own note of a step that never finished. Red *did not finish: the step at +500 MHz was running ... the next search stops below it* (an overclock or VRAM search stops one step **below** its note). `burner search forget-crash overclock` (or `efficiency`, `vram`) forgets it |
| **Last Search** | Red *did not finish: the step at -70 mV was running*: the PC locked up or restarted (or the search was killed) while the card was on that value - during the step or in the wait after a failure (or, for the overclock search, while it waited at the suggested cap); every later search of the same kind stops one step before it (above it for the undervolt and efficiency, below it for the overclock and the VRAM search). *was stopped while the card was on -70 mV* / *ended while the card was on -70 mV*: the search itself ended (Stop, or the service or the card was gone), but the card was not confirmed back on its start values - kept the same way. *... at a value SRS cannot read*: the note is damaged; no search of any kind starts until it is forgotten, once per search. `burner search forget-crash` (or **Forget this step...**) forgets it - that value was not proven safe; it removes nothing while a search runs |

A **red line** says when LACT's settings file changed after SRS's last change of this card (the *LACT fingerprint*):
SRS kept a copy of the file before its change (`~/.local/share/srs/lact-backups/`, named in the line), and the lines
that differ follow. SRS never writes LACT's file, so LACT or somebody else changed it; compare the two files.

| What the page says | What it means, and what to do |
|---|---|

| What the page says | What it means, and what to do |
|---|---|
| "SRS's GPU service (srs-burnerd) is not on this system." | This copy of SRS has no GPU service: the AppImage, or a copy built without `make install-system`. Reading works without it. The packages for Arch, Debian / Ubuntu and Fedora / openSUSE have it |
| "SRS's GPU service is installed but not set up." | Installing SRS never switches the service on. Run the command shown, `pkexec /usr/lib/srs/srs-burnerd --setup` (one administrator password): it lets you ask the service and switches it on; `--remove` switches it off again. It then only reads: **changes stay locked** until you accept the GPU tuning agreement with `--setup --accept-agreement=1` (the command shows the agreement first) |
| "changes are locked: the GPU tuning agreement has not been accepted ..." | The service reads but changes nothing. Read the agreement (`/usr/lib/srs/srs-burnerd --agreement`); to accept it: `pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1`. GPU tuning is at your own risk (see Background) |
| "... "override_lact" (test anyway) is switched off for this service ..." | LACT runs, and the administrator has not allowed test changes while it does. Stop LACT, or allow them: `pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk` (a strong warning first) |
| "changes are locked: ... limits file ..." | `/etc/srs-burner/limits.conf` is not root's alone, is a link, or holds something the service does not know: it then changes nothing, on purpose. Put the defaults back with `pkexec /usr/lib/srs/srs-burnerd --set-limit voltage-floor=default` (and `sclk-ceiling=default`) |
| "The GPU service's socket is there, but nobody answers." | The service stopped. `sudo systemctl restart srs-burnerd.socket` starts it again |
| "SRS's GPU service answered: "this user ... is not allowed ..."" | The service serves only the users it was set up for. Run the set-up command shown while logged in as this user |
| "... not set up for any user ..." / "... settings file is not safe ..." | Nobody is on the service's list, or its settings file (`/etc/srs-burner/srs-burnerd.conf`) is not owned by root alone: the service then lets **nobody** in, on purpose. Run the set-up command again |
| "This GPU service cannot be used by this SRS" | The service speaks another protocol version, or something else sits on its socket. The window and the service come in the same package; after an update restart the service: `sudo systemctl restart srs-burnerd.service` |
| "The GPU service is from SRS ...; this window is SRS ..." | SRS was updated but the running service is the old one. Restart it as shown |
| "This card has no OverDrive controls SRS can use here." | An AMD card whose driver shows no tuning table: OverDrive is switched on with the kernel option `amdgpu.ppfeaturemask` |
| "This card uses the older OverDrive table ..." | An older AMD card (before RDNA 3) that lists clock and voltage points instead of offsets. Not supported yet |
| "NVIDIA Support: UNTESTED - no NVIDIA card was ever used to build or test it" | Said on every NVIDIA card: SRS's NVIDIA support (core and memory clock offsets, a power limit at or below factory, a clock lock, the curve shown read only) was tested only against a stand-in library. Please report what you see |
| "NVIDIA cards are tuned only through SRS's GPU service ..." | For tuning, SRS's window and command line never load NVML: they ask the service (the Big Top's GPU tabs and `gpu-top` read an NVIDIA card through NVML themselves, read only). The GPU service is not running or not set up, so the NVIDIA card's values are not shown. Set the service up (as above) |
| "SRS's GPU service cannot read this NVIDIA card: ..." (`nvml-unavailable`) | The reason follows: NVIDIA's library (NVML, part of the NVIDIA driver) is not installed; NVML did not start (most often the service was set up before the NVIDIA card was in the PC - run `pkexec /usr/lib/srs/srs-burnerd --setup` again (an accepted agreement is kept), which adds the unit's NVIDIA drop-in); NVML names another card at that address than the kernel; the NVML found is not a file (in a folder) that only root may change; or its driver version is not the loaded NVIDIA driver's (another program's copy, such as ZLUDA's, or a driver updated without a restart of the PC - restart the PC). Nothing else in SRS is affected |
| "... above this card's factory limit ... never sets a power limit above factory ..." (`above-factory`) | On NVIDIA cards SRS only lowers the power limit or puts it back to factory (untested on real cards) |
| "... the card's voltage / clock curve is shaped by another program ..." (`curve-shaped`) | Another tool set the curve point by point; a clock offset could wipe that, so SRS writes none. Use that tool, or *Go back to factory settings*; the power limit still works |
| "GreenWithEnvy (gwe) is running" / "NVIDIA's settings window (nvidia-settings) is running" (`other-service`) | Two programs must not change one card: quit it first. *Go back to factory settings* and the automatic return still go ahead (they only move the card back) and say "... was running; ... went ahead anyway" |
| "Tux Burner's service (tux-burnerd) is running too ... switch it off with Switch them off..." / CoreCtrl's helper (`other-service`) | Two GPU services must not change one card, and SRS 3.0 replaces Tux Burner. **Switch them off...** on the Try a setting page (or the agreement step: Unlock GPU tuning... / `burner agree`, after I ACCEPT) runs one `pkexec systemctl disable --now` for Tux Burner's service and keeps its files and profiles; CoreCtrl has no service SRS can switch off: quit it. LACT and CoolerControl are never switched off: the agreement only names them (CoolerControl with the GPU service's answer: it "does not control this card's fan", or it "controls a graphics card's fan: SRS leaves that fan to CoolerControl") |
| "... started during the change" | Another tuning tool (gwe, nvidia-settings, Tux Burner's service, CoreCtrl's helper, LACT) started between two steps of a change: that step was not written, and what the change had already written was put back. Quit that tool and try again |
| "... did not fully work: ... Nothing is undone (each step that worked moves the card back)" | Back to factory settings, the automatic return or *Go back to how it was* on an NVIDIA card: one step failed, the others were still tried. The line says what NVML reads now; try again, or switch the PC fully off and on |
| "the power limit of N W was left out: it is above this card's factory limit now ..." | The automatic return on an NVIDIA card: the start power limit is above the factory limit now, and SRS never sets one there; the rest was put back |
| "... could not write its record of the lock to its state folder ..." (`write-failed`) / "... has no state folder it can write ..." (`state-unwritable`) | NVML cannot read a clock lock back, so SRS sets no lock it cannot keep a record of. The service's state folder (`/var/lib/srs-burnerd`) is full, read-only or missing. Removing a lock still works |
| "the voltage / clock curve is read ... only after the GPU tuning agreement was accepted ..." (`no-agreement`) | The curve is read through the driver's undocumented calls, as root: accept the agreement first (`pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1`) |
| "another NVIDIA card has the same PCI bus number in another PCI domain ..." (`curve-unavailable`) | NVAPI tells cards apart by the bus number only, so SRS shows no curve (it could be the other card's). An offset change still works; its note says the curve could not be checked |
| "Limited By" (NVIDIA) | NVML's clock event reasons: *power (the power limit)*, *temperature*, *a hardware slowdown*, *idle* ... |
| "... holds a value this request does not set and that is outside SRS's limits ..." (`foreign-value`) | The driver's commit sends its whole table of staged values to the card, not only yours, so SRS commits nothing while another value in it is outside its limits - for example LACT's -121 mV, below the -110 mV floor. Change that value too in the same request (for example a voltage offset of -110 mV or higher), or use back to factory settings. A power-limit change is refused too while it is there (on some kernels a power-limit write may send the staged values as well) |
| "... the card's OverDrive fan settings differ from the start of this change ..." (`foreign-value`) | Another program (a fan tool, LACT's fan control) changed one of the card's fan settings while SRS was writing; the driver's commit would have sent it to the card, so SRS did not commit and put its own values back. The answer names the setting with its old and new value. Close the fan tool and try again. A fan setting that cannot be read is refused the same way |
| "LACT is running or set to start with the PC: LACT controls this card's fan ..." (`lact-fan`) | SRS never changes the fan while LACT runs or is set to start - also not with *Test anyway*. Change the fan in LACT, or stop LACT's service and turn it off at start-up first (that also ends LACT's own settings for the card) |
| "CoolerControl is running ... and controls a graphics card's fan" or "... SRS could not read CoolerControl's settings ..." (`other-service`) | CoolerControl's settings set a graphics card's fan (or cannot be read), so it can drive the same fan. Leave the fan to it, remove the graphics card's fan settings in CoolerControl, or quit it and turn its service off (that also ends its control of your other fans). A CoolerControl that only runs case fans does not block the fan. The same code for Tux Burner's service, CoreCtrl's helper, and - for a fan curve - a fan program holding an RDNA 3 card's fan at a fixed speed (hwmon `pwm1_enable` not automatic) |
| "SRS does not set this fan curve ..." / "SRS does not set this ..." (`fan-unsafe`) | The curve or the zero-RPM setting breaks one of SRS's fan rules (a safe minimum speed at every temperature, the first point at 40 C or lower, full speed at 85 C or lower, a zero-RPM stop temperature of 50 C or lower - also the card's own when zero RPM is turned on), or zero RPM is on above 50 C while a curve is asked for. The answer names the rule; nothing was changed |
| "the fan curve was not confirmed ..." (`not-confirmed`) | The typed full-speed temperature does not match the curve. Type the temperature where the curve reaches 100 % |
| "a fan change of SRS (a fan curve or zero RPM) did not finish on this card ..." / "the fan curve this card's driver shows is outside SRS's fan rules ..." (`fan-staged`) | Fan curve points or zero-RPM values may wait in the driver, and a commit would send them: SRS commits no voltage or clock change on this card, and changes no power limit, until *Fans back to automatic* or *Go back to factory settings*. A restart of the service keeps this; a restart of the PC clears it |
| "The driver had moved the power limit anyway ..." | The driver refused the new power limit but had already set the card's own firmware limit on the way. SRS read it again, wrote the earlier power limit back and says what the card reads now |
| "... below the card's lowest memory clock ..." | The highest memory clock asked for is below the card's lowest one (the `0:` line under `OD_MCLK`). The driver would refuse it, but only after keeping it in its staged table, so SRS does not send it |
| "another user's tuning session is open on this card ..." (`session-active`) | A window or a search of another user is changing this card; only it may change it now |
| "... putting the start values of a tuning session ... back ..." (`session-returning`) | A window stopped answering; the service puts its start values back after the quiet wait (later while it cannot write them: LACT runs, the card sleeps, a GPU reset - at most 1 hour). Wait, then press Refresh |
| "the GPU was just reset ..." (`reset-wait`) | The kernel reported a reset of this card less than 15 s ago; the service changes nothing until no GPU reset has been reported for 15 s. A reset is a sign the last setting went too far |
| "This card is asleep ..." | A second graphics card that the kernel powered down to save energy. Neither SRS nor its service wakes it just to read it; `sysreport-search burner status --wake` reads it anyway. The service does not wake it to change it either: a change to a sleeping card is refused |

**Healthy / typical values.** On a card nobody has tuned: voltage offset `0 mV`, core clock offset `0 MHz`,
power limit = the factory setting. An example of a tuned card, the one SRS's tests are modelled on (a Radeon
RX 9070 XT set up with LACT): `-110 mV`, `+300 MHz`, highest memory clock `1375 MHz`, power limit `374 W`;
driver ranges `-200 .. 0 mV`, `-500 .. +1000 MHz`, `212 .. 374 W` (factory setting 304 W).

**Unusual values and what they suggest.**

- **The card is not at LACT's saved values** while LACT runs: another program changed the card after LACT
  applied its profile, or LACT has not applied yet. Switching the profile in LACT, or a reboot, puts LACT's
  values back.
- **A voltage offset below the floor (-110 mV)**, for example set by LACT, or a clock offset near the top of the
  driver range: past what SRS will write. SRS's service does not write such a value (not even to put it back after
  a failed change) unless an administrator moved the floor. Far past it, expect screen freezes and program
  crashes under load.
- **Every setting "not available"** on an AMD card: the driver shows no OverDrive table (see the table above).

**Where Linux gets it.**

| What | From |
|---|---|
| Voltage offset, clock offset, memory clock, driver ranges | `/sys/class/drm/cardN/device/pp_od_clk_voltage` (amdgpu's OverDrive table) |
| Power limit and its range, live readings | the card's hwmon folder: `power1_cap`, `power1_cap_min` / `_max` / `_default`, `temp*_input`, `power1_average`, `freq1_input`, `in0_input`, `fan1_input` |
| The card's name | `/usr/share/libdrm/amdgpu.ids`, else `pci.ids` |
| SRS's GPU service | its socket `/run/srs-burnerd.sock`, asked two read questions: `status` and `gpu_capabilities` (installed = `/usr/lib/srs/srs-burnerd` or `/usr/local/lib/srs/srs-burnerd` is there) |
| Modified From Stock | the values above against `0 mV`, `0 MHz` and `power1_cap_default` |
| NVIDIA cards (3.0, untested) | the GPU service's `gpu_capabilities` answer, which it reads through NVML (`libnvidia-ml.so.1`, loaded only inside the service and only for an NVIDIA card it found itself) |
| Your Agreement | `~/.config/srs/SRSDEF.ini`, `GPU Tuning Agreement = 1, DATE` |
| LACT | running = the file `/run/lactd.sock` exists (3.0: the socket alone); saved values from `/etc/lact/config.yaml` |

Nothing is written anywhere by this report or `burner status` / `burner plan`: they send the GPU service only those
two read questions. A change goes only from the Try a setting page or `burner apply / restore`, after your agreement
and the confirmed warning, as one request to the service. The service itself is the one part of SRS that changes a card (3.0): the card's
`pp_od_clk_voltage` and `power1_cap` only, after its checks (agreement, card identity, LACT, driver range, floor,
ceiling, power never above the card's maximum), in a fixed order, with every value read back - see
`man 8 srs-burnerd`. On an NVIDIA card (untested) it changes the card through NVML instead, one call per value,
after the NVIDIA checks (power never above factory) - see *NVIDIA* in the same man page. SRS never contacts LACT's
service and never edits LACT's settings file.

**Background.** A graphics chip is shipped with more voltage than most samples need, so that every chip of
the series works. Taking some of it away (*undervolting*) makes the card cooler, quieter and thriftier at
the same speed - until it is too little, and the chip starts to compute wrongly or stops answering.
*Overclocking* raises the top speed and fails the same way. The safe amount differs from card to card,
which is why it has to be tested, not copied. On Linux the amdgpu driver exposes these settings as one text
file (the OverDrive table); **LACT** is the usual program for setting them every day. SRS 3.0 brings its own
tuning, **SRS Burner**: the window plans and shows, and only its small root service `srs-burnerd` writes to
the card, behind safety limits it checks itself (the floor and ceiling above, the card's own power maximum).
**GPU tuning is at your own risk**: a wrong setting can freeze the screen, crash programs, restart the PC and
give silently wrong results, and a raised power limit can overheat or permanently damage the card, its power
cables and connectors, and the power supply; the card's maker may refuse warranty. Switching the PC fully off and
on returns the card to factory settings. SRS's own
[GPU Burnin](#gpu-burnin) will be the test that judges a setting. Earlier versions (2.6, 2.7) asked Tux
Burner's service instead; SRS Burner replaces it.

Tested on one real card only: this page was built and tested with made-up system files, a test build of the
GPU service (on a made-up amdgpu driver that records every write) and a fake service; on the author's Radeon
RX 9070 XT (with LACT) its status was read and showed the same settings as LACT, and one manual change with Try a
setting (LACT running, Test anyway) was set correctly - the author checked the value in LACT; GPU Compute ran on that
card on all 5 back ends. Apart from that one change, the GPU service has not been used on a real PC: the searches,
the start-up profile, the fan controls, Apply through LACT and NVIDIA cards were not tried on a real card. The fan, the live strip, *limited by*,
the chart, the CSV and the launch options were tested on a made-up card only; no real card's fan has been changed by
SRS. Other AMD generations, NVIDIA, Intel and laptops with two graphics cards may show something odd; please report it.
NVIDIA cards: tested only against a stand-in library for NVML and NVAPI - no NVIDIA card was ever used; if you try it
on one, please report what you see.

---
## GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL  
`gpu-compare` - Linux data

**In plain words.** The same pieces of GPU work, with the same sizes, run through every compute
back end you have installed (Vulkan, ROCm / HIP, CUDA, OpenCL) on the **same** graphics card, and
shown side by side. It answers "which way of programming this GPU is fastest here, and how much
does the vendor's own library add?". Every result is checked; a wrong one is shown as an error,
never as a speed.

**What you see.** Rows = tests, columns = back ends. The fastest in each row has a `*`; every
other column also shows its speed as a percentage of Vulkan (above 100% = faster than Vulkan; for
the launch round trip, above 100% = quicker).

| Row | What it measures | Unit |
|---|---|---|
| FP32 / FP16 / FP64 matrix multiply, own kernel | SRS's plain tiled matrix multiply, the same work on every back end | GFLOPS |
| FP32 / FP16 / FP64 matrix multiply, vendor library | the maker's tuned library: hipBLAS (ROCm), cuBLAS (CUDA), CLBlast (OpenCL); Vulkan has none ("not available") | GFLOPS |
| FP16 matrix multiply, vendor library, matrix units (4.1) | FP16 in and out, adding up in FP32, through the library made for the card's matrix units: hipBLASLt (ROCm), cuBLASLt (CUDA; with ZLUDA it runs on hipBLASLt). Vulkan: "Vulkan has no vendor library; its matrix-unit row is SRS's own kernel ("FP16 matrix multiply, own kernel, matrix units")"; OpenCL: "OpenCL has no access to the matrix units" | GFLOPS |
| FP16 matrix multiply, own kernel, matrix units (4.2) | Vulkan only: SRS's own FP16 kernel on the matrix units through the driver's cooperative matrices (`VK_KHR_cooperative_matrix`); FP16 in and out, FP32 sums, tiles of the shape the driver offers (the **how it ran** line names it). The first result is checked against SRS's own sums (positions spread over the matrix, two whole rows and every position of one tile block), then every value of each timed result is compared with that first result; any difference is WRONG RESULT. Not available with the reason when the driver lacks what it needs (for example "this Vulkan driver has no VK_KHR_cooperative_matrix, Vulkan's way to the matrix units", "the driver offers no FP16 matrix-unit shape (FP16 inputs, FP32 sums, 8 or 16 wide)"). ROCm / HIP: "SRS's own matrix-unit kernel is for Vulkan; this back end reaches the matrix units through hipBLASLt (the vendor-library matrix-unit row)" (CUDA: cuBLASLt); OpenCL: "OpenCL has no access to the matrix units". On lavapipe (Vulkan on the CPU) the matrix units are emulated, so the number says nothing about a card; the **how it ran** line then ends "(a software renderer: the matrix units are emulated on the CPU)"; on a graphics card it ends with what SRS knows: the Vulkan driver decides how it runs them, SRS checked RADV's machine code for a Radeon RX 9070 XT (gfx1201) only, and on other drivers and cards SRS cannot tell whether the driver uses the matrix units or ordinary vector instructions. SRS checked in RADV's machine code that this kernel runs on the matrix units (WMMA instructions) for a Radeon RX 9070 XT (gfx1201) only, offline; on the author's RX 9070 XT (default settings except a raised power limit) it then ran with 16 x 16 x 16 tiles and every result right, at about 60.5 TFLOPS at 1024 x 1024 (the fastest back end there), 78.8 at 4096 and 61.7 at 8192 (hipBLASLt in the same runs: 51.7, 137.8 and 99.1). On other drivers and cards SRS cannot tell | GFLOPS |
| FP32 / FP64 multiply-add chain (peak) | long chains of multiply-adds: close to the card's peak | GFLOPS |
| FP16 multiply-add chain, packed pairs (peak) (4.1) | the same with FP16 numbers worked on in pairs; on Radeon RX 7000 / 9000 not twice FP32, and how it compares with the column's own FP32 chain depends on the back end and its compiler (on a Radeon RX 9070 XT: 1.06x on Vulkan, 0.9x to 2.8x on the other back ends, whose FP32 chains are slower) | GFLOPS |
| Video memory copy | copying inside the card's memory | GB/s |
| Upload / Download | system memory to the card and back | GB/s |
| Kernel launch round trip | how long an empty piece of work takes to start and finish (lower is better) | µs |

Columns: "Vulkan", "ROCm / HIP", "CUDA" - or **"CUDA (ZLUDA)"** when the CUDA library is really
ZLUDA translating CUDA calls to an AMD GPU - and one column per OpenCL driver, such as
**"OpenCL (ROCm)"** and **"OpenCL (Rusticl)"** on the same card; CPU OpenCL drivers (PoCL) are
marked CPU. A back end that is not installed shows "not installed" with a one-line hint. Below:
each column's device and driver / runtime version, whether a vendor library was found, a **how it
ran** line when a back end's kernels were built or its transfers made in a special way (see
below), the sizes and the **Build** line. Under a ROCm / HIP or CUDA (ZLUDA) column an **FP16 library** line
(4.1) says when the vendor library's own kernel files have no matrix-unit kernels for the card (SRS only reads
the files): then the FP16 vendor-library row runs on the vector units only, far below the matrix units (on a Radeon RX
9070 XT 0.8x the FP32 library row at 1024 and 8192, 1.6x at 4096).
When no column has that line, a note (3.1.1) says that the 1024 x 1024 matrices are too small to keep a big card
busy, so the vendor library rows can stay well below the card's rated peak (4.1: it no longer says that this is
the size alone; the large rows show more; with the large rows it says the libraries *can* come closer to the rated peak
there: on a Radeon RX 9070 XT the FP16 library and matrix-unit rows were faster at 4096 than at 8192). When an FP16
multiply-add row ran, a note (4.1) says that it is packed pairs and, on Radeon RX 7000 / 9000, that FP16 is not twice
FP32 and that its ratio to the column's own FP32 chain depends on the back end. Under an OpenCL column whose platform version
contains ".dbg" (Arch's ROCm OpenCL says "OpenCL 2.1 AMD-APP.dbg (3686.0)") a **note** line (3.1.1) says that this
runtime is built with extra checks and that builds without them may be a little faster (not measured).

**The same work, compiled and timed fairly (2.6).** The work, its size and every check are the same
on every back end. Four things differ between the runtimes, and SRS evens them out for this
comparison only (GPU Burnin builds, times and queues exactly as in 2.5):

- *Wave width.* A GPU runs threads in groups called waves. The Vulkan driver (RADV) builds compute
  shaders for 64 threads per wave; AMD's own compiler (ROCm / HIP, ROCm's OpenCL) builds for 32
  unless asked. On RDNA 3 and 4 a 64-wide instruction uses the whole vector unit and a 32-wide one
  half of it, so SRS asks AMD's compiler for 64-wide waves for its FP32 kernels. The column's **how
  it ran** line says "FP32 own kernels built for 64-wide waves". The option and SRS's tuned kernel
  text (a loop compiled four passes per branch, a lighter barrier on HIP) are tried independently:
  if the compiler refuses one, the other is kept, and if it refuses both the kernels are built as
  in 2.5. The line then says what was refused and what the compiler said. `SRS_GPU_WAVE=32` keeps
  the compiler's default (for comparing). FP64 kernels are not changed. CUDA through ZLUDA stays
  32 wide: ZLUDA has no such switch.
- *Waiting.* For the **launch round trip** SRS starts one empty kernel and waits until the host
  knows it has finished. Vulkan waits inside the driver. HIP, CUDA and OpenCL have no wait with a
  time limit, so SRS asks "finished?" in a loop; for the first 2 ms it asks without sleeping, so the
  row shows the launch and not SRS's own sleep. A piece of work still gets 5 s before it is given
  up (the watchdog).
- *Copying.* **Upload / Download** time a copy between system memory and video memory. On Mesa's
  Rusticl the plain OpenCL read and write calls copy on the CPU through mapped video memory, which
  is slow to read; there SRS uses a buffer in system memory and lets the GPU copy
  (`clEnqueueCopyBuffer`), as the Vulkan test does. The **how it ran** line says so.
  `SRS_CL_XFER=plain` keeps the plain calls; if the driver refuses the copy, SRS uses the plain
  calls and the line says that.
  The columns do not copy the same way. Vulkan copies from a buffer the driver keeps locked in system
  memory and times the copies with the GPU's own clock. HIP, CUDA and ROCm's OpenCL copy from ordinary
  program memory with one waiting call per copy, timed on the host clock; ROCm locks that memory again
  for every copy, and that time is part of the result. So these columns usually show a little less than
  Vulkan (on the author's PC 83 to 99 % of it), and they vary more from run to run: a busy CPU lowers them,
  not the Vulkan column. Compare these rows on a quiet PC, and over more than one run.
- *Timing.* For the kernel rows Vulkan, HIP and CUDA report how long the GPU worked (for **Upload /
  Download** see *Copying*); OpenCL does too, but only on a queue with profiling switched on. Rusticl waits for two timestamp read-backs per command on such a
  queue, which slows a run of many short kernels to about half. On Rusticl SRS therefore uses a
  plain queue and times the run on the host (first kernel queued to last kernel finished), which can
  only make a speed look lower, never higher. The line says "timed on the host".
  `SRS_CL_TIMING=events` keeps the old way there; `SRS_CL_TIMING=host` uses host timing on any
  OpenCL driver.

| Setting | Choices |
|---|---|
| GPU | the Vulkan device that names the card (Default = the first discrete GPU); the other back ends use the card at the same PCI address |
| Back ends | Vulkan, ROCm / HIP, CUDA, OpenCL (only installed ones can be ticked) |
| Seconds per test | 0.1-60, default 1 |
| Large matrices (4.1) | Off (default), 4096, 8192, Auto (by video memory); remembered. `--matrix-large off\|4096\|8192\|auto` |

**Large matrices (4.1).** Off by default, so results stay comparable with older ones. With a size, six rows run
after the 1024 rows in each column - FP32 own kernel, FP32 vendor library, FP16 own kernel, FP16 vendor library,
FP16 matrix units, and (4.2) FP16 matrix units, own kernel (Vulkan) - titled with the size that ran ("FP16 matrix multiply, vendor library, 8192 x 8192"); FP64 stays
at 1024. Auto: 8192 on a graphics card of its own with 8 GB or more, 4096 with 3 GB or more, else none (only Vulkan
says whether a card is one of its own; the **Sizes** line says what Auto chose and why). SRS climbs one doubling at a
time (1024, 2048, 4096, 8192) and tries the next size only when 8 x the time of one multiply at the size before x 1.5
stays under half a second, so no piece of GPU work gets near the 5-second watchdog (which is not changed); a cell also
needs about 6 matrices + 256 MiB in half the video memory and twice its system memory free, and 8192 is not tried when
the video memory is not known. A cell left out says "not available: not run at 8192: ..." with the reason. A back end
that rounded or capped the size says so in a **size** line. History: `large=N` and `large N: ...` (see the User Guide).

**Safety.** It asks first (the back ends, the GPU, the time, full GPU load, the overclock /
undervolt warning). HIP, CUDA and OpenCL start their runtimes only after that Yes. Work is cut
into short pieces, each with a watchdog. A GPU that hangs or stops answering ends the run: no later
back end touches that GPU again, and the tests that did not run say **not run** (the line under the
table says why). Stop works. This benchmark never changes clocks, voltages or fans.

**Healthy / typical values.** Measured by the author on one real card only. First for CUDA through
ZLUDA: a Radeon RX 9070 XT with ZLUDA (preview build, no NVRTC), 2026-10-29 - own-kernel FP32 matrix multiply 5377 GFLOPS, cuBLAS FP32 16392, cuBLAS FP16 77046, own-kernel FP64 860; cuBLAS FP64
"not available". (2026-12-11: the same cuBLAS FP16 row measured about 11,000 GFLOPS on the same card. ZLUDA 7-preview.21 and .23
pass cuBLAS's FP16 multiply to rocBLAS, which has only generic fallback kernels for gfx1201 in the installed rocBLAS 10.2 and in the
earlier 10.1 package; which ZLUDA version gave the 2026-10-29 figure is not known.) Then all back ends, 2026-11-23, same card, SRS 2.6.0, 10 s per test (Vulkan = 100%): own-kernel FP32
matrix multiply Vulkan 5888 GFLOPS, CUDA (ZLUDA) 91%, OpenCL (Rusticl) 69%, ROCm / HIP 61%, OpenCL (ROCm) 58%;
FP32 multiply-add chain Vulkan 52375, ROCm / HIP 78%, OpenCL (ROCm) 75%, Rusticl 65%, ZLUDA 40%; upload about
53 to 56 GB/s and download about 52 GB/s on every back end; launch round trip 17 to 40 µs. Other GPUs were not
measured. In general the vendor libraries are much faster than a plain kernel for matrix
multiply, and the own-kernel rows show how well each driver compiles the same simple code; a
healthy result has every row filled in and no errors.

**Unusual values and what they suggest.**
- One back end far behind the others on the same card: an old or debug runtime, or a driver that
  does not support that card well. Since 2.6 SRS's own code is less often the reason (measured on one
  Radeon RX 9070 XT: the FP32 multiply-add chain on ROCm / HIP rose from 38% to 78% of Vulkan; the own-kernel
  FP32 matrix multiply stayed near 60% there); if
  a **how it ran** line says the compiler refused the 64-wide waves, that column's FP32
  multiply-add row runs at about half of what it can reach on RDNA 3 / 4 (on the one card measured the
  own-kernel matrix multiply row hardly changed with the wave width).
- **WRONG RESULT** in a column whose **how it ran** line says 64-wide waves: run again with
  `SRS_GPU_WAVE=32` before suspecting the card. Wrong both ways: the card or its driver. Wrong only
  64 wide: the runtime's 64-wide mode (please report it), not the card.
- Upload / download on OpenCL (Rusticl) far above every other column (hundreds of GB/s): the
  driver kept the "system-memory" buffer in video memory, so the copy never left the card. Use
  `SRS_CL_XFER=plain` and please report it.
- FP32 multiply-add chain on CUDA (ZLUDA) at about half of Vulkan: expected. ZLUDA builds for
  32-wide waves, and a chain of plain multiply-adds cannot use the other half of the vector unit.
- A launch round trip that is much higher than in another run: something else was using the
  CPU. The row needs a quiet PC (it measures tens of microseconds).
- CUDA (ZLUDA) rows: since 2.3 they run from SRS's built-in kernels (PTX); the CUDA column's
  software line says "own kernels built in (PTX), no NVRTC". "not available ... the CUDA driver
  refused the built-in kernels ...": that driver or ZLUDA version does not take them, and NVRTC is not
  installed. With an NVIDIA graphics card, install NVRTC (User Guide 9.20); without one (ZLUDA) the toolkit is
  not offered and would not be used - update ZLUDA. Either way, please report the driver or ZLUDA version.
- "FP64 matrix multiply, vendor library: not available: cuBLAS on this driver does not support FP64
  matrix multiply" with ZLUDA: ZLUDA's cuBLAS has no FP64 matrix multiply (it answers "not supported",
  cuBLAS error 15). Expected, not a fault; every other CUDA row runs. A library that says "not supported"
  only for a bigger size during the run likewise marks only that row "not available".
- "not available" in the HIP rows: without libhiprtc the own kernels cannot be built, and the
  library rows need one of them for the error check, so they say "needs the runtime compiler ...
  for the error check" and are not run. The notes under the table say why each test is "not available".
- FP64 rows "not available: this OpenCL driver has no FP64 (double precision)": that OpenCL driver
  (often Mesa's Rusticl) reports no double-precision support, so the FP64 own-kernel, CLBlast and
  multiply-add rows are not tried. A kernel that does not build always shows the OpenCL error code.
- FP16 library rows "not available" on OpenCL: the driver has no `cl_khr_fp16`.

**Where Linux gets it.** Built in: all four back ends and the libraries are opened at run time
with `dlopen` (see [GPU Burnin](#gpu-burnin)); ZLUDA is recognised by marker strings in the CUDA
library file. Stored in `~/.cache/srs/bench-gpucompare.txt`; each run is added to the
[Benchmark History](#benchmark-history). Compare results only between matching SRS builds and the
same driver and runtime versions.

---
## SRS Pi  
`srs-pi` - Linux data

**In plain words.** SRS works out pi (3.14159...) to many decimal places - from 128 thousand up to
32 million - and then checks every single digit. It is a classic CPU test: the time tells you how
fast one core is at heavy number work, and a wrong digit means the computer made a mistake, which
usually points to an unstable overclock, too little voltage or bad memory.

**What you see.**

| Line | Meaning | Why it matters |
|---|---|---|
| Digits | How many decimal places were worked out (after "3."). 1 million = 1,000,000. With **SuperPi sizes** ticked, powers of two: 1M = 1,048,576, marked "(SuperPi size 1M)". | Bigger takes longer and uses more memory. |
| Method | Chudnovsky series (fast) or Gauss-Legendre / AGM (the method SuperPi uses). | Only compare runs made with the same method. |
| Threads | 1 = single-thread score. Chudnovsky can split its work over more threads; AGM always uses one. | |
| Time | Seconds from start to the last digit (the check is not counted). | Lower is faster. |
| Check | "every digit right" when the SHA-256 checksum of all the digits matches the true digits. | Anything else means a wrong result: do not trust that PC's stability. |
| Last 20 digits | The end of the result, for a quick look. | |
| Build | Compiler and CPU code level the program was built for. | Results only compare between alike builds. |

If never run, the item shows `Status Not run yet` and the command line.

**Healthy / typical values.** Ryzen 7 7800X3D, package build (generic x86-64, -O2), one thread:
128 thousand digits 0.23 s, 1 million 3.1 s, 2 million 7.7 s, 4 million 17.7 s, 8 million 39.6 s.
1 million on 4 threads: 1.4 s. Gauss-Legendre is about four times slower than Chudnovsky
(1 million: 13.2 s). A build made for this CPU (`-march=native -O3`) did 1 million in 2.1 s.

**Unusual values and what they suggest.**
- Check says "wrong": the hardware made an error. Undo the last overclock or voltage change and run
  it again; a wrong result at stock settings points to memory (run a memory tester).
- Much slower than usual: another program is busy, the CPU is hot and throttling, or a power-saving
  profile is active.
- "Not enough memory": 32 million digits needs about 1-2 GB of free RAM (more with more threads).

**Safety.** It asks before it starts, with the expected time, the threads and the memory it needs.
From 8 million digits, or with all threads, it warns that an unstable overclock or undervolt can
crash the PC under this load, and **No** is the default answer. Stop (or closing the window) ends
it at once. On the command line `sysreport-search pi` asks the same; `--yes` starts at once.

**Where Linux gets it.** Built in (no outside program): big numbers in base 10^8, multiplied with a
number-theoretic transform; Newton steps for division and square roots. The true digits' SHA-256
checksums for 128K, 1M, 2M, 4M, 8M, 16M and 32M digits are built into SRS (computed once with the
independent mpmath library). Stored in `~/.cache/srs/bench-pi.txt`; each run is added to the
[Benchmark History](#benchmark-history).

**Background.** SuperPi (1995) made "pi to 1 million digits" a famous overclocking test. SRS Pi is
SRS's own program with its own name and timings; its times are **not** SuperPi times. SuperPi's
"1M" is 2^20 = 1,048,576 digits; SRS's 1 million is exactly 1,000,000. Tick **SuperPi sizes** to
work out the same digit counts SuperPi does (16K = 16,384 up to 32M = 33,554,432), so at least the
amount of work matches; each of these sizes has its own built-in checksum too. 1M = 1,048,576 digits
took 4.2 s on one thread on the 7800X3D (a little more than 5% over 1,000,000 digits, because the
multiplications step up to the next power-of-two size).

---
## Crypto Benchmark  
`crypto-bench` - Linux data

**In plain words.** How fast the CPU can encrypt data (AES-128, used by disk encryption, VPNs and
HTTPS) and make fingerprints of data (SHA-256, used by package checks, backups and git). Each is
measured twice: with the CPU's own crypto instructions (AES-NI, SHA-NI) and in plain C without
them, so you can see how much the hardware helps.

**What you see.** A table in MB/s (1 MB = 1,000,000 bytes) with one column for one thread and one
for the chosen number of threads (default: all), and a Check line.

| Row | Meaning |
|---|---|
| AES-128-CTR, AES-NI | AES-128 in counter mode using the AES instructions, eight blocks at a time. |
| AES-128-CTR, plain C | The same work with lookup tables in ordinary C code. |
| SHA-256, SHA-NI | SHA-256 using the SHA extensions. |
| SHA-256, plain C | SHA-256 in ordinary C code. |

A row says "not available on this CPU" when the CPU lacks those instructions.

**Healthy / typical values.** Ryzen 7 7800X3D, one thread: AES-NI about 15,000 MB/s, plain C about
180 MB/s; SHA-NI about 2,100 MB/s, plain C about 430 MB/s. With four threads the numbers grow about
four times. For comparison, `openssl speed` on the same core: AES-128-CTR about 12,600 MB/s,
SHA-256 about 2,400 MB/s.

**Unusual values and what they suggest.** Check not "pass": the CPU gave a wrong answer - treat it
like a failed stability test. AES-NI rows missing on a modern CPU: the instructions may be
switched off in the BIOS or hidden by a virtual machine.

**Safety.** It asks before it starts. With all threads (the default) every CPU thread is 100% busy,
so it warns about unstable overclocks and **No** is the default answer. On the command line
`sysreport-search crypto` asks the same; `--yes` starts at once.

**Where Linux gets it.** Built in, written from the standards FIPS 197 (AES) and FIPS 180-4
(SHA-256). Before every run the official test vectors are checked, and the hardware results are
compared with the plain C results. Stored in `~/.cache/srs/bench-crypto.txt`. Runs about
8 seconds at the default of 1 second per measurement.

---
## Prime Sieve  
`prime-sieve` - Linux data

**In plain words.** Counts all the prime numbers up to a limit (100 million to 100 billion) and
checks the count against the known answer. It is simple integer and cache work that splits well
over many threads.

**What you see.** Limit, Threads, Time, Speed (million numbers per second), Primes found, and a
Check line ("right" when the count matches the known value, for example 455,052,511 primes below
10 billion).

**Healthy / typical values.** Ryzen 7 7800X3D, up to 10 billion: 4.5 s on one thread, 1.15 s on
four threads. The specialised `primesieve` program does the one-thread run in 0.75 s: SRS uses a
plain, easy-to-read sieve, so compare SRS with SRS.

**Safety.** It asks before it starts. From 10 billion, or with all threads (the defaults), it warns
about unstable overclocks and **No** is the default answer. Stop ends it at once. On the command
line `sysreport-search prime` asks the same; `--yes` starts at once.

**Where Linux gets it.** Built in: a segmented sieve of Eratosthenes over the odd numbers, in
128 KB pieces that fit in the L2 cache, shared between threads. Stored in
`~/.cache/srs/bench-prime.txt`.

---
## Benchmark History  
`bench-history` - Linux data

**In plain words.** A list of every benchmark run - CPU Benchmark and CPU IPI Delay since 4.2.2, and SRS Pi,
Crypto, Prime Sieve, the memory, storage, network and GPU tests - newest first, so you can
compare before and after a change (BIOS setting, kernel, cooler).

**What you see.** When, Test, Settings (digits, threads, method), Result, Build, and (4.3) **Other programs** (how
much of the whole CPU other programs used during the run, and the busiest one with its share of one core, for example
"6 % of the CPU, amiberry 58 % of one core"; **BUSY:** in orange when another program was busy enough to lower the result;
`-` for runs before 4.3). Results in red were wrong. The run conditions (4.3) are shown where they change: a line
`Run conditions: EPP performance, boost off, CPU clock range 426-4200 MHz, ...` under the newest run and under each run
whose conditions differ from the run before it (a run without its own line ran under those of the nearest line below
it); the warning under every run that one lowered. Below the history table: **Newest run of each test, compared with
earlier runs** (Test, Options, Row, Value, vs last, vs best), read from `~/.cache/srs/bench-rows.tsv`, with each test's
"conditions differed" note, named (`prime: conditions differed: ...`). `[bench-history:json]` gives that part as JSON
(see the [CLI reference](../CLI-REFERENCE.md#bench-history-as-json-43)).

**Where Linux gets it.** `~/.cache/srs/bench-history.tsv`, a tab-separated text file (one line per
run) that any spreadsheet opens. Only compare lines with the same settings and the same Build: a
package built for every x86-64 CPU can be much slower than one built for this CPU. Its columns (4.3: eleven): time, test,
settings, result, build, `other_cpu_pct` (the other programs' share of the whole CPU, a whole number), `busiest` (the
busiest other program), `busiest_core_pct` (its share of one core; both shares rounded down, so a stored 10 or 50 always
means the result had the busy warning), `mem_mts` (a Cache & Memory run's memory speed in MT/s), `mb_bytes` (the bytes
in one "MB" of that run's result: `1000000`, or `1048576` with `--mib`; Cache & Memory uses both to find "your usual"),
`conditions` (the run conditions as one token, such as
`gov=performance;epp=performance;boost=1;min=426;max=5053;hwmax=5053;tuned=cachyos-gaming;sched=scx_lavd;thp=always;io=-`).
`-` = not measured or not known; no field is ever empty. An older file (five columns, from before 4.3) is still read
(missing columns = `-`) and added to as it is. On an Intel PC with the turbo switch the `conditions` token ends in
`;intel=1`. The settings of Storage Benchmark and the SLC cache test are `drive=<model> dev=<kernel name> fs=...`:
`dev=` (such as `dev=nvme1n1`) keeps two drives of the same model apart; a drive the kernel renames after a restart
starts a fresh comparison, and a file system on more than one drive has `devices=N` and no `dev=`. Cache & Memory's settings gain `mw=stream` / `mem=<N>MiB` only
when not the default, a run on one CCD ends its settings with ` ccd=0` / ` ccd=1`, and a result with a RAM value that
was not valid ends with `RAM-NOT-VALID`.

Since 4.3 each run also adds its rows to `~/.cache/srs/bench-rows.tsv` (time, test, options, flavour, boot_id, busy, row,
value, dir, cond), which the "vs last" / "vs best" columns read. The options are the run's settings minus `full=` and
`max=` (they change from run to run on their own), with a decimal comma read as a point (the window writes numbers the
way your language does, the command line always with a point). `cond` is the run conditions the run was made under
(governor, EPP, boost, clock range, tuned profile, sched_ext scheduler, THP, I/O scheduler), `-` when not known. The
comparison uses `cond` only for its "conditions
differed" note, never to decide which runs match. The file is only ever added to. Old `bench-history.tsv` lines stay as
they are and are used as "older run" when no newer run matches: they match on the test, the row, their settings (the same
way) and the build flavour from their Build column. A run limited to one CCD is compared only with earlier runs on the
same CCD; runs from before 4.3 are never used for it, so its first comparison appears with the second run on that CCD.
The "within normal variation" band of a row is +/- 3 % until it has 5 earlier runs where no other program was busy; from
then on it is three times the row's usual run-to-run spread over the last 20 of those runs (the median absolute
deviation x 1.4826, as a percentage of the median: about how far a typical run lands from your middle result), and
never less than +/- 1 %.

**Row names in `bench-rows.tsv`.** The saved names are the keys in the file, in this item's view and in its JSON; the
result's own table shows each row in the result's words instead. "Higher" = higher is better (dir 1), "lower" = lower is
better (dir -1). A row that was not measured (0) is never saved, and no row of a Stopped run, a WRONG test or a failed
self-test is saved.

| Test | Row names | Unit | Better | Older (pre-4.3) rows from bench-history.tsv |
|---|---|---|---|---|
| `crypto` | `aes-hw 1 thread`, `aes-hw all threads`, and the same for `aes-c`, `sha-hw`, `sha-c` | MB/s | higher | yes |
| `compute` | `<id> 1 thread`, `<id> all threads` for `sgemm`, `dgemm`, `fma-sp`, `fma-dp`, `fft-sp`, `fft-dp`, `nbody`, `mandelbrot`, `raytrace` | GFLOPS (`mandelbrot`, `raytrace`: Mpixels/s) | higher | yes |
| `cachemem` | `mem read`, `mem write`, `mem copy`, `mem latency`, and the same for `L1`, `L2`, `L3` | read / write / copy: MB/s (a MiB/s run is converted); latency: ns | read / write / copy higher, latency lower | the four latency rows only (`L1 latency`, `L2 latency`, `L3 latency`, `mem latency`): a line from before 4.3 does not record whether its speeds were MB/s or MiB/s, so read / write / copy are first compared at the second 4.3 run |
| `benchmark-ac`, `-as`, `-dd`, `-dw`, `-ec`, `-ep`, `-lc`, `-lp`, `-pc`, `-pp` | `total DMIPS`, `total MWIPS` | DMIPS, MWIPS | higher | yes (a `(partial)` line is skipped) |
| `pi` | `time` | s | lower | yes |
| `os-latency` | `getpid`, `sw-thr-same`, `sw-thr-diff`, `thread`, `fork`, `spawn`, `futex-diff`, `tick1ms p99`, `fault4k`, `fault2m`, `create` | ns (the median; `tick1ms p99`: the 99th percentile) | lower | yes |
| `ipi-delay` | `sibling avg`, `cross-core avg` | ns | lower | no |
| `latency` (Memory Latency; options `largest=<bytes>`) | `<N> KiB 4K pages`, `<N> KiB 2M pages` for each block size | ns | lower | no |
| `prime` | `time` | s | lower | no |
| `storage` | `seq read`, `seq write`, `4K queued read`, `4K queued write`, `4K Q1T1 read`, `4K Q1T1 write` | MB/s | higher | no |
| `storage-slc` | `cache size`, `cache speed`, `after cache speed` (only when the drop was found) | GB; MB/s | higher | no |
| `net` | `loopback TCP 1 stream`, `loopback TCP streams`, `loopback UDP`, `download 1 stream`, `download streams`, `upload 1 stream`, `upload streams` | Mbit/s | higher | no |
| `net` | `loopback TCP round trip`, `loopback UDP round trip`, `connect`, `DNS first lookup` | ms | lower | no |
| `gpu` | `fp32`, `fp16`, `fp64`, `fp16s` (GFLOPS), `int32` (GIOPS), `read`, `write`, `copy`, `upload`, `download` (GB/s); `latency` (µs) | as listed | higher; `latency` lower | no |
| `gpuburn` (a PASS only) | `GFLOPS` (the compute load) or `VRAM bandwidth` (the VRAM load's probe) | GFLOPS; GB/s | higher | no |
| `gpucompare` | `<column> gemm32`, `<column> fma32`, `<column> fma16`, `<column> gemm16lib`, `<column> gemm16mx`, `<column> gemm16ownmx`, the `large ...` rows with large matrices (GFLOPS), `<column> copy` (GB/s); `<column> latency` (µs) | as listed | higher; `latency` lower | no |
| `work-compress` | `<codec>-c <k>`, `<codec>-d <k>` (zlib-1, zlib-6, zlib-9, zstd-1, zstd-3, zstd-19, lz4, xz-1, xz-6; k = `1 thread` or `all threads`) | MB/s | higher | no |
| `work-sort`, `work-hash`, `work-text`, `work-interp` | `<id> 1 thread`, `<id> all threads` | Mkeys/s, GB/s, GB/s, Mops/s | higher | no |
| `efficiency` (CPU Checks > Efficiency; options `seconds=<S> threads=<N>`) | `work per joule` | passes per joule | higher | no |

**CPU Benchmark and CPU IPI Delay (4.2.2).** A CPU Benchmark run adds one line (the test is named after
the mode, such as `benchmark-ac`; settings: mode, seconds, number of CPUs measured) with the DMIPS and
MWIPS totals and the lowest and highest CPU; a kind the run did not measure is left out, never shown as 0.
A CPU IPI Delay run adds a line with the smallest, average and largest delay in ns for sibling threads
(two threads of one core) and for different cores: a PC without SMT says `sibling n/a`, and a run that
measured only sibling pairs says `cross-core n/a`. A CPU Benchmark you Stop is marked `(partial)`; a
benchmark Stopped before it measured any CPU, a Stopped IPI Delay and an IPI Delay on a single CPU add no line.

---
## Lookup  
`lookup` - Linux data

**In plain words.** It lists the name databases SRS uses to turn ID numbers into names (PCI, USB,
monitor maker and network card maker), with their dates and versions. It also shows the SRS program
itself.

**What you see.**

| Column | Meaning | Why it matters |
|---|---|---|
| Description | What the file is for: PCI Device Names, USB Device Names, PNP / Monitor Names, MAC Vendor Names, SRS Program, SRS Kernel Driver. | |
| File Specification | Full path of the file, for example `/usr/share/hwdata/pci.ids`. | Where to look if names are missing. |
| Current Identification | "Date ... Version ... (N)". N is the number of record lines in the file. When the file has no version line, the file size in bytes is shown instead, and Date is `?`. For SRS Program it is the SRS version. | An old file means new hardware shows as "Unknown". |
| Code Page | Text encoding (UTF-8). | |
| WEB Download Location | Where the newest copy of each file is published. | |

Since 2.4 the PCI, USB and PNP rows show the copy SRS really uses: the one **Update hardware lists**
(Tools page, or `sysreport-search update-lists`) downloaded into `~/.local/share/srs/lists`, or the
system's, whichever is newer (by the list's own version; by entry count for `pnp.ids`). The WEB Download
Location is where Update hardware lists fetches it. Under the table a note says the page itself never
downloads (SIV's WEB UPD / Latest are not reproduced): Update hardware lists is the one way, and only when
you ask. The SRS Kernel Driver
row says `none`: SRS loads no kernel driver of its own, and root-only data comes from srs-root.

**Healthy / typical values.** On the author's PC (an example from SRS 2.6.0): pci.ids Version 2026.10.01 (42452 records),
usb.ids Version 2026.06.26 (25615), pnp.ids 63479 bytes, oui.txt 6321491 bytes. SRS Program
`/usr/bin/sysreport-search`, V2.6.0.

**Unusual values and what they suggest.**
- `not found`: the hwdata package is missing. Install `hwdata` (Arch) or `hwdata` / `pciutils` /
  `usbutils` (other distros).
- A pci.ids or usb.ids date more than a year old with very new hardware: run **Update hardware lists**
  (Tools page), or update the hwdata package, to get names for new devices.

**Where Linux gets it.** `/usr/share/hwdata/pci.ids`, `usb.ids`, `pnp.ids` and `oui.txt`, or the newer
copies in `~/.local/share/srs/lists`, plus `/proc/self/exe` for the program path.

---
## Ping  
`ping` - Linux data

**In plain words.** It sends three small test packets to your router (the default gateway) and shows
whether they came back and how fast. In SIV this is a Windows ping. SRS uses the Linux `ping` tool.

**What you see.**
- `Target` - the IPv4 default gateway, read from the routing table.
- The normal `ping` output: one line per reply with `icmp_seq` (packet number), `ttl` (time to live,
  how many more router hops the reply could have made) and `time` (round trip in ms).
- The summary: packets sent and received, `% packet loss`, and `rtt min/avg/max/mdev` (fastest,
  average, slowest, and how much the times vary).
- Error lines in red when the ping fails, `No IPv4 default gateway` when there is no route out, or
  `ping not available` when the tool is missing.

**Healthy / typical values.** On the author's wired PC, pinging a home router (for example
192.0.2.1): 3 sent, 3 received, 0% loss, average about 0.3 ms. Wired links to a router are usually
below 1 ms. Wi-Fi is usually 1-10 ms.

**Unusual values and what they suggest.**
- Any packet loss to your own router: a bad cable or port, weak Wi-Fi, or an overloaded router.
- Times of tens of ms on a wired link: the router is busy, or the link fell back to a slow speed.
- 100 % loss but the internet works: the router is set to ignore ping. That is harmless.

**Where Linux gets it.** `/proc/net/route` for the gateway, then `ping -c 3 -i 0.2 -W 1 <gateway>`.

---
## Configuration Find  
`reg-find` - Linux data

**In plain words.** SIV searches the Windows Registry. Linux keeps its settings in text files
instead, so SRS searches the text files in `/etc` (system settings) and `~/.config` (your own
settings) for a word or pattern.

**What you see.**
- With no pattern: `Usage reg-find:PATTERN (regex; searches /etc and ~/.config text files)`.
- With a pattern: one line per hit, `path:line-number` followed by the matching line.
- At the end: `N Matches`, `N Matches (limit 200)` when it stopped at 200 hits, or `No Matches for
  PATTERN`. A broken pattern gives `Match String [...] is Invalid:` and the reason.

Run it from a report with `-save=[reg-find:PATTERN]`. Example: `-save=[reg-find:HandleLidSwitch]`
finds where lid-close behaviour is set.

**Healthy / typical values.** On the author's PC, `^HandleLidSwitch` gives `No Matches`, because the
setting only appears commented out (`#HandleLidSwitch=...`) in `/etc/systemd/logind.conf`. Leave out
the `^` to see commented lines too.

**Unusual values and what they suggest.** Fewer hits than expected: some files under `/etc` can only
be read by root and are skipped without a message. Use `sudo grep` for those.

**Where Linux gets it.** A walk of `/etc` and `~/.config`, up to 4 folders deep. Only regular files
up to 256 KB. Files whose name contains "shadow" (password hashes) are skipped.
Case is ignored.

**Background.** A regex (regular expression) is a search pattern. `.` means any character, `^` means
"start of line", `a|b` means "a or b".

---
## Device ID Lookup  
`id-lookup` - Linux data

**In plain words.** Type a device's ID numbers and SRS tells you the maker and the device name, from
the same databases Linux uses.

**What you see.**
- With no ID: `Usage id-lookup:VVVV:DDDD[:SSSS:ssss][:RR] or id-lookup:usb:VVVV:PPPP`.
- A list of keys, from the most exact to the least exact. Each key shows its database entry, or
  `(no entry)`. A `<` marks the key that matched.
- `Vendor` - the maker of the chip (from VVVV).
- `Subsystem` - the maker of the card or board (from SSSS). Only shown for 4-part PCI IDs.
- `Stock` - the plain chip name (VVVV:DDDD), as the chip maker names it.
- `Resolved` - the best name found (the `<` row), or `No Matches`.
- Errors: `bad ID ... expected VVVV[:DDDD[:SSSS:ssss]][:RR]` when the format is wrong, or `cannot
  find the .ids file`.

ID parts: VVVV = vendor, DDDD = device, SSSS:ssss = subsystem vendor and subsystem device (the card
maker's own ID), RR = revision. All are hexadecimal. For USB: VVVV = vendor, PPPP = product.

The GUI window (Menu -> Device ID Lookup..., or Ctrl+L) adds a PCI / USB choice and a three-way
mode box. **Tree** does a fast binary search of a sorted table. **Scan** reads the .ids file from top
to bottom. **Info** asks the system device database (systemd-hwdb) instead. A footer shows the
number of records and the load and lookup times.

**Healthy / typical values.** On the author's PC, `1002:7550:1EAE:8811:C0` (the graphics card) gives
no entry for the three exact keys and matches `1002:7550` = "Navi 48 [Radeon RX 9070/9070 XT/9070
GRE]". Vendor = Advanced Micro Devices, Inc. [AMD/ATI], Subsystem = XFX Limited. `usb:1d6b:0002`
resolves to "2.0 root hub" by the Linux Foundation.

**Unusual values and what they suggest.** Only the vendor matches, or nothing at all: the device is
newer than your pci.ids / usb.ids file (see [Lookup](#lookup)), or the ID was typed wrongly. Info mode
can sometimes still name it, because systemd-hwdb is updated separately.

**Where Linux gets it.** `/usr/share/hwdata/pci.ids` and `usb.ids`. Info mode uses systemd-hwdb.

**Background.** Every PCI and USB device reports a vendor ID and a device ID. These are the numbers
Linux uses to choose a driver. The name is only a label from a community-kept list.

---
## Find  
`find` - Linux data

**In plain words.** It searches your newest saved system report (made by srs-sysreport) for a word or
pattern and shows every matching line, grouped by section file.

**What you see.**
- With no pattern: `Usage find:PATTERN (regex over the newest ~/sysreports report)`.
- `Searching <report folder> for "PATTERN"`.
- For each file with hits: `== file - N Matches`, then each hit as `line-number: text`, with the
  matching part highlighted.
- `N Matches in X of Y sections`, or `No Matches for PATTERN`.
- `No report found under ~/sysreports - run srs-sysreport first` when there is no report yet.

From a report (`-save=[find:PATTERN]`) the search is case-sensitive and shows up to 20 hits per file.
The GUI window (Menu -> Find in Report..., or Ctrl+F) adds: Ignore case, Literal (search for the exact
text, not a regex), Highlight Matches, Max (hits shown per file, then "... N more (raise Max)"),
Report (which report folder; Browse... and Latest buttons), Next / Prev buttons and F3 / Shift+F3 to
jump between hits, Colour (the highlight colour), and Lookup (opens Device ID Lookup).

**Healthy / typical values.** On the author's PC, `find:Tctl` found 1 match in `sensors.txt` (line 7,
`Tctl: +59.6°C`), "1 Matches in 1 of 16 sections".

**Unusual values and what they suggest.** The report folder date is old: the search only looks at the
newest `sysreport-*` folder. Run srs-sysreport again for fresh data, or pick a folder with Browse.

**Where Linux gets it.** The newest `~/sysreports/sysreport-*` folder: every `.txt` and `.html` file
except `index.html`.

---
## ALL Devices  
`all-dev` - Linux data

**In plain words.** Every PCI and USB device in the PC, each one turned from its ID numbers into a
maker and device name. Devices the name lists do not know are marked.

**What you see.** One block per bus, PCI first, then USB.
- Block header: `[PCI] 54 devices, 42,228 records /usr/share/hwdata/pci.ids` - how many devices
  were found, how many entries the name list has, and which file was used.

| Column | Meaning | Why it matters |
|---|---|---|
| Slot | PCI address (domain:bus:device.function, e.g. `0000:03:00.0`) or USB port path (e.g. `1-2.4`, or `usb1` for a root hub). | Where the device sits. |
| ID | The full ID: PCI `vendor:device:subvendor:subdevice:revision`, USB `vendor:product`. | The numbers to search for online. |
| Matched | The most exact part of the ID that has a name in the list, or `-`. | Shows how well the device is known. |
| Vendor | The chip maker, or `Unknown Vendor`. | |
| Resolved | The device name. `Unknown Device` (red) when only the vendor is known. `[subsystem: ...]` is added when the card maker is known but the exact card is not in the list. | |

At the end: `N device(s) resolved only to vendor or not at all`. Use `all-dev:pci` or `all-dev:usb`
to show one bus only.

**Healthy / typical values.** On the author's PC: 54 PCI devices, all named. For example
`0000:03:00.0` = Navi 48 [Radeon RX 9070/9070 XT/9070 GRE] [subsystem: XFX Limited], and the Samsung
SSD 980 PRO matched on all four ID parts. 40 USB devices, with 16 known only by vendor or not at all.
That is common for USB: many hubs, receivers and controllers are simply not in usb.ids.

**Unusual values and what they suggest.**
- Many PCI devices "Unknown Device": your pci.ids is old (see [Lookup](#lookup)).
- A device you expect is missing from the list: it is switched off in the BIOS, not seated, or (for
  USB) not powered or not detected. Check `dmesg` for errors.

**Where Linux gets it.** PCI devices from `/sys/bus/pci/devices`, USB devices from
`/sys/bus/usb/devices`, names from `/usr/share/hwdata/pci.ids` and `usb.ids`.

---
## Stress & Burnin (CPU and GPU)  
`burnin` - Linux data

**In plain words.** A stress test (2.3.1: CPU Burnin, CPU Stress and GPU Burnin in one): it makes the
CPUs you choose 100 % busy for a set time (**Timed**, Pass or Fail) or until Stop (**Until Stop**), and
can load the graphics card at the same time with the built-in **GPU Burnin** (its own time, or **Sync to
CPU stress time**) or a **Custom GPU command**. Use it to check that a new build, cooler, overclock or
undervolt is stable. Use at your own risk: the first Start asks you to agree to the load test terms
(user guide 9.0). The saved item only shows the current state and sensor readings. It never starts a run.

**What you see in a report.**

| Field | Meaning |
|---|---|
| State | `Running`, or `Idle (start it from Benchmarks & Stress > Stress & Burnin)`. |
| Worker threads | How many CPUs can get a worker thread ("16 CPUs available"). |
| Hottest CPU sensor | The hottest CPU temperature right now, with chip and label (k10temp, coretemp or zenpower). |
| Hottest SIO sensor | The hottest motherboard Super I/O sensor right now. |
| GPU | Graphics card load %, temperature (junction if available) and core clock. |
| Command line | `srs-gui burn [--threads N \| --cpus 0,2] [--seconds S] [--mode same\|swap] [--limit C] [--accept-high-limit]`. |
| Safety note | Never auto-starts; stops at the temperature limit (default 90 C) and the time cap. |

**What you see in Stress & Burnin** (the Benchmarks & Stress page's first tab; Classic View: Menu -> Benchmarks & Stress -> Stress & Burnin (CPU / GPU)...). The CPU part:
- Settings: Burn Time (0-750, in minutes, or in hours if "Hours" is ticked; default 15 minutes),
  Cool Time (0-900 seconds idle between burns, default 60), Cycles (1-99 burn/cool rounds, default 1),
  Temperature limit °C (50-110, default 90, remembered; over 100 only after a one-time question, see
  below), **Same CPU (Whetstone)** or **Swap CPU (affinity
  test)**, the GPU part (GPU Burnin (built-in) with Time and Sync to CPU stress time, GPU options; or a Custom GPU command), and one tick box per CPU with Select All / Deselect All.
  Start asks for confirmation first. The folded **GPU options** line shows what it holds (2.4), for
  example "GPU options: Auto (Vulkan), FP32, stop at 100 °C", so the GPU's own stop limit is never hidden.
- **Stop limits over 100 °C (2.4).** Both the CPU and the GPU limit go up to 110 °C. The first time
  either is set above 100, SRS asks once: "Stop limits over 100 °C: at your own risk" - above 100 °C
  many processors and graphics cards are already at or near their own maximum (often 89-110 °C), they
  slow themselves down, and with poor cooling, worn thermal paste or an overclock a fault becomes more
  likely; the chip's own protection stays on and this test never changes clocks, voltages or fans. **Yes, I
  accept the risk** is remembered (`Accepted High Temperature Limits` in `SRSDEF.ini`); **No** puts
  both limits back to 100. A limit over 100 in `SRSDEF.ini` without that yes loads as 100. On the
  command line `burn` and `gpu-burn` refuse a `--limit` over 100 unless `--accept-high-limit` is given.
- Status line: Idle / Burning / Cooling / Pass / Fail / Stopped, with Elapsed and Remaining time
  (hh:mm:ss) and the reason text (for example "Pass - Finished").
- A sensor table with 7 rows (CPU Load, CPU Frequency, Hottest Core Temp, Hottest SIO Sensor Temp,
  GPU Load, GPU Temp, GPU Frequency) and 4 columns: **Current**, **Overall Average** (since start),
  **Rolling Average** (recent values count most) and **Maximum**.
- A thread table:

| Column | Meaning |
|---|---|
| Thread | Worker number. |
| CPU | The CPU this worker was pinned to. |
| On CPU | The CPU it actually ran on during its last pass. |
| User / Kernel | How busy that CPU was with program work / kernel work, in %. |
| Clock | That CPU's current clock in MHz. |
| Whetstone | Score of the last pass, in MWIPS. |
| Average / Min / Max | Average, lowest and highest pass score so far. |
| Affinity | `ok`, `FAIL` (red), or `-` before the first pass ends. |

- A graph of the last 10 minutes: green CPU load %, red hottest core °C, orange SIO °C, blue GPU °C,
  on a 0-100 scale.

**Pass and Fail.**
- **Fail** - the hottest CPU sensor reached the temperature limit ("Fail - k10temp Tctl 90.0 C
  reached the 90 C limit"), or a worker ran on the wrong CPU ("Fail - a worker thread ran on the
  wrong CPU (affinity / APIC check)"). The run stops at once.
- **Pass** - all cycles finished ("Pass - Finished"), or the overall time cap was reached.
- **Stopped** - you pressed Stop or closed the window.
- Command line `srs-gui burn`: exit code 0 = Pass, 1 = Fail, 130 = Stopped (Ctrl+C). It prints one
  status line per second and a thread table at the end. It also accepts `--cool S` and `--cycles N`.

**Saved results.** When a run ends (Pass, Fail or Stopped), SRS saves the window's summary - the
status, the sensor table and the thread table, the same text the Copy button gives - to
`~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt` (date and time the run ended), and the status line says
where. Each run gets its own file, so you can compare runs before and after a change, for example
with `diff` or `meld`. The command line `burn` saves its summary the same way. SRS never deletes
these files; remove old ones by hand when you no longer need them.

**Affinity ok / FAIL.** After every pass each worker checks two things: (1) Linux says it is running
on the CPU it was pinned to (`sched_getcpu`), and (2) the CPU's own ID number (APIC ID, read with the
CPUID instruction) matches the one `/proc/cpuinfo` lists for that CPU. `ok` means both matched every
time. `FAIL` means the thread was found somewhere else at least once. That should never happen, so it
points to a scheduler problem, a CPU that went offline, or a firmware or topology fault. In **Swap**
mode each worker moves to the next selected CPU before every pass. That tests that moving threads
between cores works.

**Healthy / typical values.** On the author's 7800X3D at idle: Tctl 56.0°C, nct6799 CPUTIN 30.0°C,
GPU 5 % load, 29.0°C, 1725 MHz. Under a full all-core load, a 7800X3D usually settles around
80-89°C. It is designed to hold near its 89°C limit (its Tjmax), so on this chip the default 90°C cut-off never triggers: the CPU slows itself down first. If you want the Fail cut-off to act, set the limit a few degrees below your own CPU's Tjmax. A good run shows steady Whetstone scores per
thread (Min close to Max), all Affinity `ok`, and Pass.

**Unusual values and what they suggest.**
- Fail on temperature within a few minutes: cooler not seated well, pump not running, or not enough
  case airflow.
- Min far below Max on some threads: the CPU is throttling (heat or power limit). Watch CPU
  Frequency drop at the same time.
- A sudden reboot or freeze during the burn: the system is not stable. Undo the latest overclock,
  undervolt or memory change.
- Hottest SIO sensor reading very high (80°C or more) with a cool case: usually a disconnected
  sensor input. SRS already ignores AUXTIN, PECI, TSI and PCH inputs. You can turn a real one back on
  with `SIO Sensors=chip:LABEL` in `~/.config/srs/SRSDEF.ini`.

**Where Linux gets it.** Load: built-in Whetstone in one pinned thread per CPU. Sensors:
`/proc/stat` (load), `/sys/devices/system/cpu/cpuN/cpufreq/scaling_cur_freq` (clock),
`/sys/class/hwmon` (CPU and Super I/O temperatures), `/sys/class/drm/cardN/device` (`gpu_busy_percent`,
`pp_dpm_sclk`, hwmon temperature). The GPU load command's output goes to `~/.cache/srs/gpu-load.log`.
Finished runs are saved to `~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt`.

**Background.** Tctl is AMD's "control temperature". It is the value the CPU uses for fan control and
throttling. A Super I/O (SIO) chip is the motherboard chip that reads fan speeds, voltages and board
temperatures. A burn-in finds weak cooling and unstable settings now, at your desk, instead of in the
middle of a game or a long job.

---
## Core Cycler  
`core-cycler` - Linux data

**In plain words.** A test for one CPU core at a time (new in 3.2). Each core in turn runs checked loads while the
rest of the CPU stays idle, and the table says which core passed and which failed. Use it after changing AMD's
**Curve Optimizer** (CO) per core, or any other per-core voltage setting: a core that is not stable at its setting
usually fails when it runs alone at its highest boost clock, which an all-core load never reaches. The Core Cycler
tests and reads each core's CO from the CPU (read only) - it changes no CPU setting (finding each core's best CO is the
separate [CO Search](#co-search), new in 4.0). Use at your own risk: the first Start
asks you to agree to the load test terms (user guide 9.0). The saved item shows the last run's table. It never
starts a run. How to use it, step by step: [User Guide 9.24](../USER-GUIDE.md#924-core-cycler).

**What you see in a report.** Not run yet: `Status Not run yet`, where to run it
(`Benchmarks & Stress > Core Cycler`) and the command line. After a run, the same text as the tab's **Copy
report**: the preset with its seconds per load, the Threads choice and the loads, the CO line of the run's start
(for example `CO (read from the CPU): all-core -25`, or why it was not read; after Resume also `At Resume: CO (read from
the CPU): ...` - the CO the cores still to run run at - and `CO changed since the run began: core 2 -25 -> -22.` when a
recorded value changed), the status line, the table,
the machine-check lines and the verdict. When the run was cut short (a crash, or SRS ended without Stop being pressed) a note
says how to resume it. A grey "Interrupts: ..." line under a core (4.3): that core also handled most of one device's
interrupts during its turn (more than half of them, and at least 1,000 a second; it names the device when the PC has
several of its kind); informational, see the [User Guide 9.24](../USER-GUIDE.md#924-core-cycler). It is kept with
its core in the run record (Resume and another SRS window show it); in the tab it is the row's tooltip. When identifiers
are hidden (**Copy report**, the saved summary and `sysreport-search cycle` unless `--no-redact`; 4.3), a network device
named after its MAC address keeps only the maker's half.

| Column | Meaning |
|---|---|
| Core | The core's number: the physical cores counted from 0 in package, die and core order. On a CPU with two CCDs or with disabled cores, compare the numbering with your BIOS's per-core list before you change a value (SRS was tested on made-up cores only). |
| CPUs | The Linux CPU numbers of that core's threads (for example `3,11` on an 8-core CPU with SMT). |
| CO | The core's Curve Optimizer value its result was tested at (the run's start, or the reading at Resume for a turn after it), read from the CPU (for example `-25`; the value in effect, which a tool that sets the CO at boot - ZenSMU, ZenTune, ryzenadj - can make differ from the BIOS's), or why not: `needs the ryzen_smu driver`, `needs the SRS GPU service`, `not read on this CPU yet` (SRS reads it only on Zen 4 Raphael, checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD): it read -25 while -25 was applied and -10 after the BIOS was set to -10), `could not be read reliably` (another SMU program, such as ZenTune, was busy: two passes did not agree in 3 tries), `not read` (anything else - for example `the SMU did not answer this read message (0xD5)`; a run recorded before 3.2's CO read). After Resume a core still to run shows the CO read at Resume, a finished core the one it ran at. |
| Result | `Pass` (green), `FAIL` (red), `testing...`, `waiting`, `not tested` (also the core being tested when Stop was pressed during its first pass; in a later Overnight round it keeps its Pass), `Skipped`, `interrupted` for the core a cut-short run was on (a crash, or SRS ended without Stop being pressed), or `testing (another SRS window)` while the run is going there. |
| Failed load / after | The load and the time into it when the core failed, and why: `wrong result`, `load stopped responding`, `machine-check error`, `machine-check error before its turn`, `error reported after its turn`, `crash` or `SRS itself stopped twice while this core was tested`. While a core runs: the load and the seconds left. |
| Errors (MCE) | Machine-check errors the kernel logged for that core's CPUs during the run; `(late)` when one came after its turn; `not checked` when the kernel log could not be read (never 0 then). |
| Top clock | The highest clock (`scaling_cur_freq`) of its loaded CPUs during its turns. |
| Max temp | The highest CPU temperature (k10temp Tctl / Tccd) during its turns; `-` when it cannot be read. |

Under the table: `Errors not tied to a core (shared parts such as the L3 cache or the memory controller): N`,
`Errors on cores not in this run: N` when there are any, or `Machine-check errors not checked: ...` with the reason
(for example `the kernel log cannot be read by this user (dmesg_restrict)`), and `Some kernel log lines were lost
...` when the kernel log overran while SRS read it. Then the **Verdict**: `every tested core passed at its present
CO.`, or `core 2 failed at CO -25 under AVX-512 (wrong result) - raise its CO (less negative), e.g. by 3, and test
again.` (the CO it had when the run started; `cores 2, 5 failed at CO -25` for several), with
a note when the errors were not checked, kernel log lines were lost, machine-check errors could not be tied to a core
(or came from cores not in this run), or the wait for late errors was cut short, or a core was skipped, or the run was resumed after a crash or a stop, or ended with Stop - such a pass is orange in the tab, green
only without any of these. A run that is not over never shows
a pass: `not yet - the run is still going.` (or `... going in another SRS window.`), and for a cut-short run what
Resume does next: `core 2: the PC went down during its turn - probably not stable; Resume marks it failed.` or `core
2 was not finished; Resume tests it again.`.

**What you see in the tab** (Benchmarks & Stress, after SRS Burner). The CPU's name with its cores and threads, the
CO line (read when the tab opens, at Start and at Resume: `CO (read from the CPU): all-core -25` or `... per core, -25
to -18`, `- core numbering not verified on this CPU's layout` on two CCDs or disabled cores, `CO: needs the ryzen_smu
driver`, `CO: needs the SRS GPU service (Setup on the SRS Burner page)`, `CO: not read on this CPU yet`, `CO: could not
be read reliably (another SMU program is busy: ZenTune)`; the tab reads by itself at most once a minute, not during a run,
and not while a known SMU writer runs: `CO: not read automatically while ZenTune runs (it shares the SMU buffer) - read
at Start`; Start reads it then and adds `- read while ZenTune runs ...`; the tooltip ends with the raw answer words),
**Time** (Quick, about 2 minutes per core; Standard, about 6; Overnight (until Stop), Standard's time round
after round; Custom, 1 to 120 minutes per core - always split evenly over the loads chosen; the Quick and Standard
buttons show the total for this CPU), **Loads** (Integer, Floating point, AVX2, AVX-512, SHA-256, Idle-to-load steps; AVX2 and
AVX-512 are hidden when the CPU lacks them), **Threads** (One thread, Both threads, Cycle A -> B -> both), the
estimate line, **Start** (asks first; greyed, with the reason as its tooltip, while another SRS load, an SRS Burner
search or a Core Cycler run in another SRS window is going), **Stop**, **Skip the wait**, **Copy report** and
**Guide**, the table, the status line and the verdict. A banner shows when the last run was cut short (Resume, which
asks first / Start over / Dismiss) or is going in another SRS window.

**Healthy / typical values.** Every row `Pass`, `Errors (MCE)` 0 and 0 errors not tied to a core. The top clock of
each core near the CPU's highest boost clock (the best cores often a little higher than the rest), and the max
temperature well below the CPU's limit - one loaded core heats the chip much less than an all-core load. On the
author's Ryzen 7 7800X3D (Quick, one thread, all six loads, CO -10 read from the CPU): every core `Pass`, 0 errors,
top clock about 5250 MHz (a raised reference clock), max temperature 65-75 °C.

**Unusual values and what they suggest.**
- `FAIL` with `wrong result` or `machine-check error`: that core is not stable at its setting. Make its CO less
  negative (for example by 3) and test it again (`--cores N` on the command line).
- `FAIL` with `crash` (the PC restarted during that core's turn): the same, usually more so.
- `error reported after its turn`: the kernel reported a corrected error late (it checks for them only every few
  minutes); the core is treated as failed, because its error came in after its turn.
- Errors not tied to a core: they come from parts the cores share (L3 cache, memory controller, data fabric). They
  fail no core; look at the memory and fabric settings (EXPO / XMP, FCLK, SoC voltage) instead.
- A top clock far below the others: that core does not boost (a power, heat or BIOS limit), so its test says less.
- `not checked` in Errors: the kernel log is closed to normal users (`kernel.dmesg_restrict = 1`); a pass is then
  less certain.

**Where Linux gets it.** The cores: `/sys/devices/system/cpu/cpuN/topology` (`physical_package_id`, `die_id`,
`core_id`) and `cpuN/online`. The loads: SRS's own code, one thread pinned to each tested CPU. Clocks:
`cpufreq/scaling_cur_freq`. Temperature: the k10temp hwmon. Machine-check errors: the kernel log (`/dev/kmsg`,
read only), the AMD decoder's lines ("Corrected error", the CPU, the bank and its unit); the wait for late errors
follows `/sys/devices/system/machinecheck/machinecheck0/check_interval` (at most 5 minutes). The CO (3.2): the CPU's
SMU through the ryzen_smu driver (`/sys/kernel/ryzen_smu_drv`: its `codename`, and per core one RSMU read message -
0xD5 on Zen 4 Raphael, argument `(CCD << 28) | (core << 20)`, the answer's low 16 bits as a signed number - written to
`smu_args` and `rsmu_cmd` by SRS's GPU service, srs-burnerd, which is root; message IDs from ZenSMU and ZenStates-Core,
see CREDITS.md); the CCD of a core from its L3 cache (`cpuN/cache/index3/id`). The run record:
`~/.local/state/srs/core-cycler-run.json`; the summary of each run: `~/.cache/srs/core-cycler-YYYYMMDD-HHMMSS.txt`.

**Background.** Curve Optimizer lowers each core's voltage at every clock. A core with too little voltage often
holds up under an all-core load (the clocks are lower then) but fails when it boosts alone, at its highest clock -
in a game, or when a light job starts. That is why the Core Cycler loads one core at a time. The **Core** number and
the **CPUs** are shown together because they differ: Linux usually numbers the first thread of every core first and
the second threads after them, so core 3 of an 8-core CPU with SMT is CPUs 3 and 11. The kernel's error messages name
the CPU; the BIOS's per-core CO list goes by core. On a CPU with two CCDs or with disabled cores, compare the numbering with your BIOS's per-core list before you change a value (SRS was tested on made-up cores only).

---
## CO Search  
`co-search` - Linux data

**In plain words.** (New in 4.0.) Finds, core by core, how far your AMD Curve Optimizer (CO) can go down and still pass
SRS's checked loads, and gives you one value per core to type into the BIOS. SRS lowers each core's CO step by step
through its GPU service (`srs-burnerd`; the window and the command line never write the CPU themselves), tests every
value, goes back two counts from the first failure, and then tests all found values together. It puts every core back at
its start value when it ends. Nothing stays changed; a full restart brings back the BIOS values. It asks first (the CPU
agreement, once; its limits; any SMU program running, and your choice then covers only the programs it named; another benchmark) and it never starts from a saved report.
SRS writes the CO only on a Zen 4 desktop Ryzen 7000 (Raphael) with one CCD and all 8 cores; elsewhere it says why not
and reads only. Use at your own risk, save your work first. Step by step: [User Guide 9.25](../USER-GUIDE.md#925-co-search).

**What you see in a report.** `Status Not run here`, where the tab is (Benchmarks & Stress > CO Search), the command
line, and where the last search's record is (`sysreport-search co-search status`). A saved report never starts a search
and never asks the service (a section may be drawn on the window's own thread).

**What you see in the tab** (Benchmarks & Stress, right after the Core Cycler; `srs-gui --gui-open=co-search`).

| Part | What it shows |
|---|---|
| CPU line, CO line | The CPU and the CO read from it ("CO (read from the CPU): all-core -10"), or why not (no driver, no service, a CPU SRS does not write, another SMU program running). |
| Lowest CO, **Change...** | The deepest value a search may use: -30 by default, the service's limit (`cpu-co-floor`, -50 to 0). **Change...** asks for the administrator password; below -30 shows a strong warning and asks for **I ACCEPT**. |
| Steps / Loads / Estimate | "2, then 1 near a failure; back-off never above the BIOS value", the fixed loads as text, and "About ... for 8 cores" (an upper bound). |
| **Start search...**, **Stop**, **Skip the wait**, **Copy report**, **Guide** | Start asks first (agreement, Administrator step, then the start dialog). Stop puts the values back and keeps the results. |
| Banner | After a crash, a Stop or a safety stop: what happened, with **Resume** and **Start over** (not Resume after a safety stop), and **Dismiss**. |
| Table | **Core**, **CPUs**, **BIOS CO**, **Testing**, **Best so far**, **Result**, **Errors**, **Top clock**, **Max temp**. |
| Result line | "Result: Core 0: -29, Core 1: -24, ... - type these into the BIOS (Curve Optimizer, per core)." Only when every start value is confirmed back. |
| Verdict | Green, orange (less certain) or red ("Check the CO values": the start values are not confirmed back, in every window of the same boot). |

**How a search goes.** Each core's own BIOS value is tested first (Standard set); then it goes down 2 at a time with the
Quick set; at the first failure SRS tests 1 step above it; the failed value is not used - the core goes back 2 counts,
never above its BIOS value, and that value is tested with the Standard set; at the end every found value is applied
together and each core is tested in turn (a failure raises that core 2). Only the core under test is ever moved. The
loads are fixed: every checked load the CPU can run (Integer, Floating point, AVX2, AVX-512, SHA-256, Idle-to-load
steps), one thread of the core, its sibling idle. A Quick step is about 2 minutes, a Standard one about 6; 8 cores take
about 6 hours 24 minutes from BIOS values of -10 to the default lowest CO of -30 (the command's own estimate; about 4 hours 30
minutes from -25), shorter when cores fail early, longer with repeats. The start dialog shows the estimate for your PC.

**The one write.** SRS's CO path through the SMU writes only two messages: RSMU 0xD5 (read one core's CO) and RSMU 0x06 (set
it), from public sources (CREDITS); it never sends the all-core message 0x07. Every set is read back on every core; a mismatch, an unreliable read-back or a set error
ends the search with the start values put back. The service writes a record before every set, and gives the start values
back by itself when the window sends no heartbeat for 20 seconds. A positive CO is never written.

**Pass and fail.** Green: every searched core has a found value and nothing makes it less certain. Orange: for example
another SMU program was running and you carried on, the start values were taken as found after a kexec, a crash could
not be tied to a core, the late-error wait was skipped, errors came from shared parts or from cores not searched, a core
was not searched (BIOS CO above 0), or a core is unstable at its BIOS value. Red: the start values were not confirmed
back. A safety stop (a core's CO was not what SRS set, a read failed, the service stopped for
safety) is not resumed: look at the cause, then Start over.

**After a crash.** The search record (`~/.local/state/srs/co-search-run.json`) is written before every change and test.
Resume charges the crash to the value being written or tested (the less negative one when it is unclear), backs that
core off 2 (never above its BIOS value) and goes on; if the CO changed meanwhile it says so. A crash that cannot be tied
to a core makes the result orange. A second one with every core at its new value ends the search "not confirmed".

**Healthy / typical values.** Found values below your BIOS values (the deeper, the more voltage was left over), a core now and then at or
near its BIOS value, and a green verdict with the late-error wait done. The values are a result of one short test:
type them in and run a longer Core Cycler pass (9.24) before you rely on them.

**Unusual values and what they suggest.** A core "unstable at your BIOS value": its present BIOS CO is already too low -
raise it in the BIOS. Every core at your lowest CO: the limit stopped the search, not the cores. An orange verdict says
why in plain words under the table. A red "Check the CO values": restart the PC.

**Files.** `~/.local/state/srs/co-search-run.json` (and `co-search-run.cleared.json` after Start over; an earlier one is kept as `co-search-run.cleared-DATE-TIME.json`) and `co-search.lock`
(`$XDG_STATE_HOME/srs` when set); `~/.cache/srs/co-search-YYYYMMDD-HHMMSS.txt` per search; the user's agreement in
`SRSDEF.ini` (`CPU Tuning Agreement`); the service's side in `/etc/srs-burner/cpu.conf`.

**Command line.** `sysreport-search co-search [--cores LIST] [--floor N] [--resume | --start-over] [--skip-late-wait]
[--ignore-smu-tool] [--accept-current-co] [--yes]`, `co-search agree`, `co-search status`, `co-search --check-write CORE`.
Exit codes: 0 finished and certain, 1 finished but orange or a core without a value, 2 not started, **3 a safety stop
(or start values not confirmed back)**, 130 stopped. See [CLI reference](../CLI-REFERENCE.md#co-search---find-each-cores-curve-optimizer).

**Known limits.** Tested on one PC (the CO read and a first one-core CO write checked on a Ryzen 7 7800X3D); a Raphael with fewer than 8 cores in its
CCD, a two-CCD CPU and Dragon Range are read only; a busy SMU mailbox can hang the ryzen_smu driver, so stop other SMU
tools first (the shared buffer works both ways); on core 0 a start value of 0 cannot be confirmed back (red, exit 3: check Core 0 in the BIOS or reboot); a positive
CO has never been seen; do not suspend the PC during a search. (Stress & Burnin, the benchmarks and GPU Compute do not start beside a search, in
this or another SRS window: they say why.)

---
## Memory Test  
`memory-test` - Linux data

**In plain words.** A test for the RAM itself (new in 4.0). It fills most of the free memory with test patterns, reads
every value back and counts each one that is wrong, while it watches the kernel for machine-check and ECC (EDAC)
reports. Use it after you change a memory setting in the BIOS (EXPO / XMP, a timing, the memory voltage, FCLK, the SoC
voltage, the reference clock). It changes no setting. The tests are SRS's own; SRS can open TestMem5 profile files and
lay its own tests out the way that profile does, but **its tests are not TestMem5's and results are not comparable with
TestMem5's**. Use at your own risk: the first Start asks you to agree to the load test terms (user guide 9.0), and a
memory setting that is not stable can freeze or restart the PC, so save your work first. The saved item shows the last
run's report. It never starts a run. How to use it, step by step: [User Guide 9.26](../USER-GUIDE.md#926-memory-test).

**What you see in a report.** Not run yet: `Status Not run yet`, where to run it (`Benchmarks & Stress > Memory Test`)
and the command line. After a run, the same text as the tab's **Copy report**, in these blocks:
- **Header:** the profile (name and where it came from), the memory tested and how much of it was locked, the CPU, the
  DIMMs and their timings as read at the start (and "timings changed since the run began" at a Resume), the kernel and
  SRS versions, and, after a cut-short run, the record's status.
- **Processor / Memory / Tests / Status:** the four boxes as text: the workers, the largest cache (with "assumed: not
  readable" when SRS used its 1 GB fallback - information, not a reason a pass is less certain), the memory per worker
  and what is left to the desktop, the sequence, and time, cycle and errors.
- **Steps:** one row per step of the sequence, per cycle: `done`, `FAIL`, `CRASH`, `skipped`, `running` /
  `interrupted` or `waiting` / `not run`, with its errors and the reason.
- **Errors:** the error records listed (at most 256 per step and 4096 per run; a report read back from a saved record has the first 256), then counts; it says "The first N errors listed, M in total".
- **Summary:** errors per test, cycle (the last 100 cycles) and worker, read errors against stored errors, distinct
  addresses, time to first error, whether it is "the same bit every time", and the bit lanes.
- **Machine checks and ECC:** machine-check errors by kind (memory controller, fabric or cache, one CPU core, not tied to
  anything), "Memory failure" lines, pages the kernel took away, and the ECC (EDAC) counts per labelled module.
- **What makes this result less certain:** every orange reason, always printed, also under a red verdict.
- **What SRS can't say**, then the **Verdict** and the **hints**.

| Error column | Meaning |
|---|---|
| Cycle / Step / Test | When it happened: the cycle, the step of the profile and SRS's test (and, for an opened TestMem5 profile, the TestMem5 test it stands for). |
| Worker / CPU | The worker thread and the CPU it is pinned to. |
| Offset / Address | The offset in that worker's area, and the address in the test process. **No physical address** (it would need root). |
| Read / Expected / XOR | The wrong value read, the value written, and which bits differ. |
| Bits | Each flipped bit (0-63) with its direction, 0 to 1 or 1 to 0. |
| Kind | `read error` (a re-read was right: the read path or signal timing) or `stored wrong` (a re-read was wrong twice: the write, the cell or its retention). |
| Seen before | "n-th time at this offset": the same place again. |

**What you see in the tab** (Benchmarks & Stress, after the CO Search). The **Profile** drop-down (Quick, Light, Standard,
Heavy, Extreme, "Extreme, until Stop", your own `.srsmt` files, recent TestMem5 files, Open TM5 profile..., Open SRS
profile...), **(i)** (the steps; Duplicate and Open folder), **Open TM5 profile...**,
**Guide** (next to it; also F1), **Start**, **Stop**, **Skip the wait**, **More options**
(Memory in GB with 0 = Auto, Cycles, Stop at first error, Leave one thread for the desktop), the **Processor**,
**Memory**, **Tests** (one numbered cell per step: grey waiting, blue running, green done, red errors, hatched skipped) and
**Status** boxes, the **Log** (the first 100 error lines in red), **Details** (the error table, errors per test and cycle,
the 64-cell **bit-lane chart**, machine checks, ECC, the TestMem5 mapping notes), **Copy report**, **Save report**
and the verdict in words and colour. Warnings are yellow lines under the top row; **Start** asks once with the
list. A banner shows when the last run was cut short (Resume / Start over / Dismiss), is damaged (Discard), belongs to
another PC or user (the reason only: SRS never touches it) or is going in another SRS window. **Start** is greyed, with
the reason as its tooltip, while another SRS load that must not run beside it is going.

**The verdict colours.**

| Colour | Wording | When |
|---|---|---|
| Green | `PASS - 3 cycles, 0 errors` | Every step ran in every cycle, no error of any kind, the area fully locked and never swapped, the kernel log read in full, no ECC count rose, the late-error wait done. |
| Orange | `No errors found, but ...` | Nothing wrong was found, but a pass is less certain; each reason is named: stopped early, a step or cycle did not run, a step skipped as not available, the area not fully locked or swapped, the area reduced by the safety net, "late-error wait skipped (errors the kernel logs later are not counted)" (Skip the wait), the kernel log unreadable or overrun, the ECC counts unreadable or only partly watched, a worker that could not be pinned, the out-of-memory killer, or a Resume. |
| Red | `FAIL - ...` | Any compare error, a machine-check error of any kind, an ECC count that rose, a "Memory failure" line or a page taken away, a hang ("test stopped responding") or a crash of the test process, a PC restart during a step. Red stays red after a stop. |

After a red result: plain hints (timings or voltage too tight; the refresh; the read path; one place; a btrfs scrub reminder).

**Healthy / typical values.** Green: `PASS`, 0 errors, 0 machine-check errors, "none" in the ECC lines (or "EDAC: not
present" on memory without ECC), the area locked in full, and `Time to first error: no error`. Run a profile that fits
what you changed: Quick or Light between tuning steps, Standard as the everyday check, Heavy or Extreme before you call a
setting stable.

**Unusual values and what they suggest.**
- Random single bits in the bandwidth-heavy steps (random data, block move, wide move): usually a timing or voltage that
  is a little too tight (VDD / VDDQ, tRFC, secondary timings). Loosen the last change and test again.
- Errors only in the **refresh hold**: tREFI too long or tRFC too short, or hot DIMMs (the report shows the hottest DIMM
  temperature it read; above 85 C a warning line is added, and DDR5 doubles its refresh rate there).
- Errors only with all workers, none with fewer: the memory controller or the fabric (VSOC, FCLK) rather than the DIMMs.
- The same bit or address again and again: one place (one chip, one contact, one signal line). SRS cannot tell which DIMM
  from here; test with one DIMM at a time. A **bit lane** is one of the 64 data lines as the CPU counts them; the board
  routes the wires in its own order (**swizzle**), so a lane number is not a chip number.
- `read error` only: the memory held the right value and the read came back wrong once: read path or signal timing.
- A machine-check error "from CPU core N": not the memory; test that core with the Core Cycler.
- `CRASH` ("PC restarted during this test"): the memory setting is probably not stable. After a crash the CPU settings
  (Curve Optimizer, reference clock) can be the cause too.
- A `FAIL` with "test stopped responding": a worker gave no sign of life for 10 seconds; the PC is usually in trouble, not
  just the RAM.
- Orange "the area was not fully locked": the lock limit (`ulimit -l`) is below the test size; raise it (user guide 9.26)
  or close programs.

**Where Linux gets it.** The CPU and caches: `/proc/cpuinfo`, `/sys/devices/system/cpu/cpu0/cache/index*`, and the CPUs this
process may run on. The memory: `/proc/meminfo` (`MemTotal`, `MemAvailable`), `/proc/pressure/memory`, the test process's
`/proc/PID/status` (`VmSwap`, counted only while `VmLck` does not cover the whole area), and the lock limit `RLIMIT_MEMLOCK`. Battery: `/sys/class/power_supply`; memory-hungry
programs: the process list in `/proc`. DIMM timings: SRS's Memory Timings reader. DIMM temperatures: the
`spd5118` hwmon sensors. Machine-check and "Memory failure" lines: the kernel log (`/dev/kmsg`, read only), the AMD
decoder's wording; the wait for late errors follows
`/sys/devices/system/machinecheck/machinecheck0/check_interval` (at most 5 minutes). ECC counts:
`/sys/devices/system/edac/mc/mc*/dimm*/dimm_label`, `dimm_ce_count`, `dimm_ue_count` (read every 5 s and at the end; at
most 64 modules are watched and the rest are named). The tests: SRS's own code in a separate process, one worker pinned to
each CPU. The run record: `~/.local/state/srs/memtest-run.json` (and `memtest.lock`); your profiles
`~/.config/srs/memtest/*.srsmt`; the report of each run `~/.cache/srs/memtest-YYYYMMDD-HHMMSS.txt`.

**Background.** Memory can fail in ways a simple pattern misses: a cell that cannot hold a 1 next to a neighbour that
holds a 0, a refresh that is too slow, a timing that is a little too tight only at full speed. So the tests differ on
purpose: some write and verify one pattern, some move data with the widest vector instructions the CPU has, some visit
words in random order, and one leaves the memory alone so that only the refresh keeps it alive. Every verify has to read
the RAM, not the CPU cache, so for a small chunk SRS flushes the cache first. **ECC** (error-correcting code) memory
fixes some errors by itself and counts them; **EDAC** is the kernel's name for reading those counts; DDR5 also has
**on-die ECC** inside each chip that corrects single-bit cell errors without telling anyone. **mlock** is how a program
asks Linux to keep memory in RAM and never move it to swap. Words: [Glossary](../GLOSSARY.md).

---
## CPU Stress  
`cpu-stress` - Linux data

**In plain words.** Since 2.3.1 this is the **Until Stop** mode of [Stress & Burnin](#stress--burnin-cpu-and-gpu):
the same load engine with no timer. The CPUs stay 100 % busy until you press Stop (or a safety limit
hits). The old "CPU Stress" entries open Stress & Burnin set to Until Stop.

**What you see.** In a report: exactly the same lines as [Stress & Burnin](#stress--burnin-cpu-and-gpu) (State, Worker
threads, sensors, GPU, Command line, Safety note). In the CPU Stress window (Menu -> Benchmarks & Stress -> CPU Stress...):
the same sensor table, thread table, graph and controls as CPU Burnin, but without Burn Time, Cool
Time and Cycles.

**Pass and Fail.** Stress has no "finished" point. It ends as **Stopped** when you press Stop, as
**Fail** if the hottest CPU sensor reaches the temperature limit or an affinity check fails, or as
**Pass** if the overall time cap (750 hours) is reached. Either way the summary is saved to
`~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt`, as for [Stress & Burnin](#stress--burnin-cpu-and-gpu).

**Healthy / typical values.** As for CPU Burnin: temperatures climb for a few minutes and then level
off. Clocks stay steady.

**Unusual values and what they suggest.** Temperatures that keep rising after 10-15 minutes and never
level off: the cooler is saturated (for example an AIO whose liquid keeps heating up). Improve
airflow or the fan curve.

**Where Linux gets it.** The same sources as [Stress & Burnin](#stress--burnin-cpu-and-gpu).
