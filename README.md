# SRS - System Report Search

I wanted a Linux version of SIV (System Information Viewer) for myself, so I built one and set out to
improve on it along the way. SRS is free and open source for the Linux and open-source community.
(SRS is an independent project, not affiliated with SIV or its author.)

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under the GNU General Public License v3.0 or
later (GPL-3.0-or-later).

> **Use at your own risk.** SRS's stress tests and benchmarks push the processor, the graphics card,
> the memory, the drives and the power supply to their limits. That can bring out faults and cause
> crashes, freezes, lost or damaged data, or overheating - more so with an overclock or undervolt.
> Save your work first. SRS is provided as is, **without any warranty**, as its licence says; the
> authors are not responsible for any damage, data loss or other harm from using these tools. The
> window asks you to agree once before the first stress test or benchmark (I Agree / I Disagree;
> Options -> Load test terms (warranty)... shows it again); on the command line `--yes` counts as
> agreeing. This is a plain-English summary, not legal advice; the licence text is what counts.

> **Credit:** SIV - System Information Viewer - is the work of **Ray Hinchliffe, RH Software**
> (<https://rh-software.com>). SIV has been a remarkably thorough hardware and system viewer for
> Windows for decades, and SRS exists because of it. All credit for SIV's design, its item set and
> its presentation belongs to Ray Hinchliffe.
>
> **No SIV code:** SRS contains **no SIV code, binaries or data files**, and SIV was **not
> disassembled or decompiled**. The behaviour was specified only from SIV's observable output -
> its `-save` text dump, its panels and its printable strings - and then implemented
> independently in C on Linux data sources (sysfs, procfs, CPUID, hwmon, udev, hwdata).
> See [EVIDENCE.md](EVIDENCE.md) for how the specification was gathered.
>
> **Not affiliated:** SRS is an independent project. It is not affiliated with, endorsed by or
> supported by RH Software. Please do not send SRS questions or bug reports to RH Software.
> "SIV" and "System Information Viewer" are names of RH Software's product and are used here only
> to describe what SRS is modelled on.

## What it is

Every one of SIV64X 5.87's **538 report items** has a counterpart in SRS
([CHECKLIST.tsv](CHECKLIST.tsv)) - **364** backed by real Linux data, **136** that SIV would show
as "not present" on a typical PC (Itanium, Xeon PIRs, RAID cards, IPMI, ...) and **38**
Windows-only items, most of which show their Linux equivalent instead (services -> systemd,
drivers -> kernel modules, registry find -> `/etc` and `~/.config`, WER -> coredumpctl, ...).
SRS adds 35 items of its own (its benchmarks and their history, Stress & Burnin, SRS Burner (GPU Tuning), the Core Cycler, the CO Search, the Memory Test, the CPU Monitor, Machine Checks, UMC Registers, the MSR Viewer, EC Registers (live), Find,
ID Lookup, IR Blaster, Problems and errors, Reset history, Boot Check, X3D V-Cache, Where Interrupts Land and a few more), so `sysreport-search --list` shows **573** in all.

| Program | What |
|---|---|
| `srs-gui` | GTK3 GUI: a main window with an Overview and one page per category, plus a classic view laid out like SIV's main window and panels; with arguments it is the CLI |
| `sysreport-search` | CLI: `-save` reports in SIV's text format, device-ID lookup, report search, burner, benchmarks |
| `srs-root` | optional helper (one `pkexec` prompt) that caches root-only data: dmidecode, SPD, SMART, ACPI tables, MSRs, PCI config space, and (2.4) the AMD memory controller registers, the VBIOS image, GPIO pins, RAPL power, EBDA and UEFI tables |
| `srs-sysreport` | writes a full text report folder (`~/sysreports/...`) that `srs-gui`'s Find searches |
| `srs-burnerd` | (3.0, in `/usr/lib/srs`) SRS Burner's GPU service: a small root service the SRS Burner tab asks about the cards and the **only** part of SRS that changes a card's settings (AMD; NVIDIA untested; inside strict limits; at your own risk); never switched on by installing SRS, changes locked until you accept its agreement (see below) |

## Using it

![SRS 2.0 main window: the Overview page](docs/images/overview-light.png)

- **Main window** (new in 2.0): a sidebar of pages - **Overview**, Processor, Memory,
  Motherboard & BIOS, Graphics & Audio, Storage, Network, Sensors, **Power & Cost** (2.2), USB &
  PCI devices, Operating system, Benchmarks & Stress, Tools.
  - **Overview** answers "Is my PC OK?": status lights for CPU and graphics temperature, drive
    health (SMART) and temperature, hardware errors (machine checks, ECC errors, faulty memory
    pages), free space on the system disk, memory in use and sensor alarms, each in plain words
    with a **Details** button. Cards below show the key numbers for the processor, graphics,
    memory, storage, operating system and motherboard.
  - **Each page** starts with a short explanation and the key facts, then the full panels as tabs
    (same text, colours and live updates as the classic panels) with Refresh, Copy, Guide (F1),
    a Live switch and **Open in window**. **All N items** is a searchable jump list of every item
    of the page, the expert ones too.
  - **Tabs your way** (2.2): add (**+**, Ctrl+T), close, replace (right-click > Replace with...),
    drag and keep tabs; SRS remembers each page's tabs and their order. Per page in Options: the
    standard tabs, the ones you tick, or every item; or every item as a tab on all pages. Tab bar:
    one scrolling row, wrapped rows or a side list. **Lineups** save a whole arrangement: Basic,
    Enthusiast, Expert (default), and your own (save, export, import). Windows-only items and
    hardware this PC does not have are hidden; **Options -> Check now** (or the opt-in **Check
    daily**) also hides items that come out empty here, never running the network items;
    **Show hidden items** lists them.
  - **Sortable tables** (2.2): click a column heading (first click ascending ▲, second descending ▼);
    numbers sort by value with their units (MB/GB, MHz, °C, RPM, %), dates by date. **Reset view**
    puts the item's order back; Copy and Save Report always keep it.
  - **Startup programs** (Operating system page): the tab opens on the read-only **Report**;
    **Manage** next to it opens The Big Top's **Startup Apps** (below), since 2.5 the one startup
    manager in SRS. The 2.2 Startup manager is gone; Startup Apps has its Restore Default, and its
    Restore Removed brings back the copies the old manager saved.
  - **Problems and errors** (3.1, Operating system page; `sysreport-search explain`): this PC's warnings and
    errors from the kernel log and the system journal, each explained in plain words - what it means, does it
    matter (Harmless, Worth a look, Fix soon, Serious), the detail, what you can do (safest first), which device it
    is and the sources - from a list of 211 explanations checked against the Linux and systemd source. Repeats are
    grouped, the most serious come first, lines SRS does not know yet are marked Unknown. **Explain a line** (also
    **Menu -> Explain an Error...**, the tray menu, the classic Menu and the desktop entry's action) explains up to
    200 pasted lines from any PC. Read only: nothing is changed and nothing is sent anywhere; Copy for a bug report
    and the command line remove identifiers by default.
  - **Reset history** (4.2.1, Operating system page; `sysreport-search resets [--boots N]`): why did my PC restart?
    The last 20 start-ups from the systemd journal, newest first: how each ended (a clean restart, power off or
    shutdown that the system logged, or a log that just stops), on AMD Ryzen with Linux 6.16+ the chipset's reset
    reason in the kernel's words, machine checks and pstore records (names, dates and sizes only). Read only.
  - **Sensor log** (4.2.1, Sensors > Sensor status > **Log to file...**; `sysreport-search sensors --log FILE`):
    every sensor to a CSV file every 0.5 to 60 s, with a column naming the SRS test that was running, each row saved
    to the disk at once (a log taken while chasing a random reset keeps everything up to it), and a summary with the
    minimum, average and maximum. Read only.
  - **Boot Check** (4.3, Operating system page; `sysreport-search boot-check`): what changed since your good settings?
    Mark your settings as good once (**Mark as my good settings?** or `--accept`); after a BIOS update, a CMOS reset or
    a restart you did not expect, every start-up is compared with them and with the start-up before: memory speed and
    timings, FCLK, EXPO, Curve Optimizer, PBO limits, boost, EPP, the GPU's offsets and power limit, and the BIOS, board,
    AGESA, CPU, memory modules and VBIOS. **Keep** takes over one change, and one plain sentence says how the last
    start-up ended (normally, a shutdown that did not finish, lost power or froze, a kernel error, a hardware error, a
    graphics card reset, a watchdog). **Options > Check each boot and tell me what changed** runs it at login and shows
    at most one notification, each change told once. On a new install it comes on by itself the first time srs-gui
    starts with Refresh root data at boot on; after an update it stays off, and the Boot Check page offers **Turn it
    on** once. A line on the Overview. Read only; identifiers masked, boot IDs never shown. Memory interleaving and the boost
    clock limit (Fmax) are not read; the Mesa version is read from its driver library (4.3.1).
  - **X3D V-Cache** and **Where Interrupts Land** (4.3, two tabs of the Processor page; items `x3d`, `irqmap`): the CCDs,
    the cores and L3 of each, which CCD has the 3D V-Cache, and the kernel's cache preference switch with what it means
    (the tab is not shown on a CPU without 3D V-Cache);
    which cores handle each device's interrupts (NVMe and network queues folded into one row per device) and whether
    irqbalance runs. The CPU section adds amd-pstate's dynamic EPP and floor frequency when the kernel offers them; the
    CPU Tuning window says whether the board has AMD's overclocking interface (AOD); the Power Usage page and the Power
    policy item sum up PCIe power saving (runtime power management and ASPM); the battery list shows a laptop's charge
    limits. Read only.
  - **The Big Top** (2.5; the button between the search box and the menu, Ctrl+G, the Tools page,
    or Classic Menu -> The Big Top (Live GPU and System Activity)...): a live window for the whole PC and
    each graphics card.
    - **Performance** tab, a task manager: **Summary** (LED meters, CPU overview, top processes,
      memory, pressure, network, disk and GPU tiles), **Performance** (CPU per logical CPU, memory,
      power usage - measured CPU and GPU watts, and (4.2.2, through the GPU service, read only) each NVMe
      drive's power state with its rated maximum, never added to the total; the report's NVMe list shows it too - thermals, every disk, adapter and GPU, with graphs), **Processes** (grouped,
      sortable, filterable; End Task, Force Kill, End Process Tree, Suspend / Resume, Priority, CPU
      Affinity, Properties - always asking first, never touching PID 1 or kernel threads, other users'
      processes through a polkit password; zombies explained, with End Parent Process),
      **Startup Apps** (everything that starts at login, one-click on / off, Add, Remove to a restorable
      trash, Disable for Me on system entries, Undo that survives a restart; never writes `/etc`),
      **Users** (sessions, guarded Disconnect), **Services** (Start / Stop / Restart, asks first) and
      **Run New Task**.
    - **GPU** tabs modelled on [amdgpu_top](https://github.com/Umio-Yasuno/amdgpu_top) by Umio Yasuno
      (MIT), reimplemented in C: GPU (device info, GRBM / GRBM2, VRAM / GTT, activity, per-process
      fdinfo, sensors, PCIe, ECC, every gpu_metrics field, throttling log), SMI (every card on one
      line), DRM Info, PowerPlay Table and NPU (XDNA); NVIDIA cards through NVML. Performance Counters
      (GRBM) are off by default - turn them on when you need the GRBM panels. Read-only; a card that
      can sleep (runtime PM on, no monitor) is left asleep while idle. Update every 0.25 s to 5 s;
      Guide button / F1 at each tab's section.
  - **Live tray meters** (2.5, **off by default**): CPU, cores, CPU history and temperature, memory, per
    card GPU busy / history / temperature / VRAM, disk activity, disk space and network as their own
    updating tray icons. Turn them on in **Menu -> Options -> Customize Task Manager (Performance tab,
    tray meters)... -> Live Telemetry Icons**. Left click opens The Big Top's Performance tab. The SRS
    icons stay together in the settings' order; **Tray Position** puts them with the hardware icons or first.
  - **IR Blaster** (2.5, USB & PCI devices page; `sysreport-search ir`): an ELK Smart / OCRUSTAR USB
    infrared dongle (`045c:0132`, `0184`, `0195`, `0134`) as a remote control - learn a button of your
    TV remote, name it, send it again (Repeat, Dry Run), Type Code, Import / Export, Test and Reset
    Dongle. The codes are shared with the [IR Remote](https://github.com/eugenesflanagin-spec/irremote)
    app (`~/.config/irremote/remotes.json`, one-time `.before-srs` copy). Greyed while no dongle is
    plugged in; shows the udev rule `70-elksmart-ir.rules` and a Copy Install Command button when access
    is missing. Talks usbfs directly (no new dependency). Used for real with one 045c:0132 dongle and one
    TV; the other models are untested.
  - **All Cores (Max)** (2.5, Alt+X) beside Threads on the CPU benchmark pages and on Stress & Burnin:
    every logical CPU for this run, without changing a saved setting.
  - **Badge** in the title bar: **Full access** when SRS runs as root or root data was collected
    (hover for when), else **Limited (user)** with a **Run as root...** button.
  - **Memory Timings** (2.4, Memory page): on AMD Ryzen 7000 / 9000 desktop processors the live DDR5
    timings of each channel (with the ryzen_smu driver and one Run as root), MEMCLK / UCLK / FCLK and the
    SoC voltages, the controller settings, the BIOS memory settings from the AMD AOD table when the
    kernel allows it, and for every DDR5 module (no root) maker, part number, temperature and its JEDEC /
    EXPO / XMP profiles. Intel Core 6th gen to Core Ultra: experimental. Read only; DIMM PMIC voltages
    are an opt-in under Options.
  - **CPU Clocks** (2.2) adds **Stock and in effect now**: the base clock measured (BCLK / eCLK),
    core base / boost / now at stock and in effect, and FCLK / UCLK / MCLK from the SMU (ryzen_smu).
  - **Search** in the title bar (Ctrl+F) finds any item by name or id (`processor:3` works);
    Enter searches the text of the current tab, F3 for the next match.
  - **Menu**: Save Report, Save All Items, Copy This Tab, Lineup, Options, Run as root, Find in System
    Report, Device ID Lookup, Classic View, the full Classic Menu, User Guide, Report a Problem (4.2), About SRS, Quit.
  - The tools below open from the **Benchmarks & Stress** and **Tools** pages too.
  - **Power & Cost** (new in 2.2, under Sensors, Alt+9): an estimate of the whole PC's power at the wall with its likely
    range (the CPU and graphics card measured, the rest from an editable parts list and the power
    supply's efficiency), the cost at your price (flat, tiered or time-of-use, any currency, or an
    offline area average), recording off / for a set time / always into a local SQLite history,
    daily/weekly/monthly graphs, gaming and other busy sessions, CSV export, alarms as desktop
    notifications and a CO2 estimate. **Estimates only: not a meter reading and not a bill.**
    Nothing on the page goes online.
- **Classic view** (Menu -> Classic View, the **Classic view** button under the sidebar,
  `srs-gui --gui-classic`, or **Options -> Start in classic view** to make it the default) is
  SRS's SIV-style interface, unchanged from 1.1:
  - **Classic main window** = SIV's main panel with its button row: OK, Copy, **Linux** (SIV's
    "Windows"; opens General Info), Machine, Sensors, USB Bus, Processors, Volumes, Adapters,
    PCI Bus, About, Help, plus **Menu**.
  - Each panel has SIV's own sub-buttons (Processors: Features, Hypervisor, Groups, CPU-n, Cache-n;
    Sensors: Zero, Status, Cooling, Power, Hide; Adapters: Counters, ARP, Routing, TCP V4/V6, Wi-Fi,
    Bluetooth, DNS, Ping; PCI Bus: Properties, PnP Dev, PCI Dev, UAA Dev, ALL Dev; ...).
  - **Menu** (SIV's tray menu) lists every item by group, plus the tools, Save Report, Save All
    Items, Run as root and Exit. Right-click any panel for the same menu.
- **Tools:**
  - **Stress & Burnin** (2.3.1: CPU Burnin, CPU Stress and GPU Burnin in one window; in the new main
    window a tab of the Benchmarks & Stress page, like every benchmark) - the CPU load Timed (burn /
    cool cycles, Pass or Fail) or Until Stop, plus the built-in GPU Burnin for its own time or synced
    to the CPU time (it runs as its own process), or a custom GPU command. CPU part: per-CPU worker threads (Same CPU: a rating per CPU;
    Swap CPU: affinity test) running the chosen CPU load (2.7: Whetstone, or the checked Matrix
    multiply with the CPU's widest vector units, SHA-256 or Square root - a wrong result fails the run),
    optional memory (written and read back), sync and disk-write side loads after s-tui's stress
    options, affinity/APIC check, burn/cool cycles, current / average / rolling /
    maximum CPU load, clock, core temperature, board (Super-I/O) temperature and GPU load,
    temperature and clock, plots, Pass/Fail. Asks before starting, stops at a temperature limit
    (default 90 C; 50..110 C, over 100 C only after a one-time risk question, 2.4) and a time cap. Each finished run's summary is saved to
    `~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt` for comparing runs.
  - **Benchmark** - Dhrystone 2.1 (DMIPS) and Whetstone (MWIPS) in SIV's modes (all CPUs
    concurrently or one at a time, D+D/W+W and D+W/W+D per core, physical / logical threads).
  - **IPI Delay** - core-to-core latency matrix with a heat map. **Latency** - memory latency by
    block size with a graph (4.2: every block on 4 KiB and on 2 MiB pages; a block larger than the L2 cache
    that still fits in L3 but is much slower on small pages is named "TLB-bound (page walks)").
  - **Cache & Memory** - Read / Write / Copy bandwidth and latency of the RAM and the L1, L2, L3
    caches, with the measured base clock and the Infinity Fabric clock (engine from the author's
    Linux System Audit 0.2.0, now part of SRS; x86-64).
  - **Storage** - sequential 1 MiB, 4K random (high queue depth) and 4K Q1T1 read / write speed,
    IOPS and response times of the drive under a folder you choose, on a temporary test file only
    (unlinked at once, O_DIRECT, Linux AIO); RAM / network folders refused, USB drives opt-in.
    4.2: a second test, **SLC cache size** (one long write, always asked first): how many GB the drive writes at
    full speed today before it slows down, and whether the drive borrows some of the PC's RAM (DRAM-less) or likely has its own DRAM.
  - **OS Latency** - how quickly the operating system answers: system calls, context switches,
    thread / program start, wake-ups, timer lateness (with the CPU scheduler in use), page faults
    and small-file operations, as median / 95% / 99% / worst; one or two CPUs, about 6 s.
    4.2: the 2 MiB huge-page fault row explains itself (free memory, free 2 MiB blocks, what Linux counted).
  - **CPU Compute** - matrix multiply (SGEMM / DGEMM), peak multiply-add, FFT, N-body, Mandelbrot
    and a ray tracer in GFLOPS / Mpixels/s on 1 and all threads, with the best vector code the CPU
    has (SSE2, AVX2, AVX-512); every answer checked, a wrong one shown as WRONG.
  - **Everyday Work** - compression with the system's zlib / zstd / lz4 / xz (optional, loaded at
    run time), sorting, CRC32 / CRC32C / xxHash64 / FNV-1a, text search and JSON / UTF-8 checks and
    a bytecode interpreter, 1 and all threads, every result checked, generated data only.
  - **Network** - loopback TCP / UDP throughput, packet loss and round trip time (nothing leaves the
    PC), and an optional internet speed test against Cloudflare's public speed test (DNS, connect,
    HTTPS, download / upload with 1 and N streams) that asks separately and states its data use;
    libcurl optional; no addresses or network names in the results.
  - **GPU Benchmark** - through Vulkan: FP32 / FP16 / FP64 / INT32 multiply-add (GFLOPS / GIOPS; 4.1: FP16 as packed
    pairs, as it always was, and one value at a time, with a note that packed FP16 at about the FP32 speed is expected on
    Radeon RX 7000 / 9000 - measured about 1.04x on an RX 9070 XT),
    video memory read / write / copy and upload / download (GB/s), dispatch latency (µs); every
    result checked; Vulkan loaded at run time (optional); about 18 s at full GPU load.
  - **GPU Burnin** (in Stress & Burnin) - repeated large matrix multiplications at full GPU load through Vulkan, ROCm /
    HIP, CUDA (or ZLUDA) or OpenCL, compute errors counted (0 = PASS), live temperature / power /
    clock / fan; stops by itself at the temperature limit (default 100 °C) or on a driver error;
    never changes clocks, voltages or fans. 2.4: a register-blocked matrix multiply on every back end
    loads the card much harder (ROCm / HIP and OpenCL on an RX 9070 XT: about 3.4 -> 13 TFLOPS FP32).
    2.6, for other programs: `gpu-burn --json` (one JSON result and exit codes 0 / 10-15), `--pci ADDR` and
    `--watch-kernel`, which fails a run when the kernel log shows a GPU reset or ring timeout during it - a GPU
    pushed too far often resets and takes the desktop with it while the test's own numbers look right.
    3.0: a second load, **VRAM pattern (checked)** (`gpu-burn --load vram`, Vulkan only) - most of the free video
    memory filled with changing patterns, every value read back and compared (it stops at the first wrong value:
    FAIL; a pass needs one whole pass over the fill and a closing check of every part), then a bandwidth probe (the
    median of seven timed runs of copies inside video memory). The temperature limit also watches the memory's own
    sensor when the card has one; on an integrated GPU it fills at most 512 MiB. On a graphics card it needs at least
    512 MiB to fill, and below 1 GiB the result says that only part of the video memory was tested.
  - **GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL** - the same matrix multiply (own kernel and
    hipBLAS / cuBLAS / CLBlast), multiply-add, copy, upload / download and launch tests through every
    installed back end on the same GPU, side by side, fastest marked, % of Vulkan; "CUDA (ZLUDA)"
    and one column per OpenCL driver. CUDA's kernels are built in (pre-compiled PTX), so CUDA and
    ZLUDA need no NVIDIA runtime compiler; OpenCL drivers without FP64 say so. 2.6: it runs in its own
    process, so a crashing GPU runtime no longer closes SRS. ROCm / HIP, CUDA and OpenCL lose less speed to
    SRS's own code: 64-wide waves for AMD's compiler, no sleeping in the launch wait, GPU copies and host timing
    on Rusticl; a **how it ran** line says what applied. Measured on one Radeon RX 9070 XT (10 s per test,
    before and after in one session, Vulkan = 100%): FP32 multiply-add chain on ROCm / HIP 38% -> 78% and on
    OpenCL (ROCm) 38% -> 75%; launch round trip 105 -> 17 µs (HIP, ZLUDA), 106 -> 21 (OpenCL ROCm), 310 -> 40
    (Rusticl); Rusticl upload 25.9 -> 53.0 GB/s and download 5.25 -> 52.6 GB/s. The own-kernel FP32 matrix
    multiply on HIP and OpenCL (ROCm) stayed near 60%, and ZLUDA's multiply-add near 40%. Other GPUs not
    measured. GPU Burnin
    is unchanged. 4.1: an FP16 row through the library's matrix units (hipBLASLt / cuBLASLt), a packed FP16
    multiply-add row, an "FP16 library" line when the vendor library's own files have no matrix-unit kernels for the
    card, and optional large matrices (Large matrices / `--matrix-large 4096|8192|auto`, off by default) that climb one
    doubling at a time and only while each piece of GPU work (with a 1.5x safety margin) stays under half a second and
    the memory is there.
    4.2: on Vulkan, SRS's own FP16 matrix multiply on the matrix units through the driver's cooperative matrices
    (`VK_KHR_cooperative_matrix`), a row of its own: the first result is checked against SRS's own sums (spread-out
    positions, two whole rows, every position of one tile block) and every timed result is compared with it, any
    difference is WRONG RESULT; "not available" with the reason when the driver cannot run it. Its machine code was
    checked for RADV on a Radeon RX 9070 XT only (offline, without the card). On my RX 9070 XT (default settings
    except a raised power limit) it then ran with every result right: about 60.5 TFLOPS at 1024 x 1024, the fastest
    of the back ends there, and 78.8 at 4096 x 4096, where hipBLASLt reached 137.8.
  - **SRS Burner (GPU Tuning)** (2.6 read-only, 3.0 tool tab; Benchmarks & Stress page; `sysreport-search burner
    status`) - what each graphics card is set to right now (voltage offset, core clock offset, highest memory clock,
    power limit), the driver's ranges, live readings, **LACT**'s state and saved values, the state and limits of
    SRS's own GPU service `srs-burnerd`, and an orange **"Modified from stock"** badge whenever the card is not at
    its driver's defaults, whoever set it. AMD RDNA 4 and RDNA 3 cards are read from the kernel's files with no other
    program. **New in 3.0: Quick tune** (where the tab opens; NVIDIA cards: Try a setting) - the card now and one plan on one screen, as on Tux
    Burner's tuning page: a row each for the voltage offset, core clock offset, VRAM speed and power limit with
    **Test...** (one value under load, then back) and **Find best...** (the matching search, one click and one
    confirmation, with the reason and its fix next to the button when it cannot start), Preview, Apply..., Stress
    test the plan..., profiles, Export to LACT... and **Apply through LACT...** (LACT keeps the values; SRS
    confirms only on your click; tested only against a stand-in that follows LACT 0.10.1's source). With the power
    row not ticked, Apply through LACT keeps LACT's own power limit, even above factory; before LACT raises the card's
    power above factory, it asks with its own tick (**I know LACT raises the power limit above factory**). It uses the pages below, so every warning
    stays. **Try a setting** - after a one-time agreement (GPU tuning is at your own risk), one staged
    row per setting, **Show what would change**, and **Apply...** with a warning for every change (what can be
    damaged, warranty, your responsibility, how to undo), the typed number above the factory power limit and above
    the suggested clock cap, and three ways back (how it was, factory settings, LACT's settings). The sliders stop
    at SRS's limits; the power limit never goes past the card's own maximum. **The window and the command line never
    write to a card themselves:** the change goes to `srs-burnerd`, which checks it again. Command line:
    `burner agree`, `burner apply`, `burner restore start|stock|lact`, `burner plan` (shows, changes nothing),
    `burner events`. **If the window crashes or freezes** while it tunes, SRS's GPU service puts back the values the
    card had at the window's first change by itself (after 20 s without an answer and a 15 s quiet wait, through all
    its checks, never while LACT runs; if it cannot, it says so loudly and leaves the card alone), and after a GPU
    reset it changes nothing on that card for 15 s. **New in 3.0: Find a safe undervolt** (a page beside Try a
    setting; `burner search undervolt`) - the voltage offset step by step (0, −10 ... −110 mV by default, never past
    −110 mV unless the administrator moved the floor and you type the value), 60 s of GPU Burnin at every step,
    through `srs-burnerd` and all its checks; the first failure (wrong results, a GPU reset or ring timeout of the card, a hang,
    a crash of the test, the card disappearing) ends it, the card steps back to the last value that passed, the
    suggestion (that value + 20 mV, never deeper than −110 mV - or than the floor, when the administrator moved it
    deeper: the suggestion and the start-up profile then follow it; the window then asks for the typed last value
    past −110 mV) gets a 10-minute final check, and the card ends on
    the values it had when the search began. A live table, a plot, the result and a history; a step that never
    finished (a lock-up, also in the wait after a failure) is remembered per search, and the next search of that kind stops one step before it. **An undervolt search can crash the PC
    or the graphics driver: save your work first.** It never touches the power limit, the clocks or the fans.
    (4.2.1) **Pulsed load** (`--pulse 2:2`) switches each of its loads on and off every 2 s, for cards that fail on a
    sudden change from idle to full load, and a search that starts at 0 mV checks whether the undervolt took effect.
    **New in 3.0: Find a safe overclock** (tab *Overclock*; `burner search overclock`) - the same search
    upward on the core clock offset, 25 MHz a step. It changes **only the clock offset: never the power limit,
    never the voltage**, and SRS never suggests more power. It also ends when a step passes but is slower than
    the step before (a faster clock with a lower speed: past the useful point), and it **pauses before the first
    value above +500 MHz** until you type a number then (the window's dialog, the search's terminal, or `burner
    search continue --confirm to=MHZ`); without that it ends at +500 MHz. **An overclock search can crash the PC
    or the graphics driver, and overclocking can shorten a card's life and void its warranty.** **New in 3.0:
    Find best efficiency** (tab *Efficiency*; `burner search efficiency`) - a table of a few **lower** power
    limits with the speed, the watts drawn and the work per watt at each; SRS suggests the best one that keeps
    90 % of the speed. It **only lowers** the power limit: never above the limit the card has, never above its
    factory limit (a start limit above factory is only put back at the end, by the tuning session's return) - 3.1.0:
    on a card whose limit now is above factory you may start there (a tick, the number typed to confirm it; only a
    row below factory is ever suggested). Both
    were tested on a made-up card only, with a stand-in for GPU Burnin; neither has searched a real card yet. Also
    still to be checked on a real card: the power draw it reports under load, and how it behaves at and above
    +500 MHz. **New in 3.0: Find best VRAM speed** (tab *VRAM speed*; `burner search vram`) - the highest memory
    clock up in 25 MHz steps (1 % of it, rounded up to 5 MHz, above 2500 MHz) from the value the card has now to the driver's highest, with GPU Burnin's VRAM
    pattern load and a bandwidth probe at every step. It changes **only the memory clock: never the power limit,
    the voltage or the core clock**, and not the memory timings. Graphics memory clocked too fast often shows no
    wrong value - it re-sends data and gets slower - so a step whose bandwidth is not more than 0.5 % higher than
    the best step before it (or a quarter of the memory clock's rise, if more) ends the search too; the suggestion is
    one step below the step with the best bandwidth. It starts exactly at the memory clock the card has now - never
    above it, and (3.1.0) never below it: its first step measures the card as it is, and its first change is one step
    up. *Changing the VRAM speed can freeze the whole PC on some cards - save your work first.* **It can
    crash the PC or the graphics driver, memory clocked too fast can give wrong data silently, and overclocking
    the memory can shorten a card's life and void its warranty.** **New in 3.1: the searches' temperature limit**
    (a *Temperature limit (°C)* box on the four search pages and in Quick tune; `--limit C`): 95 °C by default, from
    70 °C up to the card's own critical temperature minus 5 °C (at most 110 °C; 100 °C when the card reports none);
    above 100 °C only after a warning and the typed value (`--accept-high-limit`). Tested on a made-up card with a stand-in for
    GPU Burnin, and the VRAM pattern load on a software renderer and through a fake back end only; it has never
    searched a real card.
    **At your own risk:** a raised power limit can overheat or damage the card, its power cables and connectors and
    the power supply; warranty may not cover it; SRS has no warranty. **New in 3.0: Profiles** (the Profiles page;
    `burner profile ...`, `burner startup ...`) - named sets of values for one card with a tier label and how they
    were checked (`~/.config/srs/gpu-profiles`): made from the card's values, typed, or from a search result (only
    the value the search found; *checked* when its final check passed, and only with the other values the card had
during that search - *checked with*: applied on top of other values, it counts as not checked, and it cannot be a
start-up profile then). **Apply...** puts a profile on Try a setting,
    whose Apply dialog asks as for any change. **Save for LACT...** writes a NEW file of SRS's own with a LACT profile
    of the values (SRS never writes LACT's file or restarts LACT; a name LACT has, a power limit above factory and a
    clock offset above the suggested cap are refused; while that LACT profile is chosen LACT uses only these values and
    the fan settings SRS copies unchanged from LACT's main settings for the card; not yet tried with a real LACT). **Import from Tux
    Burner...** reads its saved AMD profiles (never "checked", no power limit taken over, none made for another card model). **Use at start-up...**
    (off by default; checked profiles only, none past a rated limit; a large warning and a tick box): SRS's GPU
    service applies it once after each login, never while the PC starts, skips it while LACT runs or is set to start
    (on a PC where LACT starts with the system: every time), skips it once (it stays on) after a freeze or hard
    reset that followed a change by SRS, and turns it off by itself after a GPU reset the kernel reports after it was
    applied, or an apply that never finished. After a normal shutdown it stays on. **Stop using at start-up** makes the service forget it (the card
    itself is not changed by that). Tested only on made-up cards so far; a real shutdown, a real login on KDE Plasma
    and GNOME and a real GPU reset are still to be checked.
    **New in 3.0: the fan** (Try a setting's *Fan* box; `burner fan ...`) - the card's OverDrive fan curve and
    zero RPM, set only through `srs-burnerd` and only inside SRS's fan rules (every point at least 15 %, on or above
    a line rising to 100 % at 85 C, the first point at 40 C or lower, the last point 100 % at 85 C or lower - from
    there up the curve asks for full speed; a zero-RPM stop temperature of 50 C or lower), after a large warning and
    the typed full-speed temperature. **Never while LACT runs or is set to start, or while CoolerControl's settings
    control a graphics card's fan** (SRS's GPU service reads them; a CoolerControl that only runs case fans and reads
    the card's temperature does not stop SRS; unreadable settings count as controlling; no "test anyway" for the fan); never the fan speed file `pwm1`. **A fan curve that is
    too slow can overheat the card; at your own risk, and warranty may not cover it.** **New in 3.0: the live strip**
    (under every page of the tab; `burner live`, read only) - clock, voltage, temperatures, power, fan and what limits
    the card now (*limited by*), with a voltage / clock chart, kept sample sets to compare and a CSV export (`burner
    csv RUN` for a search's steps). **New in 3.0: launch options** (Profiles > *Launch options...*; `burner
    launch-options NAME`) - the text to paste into a game's launch options so a profile is on the card while the game
    runs (`burner profile apply NAME --until-exit --yes -- %command%`); SRS never edits Steam's or a launcher's files.
    All three were tested on a made-up card only; SRS has never changed a real card's fan, and how a real card's
    firmware follows a curve between and above its points is not checked yet.
    **New in 3.0: NVIDIA cards - UNTESTED, no NVIDIA card was ever used.** Through `srs-burnerd` and NVIDIA's own
    library (NVML, loaded by the service at run time only for an NVIDIA card; for tuning the window and the command
    line never load it, they ask the service; SRS is not linked to it and never needs it): the core
    clock offset (at most +300 MHz, the number typed above +150 MHz), the memory clock offset (at most +1000 MHz), the
    power limit (**never above factory**) and a core clock lock, with the same warnings, agreement and ways back as for
    AMD; the voltage / clock curve is only shown (`burner curve`). A yellow line on the tab and every warning say it is
    untested. Tested only against a stand-in for NVML and NVAPI; **if you have an NVIDIA card and try it, please
    report what you see.** The searches, the fan, changing the curve, profiles (and with them the launch options), the
    start-up profile, Save for LACT and a power limit above factory stay AMD-only in this version.
    **New in 3.0: expert pages, read only** (off until **Options -> Show expert GPU pages in SRS Burner**, which shows
    the agreement again and asks for I ACCEPT; `burner expert on`): **Power stages (VRM)** - detection only, with a
    **large warning (one button, OK, greyed for its first 2 seconds) every time it is opened** (`burner vrm` prints
    it first, every time): the card's GPU firmware version and file date, the firmware's I2C buses by name, the
    regulators' temperatures and the board's sensors labelled VRM (a sensor chip on an I2C bus or on USB is not read
    at all),
    with the public facts about the RX 9070 series' GPU firmware being reported to close the path to the regulator
    chips in late 2025; it never opens an I2C device, sends no I2C or SMBus traffic and loads no module, and SRS has
    no regulator write code. **Exact clock floor / ceiling** says whether the kernel has fpsflow's `debugfs.patch` (by the
    two files' names only); **Driver power details** shows what limits the card, its power limits, temperatures and
    the full `gpu_metrics`. Tested on made-up system files only.
  - **Core Cycler** (3.2, Benchmarks & Stress tab after SRS Burner; `sysreport-search cycle`) - tests **one CPU core
    at a time** under checked loads (Integer, Floating point, AVX2, AVX-512, SHA-256, Idle-to-load steps) while the
    rest of the CPU idles, and says which core is not stable at its **Curve Optimizer** (CO) setting: a wrong result,
    a load that stops responding, a machine-check error the kernel logs for that core, or a crash fails it, and the
    run goes on with the next core. Quick (about 2 min per core), Standard (about 6), Overnight (until Stop) or Custom
    (1-120 min per core); one thread, both threads, or each thread in turn, then both. The table shows each core's number and
    its Linux CPU numbers side by side, the failed load and when, machine-check errors (or "not checked" when the
    kernel log cannot be read), top clock and max temperature; errors from shared parts (L3 cache, memory
    controller, data fabric) are listed apart, and a late wait catches errors the kernel reports minutes later. A
    run record written before every step tells a crash from a stopped run (a shutdown or logout during a run counts
    as Stop when SRS is told to end; a desktop that goes away first cannot be caught, so press Stop before you log
    out), and **Resume** goes on after a restart.
    It also **reads each core's CO** from the CPU (read only; Zen 4 Raphael, through the ryzen_smu driver and SRS's
    GPU service; other families say "CO: not read on this CPU yet") and keeps it with the run ("core 2 failed at CO
    -25"). It changes no CPU setting (finding each core's best CO is the CO Search, next). Tested on made-up
    cores and a made-up ryzen_smu driver, and with Quick runs on a Ryzen 7 7800X3D (all 8 cores passed); the CO read was
    checked there too: it read -25 while -25 was applied and -10 after the BIOS was set to -10 (raw words 0xFFFFFFE7 /
    0xFFFFFFF6). It shows the CO in effect, which can differ from the BIOS when a boot-time tool (ZenSMU, ZenTune,
    ryzenadj) changes it.
  - **CO Search** (4.0, Benchmarks & Stress tab after the Core Cycler; `sysreport-search co-search`) - finds, **core by
    core, how far your Curve Optimizer can go down** and still pass the checked loads, and gives you one value per core to
    type into the BIOS. It writes the CO through SRS's GPU service (`srs-burnerd`), one core at a time and read back on
    every core, and puts every core back to its start value when it ends. Each core's own BIOS value is tested first; the
    core then goes down 2 at a time (Quick), tests 1 step above the first failure, backs off 2 counts (never above its
    BIOS value) and tests that with the Standard set; at the end every found value is tested together. The loads are
    fixed (every checked load the CPU can run, one thread of the core, its sibling idle); a full 8-core search from BIOS values of -10 to the default lowest CO is about
    6 hours 24 minutes (the start dialog shows the estimate for your PC). It asks for a CPU agreement first (you, then the administrator for the service), **warns** when
    another SMU program (ZenTune, ZenSMU, RyzenAdj) runs and lets you choose (only for the programs it named), writes a record before every change so a
    crash is recognised and **Resume** goes on, puts the values back by itself when the window dies (a heartbeat of
    20 s), and says in red "Check the CO values" when it cannot confirm the start values are back. A safety stop is not
    resumed; the command line's exit code 3. It writes only on a Zen 4 desktop Ryzen 7000 (Raphael) with one CCD and all
    8 cores, and is read only elsewhere. Tested on made-up cores and a made-up ryzen_smu driver. One CO write step (one core, one step toward 0, returned and read
    back) was checked on one real PC, a Ryzen 7 7800X3D, on 2026-12-08, and searches started and ended there put every core back to its start
    value; a full 8-core search has not been run on real hardware. Stop other SMU tools first: the driver's command
    buffer is shared and a busy mailbox can hang it.
  - **Memory Test** (4.0, Benchmarks & Stress tab after the CO Search; `sysreport-search memtest`) - tests the **RAM itself**
    with SRS's own test patterns and says whether a memory setting (EXPO / XMP, a timing, VSOC, FCLK, the reference clock)
    is stable. A **profile** says which of the 12 tests run, in which order, for how many cycles: five are built in (Quick
    about 1.5 min on 14 GB, Light about 4 min on 16 GB, Standard about 9 min on 17 GB, as measured on a Ryzen 7 7800X3D with DDR5-6000; Heavy about 70 min and Extreme about 6.5 h on 20 GB are estimates), your own are plain `.srsmt`
    files, and a TestMem5 `.cfg` file can be opened - SRS then lays **its own tests out like that profile** (its tests are
    not TestMem5's, results are not comparable, and no TestMem5 file ships). The tests run in a separate process on
    worker threads, each on its own locked, pinned area; every wrong word is re-read to tell a read error from a stored
    one; the kernel is watched for machine-check, "Memory failure" and ECC (EDAC) reports; a safety net gives memory back
    to the desktop when it runs short. The verdict is **green** only when nothing less certain happened, **orange** when no
    error was found but something makes the pass less certain (each reason named, for example "the area was not fully
    locked" or "late-error wait skipped"), **red** for any error. A run record written before every step lets **Resume**
    go on after a crash; the report is saved (redacted by default) to `~/.cache/srs/`. It shows no physical address and
    cannot name a DIMM without ECC. Tested on small made-up areas and a test-only fault layer, and on three real runs
    (Quick, Light and Standard on a Ryzen 7 7800X3D: PASS, 0 errors); a real memory error, a real ECC report, a real crash
    with Resume and the Heavy and Extreme profiles are still untried.
  - **NVIDIA CUDA toolkit (optional)** - SRS explains what it is for and, on a PC with an NVIDIA graphics card (without one
    it is not offered), asks once before the first CUDA run when its runtime compiler (NVRTC) is missing
    (Install / Not now / Don't ask again), and offers it any time under **Options -> NVIDIA CUDA toolkit for GPU tests...** or
    `sysreport-search cuda-toolkit`: the exact command for your Linux, run in a terminal only after
    you confirm, with the package manager, sudo and pkexec only from the system folders (by full
    path, never from PATH); with ZLUDA it warns that the toolkit can break or remove ZLUDA and asks twice.
  - **SRS Pi** - pi to 128 thousand ... 32 million digits (Chudnovsky, or Gauss-Legendre / AGM like
    SuperPi), one or more threads, every digit checked against built-in SHA-256 checksums.
  - **Crypto** - AES-128-CTR and SHA-256 in MB/s, with AES-NI / SHA-NI and in plain C, one thread
    and all threads; FIPS test vectors checked first. **Prime Sieve** - counts the primes up to
    10^8 ... 10^11, checked against the known counts. Every run of the benchmarks above (all but
    Latency, which keeps its own last result; 4.2.2: the classic CPU Benchmark and IPI Delay are kept too) is kept in a
    **Benchmark History** (`~/.cache/srs/bench-history.tsv`) with a build tag, for fair compares.
  - **Benchmarks that explain their numbers** (4.3): every result ends with **Compared with earlier runs** - **vs last**
    and **vs best** against your earlier runs of the same test, options and build (green better, red worse, grey `~`
    within the row's normal run-to-run spread; `~/.cache/srs/bench-rows.tsv`), with a note when a BIOS setting or a run
    condition changed since that run. An orange warning says when another program was busy during the run (10 % of the
    whole CPU, or 50 % of one core by one program); a **Run conditions** line names the CPU driver, governor, EPP, boost,
    clock range, tuned profile, sched_ext scheduler and THP the run used, with a warning when one lowers results; Cache &
    Memory says when RAM speed is "much lower than your usual" (often memory interleaving or a channel off in the BIOS).
    On AMD CPUs with two CCDs (Ryzen 5000 and newer) the CPU Benchmark and Cache & Memory can **Run on** one CCD
    (`--run-on ccd0|ccd1`). The
    Core Cycler and the CPU checks add a note under a core that also handled most of one device's interrupts.
  - Every benchmark asks before it starts (the command line too; `--yes` skips the question). **Tested on one PC** (Ryzen 7 7800X3D, Radeon RX 9070 XT,
    wired network): parts that need other hardware may have a bug or two - please report them on
    [GitHub Issues](https://github.com/eugenesflanagin-spec/srs-sysinfo/issues) with your hardware
    and the report SRS made. Details in the [CHANGELOG](CHANGELOG.md) (Known limits).
  - **GPU features, what was and wasn't run.** The Vulkan tests,
    GPU Burnin and the GPU Compute comparison ran on lavapipe (the Mesa software renderer) in the automatic
    tests. GPU Burnin's 2.4 kernel ran on my RX 9070 XT with all four back ends, FP32, 0 errors: CUDA via
    ZLUDA about 17.2 TFLOPS, Vulkan 16.2, OpenCL 13.4, ROCm / HIP 13.0. Nothing was
    run on NVIDIA hardware. The built-in CUDA kernels
    (PTX, 2.3) were checked offline and against a fake driver, and the GPU Compute comparison ran every
    CUDA row from them through ZLUDA on my RX 9070 XT (cuBLAS FP64 "not available": ZLUDA's cuBLAS has
    none); GPU Burnin with CUDA was not run on the real card, and nothing CUDA on NVIDIA hardware.
    GPU Tuning and `gpu-burn --json` / `--watch-kernel` (2.6) were built and tested on made-up `/sys` files, a
    stand-in for Tux Burner's service, lavapipe, a fake GPU runtime and made-up kernel log lines; on the real
    card, `gpu-tune status` was read once and `gpu-burn --json --watch-kernel` passed one run on the RX 9070 XT,
    but the watch has never seen a real GPU reset; the status matched what LACT shows, and a real Tux Burner
    service was not asked. SRS Burner's **Try a setting** (3.0) - the agreement, the warnings, Apply,
    the go-back buttons, `burner apply / restore` - was tested on a made-up card, against a stand-in service
    and `srs-burnerd`'s test build, and **once on a real card**: on my RX 9070 XT (LACT running, **Test anyway**), one
    manual change was set correctly, and I checked the value in LACT; GPU Compute ran on that card on all 5 back
    ends. The searches, the start-up profile, the fan controls, Apply through LACT and NVIDIA cards were not tried on
    a real card, and other cards may show bugs. **Find a
    safe undervolt** (3.0) was tested only on a made-up card with a scripted stand-in for GPU Burnin (every way a step
    can fail) and one short run of the real GPU Burnin on lavapipe (a CPU renderer); it has **never searched a real
    card** yet. **Find a safe overclock**, **Find best efficiency** and **Find best VRAM speed** (3.0) were tested the
same way on a made-up card (no real GPU Burnin in their searches); GPU Burnin's **VRAM pattern load** (3.0) ran only
on lavapipe (32 MiB of the PC's memory: two clean runs, and one with three wrong values put in on purpose, which it
found), before its latest changes; the stop at the first wrong value, the closing check and the fill one part at a
time ran only through a fake back end in the PC's memory; none has touched a real card yet. The **expert pages** (3.0) were
tested on made-up system files only (a made-up card, board, firmware files, debug folder and Run as root list); what
a real driver, a real patched kernel and real board sensors show is still to be checked. Also not tried for real (3.0): a real NVIDIA PC and NVIDIA's real `libnvidia-ml`, `libcuda`, `libnvrtc` and `libcublas` (only made-up stand-ins; how SRS finds ZLUDA's CUDA library was tried on made-up folders only - please report it if SRS no longer finds ZLUDA), the CUDA toolkit offer on a PC with an NVIDIA card, a real LACT importing an entry SRS saved for it, GPU Burnin's new checks on a real card (the VRAM load's 512 MiB floor and "only part tested" note, the stop when a temperature sensor stops answering), and installing or removing the packages on a real system (the removal steps ran as copies on made-up folders); the full list is in the release notes and the [CHANGELOG](CHANGELOG.md) (Known limits). New in 3.1 and not yet tried by
me on the real PC (automatic tests only, on made-up logs and files): the Problems and errors page on this PC's real
logs, the Explain an Error... entries, the searches' temperature limit above 100 °C and the MSRs item's decimal table. The 2.6 GPU Compute comparison speed-ups were measured on that one RX 9070 XT (one
    10 s run before and one after, numbers above and in EVIDENCE.md); other GPUs were not measured. GPU Burnin ends by itself on a
    driver error, a GPU that stops answering, a piece of work that takes far too long, or a
    temperature at the limit (default 100 °C); it never changes clocks, voltages or fans.
  - **Device ID Lookup** (Tree / Scan / Info modes over hwdata `pci.ids` / `usb.ids` / systemd-hwdb)
    and **Find** (regex over a `srs-sysreport` folder, with highlighting and F3 navigation).
  - **Update hardware lists** (2.4, Tools page; `sysreport-search update-lists`) - downloads the newest
    `pci.ids`, `usb.ids` and `pnp.ids` from their official sources, only when you ask, into
    `~/.local/share/srs/lists` (no root); each download is checked first, and SRS uses whichever copy is
    newer, yours or the system's.
  - **ACPI method evaluation** (2.4, Tools page, for experts) - evaluates one ACPI method you type, as
    root, through the `acpi_call` module, and logs every call. Off until you accept a warning once:
    **this can change hardware state**.
  - **CPU Tuning** (4.0, Tools page > **CPU Tuning...** or the same button on the Processor page, or `srs-gui --gui-open=cputune`; `sysreport-search cpu ...`) - one
    window that shows what the CPU is doing and what holds it back: the tabs **Monitor** (power, current and temperature
    limits with their use, "Held back by", voltages, FCLK / UCLK / MCLK, the base clock, a chart of the last 600 readings and a
    machine-check strip; a kernel log that has wrapped is completed from the systemd journal, since boot when the journal still reaches that far back, 4.0.1), **Per core** (clock, requested clock,
    voltage, temperature, Curve Optimizer, CPPC rank; per-core power and C0 appear when a PM table has them), **Checks** (four timed CPU
    checks: boost by core count, clock stretch & frequency, V/F picture, efficiency; each asks first and is gated with SRS's
    other loads), **Limits**, **Curve Optimizer** and **Profiles**. Five new
    items sit behind it: CPU Monitor, Machine Checks, MSR Viewer, UMC Registers and EC Registers (live). The readings were confirmed on a real
    Ryzen 7 7800X3D (2026-12-07); a field not compared with a real CPU yet carries "(not checked on a
    real CPU yet)", and nothing is shown as 0 or as clean when it was not read. All four checks have run on that PC (2026-12-07).
    **Live CPU settings**: the Limits tab changes the PBO limits (PPT, TDC, EDC, and Tctl lower only), boost, the energy preference
    (EPP) and the highest clock; the Curve Optimizer tab sets each core's CO by hand and has **Check this CO** (a clock-stretch check, then the
    Core Cycler's Standard set, on the values in use); the Profiles tab saves, compares and applies CPU profiles (only when you press Apply).
    The same through `sysreport-search cpu-tune`. Everything is **live**: the start values always come back (Back to BIOS values, closing the
    window, quitting SRS, the command ending, a hung window after about 20 s, a safety stop, a restart), nothing is applied at start-up, and
    there is no "keep" choice. Every write goes through SRS's GPU service after the CPU agreement (version 2), only on a Zen 4 desktop Ryzen
    7000 (Raphael) with one CCD and all 8 cores, and is read back; a difference puts the start values back. Fmax, the PBO scalar and a fused
    Tjmax are "not read" and never set. **Tested on one PC** (a Ryzen 7 7800X3D; the automated tests use made-up hardware): these ran
    there, read back, with the start values back at the end - a core's CO one step toward 0 and back
    (`cpu-tune check-write co`) and several cores' CO set by hand on the tab; PPT, TDC, EDC and Tctl each one step lower and back
    (`check-write limits`); boost off and on; one core's highest clock 100 MHz lower and back; a one-step profile saved, compared and
    applied with `cpu-tune profile`; Check this CO (core 7 in the window, cores 1, 4 and 5 with the same two checks from the command
    line). Not checked on a real CPU: the EPP (the `performance` governor locks it), raising a limit, the Profiles tab and Back to BIOS
    values in the window, and the automatic returns after a hung window, a stopped or removed service, a crash or a kexec (made-up
    hardware only).
    User guide 9.27 (9.27.8: the agreement, the bounds and what SRS never does).
- Live sections (sensors, clocks, counters, GPU, disk performance) refresh on a timer.
- Hot-keys (classic view): Ctrl+F Find, Ctrl+L Lookup, Ctrl+D ALL Dev, Ctrl+M Menu, Ctrl+S Save, Ctrl+H Highlight,
  F3 / Shift+F3, F5 Refresh, F1 Help, Esc closes a panel. In the new main window Ctrl+F goes to
  the search box (Ctrl+Shift+F opens Find), Alt+1 ... Alt+0, Alt+-, Alt+= and Alt+Backspace jump to a page,
  Ctrl+T adds a tab, Ctrl+W closes the tab in view, Ctrl+PageUp / Ctrl+PageDown step through the tabs
  and Ctrl+G opens The Big Top (2.5).

## System tray

Like SIV's Icon Tray, SRS shows a tray icon (needs `libayatana-appindicator`; KDE Plasma, XFCE,
GNOME with the AppIndicator extension) with a live CPU / GPU temperature and load tooltip and a
menu (Show SRS / Hide to Tray, The Big Top (Task Manager), Sensors, Processors, Stress & Burnin,
Benchmark, Find, Explain an Error (3.1), the SRS Menu, Quit SRS; middle-click toggles). The first time the close button only hides SRS to the tray, a
notice says how to quit. **Menu -> Options** sets: tray icon, Close button hides to
tray, Minimize hides to tray (X11/XWayland), Start hidden in tray, and Start with the desktop
(autostart into the tray). `srs-gui --gui-tray` (or `--tray`, 2.5) starts hidden. The tray menu and the
close notice say **Quit SRS**. See [CHANGELOG.md](CHANGELOG.md).

**Live tray meters** (2.5) are separate icons, one per meter, redrawn every second and kept updating
while SRS is hidden. **They are off by default**; turn them on in **Menu -> Options -> Customize Task
Manager (Performance tab, tray meters)...** (the Task Manager Settings): tick **Live Telemetry Icons**,
then the meters (CPU Meter, Memory Used and GPU Meter at first). Left click opens The Big Top's
Performance tab; right click has Open SRS, Settings..., the meter list and Quit SRS. The icons stay
together in the order of the settings ("SRS 01 CPU Meter", ...); **Tray Position** keeps the SRS icons
with the hardware icons (Normal) or in the tray's first group (First) - the desktop still decides the
final order. On Plasma, Configure System Tray > Entries > Always shown keeps them out from under the
tray arrow. The same dialog sets the update speed (every 0.25 s to 5 s), the first page, per-core CPU
units, Keep Running in the
Tray When the Window Is Closed, Start Minimised to the Tray at Login and a summon shortcut (bound
through the desktop's portal; Ctrl+Shift+Esc suggested). The meters speak StatusNotifierItem over
D-Bus directly, so they need no libayatana-appindicator; tested on KDE Plasma (a test tray), not yet on
GNOME, XFCE or other trays.

## Live updates

Live sections refresh smoothly: each refresh is drawn off screen and only the lines whose values
changed are copied to the window, so the text no longer blinks, the scroll position stays put, and
an unchanged panel isn't redrawn at all. With the Sensors panel open this halved SRS's CPU use
(about 4% to 2% on a 7800X3D).

**Menu -> Options -> Text size** (2.7; **Ctrl + Plus / Minus / 0**, or **Ctrl + mouse wheel**) makes all of SRS's text larger or smaller, 50 %
to 300 %, in its main window, classic view and tool windows - the reports' columns grow with it, so tables stay lined up - and is saved as `Text Size=`.

**Menu -> Options -> Update interval** sets how often live panels refresh: *Default* (each panel's
own rate; the classic main window every 2 s; the Overview and the key-fact tiles every 3 s), 0.5, 1, 2, 3, 5 or 10 seconds, or *Paused* (press F5 to
refresh a panel by hand). Applies at once to every open window and is saved as `Update Interval=`
(milliseconds; 0 = default, -1 = paused) in `~/.config/srs/SRSDEF.ini`. Stress & Burnin always
updates its status every second.

## Dark mode

**Menu -> Options -> Theme**: *Light (SIV classic)*, *Dark*, or *Follow desktop*. Until you pick
one, the new main window follows the desktop and the classic view starts light. Dark
mode uses a dark panel with SIV's colour palette brightened so it stays readable, dark buttons and
graphs. *Follow desktop* reads the desktop colour scheme from xdg-desktop-portal
(`org.freedesktop.appearance color-scheme`, set by KDE Plasma / GNOME) and switches live when you
change it; without a portal it falls back to `GTK_THEME` or `~/.config/gtk-3.0/settings.ini`.
Changes apply at once to every open window and are saved as `Theme=` in `~/.config/srs/SRSDEF.ini`.

## Root-only data

SMBIOS serials/UUID, DIMM SPD, SMART, ACPI tables, MSRs and full PCI config space need root, and
(2.4) the AMD memory controller registers (Memory Timings, through the ryzen_smu driver), the GPU's
VBIOS image (the driver's copy), GPIO pin states, RAPL power, the EBDA and the UEFI System Table /
ESRT details. (3.1) The MSRs item shows the registers twice: in hex, and in a second table **Values in decimal
(and units)** - counts with thousands separators, the MPERF / APERF ratio and average clock, the energy counters in
joules, the P-state numbers and the CPPC byte fields.
Either use **Menu -> Run as root** (one `pkexec` prompt; the results are cached in
`~/.cache/srs/root` and every panel shows them from then on), or run the CLI with `sudo`
(`sudo sysreport-search -save`): as root it uses the invoking user's cache, or collects one
first if none exists. SMART skips USB-attached disks unless `SRS_SMART_USB=1` is set.
(4.2) For each NVMe drive it also runs the read-only `nvme id-ctrl` (needs `nvme-cli`) and saves `nvme-idctrl-<dev>.txt`:
the SLC cache size test uses only its HMPRE value, to say whether the drive borrows some of the PC's RAM (DRAM-less)
or likely has its own DRAM. The file holds the drive's serial number; SRS reads only the `hmpre` line and never shows the file.

**Menu -> Options -> Refresh root data at boot** keeps that cache fresh without any prompt: it
enables the packaged `srs-root@<you>.service` (one `pkexec` password prompt when you tick it),
which runs the same read-only `srs-root` collector as root once at every boot, at the lowest CPU
and disk priority, and hands the files to you. SRS itself still runs as your user. Untick to
disable it. By hand: `sudo systemctl enable --now srs-root@$USER.service` (or `disable`).

**SRS's GPU service (`srs-burnerd`, 3.0).** SRS 3.0 brings its own GPU tuning, **SRS Burner**.
Its root part is a small service, `srs-burnerd`, that the SRS Burner (GPU Tuning) tab and `sysreport-search burner` ask
about the cards. It is the only part of SRS that ever changes a graphics card's settings, and it holds every
safety limit: from 3.0 it changes an AMD card's **voltage offset, core clock offset, memory clock and
power limit**, its **fan curve and zero RPM** (never while LACT runs or is set to start, or while CoolerControl's settings - which it reads - control a graphics card's fan), and can
put it back to factory settings; and (untested: no NVIDIA card was ever used) an NVIDIA card's clock offsets, power
limit and clock lock. The SRS Burner tab's **Try a setting** page and
`sysreport-search burner apply / restore` (3.0) ask it for a change after a warning for every change; each
user accepts the agreement once more for themselves (Unlock GPU tuning... or `burner agree`). It also
holds the window's **tuning session**: it notes what the driver's table showed before the window's first change and,
if the window stops answering for 20 s, puts it back by itself after a 15 s quiet wait (one attempt, through every
check below; a reason that passes - the card asleep, LACT running, a GPU reset - only delays it, for at most 1 hour;
if it cannot, an error in its log and "Last Automatic Return: FAILED" in `burner status`, and the card is left
alone). When its checks would refuse that return already, the window says so before the first change and asks you
to type NO RETURN. It watches the kernel's own "card was reset" messages and changes nothing on a card for 15 s after a reset
(`burner events` lists them). The searches (**Find a safe undervolt**, **Find a safe overclock**, **Find best
efficiency**, **Find best VRAM speed**; `burner search ...`) use it too: one
tuning session for the whole search, every step a change through all its checks, the start values back at the end
(or by the service itself if the search dies; 3.1.0: the service too never puts back an offset the card had at a
GPU reset it saw, it puts 0 instead) - 3.1.0: never a start voltage or core clock offset that crashed the
card (the memory clock is put back as it was: a search never lowers it); then the value the search just checked, the last value SRS checked on the card, or factory settings, said plainly. Installing SRS never switches it on. To use it (one administrator password each):

    pkexec /usr/lib/srs/srs-burnerd --setup                       lets you ask it (reading only) and switches it on
    pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1  accepts the GPU tuning agreement: unlocks changes
    pkexec /usr/lib/srs/srs-burnerd --remove                      switches it off again
    pkexec /usr/lib/srs/srs-burnerd --setup --accept-cpu-agreement=V   (4.0) accepts the CPU agreement (V from
                                                                        `srs-burnerd --cpu-agreement-version`); it switches nothing off
                                                                        (version 2, the current text, also covers the CPU limits, boost and profiles;
                                                                        a version 1 acceptance no longer unlocks any CPU change)
    pkexec /usr/lib/srs/srs-burnerd --set-limit cpu-ppt-max=W | cpu-tdc-max=A | cpu-edc-max=A | cpu-tctl-max=C   (4.0) the highest PBO limits it sets (`cpu.conf`);
                                                                        above the default needs --i-accept-the-risk, lower needs nothing

Removing the SRS package does the same `--remove` for you: it switches the service off and deletes the list of
allowed users and the accepted agreement (and a start-up profile). If you install SRS again, run `--setup` and
accept the agreement again. A limits file (`/etc/srs-burner`) and the service's notes (`/var/lib/srs-burnerd`) stay
until you delete them; the removal says so. If SRS changed the card since the PC started, the card keeps those
values until the PC restarts.

**Programs that conflict with GPU tuning** (3.0): Tux Burner's service `tux-burnerd` (SRS 3.0 replaces Tux Burner),
CoreCtrl's helper and, with an NVIDIA card, GreenWithEnvy or nvidia-settings must not change a card at the same time
as SRS, so the service refuses every change while one runs. Unlock GPU tuning... (and `burner agree`) names them
above the tick box and, only after I ACCEPT, switches Tux Burner's service off with one `pkexec systemctl disable --now`
(`tux-burnerd.service`, and `tux-burnerd.socket` if it has one); CoreCtrl and GreenWithEnvy have no
service to switch off, so you quit them. Nothing is deleted: Tux Burner's files and profiles stay (Import from Tux
Burner... still reads them), and `systemctl enable --now tux-burnerd.service` switches it on again. If the password
is not given, the agreement stays saved and the page shows **Switch them off...** to try again. `--setup
--accept-agreement=1` switches Tux Burner's service off too (one line per unit). LACT and CoolerControl are never
switched off: SRS works alongside them, and the CoolerControl line gives the GPU service's answer (it "does not
control this card's fan", or it "controls a graphics card's fan: SRS leaves that fan to CoolerControl").

> **GPU tuning is at your own risk.** Changing a card's voltage, clocks or power limit can freeze the screen,
> crash programs and games, restart the PC, lose unsaved work and give wrong results without an error. A raised
> power limit, or anything that makes the card draw more power or run hotter, can **overheat or permanently damage
> the graphics card, its power cables and connectors, and the power supply**. The card's maker may refuse warranty
> for damage from running outside factory settings. SRS comes with no warranty (GPL v3, sections 15 and 16); you
> alone are responsible. Switching the PC fully off and on returns the card to factory settings (unless a start-up
> profile or another program such as LACT applies its own). Read the whole agreement: `srs-burnerd --agreement`.

Before every change the service checks, by itself: the card (PCI address and ids); **LACT** (while it runs, a
change is refused unless it is asked as a test); the **driver's own range**; the **undervolt floor −110 mV** and
no overvolt; the **core clock ceiling +1000 MHz** and, past **+500 MHz**, that you confirmed it; the **power limit
never above the card's own maximum** and, above the factory limit, that you confirmed it; and, because the
driver's commit sends its **whole** table of staged values, that **every other value in that table** is inside the
same limits (so while LACT's -121 mV, below the floor, sits in a card's table, SRS changes no voltage or clock on it
unless the same change sets the voltage inside the limits, and no power limit either: on some kernels a power-limit
write may also send the staged values). It writes in a fixed
order (every OverDrive value staged and committed; the driver's answer to the commit counts), reads every value
back and puts the earlier values back if the card did not take a change (never a value outside its limits). While
LACT runs it changes nothing, unless an administrator allowed "test anyway" (`--set-limit allow-lact-override=1`). The limits change only with `pkexec /usr/lib/srs/srs-burnerd --set-limit ...` (a strong
warning and `--i-accept-the-risk` to move one past its default) - also from the window: **Limits and LACT...** in the
Limits box of Try a setting (3.0) shows the floor, the ceiling and the LACT override with where they come from, and
runs that same command through pkexec (the administrator password each time; past a default the same strong warning
and the typed I ACCEPT first; the window never writes the limits file itself). Only the users set up this way may ask it (with
nobody set up, nobody gets in, not even root). Without the service the SRS Burner tab reads the card by itself,
as before. Details: `man 8 srs-burnerd` and the User Guide's SRS Burner chapter. **Tested only on made-up cards**
(a stand-in for the amdgpu driver that records every write) and against Tux Burner's service on the same requests;
on a real card it has made only one manual change (Try a setting on the author's RX 9070 XT, LACT running, Test
anyway: set correctly, checked in LACT), so the first real use of everything else may show bugs -
please report what you see, and which card it was. **NVIDIA cards (3.0):** the service also changes an NVIDIA card's
clock offsets, power limit (never above factory) and clock lock through NVML, and reads its curve. On a PC with an
NVIDIA card (only there) `--setup` adds a drop-in to the service's unit,
`/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf`: the NVIDIA device files, and - only once the GPU
tuning agreement is accepted - a line naming the capability `CAP_SYS_ADMIN`, which the NVIDIA driver asks for before a change (as
its open kernel module's source reads - not yet checked on a real card). **What the capability costs (4.2.2):** `CAP_SYS_ADMIN` is the
widest of root's split-off powers, and since 4.2.2 the service's unit holds it always, on every PC, because the kernel lets only a
program with it ask an NVMe drive which power state it is in (Power Usage and the report's NVMe list show that). With it the
kernel checks nothing else for an NVMe command (opening the drive read-only does not limit it), so someone who broke into the
service could send any drive any administration command (format, sanitize, a firmware update), reset it, or read and write a
single-namespace drive's raw data. What stands in the way: the service's own code sends a drive only two read commands
(Identify and Get Features, feature 2, every other field fixed), refuses everything else before it reaches the drive and has no
code that writes to a drive; only the users on its list may talk to it; and the unit's other rules stay (no network, a read-only
disk, a read-only `/dev`, a system call filter that blocks the mount calls, `open_tree`, the key ring calls and loading
modules; `systemd-analyze security` 1.6, with or without the drop-in). It asks only drives that work normally over PCIe, sets
no time limit shorter than the kernel's (so its question never gets a slow drive reset) and leaves a slow drive alone for 10
minutes. **NVIDIA PCs:** where the NVIDIA agreement has not been accepted,
the service's own agreement check is now the only barrier to NVIDIA clock and power-limit writes (before 4.2.2 the missing
capability blocked them too); AMD PCs are not affected. The service no longer drops the capability at its start. To remove the NVIDIA drop-in: `sudo /usr/lib/srs/srs-burnerd --remove`, or delete
the file and run `sudo systemctl daemon-reload && sudo systemctl try-restart srs-burnerd.service` (NVIDIA tuning then
stops working); to keep the card read-only, do not accept the agreement. `--remove` and removing the package delete
the drop-in. NVML is used only when it is the loaded NVIDIA driver's own (a root-owned file, the same driver version
as the kernel module). **Untested on any real NVIDIA card** - only against a stand-in library; please report what
you see.

## Command line

    srs-gui -save                          SIV's default item set to the console
    srs-gui -save=FILE                     ... to a file
    srs-gui '-save=[cpuid][sensors]=FILE'  chosen items (SIV syntax); [all] = every item
    srs-gui '-save=[all]=FILE'             every item, serials / UUIDs / MACs / host name masked (the default);
                                           3.1: includes [problems] (log lines, IP addresses and user name masked too)
    srs-gui '-save=[all]=FILE' --no-redact every item, identifiers kept
    srs-gui --list                         every item: id, category, bucket, group, title
    srs-gui --report-issue                 how to report a problem: the GitHub form address and what it asks for (4.2)
    srs-gui guide ITEM [--print]           open the user guide at ITEM's section
    srs-gui id 1002:7550 | find PATTERN | devices
    srs-gui burn --threads N --seconds S [--mode same|swap] [--load NAME] [--limit C] [--accept-high-limit] [--cool S] [--cycles N]
                 [--memory N [--memory-mb MB]] [--sync N] [--disk N [--disk-mb MB]] [--disk-dir DIR]
    srs-gui cycle [--preset quick|standard|overnight] [--minutes N] [--loads int,fp,avx2,avx512,sha,steps]
                  [--threads one|both|cycle] [--cores 0,2,3] [--resume] [--skip-late-wait] [--no-redact] [--yes]   Core Cycler (3.2)
    srs-gui memtest [--profile quick|light|standard|heavy|extreme|FILE] [--cycles N] [--time-pct P] [--workers N]
                    [--memory-gb G | --per-worker-mb MB] [--headroom-mb MB] [--stop-on-error] [--no-lock] [--resume]
                    [--skip-late-wait] [--no-redact] [--yes]   Memory Test (4.0)
    srs-gui memtest --list-profiles | --import FILE.cfg --print | --discard-record [--yes]
    srs-gui bench ac|as|dd|dw|ec|ep|lc|lp|pc|pp [--seconds S] [--yes]
    srs-gui ipi [--cpus N] [--rounds R] [--yes]    srs-gui latency [--max MB] [--yes]
    srs-gui pi [--digits 1m] [--threads N] [--yes]    srs-gui crypto [--yes]    srs-gui prime [--limit 1e9] [--yes]
    srs-gui os-latency [--samples N] [--tick-seconds S] [--only GROUPS] [--yes]
    srs-gui net [--local] [--internet] [--seconds S] [--streams N] [--yes] [--yes-internet]
    srs-gui gpu [--device N] [--seconds S] [--only TESTS] [--list] [--yes]
    srs-gui gpu-burn [--seconds N] [--backend vulkan|hip|cuda|opencl|auto] [--device N|all | --pci ADDR] [--limit C] [--accept-high-limit] [--yes]
                     [--json] [--json-live] [--watch-kernel] [--allow-rocm-rdna4 | --skip-rocm-rdna4]   for programs: JSON result, exit codes 0 / 10-15, GPU resets in the kernel log
    srs-gui burner status [--json] [--pci ADDR | --all] [--wake]   SRS Burner, read-only: what the card is set to, "Modified from stock", SRS's GPU service, LACT
    srs-gui burner plan [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W] [--factory] ...
                     what SRS's GPU service would write, by its own checks; changes nothing (gpu-tune = burner)
    srs-gui burner agree [--show | --withdraw]   the one-time GPU tuning agreement (type I ACCEPT on a terminal)
    srs-gui burner apply [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W] [--confirm WHAT=VALUE]... [--yes]
                     try a setting through srs-burnerd: a warning for every change, the typed number past a rated limit
    srs-gui burner restore start|stock|lact [--yes]   go back to how it was / factory settings / LACT's settings
    srs-gui burner search undervolt|overclock|efficiency|vram [...]   the searches (they can crash the PC; search --help)
    srs-gui burner fan [status] | curve T:S,... | zero-rpm on|off | auto [--yes]   the card's fan (AMD), with SRS's fan rules
    srs-gui burner live [--seconds N] [--csv FILE|-]  /  burner csv RUN   the live values; a search's steps as CSV (read only)
    srs-gui burner profile list|show|save|import-result|apply|rename|tier|delete|save-for-lact|import-tux-burner ...
                     named sets of values for one card; only apply changes the card (the same warnings as burner apply)
    srs-gui burner startup status | on NAME [--yes] | off | run   a checked profile applied after every login (off by default)
    srs-gui burner vrm [--json]          Power stages (VRM), detection only: a large warning first, every time (expert pages)
    srs-gui burner expert [status|on|off] | clock-limits [--json] | power-details [--json] [--pci ADDR]   the expert GPU pages, read only
    srs-gui gpu-compare [--backends vulkan,hip,cuda,opencl] [--seconds S] [--device N] [--yes] [--matrix-large off|4096|8192|auto] [--allow-rocm-rdna4 | --skip-rocm-rdna4]
    srs-gui cuda-toolkit [--check|--install|--ask-again|--never-ask]   the optional NVIDIA CUDA toolkit
    srs-gui update-lists [--list] [--yes]   newest pci.ids / usb.ids / pnp.ids into ~/.local/share/srs/lists
    srs-gui explain [--prev-boot|--since 24h|7d] [--all] [--json]   (3.1) the PC's warnings and errors, explained in plain words
    srs-gui explain --line "<a log line>"   explain one line from any PC (read only; identifiers removed unless --no-redact)
    srs-gui resets [--boots N]             (4.2.1) Reset history: how the last start-ups ended, the AMD reset reason (read only)
    srs-gui sensors --log FILE|- [--interval S] [--duration D] [--sensors PATTERN,...] [--pm-table]   (4.2.1) the sensor log (read only)
    srs-gui --gui-open=cputune             (4.0) the CPU Tuning window: what holds the CPU back, chart, machine checks, per core; live limits, boost, CO and profiles
    srs-gui cpu status [--json] | monitor [--once|--count N] [--interval S] [--json|--csv] [--pm-index LIST] | mce [--follow]   (4.0) what the CPU does, read only
    srs-gui cpu-tune status [--json] | agree | set-co C=V,.. | set-limits [--ppt W] [--tdc A] [--edc A] [--tctl C] | set-boost [--boost on|off] [--epp WORD] [--max-mhz N [--core C]] | profile list|show|compare|save|apply|rename|delete | check-write co|boost|limits   (4.0) CHANGES the CPU, live, held in the foreground; asks first; the start values come back (exit 3 for a safety stop and also for start values not confirmed back; the printed words say "NOT confirmed back")
    srs-gui cpu checks boost|stretch|vf|efficiency [--cores LIST] [--secs N] [--yes]   (4.0) a CPU load: asks first; exit 0 clean, 1 found something, 3 not possible or not complete, 130 stopped
    srs-gui --gui-open=explain             (3.1) the window's Problems and errors, cursor in Explain a line (also Menu -> Explain an Error...)
    srs-gui gpu-top [--list|--dump|--gpu-metrics|--smi|--tui|--process|...] [-J] [--device N [--wake]] [--pc]   The Big Top's GPU view (also big-top; GRBM only with --pc, sleeping GPUs only with --wake)
    srs-gui --tray                         start with only the tray icons (SRS's own and / or the live meters)
    srs-gui work [--threads N] [--seconds S] [--only GROUPS] [--libs zlib,zstd,lz4,xz] [--single] [--yes]
    srs-gui compute [--threads N] [--seconds S] [--tests LIST] [--code auto|c|sse2|avx2|avx512] [--single] [--yes]

`sysreport-search` takes the same commands. `--help` lists them all; the full reference is in
the user guide (`/usr/share/doc/srs-sysinfo/SRS-User-Guide.pdf`, menu entry **SRS User Guide
(PDF)**, or the **Guide** button / F1 on any tab or panel), sources in [docs/](docs/).

## Safety

Read-only except where said below: apart from SRS Burner's GPU service (`srs-burnerd`, at the end of this
section) nothing is written to sysfs, devices or firmware. No I2C/SMBus/DDC access apart from the PMIC opt-in below,
no hidraw, no SMU commands apart from the Core Cycler's CO read, the CO Search's CO write, the 4.0 CPU reads and CPU Tuning's live limits below, no network traffic apart from `ping` to the default gateway in the
Ping item, the Network Benchmark's internet speed test, which runs only after you say yes to
its own question, and **Update hardware lists** (2.4), which downloads three name lists only when you
ask. The Memory Timings page reads the AMD memory controller through the ryzen_smu driver's `smn`
file: srs-root writes an address there, which only selects what the driver reads (4 bytes; never the
8-byte form that writes a register). Two 2.4 opt-ins, off by default and asked about first, go
further: **Read DIMM voltages from their PMIC chips** reads the modules' power chips over SMBus
(`i2cdump`, byte reads, nothing written), and **Read the embedded controller** loads the kernel's
`ec_sys` module read-only for one copy of the EC registers. **ACPI method evaluation** (Tools, for
experts) is the one feature that can change hardware state: it runs BIOS code you choose, only after
a one-time warning, and logs every call. Burner and benchmarks never start on their own (not from `-save` either), and
every benchmark asks before it starts. Root-only
data comes only from `srs-root`'s cache in `~/.cache/srs/root`. Since 2.5 The Big Top's Performance
tab can also change things, only when you click and always after asking first for anything that ends,
stops or turns off: it ends, pauses or re-prioritises processes (never PID 1 or kernel threads, never a
reused PID; another user's process only through a polkit password), turns startup apps on and off in
your home folder only (never `/etc`; removed entries go to a restorable trash, Undo survives a
restart), starts and stops services and disconnects sessions. Its GPU tabs only read. **SRS Burner (GPU
Tuning)** reads the card's files in `/sys`, asks SRS's GPU service `srs-burnerd` two read questions (`status`,
`gpu_capabilities`) and reads LACT's settings file; it never contacts LACT's service and never writes to a graphics
card itself (nor does `burner plan`). Its **Try a setting** page and `burner apply / restore` (3.0) send one change
request to `srs-burnerd` only after your one-time agreement and the confirmed warning for that change (Cancel is
the default everywhere); "Go back to LACT's settings" runs LACT's own command as you. `srs-burnerd` itself is the one
part of SRS that changes a card's settings (voltage offset, clocks, power limit, fan curve and zero RPM): AMD cards, and (untested) NVIDIA cards, only inside the driver's range and its own limits, only
after the administrator accepted the agreement for it, never while LACT runs unless asked as a test. For the
**Core Cycler** (3.2) `srs-burnerd` also answers one CPU read question, each core's Curve Optimizer value: through the
ryzen_smu driver it writes the per-core **read** message of its own table (RSMU 0xD5, Zen 4 Raphael only) and the
core's mask to the driver's `rsmu_cmd` and `smu_args` and reads the answer back. For the **CO Search** (4.0) it also
holds one CPU CO session, separate from the GPU's: after the CPU agreement (the user's and the administrator's, in
`/etc/srs-burner/cpu.conf`) it sets one core's Curve Optimizer value at a time with RSMU 0x06, from public sources, and
reads every core back after every set. The client names only "Core N" and a value, never a message or a mask; a positive
value is never written; this CO path never sends the all-core message (0x07), anything on MP1 or HSMP, or any message
but 0xD5 / 0x06 (its never-list is checked first on every send); it records every set first, stops at any mismatch and puts
the start values back, by itself when the window sends no heartbeat for 20 seconds. The CO Search's write is only 0xD5 / 0x06.
**CPU Tuning's live changes** (4.0) go through the same CPU session and need the CPU agreement version 2 (the current text; a version 1 acceptance
unlocks nothing): the manual CO (the same 0x06, never above 0), the PBO limits (one RSMU message each, 0x56 to 0x59 for PPT, TDC, EDC and
Tctl, read back from the PM table; no SMU "get" message) and boost, the energy preference and a core's highest clock (the kernel's own
cpufreq files, with a block of `ReadWritePaths=` in the unit; no extra capability). Never sent, and no code path for it: an all-core CO, a PBO scalar,
boost-override, overclock-mode, frequency or voltage message, anything on MP1 or HSMP, a positive CO (except a core's own start value, kept),
a Tctl above its start value, an MSR write, a fan write, a boot-time apply. Every value is checked by the service against bounds (the
administrator's maximums in `cpu.conf`, fixed floors), every change is read back, and the start values come back in the order CO, limits, clocks
when the session ends, the heartbeat stops for 20 s or a safety stop happens. Warn, don't refuse: another SMU program, a kernel-power program and
CoolerControl are warned about and you decide. Tested on one PC (a Ryzen 7 7800X3D): the manual CO, each of the four limits one step lower,
boost, one core's highest clock and a one-step profile went through this session there, each read back, and the session's normal end put the
start values back. The EPP, raising a limit, and the returns after a lost heartbeat, a stop of the service, `--remove`, a crash or a kexec, ran on made-up hardware only.
**CPU Tuning** (4.0) adds four more read questions to `srs-burnerd`
(`cpu_pm_read`, `umc_read`, `msr_read`, `ec_read`) and they only read: the PM table (at most once a second per user, across SRS's programs through a private file in `$XDG_RUNTIME_DIR/srs`), the named
memory-controller registers (SRS names a channel, never an address; the driver's `smn` file gets only the 4-byte select), the MSRs
on a fixed list of named registers (never a register that holds a kernel or physical address, and never the RAPL energy
counters: PLATYPUS), and the EC's 256 registers (through `ec_sys`, loaded read only on request and offered for unloading when
SRS quits). The service never opens an MSR file itself: systemd hands it each CPU's MSR file already opened read-only (`OpenFile=`,
systemd 253 or newer). Its one capability, `CAP_SYS_ADMIN` (4.2.2), is for the NVMe power-state read (`nvme_ps_read`, read only; see
the NVIDIA paragraph above). The CPU checks are the one load it starts, only after asking. **IR Blaster**
(2.5) sends infrared only when you press Send or Learn (the command line asks first); it writes only
IR Remote's codes file, keeping a one-time `.before-srs` copy. The **Memory Test** (4.0) writes no setting and loads no
module: it allocates and locks ordinary memory in its own process (the child has `oom_score_adj` 1000, so Linux ends the
test before the desktop), reads `/proc`, `/sys` (CPU, memory, EDAC, DIMM temperature sensors) and the kernel log, and
writes only its run record (`~/.local/state/srs/memtest-run.json`, `memtest.lock`) and its reports
(`~/.cache/srs/memtest-*.txt`, redacted unless `--no-redact`). It never starts by itself, warns instead of refusing
(except for bad input, a second run, another SRS load running beside it and an unwritable record), and a memory setting
that is not stable can freeze or restart the PC while it runs.
The **SLC cache size test** (4.2, Storage, `storage --slc`) is a real write load: one long new file of tens of GB on
the drive you choose, which means a little SSD wear. It keeps 5 % of the file system free (at least 20 GB, at
most 50 GB; read again every second), writes at most 512 GB, needs direct I/O (and NOCOW on btrfs) or does not start, always asks first, and leaves no
file behind: the file has no name while it runs and its space comes back at the end, also after Ctrl+C or a crash.

## Install

Every [release](https://github.com/eugenesflanagin-spec/srs-sysinfo/releases) has packages for
Arch, Debian 13, Ubuntu 24.04, Fedora 44 and openSUSE Tumbleweed, a generic tarball, and an
**AppImage** for any other distribution. On Arch: `yay -S srs-sysinfo` (AUR).

**AppImage** (one file, nothing to install, runs on distributions from about 2022 on, glibc 2.35+):

    chmod +x srs-sysinfo-<version>-x86_64.AppImage
    ./srs-sysinfo-<version>-x86_64.AppImage                  # the window
    ./srs-sysinfo-<version>-x86_64.AppImage --version        # with arguments it is sysreport-search
    ./srs-sysinfo-<version>-x86_64.AppImage srs-sysreport    # the full text report

It can update itself: AppImageUpdate (or a manager that uses it, such as AppImageLauncher) fetches only the changed
parts of a new release. **Run as root** works from the AppImage too (the helper script is copied
to a private folder first, because the administrator account cannot look inside a running
AppImage). The boot-time refresh (**Refresh root data at boot**) needs the distribution package.

**Flatpak** (sandboxed). Every release from **3.0.0** on has a `.flatpak` file (and its `.sha256`),
built by the release workflow from the tag's own source; if a later release has none, that build did not
work that time (the other files are complete without it). 2.7.0 and earlier have none. With the file
(put the release's version in place of `<version>`):

    flatpak install --user ./srs-sysinfo-<version>-x86_64.flatpak
    flatpak run io.github.eugenesflanagin_spec.srs_sysinfo

**Snap:** prepared (`snap/snapcraft.yaml`, built by the release workflow), not in the Snap Store
yet and not tried on a real system yet. SRS is not on Flathub either; see
[packaging/flatpak/SUBMIT.md](packaging/flatpak/SUBMIT.md) and
[packaging/snap/SETUP.md](packaging/snap/SETUP.md) for where that stands.

**Fedora (Copr): coming once the author enables it.** The source has what Fedora's Copr build service needs
(`.copr/Makefile`), but there is no Copr repository yet. When there is, `sudo dnf copr enable <owner>/srs-sysinfo`
then `sudo dnf install srs-sysinfo` will install SRS and keep it updated; until then use the `.rpm` from the release.

**A sandbox shows less.** Inside the Flatpak or the snap, **Run as root** is not possible (SMART
drive health, memory SPD, DMI serial numbers, MSRs, ACPI tables and the kernel log cannot be
collected there), The Big Top
sees only SRS's own processes, the system's helper programs are missing, and **SRS Burner (GPU
Tuning) changes nothing**: Try a setting and the searches need SRS's GPU service
`srs-burnerd`, a root service that only the distribution packages have and that a sandbox cannot
use. For everything, use the package for your distribution (the AppImage has everything except
SRS Burner's service). SRS says so itself: the Overview shows
"Running inside a Flatpak sandbox" with a **What is limited** button
([user guide 3.7, 3.8, 6.16](docs/USER-GUIDE.md#37-any-distribution---flatpak)).

**Virtual machines.** In a virtual machine SRS names it on the Overview ("Running in a virtual
machine (QEMU / KVM)") and in saved reports, and Processor > Hypervisor lists which readings a
virtual machine cannot give (sensors, SMART, memory modules, GPU details, power). SRS Burner is not
blocked there: an emulated card has nothing to tune, a card passed through to the virtual machine
is a real one (not tested). **Not tried yet:** SRS 3.0 as a Flatpak or a snap in real use (the
Flatpak was built once on my PC and only `--version` was started in it; the snap was not built here), and
SRS in a real virtual machine; the notice was checked on made-up machines in the tests (and the
2.7-based version of it in one real Flatpak sandbox).

## Build

    make native                 # srs-gui + sysreport-search for this machine
    make install-system DESTDIR=... SYSPREFIX=/usr
    make install                # per-user install into ~/.local
    make all                    # also i686/aarch64 CLIs and the Windows images (needs mingw-w64)
    make test-power             # unit tests of the Power & Cost arithmetic and history database

Dependencies: gtk3, sqlite (srs-gui only: the Power & Cost history), glibc, hwdata, systemd (hwdb). Optional: libayatana-appindicator (tray icon), dmidecode, i2c-tools (decode-dimms),
smartmontools, nvme-cli, pciutils, polkit (srs-root), vulkan-tools, clinfo, mesa-utils, iw,
bluez-utils, wireplumber, inxi, lshw, hwinfo, lm_sensors. Loaded at run time when present (a missing one only
skips its rows): zlib, zstd, lz4, xz (Everyday Work), libcurl (the internet speed test), the Vulkan loader
(vulkan-icd-loader) and a Vulkan driver (GPU Benchmarks), ROCm / HIP (rocm-hip-runtime, hipblas), CUDA (the
NVIDIA driver's libcuda, or ZLUDA), an OpenCL loader and driver, and CLBlast (the other GPU back ends). The NVIDIA
CUDA toolkit (Arch `cuda`, Debian / Ubuntu `libnvrtc12`) is optional: only its runtime compiler is used, as a
fallback, and SRS can install it later from Options; not recommended with ZLUDA. For 2.4: the ryzen_smu
driver (AUR `ryzen_smu-dkms-git`) for the AMD live memory timings, `acpi_call` (Arch `acpi_call-dkms`) for
ACPI method evaluation, and curl or wget for Update hardware lists. The CUDA kernels are pre-compiled
into `gpu_kernels_ptx.inc` (`make cuda-ptx` remakes it; needs clang with the NVPTX target, no NVIDIA toolkit). `make check-licence` checks that no file of SRS still names the licence of the 2.x releases as SRS's licence, that the packages, About and `--version` name GPL-3.0-or-later and that the third-party notices are still there (it also tests itself with known mistakes). `make check-mnemonics` checks that no menu or
window page has two entries with the same Alt+letter.

## Source map

| File | Content |
|---|---|
| `sec.h`, `sec_core.c` | section API, registry, text backend, `-save`, data helpers |
| `sec_cpu.c` ... `sec_siv.c` | one file per group (cpu, machine, sensors, storage, network, os, gpu, bus, tools, siv) |
| `sec_stubs.c` | generated from `CHECKLIST.tsv` by `gen_stubs.py`: every SIV item is registered |
| `burner.c`, `bench.c` | Stress & Burnin engine (CPU load, the GPU part's process); Dhrystone, Whetstone, IPI, memory latency, run history |
| `cycler.c`, `cycler.h`, `cycler_gui.c`, `cycler_gui.h` | the Core Cycler (3.2): the run engine (one core at a time, the watchdog, the verdict per core, the run record, the run lock and Resume, the report text) and its tab; `sysreport-search cycle` |
| `core_test.c`, `core_test.h`, `run_record.c`, `run_record.h` | (4.0) moved out of `cycler.c` unchanged, to be shared with the CO search and Memory Test: one checked load on given CPUs for a set time (pinned workers, the watchdog, the wrong-result rule, stopping them); the run-record helpers (the state folder, the synced write, the boot identity, the flock run locks) |
| `load_gate.c`, `load_gate.h`, `tests/load-gate-test.sh`, `tests/load_gate_harness.c` | (4.0) the one gate between SRS loads that must not run together (Stress & Burnin, GPU tests, benchmarks, the SRS Burner search, the Core Cycler, the CO search, Memory Test, the CPU checks, a live CPU setting session): which load may start beside which, refused or asked first, with plain words naming the other load and where to stop it; `make test-load-gate` holds every lock file from a child process. The CO Search, the Core Cycler and the SRS Burner searches use it, and so do Memory Test and the Starts of Stress & Burnin, the GPU tests and the benchmarks; the CPU checks wire theirs later |
| `co_search.c`, `co_search.h`, `tests/co_search_unit.c` | (4.0) the CO search's decisions, pure (no I/O): each core's BIOS value first (Standard), then a coarse Quick pass in steps of 2 toward the lowest CO allowed, refined with a step of 1 at the first failure, a +2 Standard back-off that never goes above the core's BIOS value, then every found value together in a final run and a wait for late machine-check errors; late errors and crash charges, the table to type into the BIOS and the search record's JSON. `make test-co-search` (a property test over 10 000 random searches). Used by the runner (`co_run.c`) |
| `cpu_smu.c`, `cpu_smu.h` | (3.2) the Core Cycler's CO read, read only: the ryzen_smu driver's codename, each core's Curve Optimizer value through its per-family read message (only Zen 4 Raphael is read), two equal passes, up to 3 tries; srs-burnerd's `cpu_co_read` and the window's `gtune_cpu_co` (gpu_tune.c) use it. 4.0: its one SMU lock (`smu_mu`) is shared as `cs_smu_lock` / `cs_smu_unlock`; ONE write, one core's CO (RSMU 0x06 on Zen 4 Raphael, from public sources, `cs_smu_set`), sent only through `cs_smu_send` (never-list first, then the test-mode guard, the message table row for this CPU's codename, the row's argument check, for every write - read or write is decided by the central list in `cpu_smu_msgs.c`, never by the caller's row - srs-burnerd's write switch, the built-in gate and the row's extra gate, exact byte counts; -1 = not sent, -2 = sent with an unknown outcome: read back); writes only after `cs_smu_writes_enable`, which only srs-burnerd itself calls - its service and, for the return of an open session, `--remove` (`make test-co-search` checks that no other file does); the write gate `cs_write_gate` (desktop Raphael, one CCD, all 8 cores; Dragon Range read only); the read-back compare `cs_vec_diff` (a core 0 read of 0 is "not confirmed"); ZenSMU's lock file taken as cooperation (`cs_zensmu_lock`; 4.0: `cs_tool_lock` over a small list, ZenSMU's `/run/lock/zensmu.lock` and linux-ryzen-undervolt's `/var/run/ruv.lock`, opened read-only, never created; `cs_tool_lock_holder` names the holder from `/proc/locks`, read to its end within 300 ms and at most 4 MB - any doubt counts as held); 4.0: the write gate with a typed reason (`cs_write_gate_r`: read-only or "CO unreadable") and without the reading (`cs_write_static`: no SMU command, for status). The status of a set proves nothing: srs-burnerd reads every core back. Its one caller is srs-burnerd's CPU CO session (`burnerd_cpu.c`) |
| `co_run.c`, `co_run.h` | (4.0) the CO search's runner: one controller thread follows `co_search.c`, writes through `cpu_tune.c` (only the core under test away from its BIOS value; the core whose turn ended is put back first), runs the fixed checked loads on one thread of the core, reads every core's CO before and after each test (a change is a safety stop), writes the record (`co-search-run.json`) before every write and test, charges a crash, resumes, and renders the report and verdict (green only when nothing makes it less certain); the load gate and `bench.lock` |
| `cpu_tune.c`, `cpu_tune.h`, `cpu_agree.h`, `tests/cpu-tune-test.sh`, `tests/cpu_tune_harness.c` | (4.0) the one door from the window and the command line to the service's CPU CO session: fixed request texts, the SMU-tool and not-reset questions (warn, don't refuse), the CPU agreement text and your acceptance (`CPU Tuning Agreement` in SRSDEF.ini), older-service handling |
| `co_search_gui.c`, `co_search_gui.h`, `agree_dialog.c`, `agree_dialog.h`, `tests/co-search-gui-test.sh` | (4.0) the CO Search tab (limits, estimate, live table, result to type into the BIOS, banners with Resume / Start over, the red "Check the CO values" line; Start's dialogs) and the agreement dialog shared with GPU tuning and CPU Tuning (4.0.1: its text scrolls when the screen is too low; the tick box, field and buttons stay in view); `make test-co-search-gui` |
| `tests/co-search-cli-test.sh` | (4.0) `make co-search-cli`: `sysreport-search co-search` against the made-up service (agree, run, SMU tool, signals, crash and Resume, exit codes) |
| `cpu_smu_msgs.c`, `cpu_smu_msgs.h` | (4.0) the SMU message tables, data only: The CO Search's write path sends only RSMU 0xD5 (read) and 0x06 (set one core); the shared never-list (RSMU 0x07 all-core CO, 0x5B, 0x5D-0x61, 0xA6, 0xA7, every MP1 and HSMP message), checked first by every send; the central list `cs_ops` (read or write per codename and opcode, each message's argument rule - allowed bits and value range, 0x06 = CO -50..0 - and each write's built-in gate - anything not listed as a read is a write, a write without a gate is never sent); compiled into the made-up SMU of `tests/fake_sysfs.c` too, so it allows exactly what SRS may send |
| `memtest.c`, `memtest.h`, `memtest_cli.c`, `memtest_gui.c`, `memtest_gui.h` | (4.0) the Memory Test: the controller (sizing, the sequence, the watchdog, the desktop safety net, the machine-check / EDAC / "Memory failure" watch, the verdict, the run record and Resume, the report), `sysreport-search memtest`, and the tab; the item `memory-test` |
| `memtest_profile.c`, `memtest_profile.h`, `memtest_builtin.inc` | (4.0) the `.srsmt` profile format (INI style), the five built-in profiles, and the TestMem5 `.cfg` import with SRS's own reading of each number and its plain-words sheet |
| `memtest_algo.c`, `memtest_algo.h`, `memtest_fault.c`, `memtest_fault.h` | (4.0) the 12 memory tests, SRS's own seeded generator (MurmurHash3's `fmix64`), the work calibration, and a fault layer that works only in test mode |
| `memtest_engine.c`, `memtest_engine.h`, `memtest_sys.c`, `memtest_sys.h` | (4.0) the test process (`sysreport-search --memtest-engine`: locked pinned areas, the pipe protocol, the heartbeat) and the read-only system facts (memory sizing inputs, caches, DIMM temperature, battery, EDAC, the kernel's memory-failure lines) |
| `tests/memtest_unit.c`, `tests/memtest_algo_unit.c`, `tests/memtest_profile_unit.c`, `tests/memtest_profile_fuzz.c`, `tests/memtest_oracle.h`, `tests/memtest_fixtures/`, `tests/memtest_corpus/`, `tests/kmsg_fixtures/memtest-*.txt`, `tests/memtest-cli-test.sh`, `tests/memtest-gui-test.sh`, `tests/memtest-gates-test.sh`, `tests/memtest-lib.sh`, `tests/memtest-owner-files-check.sh` | `make test-memtest`, `make memtest-cli`, `make test-memtest-gui`, `make fuzz-memtest` (4.0): the profiles, the tests against an independent oracle with the fault-model matrix (and the same tests built with the checks off, which must all fail), the controller on made-up kernel logs and records, the command line and the window on made-up sizes of 16-256 MB (`SRS_TESTING=1` and `SRS_TEST_MEMTEST_MB` are asserted before every run), and the load gate |
| `cpu_loads.c`, `cpu_topo.c`, `mce_watch.c` | (3.2) the checked single-core loads shared by Stress & Burnin and the Core Cycler; the physical cores and their CPUs from `/sys`; machine-check reports read from the kernel log and tied to a core (shared parts kept apart) |
| `tests/cycler_unit.c`, `tests/cpu_smu_unit.c`, `tests/burnerd-co-test.sh`, `tests/core-cycler-cli-test.sh`, `tests/core-cycler-gui-test.sh` | `make test-cycler`, `make test-cycler-gui` (3.2: the CO read against the made-up ryzen_smu driver of `tests/fake_sysfs.c`; `tests/burnerd-co-test.sh` and, 4.0, `tests/burnerd-co-write-test.sh` - the CPU CO session, its safety stops and the goldens of `tests/burnerd_cpu_golden` - run from `tests/burnerd-write-test.sh`): the Core Cycler on made-up cores, kernel logs and records (1 s per load). 4.0: `tests/cpu_smu_unit.c` (also in `make test-co-search`) covers the CO set too - the made-up SMU stores 0x06 in `fake_co`, has set faults (ignored, wrong core, off by one, busy, once / after N, another program, the core 0 echo, a short write), logs FORBIDDEN for any other message, a text opcode and any `mp1_smu_cmd` / `hsmp_smu_cmd` write, and INTERLEAVED when two threads' commands mix (`smu-args-pause-ms:N` holds each command open so the lock test is deterministic) |
| `cpu_pm.c`, `cpu_pm.h`, `cpu_mon.c`, `cpu_mon.h` | (4.0) the SMU PM table's checked map and its one reader (open / read, at most once a second; "not read" is never 0), and the CPU Monitor's sample, the limiter ("Held back by") and its report |
| `mce_monitor.c`, `mce_monitor.h` | (4.0) machine checks since boot per core, bank and kind, from `/dev/kmsg` as the user; (4.0.1) a wrapped log is completed from the systemd journal (`journalctl -k -b 0`); lost, unreadable logs and a wrapped log the journal cannot fill are said |
| `reset_hist.c`, `reset_hist.h`, `tests/reset_hist_unit.c`, `tests/reset-history-test.sh` | (4.2.1) Reset history (`resets`, `sysreport-search resets`): the start-ups from `journalctl --list-boots`, how each ended (the shutdown lines by message ID), the AMD reset reason the next start-up logged, machine checks and pstore records per start-up; read only. Tests: made-up journal text (clean, abrupt, a reason, a machine check) in `make test-reports` |
| `bootcheck.h`, `bootcheck_collect.c`, `bootcheck_snap.c`, `bootcheck_state.c`, `bootcheck_render.c`, `bootcheck_share.h`, `bootcheck_il.c` | (4.3) Boot Check: the readers of this start-up's settings (the user part at login, srs-root's boot data), the snapshots and the comparison with your good settings and the start-up before (`~/.cache/srs/boot-check`, `~/.local/share/srs/boot-check`), when to notify (each change once), the page's text shared by `sysreport-search boot-check`, the `[bootcheck]` item and the window, and memory interleaving's "not readable here"; read only on the hardware |
| `bootcheck_gui.c`, `bootcheck_gui.h`, `bootcheck_notify_gui.c`, `srs_notify.c`, `srs_notify.h` | (4.3) the Boot Check page of srs-gui (**These are my good settings**, **Keep**, **Show older boots...**, the two notification options), `srs-gui --boot-check-notify FILE` (the login notification with **Open Boot Check** and **Keep this change**), and desktop notifications with actions over D-Bus (power.c's notification moved here) |
| `bootend.c`, `bootend.h` | (4.3) how the last start-up ended, in one sentence: from srs-root's boot data when it belongs to this start-up, else (also when srs-root could not read the journal in time) from the journal as the user; normal (with the program that asked), a shutdown that did not finish, a kernel error (panic, Oops or BUG), a hardware error, a graphics card reset, a watchdog, lost power or froze, or not known and why |
| `busy.c`, `busy.h` | (4.3) "another program was busy": the other programs' share of the whole CPU and the busiest one during a benchmark or CPU check (SRS's own programs and kernel threads never count), and the run conditions captured when a run starts |
| `bench_cmp.c`, `bench_cmp.h` | (4.3) vs last / vs best: every measured row of a run in `~/.cache/srs/bench-rows.tsv`, the last and best earlier run of the same test, options and build, the normal-variation band, the older-run fallback to `bench-history.tsv`, and the settings and conditions notes |
| `runcond.c`, `runcond.h` | (4.3) the run conditions: CPU driver and governor, EPP, boost, clock range, tuned profile, sched_ext scheduler, THP and a drive's I/O scheduler, as a line, a warning, a history token and a then / now difference; read only (idea from archmode) |
| `x3d_cache.c`, `x3d_cache.h`, `irq_map.c`, `irq_map.h`, `aod.c`, `aod.h`, `pstate_extra.c`, `pstate_extra.h`, `pcie_pm.c`, `pcie_pm.h` | (4.3) the X3D V-Cache panel (`[x3d]`) and Run on's CCD choices (AMD CPUs with two CCDs, cpu family 25 = Ryzen 5000 or newer); Where Interrupts Land (`[irqmap]`) and the per-core interrupt note of the Core Cycler and the CPU checks; the AMD overclocking interface line; amd-pstate's dynamic EPP and floor frequency; the PCIe power-saving line. All read only (facts and patterns from x3d-toggle, ideas from archmode; no code copied) |
| `tests/bootcheck_unit.c`, `tests/bootcheck-cli-test.sh`, `tests/srs-root-bootcheck-test.sh`, `tests/bootcheck-notify-test.sh`, `tests/bootcheck-gui-test.sh`, `tests/bench-colour-gui-test.sh`, `tests/fake_notifyd.c`, `tests/bootcheck_fixtures/` | `make test-bootcheck` (4.3): Boot Check on made-up start-ups, a made-up `/sys` and PM table and stand-in programs (the comparison, the once-per-value notification, the login check through a stand-in notification service, srs-root's boot-check block, the page and Options switch under Xvfb), the Processor page's two new tabs and the Run on drop-down; `make test-bench-colour` (4.3): benchmark results keep their colours in the window (two Cache & Memory runs at the smallest settings under Xvfb) |
| `tests/bootend_unit.c`, `tests/bootend_fixtures/` | `make test-bootend` (4.3): how the last start-up ended, on made-up journal lines and boot data |
| `tests/busy_unit.c`, `tests/busy-bench-test.sh`, `tests/busy_fixtures/` | `make test-busy` (4.3): the busy figures on a made-up `/proc`, short benchmark runs with the busy line, the run conditions, "much lower than your usual" and Run on one CCD of a made-up two-CCD CPU |
| `tests/bench_cmp_unit.c`, `tests/bench_cmp_fixtures/` | `make test-bench-cmp` (4.3): vs last / vs best, the band, the older-run fallback and the conditions note on made-up rows files |
| `tests/x3d_unit.c`, `tests/x3d_probe.c`, `tests/runcond_unit.c`, `tests/x3d_fixtures/`, `tests/irq_fixtures/`, `tests/aod_fixtures/`, `tests/runcond_fixtures/`, `tests/pcie_fixtures/`, `tests/battery_fixtures/` | `make test-x3d` (4.3): the X3D panel, Run on's helpers, the interrupt map and note, the AOD line, the amd-pstate extras, the run conditions, the PCIe line and the battery charge limits on made-up `/sys` and `/proc` trees, and archmode in the other-programs list (`cpu-tune-harness archmode`). It never writes into the source folder (its scratch trees are under `$TMPDIR`); with `SRS_TESTING=1`, `SRS_TEST_IRQ_MAX_FILE` sets a smaller read limit for `/proc/interrupts` (64 bytes or more) |
| `tests/run-on-cli-test.sh` | (4.3, run by `make test-bootcheck`) `sysreport-search bench` / `cachemem` with `--run-on` on made-up one- and two-CCD CPUs: the refusals, the question and short runs pinned to one CCD |
| `cpu_hwread.c`, `cpu_hwread.h`, `burnerd_hwread.c`, `burnerd_hwread.h` | (4.0) the client's side and the service's side of the four CPU reads (`cpu_pm_read`, `umc_read`, `msr_read`, `ec_read`): the compiled lists (named UMC registers, allowed MSRs, no RAPL), the once-a-second limits, the one SMN function |
| `cpu_checks.c`, `cpu_checks.h` | (4.0) the four CPU checks (boost by core count, clock stretch & frequency, V/F picture, efficiency), their run record and lock, and the verdict rules |
| `cpu_tuning_gui.c`, `cpu_tuning_mon_gui.c`, `cpu_tuning_checks_gui.c`, `cpu_tuning_gui.h` | (4.0) the CPU Tuning window: the six tabs, the sampler thread, the Checks tab, the exit question for `ec_sys` |
| `tests/cpu_pm_unit.c`, `tests/cpu_mon_unit.c`, `tests/cpu-items-test.sh`, `tests/cpu-tuning-gui-test.sh`, `tests/fake_hw_c.c` | `make test-cpu-see`, `make test-cpu-tuning-gui` (4.0): made-up hardware only (`FAKE_SYSFS_ROOT`), the real CPU is never read |
| `cpu_pstate.c`, `cpu_pstate.h`, `cpu_pstate_w.c` | (4.0) the kernel's power files for boost, the energy preference (EPP) and each core's highest clock: the reads and the rules for what a write should show (`cpu_pstate.c`, in the client and the service), the writers (`cpu_pstate_w.c`, srs-burnerd only: each value written, the whole state read back), and the one table of kernel-power programs |
| `cpu_profile.c`, `cpu_profile.h` | (4.0) CPU profiles (`~/.config/srs/cpu-profiles/NAME.srscpu`): the file format, the checks (this CPU, the ranges), the compare table and the safe-order plan that `profile apply` and the Profiles tab run; pure code, it sends and writes nothing |
| `cpw_gui.c`, `cpw_gui.h`, `cpw_limits_gui.c`, `cpw_co_gui.c`, `cpw_profiles_gui.c` | (4.0) the live pages of the CPU Tuning window: the session bar and Back to BIOS values, the first-Apply questions and warnings, the machine-check wait, the heartbeat from the main loop, the crash banner, the Limits, Curve Optimizer (with Check this CO) and Profiles pages |
| `live_note.h`, `tests/live_note_unit.c`, `tests/live-note-search-test.sh` | (4.0) the "live CPU settings in effect" line that the reports of the other loads carry: sampled during the run by the Core Cycler, Stress & Burnin, the CPU checks and the Memory Test; taken when the report is saved by the benchmarks and GPU tests; read once by the SRS Burner search command, where it appears in the plain command-line output only |
| `tests/fake_hw_d.c`, `tests/never-list-test.sh`, `tests/burnerd-cpu-write-test.sh`, `tests/cpu-write-test.sh`, `tests/cpu-tune-cli-test.sh`, `tests/cpu-write-gui-test.sh`, `tests/cpu_profile_unit.c`, `tests/cpw_limits_unit.c`, `tests/cpw_earlier_unit.c` | `make test-cpu-write`, `make cpu-tune-cli`, `make test-cpu-write-gui` (4.0): made-up SMU, PM table and cpufreq only; the made-up hardware logs any forbidden SMU message, MSR write-open or fan write, and the never-list test fails on one (its source check is the second line) |
| `bench_storage.c` | Storage Benchmark (temporary unlinked test file, O_DIRECT, Linux AIO) |
| `slc.c`, `slc.h` | (4.2) the SLC cache test's safety limits, drop detection and the DRAM / HMB readings; it writes nothing and reads only /sys/fs/btrfs (to list a file system's drives) |
| `bench_cachemem.c` | Cache & Memory Benchmark (engine from Linux System Audit 0.2.0) |
| `bench_compute.c` | CPU Compute benchmark (SGEMM / DGEMM, multiply-add, FFT, N-body, Mandelbrot, ray tracer; SSE2 / AVX2 / AVX-512) |
| `bench_net.c` | Network Benchmark (loopback sockets; internet test through libcurl loaded with dlopen) |
| `bench_gpu.c` | GPU Benchmark (Vulkan compute: multiply-add, video memory, transfers, dispatch latency) |
| `gpu_vk.c`, `bench_gpu_spv.inc`, `shaders/gpu/` | the Vulkan layer of the GPU Benchmarks (loader opened with dlopen, own copy of the few Vulkan types it needs); the GLSL compute shaders and their pre-compiled SPIR-V (`shaders/gpu/build.sh`, `make gpu-shaders`); 4.2: `shaders/gpu/gemm16mx.comp`, GPU Compute's FP16 matrix multiply on the matrix units through `VK_KHR_cooperative_matrix` |
| `bench_gpuburn.c`, `gpu_backend.c`, `gpuburn_vk.c`, `gpuburn_rt.c`, `gpuburn_cl.c`, `gpu_kernels.h` | GPU Burnin and the compute back ends: Vulkan, ROCm / HIP and CUDA (`gpuburn_rt.c`), OpenCL, each loaded with dlopen; GPU sensors from hwmon |
| `gpuburn_vram.h`, `tests/gpuburn_vram_unit.c` | GPU Burnin's VRAM pattern load (3.0): the pattern of a word, the seeds and how much video memory it fills (shared by the Vulkan back end and the test); `make test-vram` runs the load through a fake back end in the PC's memory (no Vulkan, no GPU): the stop at the first wrong value, the closing check, a run too short, the memory temperature stop, the probe's copies, the pattern and the fill sizes |
| `tests/private-runtime.sh` | sourced by every test that starts an SRS program (3.0): a private runtime folder for each test, and a check that the real `/run/user/UID/srs` was not touched |
| `bench_gpucompare.c` | GPU Compute comparison: Vulkan vs HIP vs CUDA vs OpenCL on the same GPU |
| `runenv.c` | where SRS is running: in a virtual machine (hypervisor flag, CPUID signature, DMI name) and / or a Flatpak or Snap sandbox, with the plain-words notice and the lists of what is limited |
| `explain.c`, `explain.h`, `explain_gui.c`, `data/explain/*.txt`, `explain_data.inc`, `tools/gen_explain.py` | Problems and errors (3.1): the explanation list (one text file per area, compiled in as `explain_data.inc` by `make explain-data`), its strict loader and matcher, the kernel log and journal readers (read only), `sysreport-search explain`, the report item `[problems]` and the page; tests: `make check-explain`, `make test-explain` (`tests/explain_unit.c`, `tests/explain-test.sh`, `tests/explain-gui-test.sh`, made-up logs only) |
| `kmsg_watch.c` | `gpu-burn --watch-kernel`: reads the kernel log for GPU resets during a run (read only; the pattern table for amdgpu, NVIDIA Xid, i915 / xe) |
| `gpu_tune.c` | SRS Burner (GPU Tuning), the window's and command line's part (it never writes to a card): the card's OverDrive settings from `/sys` (through `burner_card.c`), two read requests to srs-burnerd's socket and the one change request (`gtune_send`, after the confirmed warnings), the window's tuning session (`gtune_session_*`, 3.0) and `gpu_reset_events`, the user's agreement, the "Modified from stock" badge, "how it was" (from the service), LACT's state, saved values and the LACT fingerprint; `burner status / plan / agree / apply / restore / events` |
| `burner_profile.c`, `gpu_tune_profile_gui.c` | SRS Burner's profiles (3.0): the profile files, a search result or a Tux Burner profile made into one, LACT's names and the new LACT file of Save for LACT, the start-up profile's autostart entry (no GTK, fuzzed); the tab's Profiles page; `burner profile ...`, `burner startup ...` |
| `burnerd_cpu.c`, `burnerd_cpu.h` | (4.0) srs-burnerd's CPU CO session, separate from the GPU's: `cpu_co_session_begin` / `cpu_co_set` / `cpu_co_heartbeat` / `cpu_co_session_end`, one session at a time. Begin checks the CPU agreement and `cpu.conf` (before any SMU access), another SMU program running (named; the user may carry on), the write gate (`cs_write_gate`: desktop Raphael, one CCD, all 8 cores) and reads the start values; the session's floor can only be made stricter by the request. Every set: the session, the core, the value (a positive value or a core whose start value is positive is never written; outside the floor .. 0 only the core's start value), a new SMU program, the other tools' SMU locks (only a plain root-owned file counts; 5 s, then refused naming the tool), the record `cpu-co-session` written and synced FIRST (nothing is sent without it), `cs_smu_set`, then every core read back and compared as a whole (`cs_vec_diff`; core 0 at 0 read as 0 is "not confirmed"). A mismatch, an unreliable read-back or a set error ends the session and puts the start values back at once (decided from the read, falling back to what SRS wrote); End always does; after a return that failed, no new session begins until a retry of it succeeds or the PC restarts. 4.0: a thread gives up a session with no heartbeat for 20 s and puts the start values back at once (no client needed), and tries a failed return again every 30 s for 10 min; a service restart in the same boot brings the session back from its record (or tries its return again); a record of an earlier boot becomes `cpu-co-prev`, shown as `earlier_boot` (never a write); one that cannot be trusted is never used. `status` "cpu" (agreement, floor, write gate without the reading, session, last return, earlier boot) reads a snapshot, never waiting for a return. Never notes "tuned" (the GPU start-up profile's guard). The extension points for the CPU limits and boost (`bcp_ext`, `tests/bcp_ext_stub.c` in the test build only). 4.0 (protocol 1.9, `cpu-boost-tune-v1`): `cpu_boost_set` puts boost, EPP and each core's highest clock in the same session (the kernel's power files only; each write read back as a whole state); the return is CO first, then the clocks, each kind in `last_return.kinds`, and a failed kind does not stop the others; `status` "cpu" gains `boost` and `agreement_needed` (`boost.write` and `epp_locked` come from a cached reading of the kernel's power files, at most once a second, read outside every lock; no SMU command), `earlier_boot` gains `boost`; nothing is written at start or at boot (`tests/never-list-test.sh`). 4.0 (`cpu-limits-tune-v1`): `cpu_limits_set` puts the PBO limits (PPT, TDC, EDC, Tctl) in the same session; every limit write is read back on all four limits from the PM table (`cpw_limits.c`); the return is CO, then the limits, then the clocks; `status` "cpu" gains `limits`, `earlier_boot` gains `limits` |
| `cpw_limits.c`, `cpw_limits.h` | (4.0) srs-burnerd's one read of the four PBO limits (PPT, TDC, EDC, Tctl) from the SMU's PM table, for the limits' start values and every read-back: the PM table reader (`cpu_pm.c`) in its gated order under the one SMU lock, two agreeing reads, and only real reads (the PM table's once-a-second limiter would otherwise hand out the table from before a write). No SMU message, no "get". This CPU's table has no fused Tjmax field, so Tctl is only ever lowered. In srs-burnerd only (not in the GUI or CLI) |
| `burnerd_boot.c` | srs-burnerd's start-up profile (3.0): kept by the service, applied once per boot only when its user's desktop session asks, skipped while LACT runs or is enabled, skipped once (staying on) after an unclean shutdown that followed a change, turned off after an apply that never ended or failed, a GPU reset after it was applied, another card |
| `tests/burner-profile-test.sh`, `tests/burner_profile_unit.c`, `tests/burner-profile-gui-test.sh` | `make test-profiles`: the profile readers and writers, `burner profile` / `burner startup` with srs-burnerd's test build on the made-up card (service restarts, new made-up boots, a made-up LACT and Tux Burner files), and the Profiles page under Xvfb |
| `gpu_tune_gui.c`, `burner_warn.c`, `burner_agree.h` | the SRS Burner tab's Try a setting page (3.0: staged rows, Show what would change, Apply with its dialogs, the go-back buttons, the badge); the per-change warnings and the refusals in plain words (shared with the CLI); the agreement text (shared with srs-burnerd) |
| `burner_card.c` | the OverDrive / hwmon / LACT reader shared by the window and srs-burnerd (3.0); never reads a card the kernel has powered down unless asked to wake it |
| `srs_burnerd.c`, `burnerd_api.c`, `burnerd_req.c`, `burnerd_write.c`, `burnerd_session.c`, `burnerd_watch.c`, `srs-burnerd.socket`, `srs-burnerd.service.in` | srs-burnerd, SRS Burner's GPU service (3.0): socket server and allowed users, the agreement and limits files, `--set-limit`, the read answers, the strict request reader, the write path (one writer, identity check, write order, read-back, putting values back), the tuning session with its automatic return and "how it was", the reset watch (the kernel's device events); its systemd units |
| `burner_plan.c` | the checks and the write order of a change (driver range, floor, ceiling, suggested cap, factory power limit, LACT gate), shared by srs-burnerd and `burner plan` (3.0); (4.2.1) the power limit before the commit, and the card's other OverDrive lines staged again before the commit of every voltage, clock, memory clock or power-limit change (older kernels put unstaged values back to factory; not yet for fan changes or the line-by-line factory reset) |
| `burner_pulse.h` | (4.2.1) the pulsed load of Find a safe undervolt (`--pulse ON:OFF`): GPU Burnin's own load switched on and off on a fixed schedule, for cards that fail on a sudden change from idle to full load |
| `sensor_log.c`, `sensor_log.h`, `sensor_log_src.c`, `sensor_log_gui.c`, `sensor_log_gui.h`, `tests/sensor_log_unit.c`, `tests/sensor-log-test.sh`, `tests/sensor-log-gui-test.sh` | (4.2.1) the sensor log (`sensors --log`, Sensors > Log to file...): the CSV file and its summary, the readings (every hwmon sensor, zenergy, the AMD cards' busy %, VRAM and checked energy-counter watts), the Sensors tab's button; read only. Tests in `make test-sensor-log` |
| `gpu_energy.c`, `gpu_energy.h`, `tests/gpu_energy_unit.c` | (4.2.1) an AMD card's energy counter from `gpu_metrics` (`energy_accumulator`), plain file reads, and the plausibility check against the card's reported power that Power & Cost and the sensor log share (`make test-power`) |
| `burner_nvml.c`, `burner_nvplan.c`, `burnerd_nvidia.c` (and their `.h`) | NVIDIA cards (3.0, **untested on real cards**): NVML and NVAPI loaded at run time inside srs-burnerd only for an NVIDIA card it found itself, and used only when they are the loaded NVIDIA driver's own (a root-owned file, the same driver version as the kernel module); SRS's NVIDIA limits and write order (shared with `burner plan`); the NVIDIA change with its checks before every step, the clock lock record and the two ways back |
| `tests/nvml_stub.c`, `tests/burnerd-nvidia-test.sh`, `tests/burnerd-nvidia-scenarios-test.sh`, `tests/burner-nvidia-gui-test.sh`, `tests/nvidia-test-lib.sh`, `tests/nvidia-maps.sh`, `tests/nvml_release_harness.c` | `make test-nvidia` (the two service tests are also in `make test-burnerd`): the NVIDIA path against a stand-in NVML / NVAPI that can also play a second card (`NVML_STUB_STATE2`) and follows scenarios written in C; what happens between two NVML calls of one change; the drop-in's two forms and its failure paths; the release build's way of finding NVML by name through a test link with a name of its own; the window's NVIDIA panel under Xvfb; checks that no real NVIDIA, CUDA or ZLUDA library was ever loaded. No NVIDIA card was used |
| `tests/burnerd-test.sh`, `tests/burnerd_unit.c`, `tests/burnerd_fuzz.c`, `tests/burnerd_corpus/`, `tests/burnerd-client.py` | `make test-burnerd`: srs-burnerd's test build on a made-up `/sys` and a scratch socket as the normal user (refusals, setup / remove with a stand-in systemctl, socket activation, notify), the release build ignoring every test switch, the request reader's checks, a fuzz replay under ASan + UBSan; `make fuzz-burnerd` runs libFuzzer |
| `tests/gpu-burn-json-test.sh`, `tests/kmsg_fixtures/` | `gpu-burn --json` / `--watch-kernel` on lavapipe, the fake GPU runtime and made-up kernel log lines (no GPU) |
| `tests/gpu-tune-test.sh`, `tests/fake-srs-burnerd.py` | GPU Tuning against a made-up `/sys`, srs-burnerd's test build and a fake service for the odd answers (no GPU, no real service, nothing written), Xvfb GUI check; `make test-asan` runs its command-line part under AddressSanitizer + UBSan |
| `tests/burner-try-test.sh` | `make test-burner-try`: Try a setting - `burner agree / apply / restore` on a pseudo-terminal and the SRS Burner tab with every dialog under Xvfb (private runtime folder and bus), against a stand-in service that records every request and srs-burnerd's test build on the made-up driver: nothing sent before Apply, Cancel the default everywhere, the typed numbers, the refusals in plain words |
| `tests/gpucompare-child-test.sh` | the GPU Compute comparison's own process on lavapipe under Xvfb: a crash made on purpose, a normal run, Stop, a back end that crashes while starting, a decimal-comma language, the Large matrices drop-down reaching the child (4.1) |
| `tests/gpucompare-large-test.sh` | (4.1) the GPU Compute comparison's large-matrix rows on the fake GPU runtime: off / 4096 / 8192 / auto, the time and memory guards, the size in the titles and Sizes, the new history keys |
| `cpu_clock.c` | the measured base clock (BCLK / eCLK) behind the CPU speed lines (2.6) |
| `srs-root.sh`, `srs-root@.service`, `tests/srs-root-args-test.sh` | the root helper and its boot unit; the test checks its argument and root checks, a dry run and the hand-over step as a normal user on throw-away folders (never as root, never a real collection) |
| `gpu_kernels_ptx.inc`, `tools/gen-cuda-ptx.sh` | the CUDA kernels of `gpu_kernels.h` pre-compiled to PTX with clang (`make cuda-ptx`), loaded instead of compiling with NVRTC |
| `gpu_fill.h` | (4.1) the input matrices of every matrix-multiply test: one pattern for all back ends and the fake runtime, FP16 exact up to 8192 x 8192 |
| `gpu_libscan.c` | (4.1) the "FP16 library" line: reads rocBLAS's / hipBLASLt's kernel file names and listed kernels for the card (no GPU used, no GPU library loaded; zlib is loaded to unpack the files) |
| `tools/gpu-isa-check.sh` | (4.1, developers) compiles SRS's own HIP and OpenCL kernel text offline with ROCm's clang (no GPU, no runtime) and checks that the FP16 chain is packed; SKIP without ROCm's clang |
| `tools/vk-isa-dump.c` | (4.1, developers, not built by default) shows the Vulkan driver's machine code of SRS's shaders without running them (pipelines only; refuses to start unless Mesa's drm-shim stands in for the card, or `--real-device` is given); 4.2: `--coopmat` creates the device with cooperative matrices, lists the driver's shapes and counts the `v_wmma_*` instructions; `--spv FILE NAME` dumps another SPIR-V file and `--spec M,N,K,L` sets the tile shape and workgroup size; `--srs-gate` opens the device the way GPU Compute does (SRS's own checks, `gpu_vk.c`) and prints whether the matrix-unit row would run, then closes it (built with `gpu_vk.c`) |
| `gpu_coopmat.h`, `tests/gpu_coopmat_unit.c` | (4.2) the Vulkan matrix-unit row's plain rules, with no Vulkan types: which of the driver's cooperative-matrix shapes SRS takes (FP16 in, FP32 sums), the block layout and the size that runs, the host check's positions, FP16 to double; the unit test (62 checks) is the only automated cover of the 16 x 16 x 16 path, which lavapipe cannot run |
| `tests/coopmat-probe-test.sh`, `tests/coopmat_probe.c`, `tests/coopmat_probe.comp` | (4.2) the cooperative-matrix toolchain gate: builds a small cooperative-matrix shader and runs it on lavapipe only, checks every value, and with the Khronos validation layer installed checks the run has no validation errors; SKIP without lavapipe, glslangValidator or the Vulkan headers |
| `cuda_toolkit.c` | the optional NVIDIA CUDA toolkit: detection, explanation, install command per distribution, "don't ask again", checks before an install |
| `tests/gpu-stub-test.sh`, `tests/gpu_stub.c` | HIP / CUDA / OpenCL back ends against a fake runtime (no GPU), and the built-in PTX checked offline |
| `tests/cuda-toolkit-test.sh` | the NVIDIA CUDA toolkit question and install with fake package managers (nothing installed), Xvfb GUI check |
| `tests/cuda-libs-test.sh`, `tests/cuda_libs_harness.c` | which CUDA library files SRS may load and when (NVIDIA's own only with an NVIDIA card, ZLUDA's found by file), on made-up folders; no real library is loaded. 4.0: ZLUDA's device list itself refuses before cuInit when a made-up /sys has an RDNA4 card and no choice was made |
| `gpu_tune_gui_dlg.h`, `tests/gui_hooks_unit.c` | the one way the SRS Burner pages run a dialog (safe when the window goes while it is up) and the gate of their test scripts; the unit test checks that gate without a window |
| `tests/package-hooks-test.sh` | the three packages' removal steps for SRS's GPU service (Arch install hook, Debian prerm / postrm, RPM `%preun`) on made-up folders (nothing installed or removed) |
| `tests/release-info-test.sh` | the release workflow's first check (`packaging/release-info.sh`): release notes too long, a changelog heading that still says "unreleased" |
| `tests/report-issue-test.sh` | `make test-report-problem` (4.2): `sysreport-search --report-issue` prints the issue-form chooser address (one address, nothing added to it), the version line and the saved-report hints, and starts no browser; the GitHub issue forms are valid YAML, keep the "Saved SRS report (redacted)" box and their version placeholders follow `srs.h` |
| `tests/report-problem-gui-test.sh` | `make test-report-problem` (4.2): Menu -> Report a Problem..., the About tab's and the classic About panel's button and the dialog (Copy version, Cancel, Open the report form) under Xvfb on a private bus; the address is written to a file, never opened, and without `SRS_TESTING=1` the test hooks do nothing |
| `tests/menu-icons-test.sh` | `make test-menu-icons` (4.2): every menu entry `make install-system` puts in a scratch folder names an installed hicolor icon or `application-pdf` and passes `desktop-file-validate`; the companion entries' own icon names; the user install's icon lines; the RPM file list and the Flatpak / snap / AppImage build steps that remove the companion icons |
| `bench_work.c` | Everyday Work benchmark (compression via dlopen, sorting, checksums, text, interpreter) |
| `bench_os.c` | OS Latency benchmark (system calls, context switches, wake-ups, timers, page faults, file metadata) |
| `thp_info.c`, `thp_info.h`, `tests/thp_info_unit.c`, `tests/thp-info-test.sh` | (4.2) reads and explains huge pages for OS Latency and Memory Latency; only reads. The test (`make test-bench`, and `make test-asan` under AddressSanitizer + UBSan) checks the parsers, the sentences and the `SRS_TEST_THP_DIR` made-up-files hook |
| `tests/slc_unit.c`, `tests/slc-test.sh` | (4.2) unit test of `slc.c` (`make test-bench`, and `make test-asan` under AddressSanitizer + UBSan): the safety plan (margin, 512 GB cap, refusals), the drop detector on made-up speed traces, the HMPRE / kernel-log parsers, the DRAM line and the btrfs member scan on a made-up folder tree, and the "Drive memory (DRAM)" line from a made-up root cache. Writes nothing to a drive unless `SRS_TEST_STORAGE_DIR` is set (then 64 MB, deleted again) |
| `tests/latency-pages-test.sh` | (4.2) Memory Latency's 4 KiB and 2 MiB columns and the "TLB-bound (page walks)" label: tiny runs on made-up huge-page files (`SRS_TEST_THP_DIR`), the Level rule, the note texts, Stop before the run, the question (`make test-bench`) |
| `tests/slc-gui-test.sh` | (4.2) `make test-slc-gui`: the Storage window's Test choice under Xvfb on made-up speed traces only: a finished run, Stop, the speed result kept, the refusal under tests with no hook, the autorun gate. Writes nothing to a drive |
| `bench_pi.c`, `bench_crypto.c`, `bench_prime.c` | SRS Pi (big numbers, NTT, Chudnovsky / AGM), AES-128 / SHA-256, prime sieve |
| `tests/bench-test.sh` | correctness tests for SRS Pi, Crypto and Prime Sieve (short runs) |
| `tests/bench-compute-test.sh` | CPU Compute self-test on every code path, spoilt-result detection, Stop, CLI |
| `tests/bench-net-test.sh` | Network loopback test, privacy checks, Stop, refusals, strace (loopback only), CLI |
| `tests/bench-gpu-test.sh` | GPU Benchmarks on lavapipe only (software Vulkan; refuses any real GPU), ASan + UBSan, Vulkan layouts, shaders, Stop, CLI |
| `tests/bench-work-test.sh` | Everyday Work known answers, round trips, "not installed" path, Stop, CLI (ASan + UBSan) |
| `tests/bench-os-test.sh` | OS Latency engine and CLI test (tiny runs, throw-away HOME; `make test-bench` runs all bench tests) |
| `tests/report-clinfo-test.sh` | (4.0) `make test-reports`: on a made-up /sys with an RDNA4 card the OpenCL page runs only `clinfo -l` and says why and the DirectX page none, and with no RDNA4 card plain `clinfo` runs; a stand-in clinfo, never the real one |
| `tests/report-engine-test.sh` | (4.3.3) `make test-reports`: the shared and combined program calls of one report, with stand-in programs |
| `tests/sysreport-root-test.sh` | (4.3.3) `make test-reports`: the root part of `srs-sysreport` never writes into the user's folder |
| `tests/item-count-check.sh` | `make check-items` (also in `make test-reports`, 3.1.1): the number of items the docs and the package descriptions name is the one `sysreport-search --list` gives |
| `gui_gtk.c` | the GTK GUI; `core.c` / `cli.c` the lookup / find engine and CLI |
| `mem_timings.c` | Memory Timings (2.4): AMD UMC, PM table, AOD and SPD decoding, Intel memory controller reading (experimental) |
| `lists.c` | Update hardware lists (2.4): download, checks, and the newer-copy choice for `pci.ids` / `usb.ids` / `pnp.ids` |
| `power*.c`, `tools/gen_power_rates.py`, `data/` | the Power & Cost page: `power_model.c` (estimate, counters, prices, alarms; `make test-power`), `power_src.c` (sysfs sources), `power_db.c` (SQLite history), `power_rates.c` + `power_rates_data.inc` (offline price / CO2 tables, made by the script) |
| `gpu_top.h`, `gpu_top.c`, `gpu_top_amd.c`, `gpu_top_nvml.c`, `gpu_top_metrics.inc` | The Big Top's GPU data layer (2.5): device list, sysfs sensors, gpu_metrics layouts, GRBM sampling, per-process fdinfo, AMD (libdrm_amdgpu via dlopen) and NVIDIA (NVML via dlopen) back ends, text and JSON output; a C reimplementation of amdgpu_top |
| `gpu_top_gui.c` | The Big Top window: the GPU, SMI, DRM Info, PowerPlay Table and NPU (XDNA) tabs, top row, Guide buttons |
| `perf_view.c`, `perf_data.c`, `perf_procs.c`, `perf_admin.c`, `perf_autostart.c` | The Big Top's Performance tab: the pages, the shared sampler (`/proc`, `/sys`, GPU), process actions, Startup Apps / Users / Services / Run New Task, and the autostart core |
| `perf_tray.c`, `perf_sni.c` | live tray meters (StatusNotifierItem + dbusmenu over GDBus) and the Task Manager Settings |
| `tests/gpu-top-test.sh`, `tests/perf-view-test.sh`, `tests/autostart-test.sh`, `tests/perf-tray-test.sh` | GPU Top on recorded fixtures (five made-up GPUs, an NVML stand-in), the Performance tab on `/proc` + `/sys` fixtures under Xvfb, Startup Apps on a throw-away HOME with a fake systemctl, the tray meters on a private bus with a fake tray |
| `ir.c`, `gui_ir.c`, `tests/ir-test.sh` | IR Blaster (2.5): dongle detection, the elksmart-comm protocol over usbfs, IR Remote's codes file, `sysreport-search ir`; the IR Blaster tab; tests (packets checked byte for byte against elksmart-comm) |
| `gui_tabs.inc`, `tblsort.c` | main window: tab lineups and the item jump list; unit-aware table sorting |
| `gui.c`, `plat_win32.c`, `srs.rc` | optional Windows build (`SRS64X.exe` / `SRS32X.exe`, search features only) |
| `guide.c`, `guide_map.inc` | Guide button / F1 / `guide`: item -> guide section (map generated by `docs/gen_guide_map.py`) |
| `sync_checklist.py` | copies each item's bucket, root flag and source from the code into `CHECKLIST.tsv` |
| `docs/` | user guide, CLI reference, glossary, section reference (Markdown), prebuilt `SRS-User-Guide.pdf` + `html/`; `build_srs_pdf.py` rebuilds them (pandoc + WeasyPrint) |

## Reporting a problem

Found a bug, or a value that is wrong for your hardware? Please tell me on
[GitHub Issues](https://github.com/eugenesflanagin-spec/srs-sysinfo/issues/new/choose) - there is a form for each
kind of report. In SRS, **Menu -> Report a Problem...** (also a button on the About tab) opens that page after a
short reminder of what helps most, and `sysreport-search --report-issue` prints the same:

- your **SRS version** (the first line of `sysreport-search --version`; the dialog's **Copy version** button copies it);
- if you can, a **saved report**: **Menu -> Save Report** with **Options -> Redact** on (the default), or
  `sysreport-search -save=srs-report.txt`. Redact hides serial numbers, MAC addresses and your PC's name; IP addresses,
  Wi-Fi names and folder paths (which can hold your user name) are not hidden, so check the file before you post it.

SRS sends nothing itself: only what you type or paste into the form leaves your PC. Details:
[User Guide 18.1](docs/USER-GUIDE.md#181-reporting-a-problem-42).

## Licence

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under the GNU General Public License v3.0 or
later (GPL-3.0-or-later); the full text is in [LICENSE](LICENSE). SRS 3.0 and newer carry this licence.
SRS 2.7 and earlier releases were published under GPL-2.0-or-later and stay under it. The change was made
because SRS 3.0 brings in the GPU tuning of Tux Burner, which is GPL-3.0-or-later.
Three files of SRS's GPU service `srs-burnerd` (`srs_burnerd.c`, `burnerd_req.c`, `burnerd_api.c`) are **GPL-3.0-only** - GPL version 3 only, not "or any later version" - because they are ported from PenguinBurner's daemon, whose own label (its `burnerd/Cargo.toml`) says GPL-3.0-only; so the program `srs-burnerd` as a whole can be shared under GPL version 3 only. They can become GPL-3.0-or-later like the rest of SRS if PenguinBurner's author confirms that licence for the daemon.

Device names come from the hwdata project's `pci.ids` / `usb.ids` / `pnp.ids`, which are not
part of SRS; Update hardware lists (2.4) downloads newer copies from the PCI ID Repository
(pci-ids.ucw.cz), the Linux USB ID list (linux-usb.org) and hwdata.

The Memory Timings page (2.4) is SRS's own code. Its AMD memory controller register map and SPD /
AOD table layouts follow ZenStates-Core / ZenTimings by Ivan Rusanov, and its AMD and Intel memory
controller layouts memtest86+ by Sam Demeulemeester and contributors; five of its DDR5 fields come from
QTuxTimings (drizzt) / TuxTimings (Death4two) - facts only, no code copied.
It reads through the ryzen_smu driver (leogx9r, amkillam fork), and ACPI method evaluation uses the
acpi_call kernel module; neither is shipped. Details: [CREDITS.md](CREDITS.md).

The CPU Benchmark and the Whetstone load of Stress & Burnin are SRS's own code of two published benchmarks:
Dhrystone 2.1 by R. P. Weicker (1988; its C source's structure and names, globals made per thread) and Whetstone
by H. J. Curnow and B. A. Wichmann (1976; double precision, MWIPS).

The new benchmarks are SRS's own code, written from published sources: the Chudnovsky series
(D. V. and G. V. Chudnovsky, 1988), the Gauss-Legendre / Brent-Salamin AGM (1976), FIPS 197 (AES),
FIPS 180-4 (SHA-256) and the sieve of Eratosthenes; CPU Compute uses the register-blocked
matrix multiply described by Goto and van de Geijn (2008), the Cooley-Tukey FFT (1965), direct-sum
N-body gravity with Plummer softening, the Mandelbrot escape-time algorithm and Whitted-style ray
tracing (1980); Everyday Work uses the xxHash64 design by Yann Collet (written from its published
specification), CRC32 / CRC32C with slicing-by-8 (Kounavis and Berry), FNV-1a (Fowler, Noll, Vo),
Boyer-Moore-Horspool (1980) and multikey quicksort (Bentley and Sedgewick, 1997), and loads the
system's zlib, zstd, lz4 and xz libraries at run time (not shipped or linked). The Network
benchmark's internet test uses Cloudflare's public speed test endpoints (speed.cloudflare.com,
`/__down` and `/__up`; SRS is not affiliated with Cloudflare) through libcurl, loaded at run time.
The GPU Benchmarks open the system's Vulkan loader at run time and use their own copy of the few
Vulkan structures they need, laid out as in the Khronos Vulkan-Headers (Apache-2.0 OR MIT); they
were tested on Mesa's lavapipe software renderer (MIT). GPU Burnin's way of finding compute errors
(every result compared with the first) follows gpu-burn by Ville Timonen (BSD-2-Clause,
<https://github.com/wilicc/gpu-burn>); the code is SRS's own. ROCm / HIP, CUDA, OpenCL and their
matrix libraries (hipBLAS, cuBLAS, CLBlast) are opened at run time when installed and are not
shipped. SRS Pi's reference checksums were computed once
with [mpmath](https://mpmath.org) (BSD licence); mpmath is not part of SRS.

The Core Cycler (3.2) is SRS's own C code. Its idea - one core at a time under single-thread loads, to find the core
that is not stable at its Curve Optimizer value - comes from CoreCycler by sp00n
(<https://github.com/sp00n/corecycler>) and the core cycler of ZenSMU; the thread modes, the custom time, Resume
after a crash and the temperature column come from a community Bash "Ryzen Curve Optimizer Stability Tester"
script (author unknown). Ideas only, no code. The machine-check message wording it reads is the Linux kernel's
(`drivers/edac/mce_amd.c`). Its CO read (`cpu_smu.c`) uses public facts only: the SMU message IDs and their argument
and answer from ZenSMU by Braulio Oliveira (MIT, <https://github.com/brauliobo/zensmu>) and ZenStates-Core by
Ivan Rusanov (GPL-3.0, <https://github.com/irusanov/ZenStates-Core>), and the ryzen_smu driver's interface
(<https://github.com/amkillam/ryzen_smu>; not shipped). Details: [CREDITS.md](CREDITS.md).

The CO Search (4.0) is SRS's own C code. Its test is the Core Cycler's (the idea of CoreCycler by sp00n); the set message
(RSMU 0x06, one core's mask and the CO's low 16 bits) and its read-back rule are public facts from ZenStates-Core by Ivan
Rusanov (GPL-3.0) and ZenSMU by Braulio Oliveira (MIT), checked against RyzenAdj by FlyGoat and contributors (LGPL-3.0)
and the Universal x86 Tuning Utility by JamesCJ60 (GPL-3.0), and the ryzen_smu driver's behaviour from its source
(licence in CREDITS.md). Facts only, no code copied; the ZenSMU MIT notice is in [CREDITS.md](CREDITS.md).

The Memory Test (4.0) is SRS's own C code, written clean-room from public descriptions. Its idea - a profile-driven
sequence of memory tests with cycles, and the `.cfg` file layout SRS can open - comes from TestMem5 by Serj
(testmem.tz.ru): idea and file layout only; the profile authors anta777, 1usmus, Ollie and serj are named for
the profiles SRS can open, **none of their profiles ships**, no TestMem5 program file (TM5.exe, MT0.dll) was opened, and SRS's tests are not
TestMem5's. The tests follow public literature: the March tests (A. J. van de Goor, *Testing Semiconductor Memories*) and
the moving-inversions and bit-fade ideas as publicly described for memtest86 and memtest86+ (GPL, ideas only, no code), and
the idea of heavy copy traffic with verification from stressapptest (Apache-2.0, idea only). The kernel's EDAC sysfs and
memory-failure wording are facts; the data generator uses the public-domain MurmurHash3 `fmix64` by Austin Appleby.
Details: [CREDITS.md](CREDITS.md).

The X3D V-Cache panel, "Where interrupts land", Run on one CCD, the amd-pstate extras and the AMD overclocking interface
line (4.3) are SRS's own C code and read-only. Facts and patterns from x3d-toggle (GPL-3.0-or-later,
<https://github.com/X3D-Toggle/x3d-toggle>): ccd.sh's L3 rule, the amd_x3d_mode sysfs paths from sysfs.c / modes.c,
irq.c's per-device grouping and aod.c's guard pattern, and the ideas of Run on one CCD and of showing amd-pstate's
dynamic EPP and floor frequency; no code copied. The run conditions, the PCIe power-saving line, archmode in CPU Tuning's
other-programs warning and the battery charge-limit line (4.3) take ideas only from archmode by the ArchMode Contributors
(theofficalnoodles; MIT, <https://github.com/theofficalnoodles/ArchMode>); no code adapted. Details:
[CREDITS.md](CREDITS.md).

The Big Top (2.5) is SRS's own C code. Its GPU tabs and `sysreport-search gpu-top` reimplement
amdgpu_top and the parts of libdrm_amdgpu_sys it uses, both by Umio Yasuno (MIT,
<https://github.com/Umio-Yasuno/amdgpu_top>); the gpu_metrics and PowerPlay table layouts come from the
Linux kernel's AMD headers (MIT). libdrm and NVIDIA's NVML are loaded at run time when present and are
not shipped. The Performance tab's layout is inspired by classic task-manager designs; its code,
drawing and icons are SRS's own or the GTK theme's. IR Blaster's dongle protocol is a port of
elksmart-comm by Přemysl Eric Janouch (0BSD, <https://git.janouch.name/p/usb-drivers>), and its codes
file, wording and udev rule follow IR Remote (MIT, the same author as SRS). Details:
[CREDITS.md](CREDITS.md).

GPU Tuning (2.6) is SRS's own C code; it ships and copies nothing from the programs it reads. SRS's GPU
service `srs-burnerd` (3.0) is **based on** the service of **Tux Burner**
(<https://github.com/eugenesflanagin-spec/tux-burner>, GPL-3.0-or-later, the author's own fork of PenguinBurner
by jpietek): its socket rules, request rules and answer shape are ported to C, with the changes listed in CREDITS; those three files are GPL-3.0-only (see Licence). SRS Burner's **Find a safe overclock**, **Find best efficiency** and **Find best VRAM speed** (3.0) run on the runner of Find a safe undervolt; the three searches themselves (the speed-drop rule, the pause at +500 MHz, the work-per-watt table, the bandwidth rule) and GPU Burnin's VRAM pattern load are SRS's own (Tux Burner has no AMD overclock or efficiency search). SRS Burner's **Find a safe undervolt** (3.0) is **based on** Tux Burner's
Auto-UV ladder (`auto_uv/amd_sweep.py`, `run_ladder`), rewritten in C. Tux Burner is Copyright (C) 2026 Eugene
Flanagin, a fork of PenguinBurner by jpietek, GPL-3.0-or-later. The NVIDIA backend (3.0, untested on real cards) is SRS's own C
code based on facts from Tux Burner's `gpu/backend.rs` and `gpu/nvapi.rs` (no code copied); NVML and NVAPI are parts of
NVIDIA's driver, loaded at run time, not shipped. GPU Tuning reads the settings file of **LACT** by Ilya Zlobintsev (MIT,
<https://github.com/ilya-zlobintsev/LACT>), and Apply through LACT talks to LACT's service in the request and answer
shapes of LACT 0.10.1's source (facts only, no code copied). `gpu-burn --watch-kernel`
looks for the amdgpu driver's reset messages and NVIDIA's documented Xid lines. Details:
[CREDITS.md](CREDITS.md).

SRS Burner's expert pages (3.0) state public facts only: linux-firmware's history of the amdgpu firmware files,
amdgpu bug report 4735, and fpsflow's public notes and patch file names (gitlab.com/fpsflow/power_limit_removal,
GPL-3.0) - no code or text of them is used. Details: [CREDITS.md](CREDITS.md).

The Power & Cost page's built-in price and CO2 tables come from public data: U.S. Energy
Information Administration (Electric Power Monthly; public domain), NREL utility rates by ZIP code
(CC BY 4.0), Eurostat (`nrg_pc_204`; reuse with acknowledgement), Ofgem (energy price cap) and
Ember (yearly electricity data; CC BY 4.0). These organisations are not responsible for SRS's use
of their data. Details and dates: [CREDITS.md](CREDITS.md) and the user guide, section 6.11.
