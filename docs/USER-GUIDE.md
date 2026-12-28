# SRS System Information - User Guide

Version 4.3.3. Package `srs-sysinfo`. Programs: `srs-gui`, `sysreport-search`, `srs-root`, `srs-sysreport`, and the GPU
service `/usr/lib/srs/srs-burnerd`.

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under the GNU General Public License v3.0 or later
(GPL-3.0-or-later).

I wanted a Linux version of SIV (System Information Viewer) for myself, so I built one and set out to improve on it along the way. SRS is free and open source for the Linux and open-source community. (SRS is an independent project, not affiliated with SIV or its author.)

> **Credit.** SRS ("System Report Search") is modelled on **SIV64X - System Information Viewer**.
> SIV is the work of **Ray Hinchliffe, RH Software** (<https://rh-software.com>). All credit for
> SIV's design, its item set and its presentation belongs to Ray Hinchliffe.
>
> **No SIV code.** SRS contains **no SIV code, binaries or data files**, and SIV was **not
> disassembled or decompiled**. SRS was specified only from SIV's observable output (its `-save`
> text dump, its panels and its printable strings) and written independently in C on Linux data
> sources (sysfs, procfs, CPUID, hwmon, udev, hwdata). See `EVIDENCE.md` in the source.
>
> **Not affiliated.** SRS is an independent project. It is **not affiliated with, endorsed by or
> supported by RH Software**. Please do not send SRS questions or bug reports to RH Software.
> "SIV" and "System Information Viewer" are names of RH Software's product, used here only to say
> what SRS is modelled on.

Other pages:

- [SECTIONS/README.md](SECTIONS/README.md) - **Section Reference**: every one of the 573 items,
  field by field, what each value means, what is normal and what is not. Start here to *learn*.
- [CLI-REFERENCE.md](CLI-REFERENCE.md) - every command-line command and option.
- [GLOSSARY.md](GLOSSARY.md) - every technical word, in plain English.

---

## Contents

1. [What it is, in plain words](#1-what-it-is-in-plain-words)
2. [Who it is for](#2-who-it-is-for)
3. [Install](#3-install)
4. [First launch](#4-first-launch)
5. [Root-only data (srs-root)](#5-root-only-data-srs-root)
6. [A tour of the main window](#6-a-tour-of-the-main-window)
7. [The panels and their buttons](#7-the-panels-and-their-buttons)
8. [The Menu](#8-the-menu)
9. [Tools](#9-tools)
10. [Options](#10-options)
11. [System tray](#11-system-tray)
12. [Keyboard shortcuts](#12-keyboard-shortcuts)
13. [Reports and exports](#13-reports-and-exports)
14. [Settings and files](#14-settings-and-files)
15. [Reading results and comparing runs](#15-reading-results-and-comparing-runs)
16. [Known limits and differences from SIV](#16-known-limits-and-differences-from-siv)
17. [Privacy: before you share a report](#17-privacy-before-you-share-a-report)
18. [Troubleshooting](#18-troubleshooting)
19. [Uninstall](#19-uninstall)
20. [FAQ](#20-faq)
21. [Glossary](#21-glossary)

---

## 1. What it is, in plain words

SRS tells you **what is inside your computer and how it is doing right now**.

It lists your processor, memory sticks, motherboard, drives, graphics card, monitors, USB and PCI
devices, network adapters, sensors (temperatures, fan speeds, voltages) and a great deal of
operating-system detail. Most values update live.

It also has tools:

- **Stress & Burnin** - load every CPU thread and / or the graphics card to check the PC is stable and cool enough.
- **Benchmark** - classic Dhrystone and Whetstone CPU scores.
- **IPI Delay** - how long cores take to signal each other.
- **Latency** - how long memory takes to answer, by block size (shows your cache levels).
- **Device ID Lookup** - turn a number like `1002:7550` into a device name.
- **Find** - search a saved full system report.
- **IR Blaster** (2.5) - learn and send TV-remote codes with a USB infrared dongle.
- **The Big Top** (2.5) - a live window for the whole PC (a task manager: processes, startup apps,
  users, services) and for each graphics card (a GPU view modelled on amdgpu_top).
- **SRS Burner (GPU Tuning)** (2.6 read-only, 3.0 Try a setting) - what your graphics card is set to right now
  (undervolt, overclock, power limit), its limits, an orange "Modified from stock" badge, and whether SRS's own GPU
  service (3.0) and LACT are there. From 3.0 you can **try a setting** - at your own risk, after a one-time
  agreement and a warning for every change - through SRS's GPU service ([9.23](#923-srs-burner-gpu-tuning)).
- **Core Cycler** (3.2) - test one CPU core at a time under checked loads, to find the core that is not stable at its
  Curve Optimizer (CO) setting ([9.24](#924-core-cycler)).
- **Memory Test** (4.0) - test the RAM itself with SRS's own memory test patterns, in profiles you can pick (five
  built in, TestMem5 files can be opened), and say whether a memory setting is stable ([9.26](#926-memory-test)).

Its main window puts everything in one place: an **Overview** that answers "Is my PC OK?", and
one page per topic (processor, memory, sensors ...). For SIV users, the **classic view** looks and
behaves like SIV, the long-running Windows tool, so they feel at home.
It has all 538 of SIV 5.87's report items (573 in total with SRS's own extras):

- **364** show real Linux data.
- **136** are hardware most PCs do not have (Itanium, IPMI, RAID cards...). On a normal PC they
  say "not present", as SIV would.
- **38** are Windows-only ideas. Most show the Linux equivalent instead
  (Windows services -> systemd units, drivers -> kernel modules, registry -> `/etc` and `~/.config`,
  Windows Error Reporting -> `coredumpctl`).

**SRS only reads, with the exceptions below.** It does not change a setting or write to hardware or firmware
except where this paragraph says so, and makes no network traffic except one `ping` to your router when you open the Ping item (and, only when you
ask, the Network Benchmark's internet test and Update hardware lists). The places that change
something are, since 2.4, ACPI method evaluation for experts ([9.22](#922-acpi-method-evaluation-experts)), which runs a BIOS method
you type, only after a one-time warning; and, since 2.5, the task manager pages of The Big Top's
Performance tab ([6.14](#614-the-performance-tab-a-task-manager)): ending, pausing or re-prioritising
a program, turning startup apps off and on (never deleting anything for good), starting and
stopping services, and disconnecting a session - each only when you click, and each asks first before it ends, stops or turns off anything.
The Big Top's GPU tabs only read. SRS's window never writes to a graphics card itself. SRS 3.0 adds a small root
service for GPU tuning, `srs-burnerd`: **the one part of SRS that changes hardware settings** - an AMD card's
voltage offset, clocks, power limit, fan curve and zero RPM, and (untested: no NVIDIA card was ever used) an NVIDIA
card's clock offsets, power limit and clock lock, only inside the driver's range and its own limits, and only after the
"at your own risk" agreement is accepted. The SRS Burner tab's **Try a setting** page and `burner apply` ask it for
a change only after you confirmed the warning for that change ([9.23](#923-srs-burner-gpu-tuning)). Installing
SRS never switches the service on.

## 2. Who it is for

- **Beginners** who want to know what hardware they have ("which graphics card? how much RAM?
  is my RAM at its rated speed?") without opening the case.
- **Enthusiasts and tuners** who watch temperatures, clocks and fan speeds, run a burn-in after a
  change, and compare before and after.
- **SIV users moving to Linux** who want the same layout and item names (the classic view).
- **Helpers and support people** who need a full text report from someone else's PC.
- **Power users** who script it: everything is also available as plain text from the command line.

## 3. Install

SRS runs on 64-bit x86 Linux with GTK 3. The command line (`sysreport-search`) also runs without
a desktop, for example over SSH.

### 3.1 Arch Linux and derivatives - AUR

```
yay -S srs-sysinfo
```

or by hand:

```
git clone https://aur.archlinux.org/srs-sysinfo.git
cd srs-sysinfo
makepkg -si
```

### 3.2 Arch Linux - prebuilt package from the release

Put the release's version in place of `<version>`:

```
sudo pacman -U srs-sysinfo-<version>-1-x86_64.pkg.tar.zst
```

### 3.3 Optional extras (recommended)

SRS works on its own. These packages let it show more (Arch names; other distributions use
similar names):

| Package | What it adds |
|---|---|
| `libayatana-appindicator` | System tray icon |
| `polkit` | The password prompt for `srs-root`, and for setting up SRS's GPU service `srs-burnerd` ([9.23](#923-srs-burner-gpu-tuning)) |
| `dmidecode` | Memory stick, board and BIOS details, serials (via srs-root) |
| `smartmontools`, `nvme-cli` | Drive health (SMART) (via srs-root) |
| `i2c-tools` | Memory SPD decode (via srs-root), and the opt-in DIMM PMIC voltages of Memory Timings ([6.12](#612-memory-timings)) |
| `ryzen_smu-dkms-git` (AUR) | AMD Ryzen 7000 / 9000: the live memory timings, memory clocks and SoC voltages of Memory Timings ([6.12](#612-memory-timings)), and the PM table items |
| `acpi_call-dkms` | Tools > ACPI method evaluation, for experts ([9.22](#922-acpi-method-evaluation-experts)) |
| `pciutils`, `usbutils` | Full PCI config space, `lsusb` in the full report |
| `lm_sensors` | Sensor labels and the full report's sensor section |
| `vulkan-tools`, `clinfo`, `mesa-utils` | Vulkan, OpenCL and OpenGL details |
| `iw`, `bluez-utils` | Wi-Fi link and Bluetooth details |
| `wireplumber`, `libpulse` | Audio graph details |
| `inxi`, `lshw`, `hwinfo` | Extra sections in the full system report |
| `zlib`, `zstd`, `lz4`, `xz` | The compression rows of Everyday Work ([9.15](#915-everyday-work)); almost every system has them, a missing one only skips its rows |
| `curl` (libcurl) | The internet speed test of the Network Benchmark ([9.16](#916-network)); the `curl` command (or `wget`) for Update hardware lists ([9.21](#921-update-hardware-lists)) |
| `vulkan-icd-loader` and your GPU's Vulkan driver (`vulkan-radeon`, `vulkan-intel`, `nvidia-utils`) | The GPU Benchmarks ([9.17](#917-gpu-benchmark)); almost every desktop has them |
| `rocm-hip-runtime` (and `hipblas`), `cuda` (or the NVIDIA driver), `opencl-icd-loader` with an OpenCL driver, `clblast` | The ROCm / HIP, CUDA and OpenCL back ends of GPU Burnin ([9.18](#918-gpu-burnin)) and the GPU Compute comparison; only if you want them |

### 3.4 Any other distribution - generic tarball

Each release has `srs-sysinfo-<version>-linux-x86_64.tar.gz`, built on an older distribution
(Ubuntu 24.04) so it runs on most current ones (glibc 2.38 or newer, GTK 3).

```
tar xzf srs-sysinfo-<version>-linux-x86_64.tar.gz
cd srs-sysinfo-<version>-linux-x86_64
./usr/bin/srs-gui                       # try it without installing
sudo cp -r usr/bin usr/share /usr/local/     # install for all users
```

The optional boot-time unit (see [5.3](#53-refresh-root-data-at-boot)) expects `/usr/bin/srs-root`.
`INSTALL.txt` in the tarball shows how to point it at `/usr/local/bin` instead, and how to put SRS's GPU
service (`srs-burnerd`, [9.23](#923-srs-burner-gpu-tuning)) in a root-owned place if you want it.

Run-time needs: glibc 2.38+, GTK 3, GLib, Pango, Cairo, and **hwdata** (the PCI / USB name lists in
`/usr/share/hwdata`). Debian/Ubuntu: `sudo apt install hwdata libgtk-3-0`.

### 3.5 Any distribution - AppImage

Each release also has `srs-sysinfo-<version>-x86_64.AppImage`: the whole program in one file,
with GTK and everything else it needs inside. Nothing is installed; you just run the file. It is
built on Ubuntu 22.04, so it runs on distributions from about 2022 on (glibc 2.35 or newer).

```
chmod +x srs-sysinfo-<version>-x86_64.AppImage
./srs-sysinfo-<version>-x86_64.AppImage                   # the window
./srs-sysinfo-<version>-x86_64.AppImage --version         # with arguments it is the command line
./srs-sysinfo-<version>-x86_64.AppImage srs-sysreport     # the full system report
```

- **Command line:** every `sysreport-search` command works with the AppImage, for example
  `./srs-sysinfo-<version>-x86_64.AppImage find smart`. A link named `sysreport-search` that points to
  the AppImage behaves like the real `sysreport-search`.
- **Updates:** the AppImage knows where its updates are. AppImageUpdate (or an AppImage manager
  that uses it, such as AppImageLauncher) downloads only the parts that changed in the newest
  release.
- **Run as root** works (see 5.2). **Refresh root data at boot** (5.3) is greyed out: the
  boot-time service can only be installed by the package for your distribution.
- **Device names:** SRS uses your system's PCI / USB name lists (`hwdata`) when they are
  installed, and its own copy when they are not.
- **If it does not start** with a message about FUSE: install the `fuse3` package (or `fuse`
  on older systems), or run it with `--appimage-extract-and-run`.
- **Window theme:** the AppImage uses GTK's own Adwaita theme, light or dark as your desktop asks.
- **Start with the desktop:** an update gives the AppImage a new file name, so tick
  **Options -> Start with the desktop** again after updating.
- **Boot Check's login check (4.3):** after you update or rename the AppImage, start SRS once: the login entry then
  follows the new file. The boot-time service (Refresh root data at boot) is not installed with the AppImage, so the
  BIOS and memory rows are read only when you use Run as root in the menu, once after each start-up; the option's
  tooltip says so.
- **Licences:** the libraries inside the AppImage (GTK and the rest) come from Ubuntu 22.04
  packages. Their licence files are inside it in `usr/share/doc/<package>/copyright`, and
  `usr/share/doc/srs-sysinfo/BUNDLED-LIBRARIES.txt` lists which library came from which package
  (see them with `./srs-sysinfo-<version>-x86_64.AppImage --appimage-extract`).

### 3.6 Build from source

You need `gcc`, `make`, `pkg-config` and the GTK 3 development files
(Arch `gtk3`; Debian/Ubuntu `libgtk-3-dev`; Fedora `gtk3-devel`).

```
git clone https://github.com/eugenesflanagin-spec/srs-sysinfo.git
cd srs-sysinfo
make native                                        # dist/native/srs-gui and sysreport-search
sudo make install-system DESTDIR= SYSPREFIX=/usr   # what the Arch package does
```

Other targets:

| Target | What it does |
|---|---|
| `make native` | Build for this machine, with your `CFLAGS` / `LDFLAGS` (the packaging path). |
| `make install-system DESTDIR=... SYSPREFIX=/usr` | Install programs, menu entries, icons, docs, systemd unit. |
| `make install` | Per-user install under `~/.local` (also builds the cross targets below, so it needs the cross compilers). |
| `make all` | Also i686 and aarch64 command-line builds and the Windows images `SRS64X.exe` / `SRS32X.exe` (needs mingw-w64 and cross gcc). |
| `make clean` | Delete `dist/`. |

Note: `make` / `make all` build into `dist/linux-x86_64/`; only `make native` builds `dist/native/`.
If you test from `dist/native/`, rebuild with `make native`.

The optional Windows images (`SRS64X.exe`, `SRS32X.exe`) contain only the device-ID lookup and
report search features, not the full system viewer.

### 3.7 Any distribution - Flatpak

**In plain words:** a Flatpak is SRS in a sandbox. It installs on any distribution that has
Flatpak, but the sandbox hides parts of the PC, so **SRS shows less than the package for your
distribution or the AppImage**. Pick it when you want a sandboxed install, not when you want
everything.

From 3.0.0 on, every release has `srs-sysinfo-<version>-x86_64.flatpak` (and its `.sha256`), built
by the release workflow from the tag's own source; if a later release has none, that build did not
work that time. 2.7.0 and earlier have none. With the file (put the release's version in place of
`<version>`):

```
flatpak install --user ./srs-sysinfo-<version>-x86_64.flatpak
flatpak run io.github.eugenesflanagin_spec.srs_sysinfo
flatpak run --command=sysreport-search io.github.eugenesflanagin_spec.srs_sysinfo --version
```

The first install fetches the GNOME runtime from Flathub (several hundred MB, shared with other
GNOME apps). SRS is **not on Flathub**; a `.flatpak` file does not update by itself, so for a new
version download and install the new file.

What the sandbox lets SRS reach, and why:

| It may | Why |
|---|---|
| Open a window (Wayland, or X11) | The program's window |
| See every device node (`--device=all`) | Graphics cards, USB devices, the IR Blaster's dongles |
| Read all of `/sys` | BIOS and DMI tables, driver settings, IOMMU groups (Flatpak shows only part of `/sys` by itself) |
| Use the PC's network | Without it the Network pages are empty; also the Network Benchmark and Update hardware lists, when you start them |
| Read and write your home folder | Saving reports, `~/sysreports`, the Storage benchmark's test folder |
| Send desktop notifications | Notices from Power & Cost and long tests |

**What is limited in the Flatpak** (SRS says so itself, see [6.16](#616-in-a-virtual-machine-or-a-sandbox)):

| Limited | Why |
|---|---|
| **Run as root (srs-root)**: SMART drive health, memory SPD, DMI serial numbers, MSRs, ACPI table copies and the kernel log cannot be *collected* | A sandbox has no administrator prompt (`pkexec`). If a normal install of SRS (package or AppImage) collected them before, the Flatpak shows that copy from `~/.cache/srs/root`, as old as it is |
| **The Big Top and the Performance tab** show only SRS's own processes | The sandbox cannot see the PC's other programs |
| **Refresh root data at boot**, **Start with the desktop**, **Check each boot and tell me what changed** (4.3), the **tray icon** | Cannot be set up from inside a sandbox (the three options are greyed out; the Boot Check one says "needs a session with root data") |
| The Overview's **Free disk space** line, and **Drive health** unless an older copy of the root data exists | They need the real system disk and root data |
| **Devices**, **Device properties** and similar lists | They come from the `udevadm` program, which is not in the sandbox. The PCI, USB, sensor, drive and graphics pages are complete |
| Rows that call the system's helper programs (`sensors`, `smartctl`, `dmidecode`, `lsusb`, `iw`, `nmcli`, `vulkaninfo`, `clinfo`, `inxi`), and the full system report | Those programs are not in the sandbox |
| **Operating system** pages: installed packages, services, startup programs, users and groups | They describe the sandbox. The distribution's name and the kernel are the PC's |
| Saving outside the home folder, testing other drives | Allow a folder with `flatpak override --user --filesystem=/path io.github.eugenesflanagin_spec.srs_sysinfo` |
| GPU tests with ROCm / HIP, CUDA or OpenCL | Only the runtime's graphics drivers are there: Vulkan is expected to work (not tried yet) |
| **SRS Burner (GPU Tuning)**: Try a setting and the searches (Find a safe undervolt, Find a safe overclock, Find best efficiency, Find best VRAM speed) change nothing | Every change goes through SRS's GPU service (`srs-burnerd`), a root service that runs outside the sandbox and is not in the Flatpak. The tab still shows the card's values and says why nothing can be changed; its buttons stay greyed |

Not limited (compared item by item with a normal run on one PC, with the 2.7-based code; SRS 3.0
has not been built or run as a Flatpak yet): processor, memory amounts,
sensors and temperatures, PCI and USB devices, drives and volumes, graphics, network adapters.

Your settings live in `~/.var/app/io.github.eugenesflanagin_spec.srs_sysinfo/config/srs` instead
of `~/.config/srs`, so the Flatpak and a normal install keep separate settings. The root-data cache
is the same `~/.cache/srs/root` in your home folder for both.

Not tried yet in the Flatpak: opening the user guide with F1 (it goes through the desktop's
"open file" portal and may open the guide's start instead of the section), the GPU tests, and
Stress & Burnin. They are expected to work, with Vulkan as the only GPU back end.

### 3.8 Ubuntu and others - Snap

**In plain words:** a snap is the same idea as a Flatpak, from Ubuntu's maker. SRS's snap is
*strictly confined* (sandboxed), so it too **shows less than the package or the AppImage**.

**Status: prepared, not published yet.** The recipe (`snap/snapcraft.yaml`) is in the source and
the release workflow builds it, but the snap has not been built or tried on a real system yet and
is not in the Snap Store. When it is:

```
sudo snap install srs-sysinfo
sudo snap connect srs-sysinfo:hardware-observe
sudo snap connect srs-sysinfo:system-observe
sudo snap connect srs-sysinfo:mount-observe
sudo snap connect srs-sysinfo:network-observe
srs-sysinfo                              # the window
srs-sysinfo.sysreport-search --version   # the command line
```

The four `snap connect` lines switch on the read-only permissions SRS needs to see the hardware.
Until the Snap Store allows them to connect by themselves, most pages stay empty without them.

| Permission (interface) | What SRS reads through it |
|---|---|
| `hardware-observe` | Processor, memory, PCI, USB, sensors, DMI |
| `system-observe` | Load, memory, the process list, the PC's own distribution name |
| `mount-observe` | Mounted file systems and free space |
| `network-observe` | Network adapters, addresses, routes |
| `network` | Network Benchmark and Update hardware lists, when you start them |
| `home` | Saving reports and the Storage benchmark's folder (not hidden folders) |
| `opengl`, `x11`, `wayland`, `desktop` | The graphics card and the window |

**What is limited in the snap** (expected, not measured yet): Run as root and everything behind
it (SMART, SPD, DMI serial numbers, MSRs, ACPI tables, kernel log); Refresh root data at boot and
Start with the desktop; rows that call the system's helper programs; the operating system pages
about packages and services; files outside the home folder; GPU tests with ROCm / HIP, CUDA or
OpenCL; SRS Burner's changes (Try a setting and the four searches: the GPU service is not in the
snap, and the tab says so).

### 3.9 Fedora - Copr (coming)

**In plain words:** Copr is Fedora's service where projects build their own packages; with it, `dnf`
installs SRS and keeps it updated like any other package.

**Status: coming once the author enables it.** The source already has what Copr needs (`.copr/Makefile`
builds the source package from the release tag), but the Copr repository does not exist yet. When it does:

```
sudo dnf copr enable <owner>/srs-sysinfo
sudo dnf install srs-sysinfo
```

`<owner>` will be the author's Fedora account name, given in the release notes. Until then, install the
Fedora `.rpm` from the release page (`sudo dnf install ./srs-sysinfo-<version>-1.fc44.x86_64.rpm`).

## 4. First launch

Open your application menu. SRS installs five entries (category System):

| Menu entry | Opens |
|---|---|
| **SRS System Information** | The main window. Right-click it in the menu for shortcuts: Sensors, Processors, Stress & Burnin, Benchmark, Cache & Memory, Storage, OS latency, CPU compute, Everyday work, Network, GPU Benchmark, GPU compute comparison, SRS Pi, Device ID Lookup, Find in System Report, Explain an Error (3.1), Classic View (17 in all). |
| **SRS Stress & Burnin** | The Stress & Burnin tab (CPU and GPU load; nothing starts until you press Start). |
| **SRS Benchmark** | The Benchmark, IPI Delay and Latency windows (nothing runs until you press Run). |
| **SRS Full System Report** | A terminal that writes a full text report folder (see [13.3](#133-full-system-report-srs-sysreport)). |
| **SRS User Guide (PDF)** | This guide as a PDF. |

Or type `srs-gui` in a terminal.

**What you see first:** the main window. The first time it opens, SRS asks which tabs you want on
its pages - **Welcome to SRS** with Basic, Enthusiast or Expert (the default); if you used SRS 2.0,
the question is **SRS 2.2: your tabs** with Enthusiast, the 2.0 tabs, already picked. Click OK (or
close it: the preselected one is used); you can change it at any time ([6.7](#67-arranging-the-tabs-and-lineups)).
On the left is a list of pages; the first one, **Overview**, tells you whether the PC looks healthy
and shows its key facts. (The SIV-style
window of SRS 1.1 is still there: see [Classic view](#66-classic-view-the-siv-style-windows).)

![SRS main window, Overview page](images/overview-light.png)

*The main window with the Overview page, on the author's PC (light theme).*

**First things to try:**

1. Read **Is my PC OK?** on the Overview. Every line has a green, yellow or red light and says
   what it means; press **Details** to see the readings behind it.
2. Click **Sensors** on the left for temperatures, fans and voltages.
3. Click **Processor** for the CPU, its cores and caches, and **Memory** for the memory sticks.
4. Type a word such as `temperature` or `BIOS` into the search box at the top and pick an item.
5. Run **Menu -> Run as root (srs-root)...** once, so the items that need root data fill in
   (next section). Until then the drive health line says "Not checked yet".

## 5. Root-only data (srs-root)

### 5.1 In plain words

A few things on Linux can only be read by the administrator (root): memory stick details (SPD),
SMBIOS serial numbers and UUID, drive health (SMART), ACPI tables, CPU model-specific registers
(MSRs), the full PCI configuration space, and (2.4) the memory controller's live timings, the
graphics card's VBIOS image, the GPIO pin states and a few firmware tables.

SRS itself **always runs as your normal user**. Instead, a small helper called **`srs-root`**
reads those things once, as root, and saves them as text files in your own folder
`~/.cache/srs/root/`. From then on every panel shows them, without root.

`srs-root` is read-only. It runs: `dmidecode`, `decode-dimms`, `smartctl -x` and
`nvme smart-log` for each disk (4.2: also `nvme id-ctrl`, read only), copies of `/sys/firmware/acpi/tables`, `lspci -vvvnnxxx`, copies
of `/proc/ioports` and `/proc/iomem`, `dmesg` (also `dmesg -r`, with each line's level, 3.1), `smbstatus` (if Samba is installed) and reads of a
fixed list of AMD and architectural MSRs through `/dev/cpu/N/msr` (it loads the `msr` kernel module
for that). The MSRs item shows them in hex and (3.1) again in a second table, **Values in decimal (and units)**: plain
numbers with thousands separators, the MPERF / APERF ratio and average clock, the energy counters in joules, the
P-state numbers and the CPPC byte fields (details in the section reference, Processors). Since 2.4 it also reads the items in [5.4](#54-what-srs-root-reads-since-24-and-the-opt-ins).

Since 2.6 it collects everything in a folder of its own that only root can enter, and only when the
collection is complete does it hand the folder to you; the last step, putting it in place of
`~/.cache/srs/root`, is done by a process running as you, not as root. So a run that fails or is
interrupted leaves the data you had, and root never writes inside your home folder.

### 5.2 Three ways to run it

1. **From the window:** **Menu -> Run as root (srs-root)...** -> OK -> enter your password once.
   When it finishes, a dialog says "Root data collected into ~/.cache/srs/root" and every open
   panel refreshes.
2. **From a terminal:** `pkexec srs-root` (or `sudo srs-root`). It has to be root: plain `srs-root`
   says "needs root (use: pkexec srs-root). Nothing was changed." and stops. `srs-root --help` shows
   its few options. (Before 2.6, `srs-root` without root, with `--help` or with a mistyped option ran a
   collection anyway and replaced good cached data with error texts; if items that need root look empty
   after an older version did that, run it once more as root.)
3. **At every boot, automatically:** see 5.3.

**From the AppImage:** way 1 works the same. The administrator account cannot look inside a
running AppImage (only you can), so SRS first copies the `srs-root` script into a new folder that
only you can open (in `/run/user/<your id>`, or `~/.cache/srs` if that is not possible) and
asks for the password to run that copy. The copy is the same read-only script and is deleted as
soon as it has finished. Nothing is installed and no system settings are changed.

Run it again after you change hardware (new RAM, new drive) or update the BIOS, so the cache is
current. `~/.cache/srs/root/collected.txt` holds the date of the last collection.

**USB drives:** SMART is skipped for USB-attached disks by default, because SMART pass-through is
meaningless on USB sticks and can upset flaky USB enclosures. To include them anyway:
`pkexec env SRS_SMART_USB=1 srs-root`.

**Running the command line as root:** `sudo sysreport-search -save` uses the cache of the user who
ran sudo (or collects one first if there is none). You do not need to do this normally.

### 5.3 Refresh root data at boot

**Menu -> Options -> Refresh root data at boot** keeps the cache fresh with no prompts.

- Ticking it asks for your password **once** and enables the systemd unit
  `srs-root@<your user>.service`. It also collects straight away.
- At every boot the unit runs `srs-root --user <you>` as root, at the lowest CPU priority (Nice 19)
  and idle disk priority, so boot is not slowed. The files are owned by you. If you start
  Run as root while the boot run is still going, the second one waits for the first (2.6).
- Unticking it disables the unit (one password prompt). If you cancel the prompt, the tick stays
  as it was.
- By hand: `sudo systemctl enable --now srs-root@$USER.service` (or `disable`).
- (4.3) On a new install, turning it on also turns on **Check each boot and tell me what changed** if you have never
  set that option; after an update from an older SRS that option stays off until you turn it on
  ([6.19](#619-boot-check-what-changed-since-my-good-settings-43)).
- The option is greyed out if the unit file is not installed (`/usr/lib/systemd/system/srs-root@.service`
  or `/etc/systemd/system/srs-root@.service`). That is always the case with the AppImage: use the
  package for your distribution if you want this.

### 5.4 What srs-root reads since 2.4, and the opt-ins

**In plain words:** 2.4 turns most of the items that used to say "not read" into real data. Some of
it needs no root at all; the rest comes from the same one **Run as root**. Two extras are off until
you turn them on, because on some machines reading them is not entirely harmless.

No root needed (any time):

- **System CMOS** - the CMOS RAM next to the clock, from the kernel's own read-only copy, with the
  standard bytes decoded.
- **AMD Fuses** - each core's factory ranking and highest clock (the fuse registers themselves stay
  unread).
- **Memory Timings**: the memory and fabric clocks, the SoC voltages (with the `ryzen_smu` driver)
  and every DDR5 module's profiles and temperature ([6.12](#612-memory-timings)).

With **Run as root** (read-only, files in `~/.cache/srs/root/`):

| What | File | Shown on |
|---|---|---|
| AMD memory controller registers (Ryzen 7000 / 9000 desktop, through the `ryzen_smu` driver) | `umc.txt` | Memory Timings |
| Intel memory controller registers (Core 6th gen to Core Ultra, experimental) | `intel-imc.txt` | Memory Timings |
| The BIOS's AMD AOD table (memory settings), only when the kernel allows it (below) | `aod.bin`, `aod.txt` | Memory Timings |
| The EBDA pointer and, if there is one, its contents (memory below 1 MB) | `ebda.txt`, `ebda.bin` | System EBDA |
| The graphics driver's own copy of each AMD VBIOS (the GPU's ROM is not touched) | `vbios-<pci address>.bin` | GPU VBIOS status |
| The kernel's GPIO table | `gpio.txt` | I/O GPIO |
| Whether the two debug files of a kernel patch for an exact clock floor / ceiling are there - their **names** only, the files are never read (3.0) | `dri-debugfs.txt` | SRS Burner's expert page *Exact clock floor / ceiling* |
| *(SRS 2.4 to 3.2 only)* The RAPL energy counters, read twice one second apart. **Not read since 4.0** (the 2020 PLATYPUS attack: SRS offers no energy MSR; `srs-root` deletes an old `rapl.txt`). Live power: Power & Cost, Sensors > Power status. **4.2.1:** MSR Setup shows package and per-core watts again, from the `zenergy` driver's energy counters (`/sys/class/hwmon`, readable by normal users; no root, no MSR read). Without `zenergy` it shows one line instead, never a RAPL MSR or powercap reading | | |
| The UEFI System Table pointers and the firmware-update table (ESRT) details | `efi-systab.txt`, `esrt.txt` | Firmware |
| (4.3) **Boot Check:** how the previous start-up ended. Read only; the previous start-up's journal lines, never its full log: its shutdown-initiated, journal-stopped, journal-started and unit start / stop / failure lines (the newest 2000), kernel lines, warnings, logind and rasdaemon lines (each a fixed `journalctl -b -1` query with a 20-second limit and a line cap; after 60 seconds the step starts no more queries and says "skipped time budget" for the rest), the name, size and time of each crash record in `/sys/fs/pstore` and of those systemd-pstore already moved to `/var/lib/systemd/pstore` (never their contents), whether start-ups -2 to -6 were asked to shut down and finished (after the newest shutdown-initiated line: an unmount, a final shutdown step, or the journal-stopped line with no journal-started line after it), and this start-up's ID. Memory interleaving is not read: on AMD Ryzen CPUs the setting can only be reached by writing to the chip, and SRS never does that; if it is off, the Cache & Memory benchmark's "much lower than your usual" note is the sign to check. Collected by every Run as root and by the boot unit; `status.txt` says which steps worked | the folder `boot-check/` | Boot Check |
| (4.2) The NVMe *Identify Controller* data of each NVMe drive, from the read-only `nvme id-ctrl` command (needs `nvme-cli`). SRS uses only one number from it, **HMPRE**: whether the drive borrows some of the PC's RAM. The file also holds the drive's serial number: SRS reads only the `hmpre` line and never shows the file | `nvme-idctrl-<dev>.txt` | Storage Benchmark: the SLC cache size test's **Drive memory (DRAM)** line |

How the AMD memory controller is read: the `ryzen_smu` driver has a file (`smn`) where a program
writes an address and then reads the value there. Writing the 4-byte address only selects what the
driver reads; srs-root never uses the 8-byte form, which would write a register. Each value is read
twice, and a value that changed in between is left out.

**The AOD table and `iomem=relaxed`.** The BIOS's memory settings (ProcODT, drive strengths, the DIMM
voltages it set) sit in a part of memory that most Linux kernels keep from every program, root
included (kernels built with IO_STRICT_DEVMEM). srs-root reads the table only when the kernel allows
it - that is, when the PC was booted with the kernel option `iomem=relaxed`, which weakens that
protection. **SRS never asks you to change this.** Without it, Memory Timings says why that part is
missing, and everything else on the page works. Since 2.6.0 there is another way: QTuxTimings' `aod_voltages` kernel module,
once loaded with `sudo modprobe aod_voltages`, shows the same table to every user, and SRS then
reads it from `/sys/kernel/aod_voltages/full_raw` (the page's Source line says so). SRS never loads that module itself.

**The two opt-ins** (Menu > Options, both off by default, both ask first; they apply from the next
Run as root):

- **Read DIMM voltages from their PMIC chips (SMBus; from the next Run as root)** - each DDR5 module
  has a small power chip (PMIC). srs-root reads its registers over the memory's SMBus with `i2cdump`
  (byte reads, nothing written) and Memory Timings shows the voltages it is set to. Why it is off:
  on some boards the BIOS or the board's controller uses the same bus at the same time without telling
  Linux, and a collision there can, rarely, upset a sensor or the board's lighting until the next boot.
  File: `pmic-*.txt`.
- **Read the embedded controller (expert, read-only; from the next Run as root)** - the EC is the
  board's small helper chip for fans, power buttons, the battery and some sensors. srs-root loads the
  kernel's `ec_sys` module read-only, copies its 256 registers once and unloads the module again. Why it
  is off: on a few machines (mostly laptops) reading certain EC registers clears a pending event, such
  as a battery or key notification, which may then be missed once. File: `ec.bin`; shown on ACPI
  Embedded Controller.

Nothing above is written to a device. The one 2.4 feature that can change hardware state is ACPI
method evaluation ([9.22](#922-acpi-method-evaluation-experts)), which is separate and asks first.

## 6. A tour of the main window

The main window is one window with everything in it. In plain words: **the left side is a list of
topics, the right side shows the topic you picked.** Nothing that SRS showed before is gone: every
detail is still on the pages, and the SIV-style windows are one click away
([6.6](#66-classic-view-the-siv-style-windows)).

From top to bottom:

| Part | What it is |
|---|---|
| **Title bar** | **Refresh** (left; also **F5**) reads the page again. Next to it the **badge** says whether SRS can read everything: **Full access** or **Limited (user)** with a **Run as root...** button ([6.10](#610-full-access-or-limited-the-badge)). The **search box** finds any item or text ([6.4](#64-search)). The Big Top button (an icon between the search box and the menu button; also **Ctrl+G**) opens The Big Top ([6.13](#613-the-big-top-live-pc-and-gpu-activity)). The **menu button** (three lines; also **Ctrl+M**) has Save Report, Lineup, Options, Run as root and more ([6.5](#65-the-menu)). |
| **Sidebar** (left) | The pages: Overview, Processor, Memory, Motherboard & BIOS, Graphics & Audio, Storage, Network, Sensors, Power & Cost, USB & PCI devices, Operating system, Benchmarks & Stress, Tools. **Alt+1** ... **Alt+9**, **Alt+0**, **Alt+-**, **Alt+=** and **Alt+Backspace** jump straight to them, in that order ([12](#12-keyboard-shortcuts)). Below the list: **Classic view**, the tab **lineup** in use ([6.7](#67-arranging-the-tabs-and-lineups)) and the SRS version. |
| **Page** (right) | What you picked. The title bar's second line names it. |

The window follows your desktop's light or dark theme (see **Options -> Theme** in [10](#10-options)).

### 6.1 The pages and the items on them

Every page groups the items of one topic. "Item" is SRS's word for one table of information, such
as **Sensor status** or **SMART drives**; there are 573 of them.

| Page | What it covers | Tabs |
|---|---|---|
| **Overview** | Is the PC healthy, and its key facts | - |
| **Processor** | The CPU: model, cores and threads, clocks, features, caches | CPU Summary, Processors, X3D V-Cache, Where Interrupts Land, CPU Clocks, CPUID Features, Cache Levels, CPUID, Microcode, Speculation Control |
| **Memory** | RAM: installed, in use, the sticks and their timings | Memory, DIMMs, SPD (DIMMs), Memory timings, DIMM status/temperatures, Physical memory map, NUMA |
| **Motherboard & BIOS** | The board and its firmware | Machine, Hardware summary, Firmware, BIOS / SMBIOS tables, UEFI information, ACPI tables, TPM device |
| **Graphics & Audio** | Graphics cards, monitors, sound | Graphics, GPU information, GPU clock speeds, GPU temperatures, Monitors, OpenCL, Audio devices |
| **Storage** | Drives, file systems, drive health | Disk drives, Volumes, SMART drives, Partitions, Disk performance, USB disk drives |
| **Network** | Adapters, addresses, Wi-Fi, Bluetooth, connections | Network adapters, IP address, Wi-Fi SSIDs, Bluetooth radios, Routing table, TCP V4 ports, TCP/IP counters |
| **Sensors** | Temperatures, fans, voltages, power | Sensor status, Hardware status, Cooling status (fans), Power status |
| **Power & Cost** | How much power the PC uses, what it costs, history (estimates; see [6.11](#611-power--cost)) | Now, History, Sessions, Price, Setup, Alarms, Sources |
| **USB & PCI devices** | Every device in or plugged into the PC | ALL Devices, PCI bus, USB bus, USB tree, HID bus, Thunderbolt, IR Blaster ([6.15](#615-ir-blaster)) |
| **Operating system** | Linux itself | General Info (SIV's "Windows" panel; the classic **Linux** button), Problems and errors (3.1, [6.17](#617-problems-and-errors-31)), Drivers, Processes, Startup programs, Installed software, Environment, Users. Under **All N items** (tabs of their own in the Expert lineup): Reset history (4.2.1, [6.18](#618-reset-history-why-did-my-pc-restart-421)) and Boot Check (4.3, [6.19](#619-boot-check-what-changed-since-my-good-settings-43)) |
| **Benchmarks & Stress** | Measure or load the CPU, memory, drives, network and GPU | Stress & Burnin (with GPU Burnin), SRS Burner (GPU Tuning), Core Cycler, CO Search, Memory Test, CPU Benchmarks, Cache & Memory, Storage, OS Latency, CPU Compute, Everyday Work, Network, GPU Benchmark, GPU Compute comparison, SRS Pi, Crypto, Prime Sieve, CPU IPI Delay, Memory Latency, Benchmark History (the last results) |
| **Tools** | Look-ups, reports and SRS's own items; buttons for The Big Top ([6.13](#613-the-big-top-live-pc-and-gpu-activity)), Device ID Lookup, Find and more | About SRS, Help |

The tabs above are the standard ones (the **Enthusiast** lineup; SRS's default is **Expert**). You can change
them on any page at any time ([6.7](#67-arranging-the-tabs-and-lineups)).

**All N items** at the right end of the tab row lists **every** item of the page, the expert ones
included, in alphabetical order. It is a jump list: type a few letters to filter it (every word
must match), then pick an item or press **Enter** for the first one. If the item already has a
tab, SRS goes to it ("open" at the right of the row); otherwise it opens as a **temporary tab**
(its name in *italics*), which is gone the next time SRS starts unless you keep it
(right-click it > **Keep this tab**). On the Processor page the list ends with **Processor CPU-n**
and **Cache levels CPU-n** for each CPU (SIV's CPU-n and Cache-n buttons).

Items that cannot show anything on this PC are left out of the list and the tabs: SIV's
Windows-only items, hardware SIV checks for that this PC does not have (for example RAID
controllers), and - only after you ask SRS to check (**Options -> Check now**, or **Check daily**,
which is off unless you turn it on; [10](#10-options)) - items that came out empty here. The list
says how many are hidden; **Options -> Show hidden items** lists them greyed, with the reason ("Windows-only", "not present", "nothing to
show on this PC"), and you can still open them.

### 6.2 Overview: "Is my PC OK?"

The Overview starts with a line about the PC (board, Linux distribution, time since start-up), then
**Is my PC OK?**: one line per check, each with a light and a plain-words verdict.

![Overview page, dark theme](images/overview-dark.png)

*The Overview in the dark theme: every check is green, and the cards under "At a glance" start below.*

| Light | Means |
|---|---|
| Green dot, "OK:" | Normal. |
| Yellow dot, "Check:" | Worth a look, not urgent. |
| Red dot, "Problem:" | Act on it (the text says what to do). |
| Hollow grey circle, "Unknown:" | SRS could not check it (for example no sensor, or no root data yet). |

| Check | Based on | OK / check / problem |
|---|---|---|
| **CPU temperature** | The hottest CPU sensor (k10temp, coretemp, zenpower), against the CPU's own maximum temperature (*limit*, see below) | below limit − 10 °C / up to limit − 3 °C / limit − 2 °C and up |
| **Graphics temperature** | The GPU's hotspot (junction) sensor, which runs hotter than the edge, against the card's own critical temperature (*crit*) | below crit − 15 °C / up to crit − 6 °C / crit − 5 °C and up |
| **Drive health (SMART)** | Each drive's own self-check, from srs-root's cache | all PASSED / - / any FAILED. "Not checked yet" until srs-root has run once. USB adapters usually cannot pass SMART on. |
| **Drive temperature** | Every drive, against its own warning temperature (*warn*) | below warn − 10 °C / up to warn − 1 °C / warn and up |
| **Hardware errors** | Kernel taint flag M (the CPU reported a machine check), EDAC counters (ECC memory), HardwareCorrupted in /proc/meminfo | none / corrected ECC errors / a machine check, uncorrected errors or faulty pages taken out of use |
| **Free disk space** | The file system mounted at / | below 90 % used / 90-96 % / 97 % and up |
| **Memory in use** | Memory used by programs (cache does not count) | below 90 % / 90-94 % / 95 % and up |
| **Sensor alarms** | Alarm flags of the hardware monitor chips | none / any flag set / - |
| **CPU throttling** | Thermal throttling counters (shown only on CPUs that count them, such as Intel) | never / slowed down at least once / - |
| **Boot Check** (4.3) | This start-up's stored Boot Check snapshot against your good settings, and how the last start-up ended ([6.19](#619-boot-check-what-changed-since-my-good-settings-43)); shown only once this start-up is stored and good settings are marked, or when the last start-up did not end normally | no changes / settings changed since your good settings / the last start-up did not end normally |

**Where the limits come from.** Each sensor's own limit wherever it publishes one:

- **CPU:** Intel processors report their maximum (coretemp). AMD's driver does not, so for AMD
  desktop Ryzen SRS uses AMD's specified maximum for the model, for example 89 °C for a Ryzen 7
  7800X3D and 95 °C for a Ryzen 9000.
- **Graphics:** the card's own critical temperature for the hotspot sensor, for example 110 °C on
  a Radeon RX 9070 XT.
- **Drives:** each NVMe or SATA drive's own warning temperature, for example 81.85 °C on a
  Samsung 980 PRO. Drives are compared one by one, so a cooler drive with a low limit is not
  hidden behind a warmer one. A drive that only publishes a critical temperature is judged against
  5 °C below it.

Where no limit is known, a general one is used: CPU 85 / 95 °C, graphics 95 / 105 °C, drives
60 / 70 °C. The tooltip says which one applies.

Hover over a line for its limits; **Details** opens the page and tab with the full readings. The
checks repeat every 3 seconds (drive data every 30 seconds); **F5** reads everything again now.
They only read what SRS already shows, and change nothing.

**In a virtual machine or a sandbox** a line above the checks says so ("Running in a virtual
machine (QEMU / KVM)", "Running inside a Flatpak sandbox") with a **What is limited** button; see
[6.16](#616-in-a-virtual-machine-or-a-sandbox). On a real PC with a normal install there is no such
line.

Below the checks, **At a glance** has a card for the processor, graphics, memory, storage, operating
system and motherboard, with the numbers people look for (model, cores, speed now, memory in use,
free space, kernel, BIOS version ...). The button on each card opens its page.

### 6.3 A page

Each page has three parts:

![Processor page](images/processor-page.png)

*The Processor page: the heading, the key facts as tiles, then the tabs. **+** adds a tab, and
**All 36 items** at the right end of the tab row lists every processor item that can show
something on this PC.*

1. **The heading:** the topic and one sentence about what it is. The Processor page's heading also has a **CPU Tuning...**
   button (4.0) that opens the CPU Tuning window ([9.27](#927-cpu-tuning)), the same as the Tools page's; opening it changes nothing.
2. **Key facts** as tiles (for example Model, Cores, Speed now, Busy, Temperature on the Processor
   page). They update while the page is open; hover over a tile for an explanation and the full
   value.
3. **The tabs** with the full items - the same text and colours as the classic panels, nothing
   left out. Above the text:

| Control | What it does |
|---|---|
| **Source:** | Where the data comes from (sysfs file, tool, srs-root cache). Hover for the item's id. |
| **Needs root data...** | Shown when part of the item can only be read as root and srs-root has not run yet. |
| **Live** switch | Live items (sensors, clocks, counters ...) refresh by themselves while shown. Turn it off to freeze this tab. **Options -> Update interval** sets the rate for all. |
| **Zero**, **Hide unused** | Sensor status only: start minimum / maximum again; hide sensors that read nothing. |
| **Log to file...** / **Stop logging** | Sensor status only (4.2.1): write the sensors to a CSV file over time, with a summary at the end ([below](#the-sensor-log-csv)). |
| **Refresh** | Read the item again (**F5**). |
| **Reset view** | Only on tabs with tables: puts the tables back in the item's own order ([6.8](#68-sortable-tables)). Greyed until you sort. |
| **Copy** | Copy all the text, in the item's own order even when a table is sorted. With **Options -> Redact** on, serials, UUIDs, MACs and the computer name are masked in the copy ([17](#17-privacy-before-you-share-a-report)). |
| **Guide** | This guide at the item's section (**F1**). |
| **Open in window** | The item as a classic panel with its SIV-style button row. |

![Sensors page, dark theme](images/sensors-page.png)

*The Sensors page in the dark theme, with the Sensor status tab: the same text and colours as the
classic Sensors panel, plus the Live switch and the Zero and Hide unused buttons.*

#### The sensor log (CSV)

**In plain words (4.2.1):** **Log to file...** on the Sensor status tab writes what the sensors say
to a file, one line every second (or as often as you choose), for as long as you like. Open the file
in a spreadsheet to see how temperatures, fan speeds and power changed during a game, a long test or
the night, or to see what the sensors said just before the PC reset.

1. Press **Log to file...**. Choose where to save it (the name starts as
   `srs-sensors-DATE-TIME.csv` in your Documents folder) and, under the file list:
   - **Every (seconds):** 0.5 to 60 (1 by default).
   - **Stop after (minutes):** 0 = until you press **Stop logging**.
   - **Only these sensors:** empty = every sensor; or patterns such as `k10temp*, *fan*, amdgpu*`
     (upper and lower case are the same; a pattern can also match a column's key, such as
     `nct6799-isa-0290/fan2`).
   - **Add the CPU's PM table values** (off by default; needs the `ryzen_smu` driver, and SRS reads
     the table at most once a second).
2. Press **Start logging**. A line under the buttons says how it is going: *Logging 23 sensors every
   1 s to srs-sensors-....csv, 4:12 so far (252 rows)*, and the name of a test while one runs.
3. Press **Stop logging** (the same button) to end it, or let the time run out. The log goes on
   while you look at other pages, and when SRS closes it ends properly with its summary.

**What is in the file:** the first line names the columns: `time` (date and time, with
milliseconds and the time zone, for example `2026-12-17T21:04:05.250-05:00`), `elapsed [s]`, `run`,
then one column per sensor with its unit in brackets, such as `k10temp Tctl [C]` or
`nct6799 fan2 [RPM]`. The sensors are the ones on the Sensor status tab, the zenergy CPU watts
(worked out with the careful rule in [Power & Cost](#611-power--cost)), and each AMD graphics card's
busy %, memory busy % and VRAM used; when the card's firmware reports its energy counter, a column
for its watts too. That column gets a number only while the counter agrees by the same check Power &
Cost uses (the last 20 s at 5 W or more, against the card's reported power, see
[Power & Cost](#611-power--cost)): the counter's unit is not documented for consumer cards. The check
runs all through the log, so before the first agreement, and whenever a later 20 s do not agree, the
cells are empty; the summary says whether it agreed, agreed at first and then left the band, or why it
is unverified.

- **`run`** names the SRS test running at that moment (for example *CPU Benchmark*, *Stress &
  Burnin*, *Memory Test*, *Core Cycler*), and is empty when none runs, so you can find a test's rows.
- **A missing reading is an empty cell, never 0** (a sensor that went away, a card that is asleep, an
  energy counter waiting for its second value, a graphics card's energy counter not yet checked: with a zenergy driver that makes a new value only every
  1 - 2 s, the first 2 - 3 seconds of its column are empty, then each row has the latest watts). The
  columns are fixed when the log starts.
- **Numbers always use a dot** as the decimal mark, whatever language your desktop uses.
- **Each line is saved to the disk as soon as it is read**, so a log cut short by a crash or a hard
  reset keeps every line up to that moment. On a slow USB stick this costs a little time per line.
- **Privacy:** the file has no computer name, user name, serial number or folder name in it, only the
  sensor names (as the drivers give them) and their readings, plus the test names. Look it over
  before you share it if you added your own sensor labels.

**The summary:** when the log ends, SRS writes `FILE.summary.txt` beside it: when it started and
ended and how it ended, the tests it saw, and for every column the number of readings, the minimum,
the average and the maximum, for the whole log and then for each test run on its own. It also
says when the file could not be forced to the disk (a pipe or a special file: then a hard reset can
lose the last rows), and when sensors, readings or test runs did not fit SRS's lists (512 columns,
1024 readings at a row, 32 runs). Its numbers use a dot whatever language the desktop uses.

The command line has the same log: `sysreport-search sensors --log FILE` ([CLI reference](CLI-REFERENCE.md#sensors---sensor-log-the-sensors-to-a-csv-file-over-time-421)).

Double-click a line with a PCI or USB ID to look it up (it opens as a tab on the Tools page).
Right-click the text for Copy, Select All, the guide link and the Classic Menu. Click a column
heading in a table to sort it ([6.8](#68-sortable-tables)); right-click a tab for Keep, Replace
with..., Move and Close ([6.7](#67-arranging-the-tabs-and-lineups)).

The **Benchmarks & Stress** page has one tab per tool (2.3.1): Stress & Burnin (CPU and GPU), (2.6, 3.0) the
**SRS Burner (GPU Tuning)** tab ([9.23](#923-srs-burner-gpu-tuning)), (3.2) the **Core Cycler** tab
([9.24](#924-core-cycler)), (4.0) the **CO Search** tab ([9.25](#925-co-search)), the **Memory Test** tab ([9.26](#926-memory-test)), CPU Benchmarks, Cache & Memory, Storage, OS latency, CPU compute, Everyday work, Network, GPU Benchmark,
GPU Compare, SRS Pi, Crypto, Prime Sieve, IPI delay and Memory latency, each with its controls and
live results, and compact sections at the top that jump to them ([9](#9-tools)); nothing runs until you press **Run** or
**Start** there. The **Tools** page opens Device ID Lookup, Find in
a system report, Save Report, Run as root, the Classic view, (2.4) Update hardware lists
([9.21](#921-update-hardware-lists)) and ACPI method evaluation ([9.22](#922-acpi-method-evaluation-experts)), and (4.0)
CPU Tuning ([9.27](#927-cpu-tuning)).

![Benchmarks & Stress page](images/benchmarks-page.png)

*The Benchmarks & Stress page (light theme): a button for each tool, with what it measures and how long it keeps the PC busy. Only the first launchers show here; scroll for the rest. The tabs below show the last results.*

![Tools page](images/tools-page.png)

*The Tools page, here with the Colour RGB debug tab open below the launchers.*

### 6.4 Search

The search box in the title bar (**Ctrl+F**):

- **Find an item:** type part of a name or id, for example `temperature`, `smart`, `bios` or
  `usb`, and pick from the list (arrow keys + Enter, or click). The item opens on its page. Page
  names work too. Every word you type must match, so `cpu clock` finds CPU Clocks.
- **Find text on the current tab:** type the text and press **Enter**. All matches are
  highlighted and the first one is selected; **F3** / **Shift+F3** go to the next / previous one.
  The title bar shows how many there are.
- **Item ids with an argument:** type the id and press Enter, for example `processor:3` (CPU-3),
  `cache:0`, `volumes:/`.
- **Esc** clears the box and the highlights.

![Search suggestions](images/search-items.png)

*Typing `temp` in the search box: each suggestion shows the item's name, its id in brackets and the
page it is on.*

To search a full text report on disk, use **Find in System Report** (**Ctrl+Shift+F**, see
[9.6](#96-find-search-a-full-system-report)).

### 6.5 The menu

| Entry | What it does |
|---|---|
| **Save Report...** (Ctrl+S) / **Save All Items...** | Save a text report ([13.1](#131-save-report-and-save-all-items-siv-format-text)). |
| **Copy This Tab** | Same as the tab's Copy button. |
| **Lineup** | Switch between tab lineups, save, export or import one ([6.7](#67-arranging-the-tabs-and-lineups)). |
| **Options** | See [10](#10-options). |
| **Run as root (srs-root)...** | Collect the root-only data ([5](#5-root-only-data-srs-root)). |
| **ACPI method evaluation (experts)...** | Runs one ACPI method of the BIOS as root, after a warning ([9.22](#922-acpi-method-evaluation-experts)). |
| **Find in System Report...** (Ctrl+Shift+F) / **Device ID Lookup...** (Ctrl+L) | The tools of [9.6](#96-find-search-a-full-system-report) and [9.5](#95-device-id-lookup). |
| **Explain an Error...** (3.1) | Opens Operating system > Problems and errors with the cursor in its **Explain a line** box: paste a log line and press Explain ([6.17](#617-problems-and-errors-31)). |
| **Classic View** | Opens the classic main window ([6.6](#66-classic-view-the-siv-style-windows)). |
| **Classic Menu** | The full menu of the classic view: every item by group and every tool ([8](#8-the-menu)). Items open as classic panels. |
| **User Guide** (F1) / **About SRS** | This guide; version, build and data files. |
| **Report a Problem...** (4.2, between the two) | A short reminder of what helps, then GitHub's report forms in your web browser; SRS sends nothing ([18.1](#181-reporting-a-problem-42)). |
| **Quit** (Ctrl+Q) | Exit SRS. |

### 6.6 Classic view (the SIV-style windows)

The classic view is SRS's SIV-style interface, exactly as in SRS 1.1: a main window with SIV's
button row, and every item in its own panel window with its own buttons ([7](#7-the-panels-and-their-buttons)).

- **Open it** from **Menu -> Classic View**, the **Classic view** button under the sidebar, or the
  Tools page. Closing it does not close SRS.
- **Start SRS in it:** `srs-gui --gui-classic`, the **Classic View** action of the SRS menu entry
  (right-click it in your application menu), or tick **Options -> Start in classic view** to make it
  the default. From the classic Menu, **Open the new main window** brings the sidebar window back;
  `srs-gui --gui-new` starts with it whatever the option says.

![SRS classic main window](images/main-window.png)

*The classic main window on the author's PC (Ryzen 7 7800X3D, ASUS TUF GAMING X870-PRO WIFI7, 2 x 16 GB DDR5-6000).*

The classic main window is SRS's version of SIV's main panel: **one screen that tells you what this
PC is and how busy it is**. From top to bottom:

| Line | Meaning |
|---|---|
| First line | Operating system and kernel (`CachyOS 7.3.0-...`), motherboard, `host::user`, locale, time zone, BIOS version and date. |
| Second line | Up-time (days, hours:minutes:seconds), current date and time, BIOS, power source (`Mains Power`) and battery charge (empty on a desktop). |
| **Resource Usage** | How much of the memory budget is in use, in percent. |
| **System Physical Memory** | RAM in use now, the total "committed" (promised to programs), and the RAM size. |
| **System Paging File (swap)** | Swap in use and swap size. |
| **Commit Charge (limit)** | Memory promised to programs vs. the kernel's limit (RAM + swap, depending on settings). |
| Kernel line | The running Linux kernel. |
| **CPUs / Cores / Chips / DIMMs** | Logical CPUs (threads), physical cores, CPU packages (sockets) and memory sticks. |
| CPU name | The processor model, as the CPU reports it. |
| DIMM lines | One per memory stick: slot, size, type, speed, maker and part number (needs srs-root data). |
| Last line (grey) | Board maker, model and BIOS. |

The classic main window refreshes every 2 seconds (see [Options -> Update interval](#10-options)).

The full meaning of every value is in the Section Reference: [srs-items.md](SECTIONS/srs-items.md)
and [machine.md](SECTIONS/machine.md).

#### The button row

| Button | Opens |
|---|---|
| **OK** | Closes the window. On the main window this exits SRS. (The window's own close button [X] hides SRS to the tray instead when "Close button hides to tray" is on, see [11](#11-system-tray).) |
| **Copy** | Copies the window's whole text to the clipboard. |
| **Linux** | The operating-system panel (SIV's "Windows" button). |
| **Machine** | Board, BIOS, SMBIOS and memory sticks. |
| **Sensors** | Temperatures, fans, voltages, power. |
| **USB Bus** | The USB tree. |
| **Processors** | CPUs, cores, threads, caches, clocks. |
| **Volumes** | Mounted file systems and disks. |
| **Adapters** | Network adapters. |
| **PCI Bus** | PCI / PCI Express devices. |
| **About** | Version, build, data files, credit and licence. |
| **Help** | Help text and command-line qualifiers. |
| **Menu** | The full menu of every item and tool ([section 8](#8-the-menu)). |

Every button label has an underlined letter: press **Alt + that letter** to click it.

### 6.7 Arranging the tabs and lineups

Each page's tabs are yours to arrange. Nothing you do here changes what SRS reads or shows inside
a tab; it only decides which items have a tab and in what order.

**On the fly:**

| To | Do |
|---|---|
| Add a tab that stays | **+** at the right end of the tab row (or **Ctrl+T**), then pick the item |
| Look at an item once | **All N items**: it opens as a temporary tab (*italic*), not kept |
| Keep a temporary tab | Right-click it > **Keep this tab** |
| Swap a tab for another item | Right-click it > **Replace with...** (same place in the row) |
| Move a tab | Drag it, or right-click > **Move left** / **Move right** |
| Close a tab | Its **x** (shown on the tab in view and on temporary tabs), **Ctrl+W**, a middle-click, or right-click > **Close tab**. The item stays in All N items. |
| Go back to the lineup's tabs for this page | Right-click a tab > **Reset this page's tabs to the lineup** |

SRS remembers each page's tabs and their order when it closes. Temporary tabs are not remembered.

**Navigating long tab lists (2.3.1).** With the tabs in a side list, the mouse wheel over the list goes
to the tab above or below (one notch per tab, no wrap-around), so you get from the top tab to the
bottom one quickly; the arrow keys, Home and End keep working as before ([12](#12-keyboard-shortcuts)).
The Benchmarks & Stress page always starts with its tools as tabs ([9.0](#90-use-at-your-own-risk)).

**Lined-up columns (2.3.1).** On every page with columns, each column is as wide as its longest
entry, so the columns line up on every row; an entry too long for a sensible width ends in "..." -
hover over it for the full text, and Copy, a copied selection and Save Report always give the full
text.

**Which tabs a page opens with:** **Options -> Tabs on each page...** (also right-click a tab >
**Tabs on this page...**). Pick the page, then one of:

- **The standard tabs only** - the tabs listed in [6.1](#61-the-pages-and-the-items-on-them);
- **The tabs ticked below** - tick any items of the page (the filter box finds them); new ones go
  at the end;
- **Every item of the page** - one tab per item that can show something here.

**Options -> Show every item as a tab (all pages)** does the last one for every page at once,
whatever each page is set to. With many tabs the **All N items** jump list is still there, and
the tab bar can take three shapes (**Options -> Tab bar**):

| Tab bar | Looks like |
|---|---|
| **One row that scrolls** | The default: one row with arrows when the tabs do not fit (**Ctrl+PageUp / Ctrl+PageDown** step through them) |
| **Wrapped rows** | Every tab visible, on as many rows as needed |
| **Side list** | The tabs in a column on the left of the page, with a scroll bar when needed |

In a side list, a tab has room for about 24 characters of an item's name: a longer name ends in "..." when it
does not fit (3.1.1, so the window stays narrow), and holding the mouse over the tab shows the whole name. One row
and wrapped rows show every name whole.

![Wrapped tab rows](images/tabs-wrapped.png)

*The Processor page with wrapped tab rows: every tab visible, + and All N items at the end.*

**Lineups** are saved arrangements: which tabs each page has, their order and the tab bar.
**Menu -> Lineup** (also in Options and a tab's right-click menu):

| Lineup | Tabs |
|---|---|
| **Basic** | A few friendly tabs per page (for example Processor: CPU Summary, CPU Clocks, Cache Levels) |
| **Enthusiast** | The standard tabs of [6.1](#61-the-pages-and-the-items-on-them) (the tabs of SRS 2.0). |
| **Expert** | Every item of every page as a tab, in a side list. The default. |
| *Your own* | **Save as new lineup...** keeps the current tabs under a name you choose |

Changes on the fly are allowed at any time without saving: the sidebar then says
"Lineup: Expert (changed)". **Save to this lineup** stores them in your own lineup (the three
built-in ones stay as they are: use **Save as new lineup...**). **Export lineup...** writes a
`.srslineup` file you can share or keep, **Import lineup...** reads one (it gets a new name if one
of yours already has it), **Remove this lineup...** removes one of your own, and **Reset to the
default lineup** goes back to Expert.

The first time the main window opens it asks which lineup you want (Basic, Enthusiast or Expert)
and tells you where to change it later: the menu button (or **Ctrl+M**) -> **Lineup**. It asks only
once. (If you start in the classic view, the question waits until you first open the main window.)
If you used SRS before 2.2, your pages keep the standard tabs of 2.0 (the Enthusiast lineup,
preselected as "the standard tabs, kept") unless you pick another one.

### 6.8 Sortable tables

Tabs that show a table (a row of blue headings over rows of values, such as Processes, CPU Clocks,
Drivers or Installed software) can be sorted: **click a heading**. The first click sorts by that
column smallest or A first (**▲** after the heading), the second click largest or Z first (**▼**).
The headings are underlined and the mouse pointer becomes a hand over them; hover for a hint.

- Numbers sort by value with their units: 512MB comes before 1.5GB, 900 MHz before 4.41GHz,
  9 °C before 45 °C, and RPM, %, V, W and times the same way. Dates sort by date (2026-10-26,
  09/18/2026), `[1234]` process numbers by number, and names with numbers in them naturally
  (CPU-2 before CPU-10).
- Empty cells and `-` always go last.
- Tabs that update by themselves keep the order while they refresh.
- **Reset view** (above the text) puts the item's own order back.
- **Copy** and **Save Report** always give the item's own order, so reports look the same as
  before; only what you see on screen is sorted.
- **Options -> Sortable tables** turns sorting off (the tables are then plain text, as in 2.0).
  The classic panels never sort.

### 6.9 Startup programs

**Operating system -> Startup programs** opens on **Report**: the Startup programs item as text,
read-only (what Copy and Save Report give). **Manage**, one click away next to it, opens **The Big
Top -> Performance -> Startup Apps** ([6.14.4](#6144-startup-apps)), the one place in SRS where
startup items are turned off and on, added, removed (restorably) and put back to their default. The
Manage page itself only says so and has an **Open Startup Apps** button for a second try.

SRS 2.2 to 2.4 had a separate Startup manager on that Manage page. Since 2.5 it is gone, and
Startup Apps does its work:

- Its **Restore default** is now **Restore Default** in Startup Apps.
- The copies it kept in `~/.config/srs/startup-backup` are listed in Startup Apps' **Restore
  Removed...** under "Saved by the old Startup manager" and come back as copies: nothing there is
  deleted or replaced.
- Entries it turned off or added (marked `X-SRS-Override` or `X-SRS-Added`) show and switch in Startup
  Apps as before.
- **System services** are started, stopped and restarted on The Big Top's **Services** page
  ([6.14.6](#6146-services)). Startup Apps itself never writes to `/etc` and never needs the
  administrator password; to change whether a system service starts at boot, use
  `sudo systemctl enable` / `disable` in a terminal.

### 6.10 Full access or Limited: the badge

The badge left of the title says what SRS can read right now:

| Badge | Means |
|---|---|
| **Full access** (green shield) | SRS runs as root, or the root-only data has been collected by srs-root ([5](#5-root-only-data-srs-root)). Hover for when it was collected. |
| **Limited (user)** (grey shield) and a **Run as root...** button | SRS runs as you, without root data. Drive health (SMART), memory stick details (SPD), serial numbers and BIOS tables, ACPI tables, CPU registers (MSRs) and the kernel log need it; the tooltip lists them. **Run as root...** collects them once with one password prompt (read-only). |

With **Options -> Refresh root data at boot** the badge says Full access from the start.

### 6.11 Power & Cost

> **Estimates only. Please read.** SRS shows how much power your computer **probably** uses and
> what it **might** cost. These numbers are **estimates**, not a meter reading and not a bill.
> Only some parts of a PC report their own power (usually the processor and the graphics card),
> and even those reports can be off. Everything else (motherboard, memory, drives, fans, lights,
> the power supply's own losses, and your screens) is **guessed** from typical values: that is why
> SRS shows a range. Prices come from what you type or from public tables that may be out of date
> or not match your plan. CO₂ figures use grid averages. Alarms can be late, missed or wrong.
> **Do not use SRS for billing, for safety decisions, or as proof of energy use.** Always check
> your electricity bill and your supplier. SRS is free software provided "as is", without any
> warranty (GPL v3.0 or later, sections 15-16); Eugene Flanagin and the SRS contributors are not
> responsible for any errors, losses, costs or damage that come from using these estimates.

SRS shows this note in full the first time you open the page (press **I understand**), then as a
yellow banner at the top of the page (**Read the note** shows it again) and at the top of every
CSV export.

**In plain words:** the page answers "how much power does this PC use, and what does that cost
me?". The processor and the graphics card tell Linux how much power they use; SRS adds a low and a
high guess for every other part, then allows for the power supply's own losses. The result is a
centre figure with a likely range, for example **about 160 W, likely between 116 W and 205 W at the
wall**. Recording keeps one line per minute, so you can see days, weeks and months, with the cost
at your price.

The page is in the sidebar right under **Sensors** (**Power & Cost**, **Alt+9**). Open it from the
command line with `srs-gui --gui-open=power-cost`. The classic view has no Power & Cost page.

![Power & Cost, Now tab (this PC idling)](images/power-now.png)

#### Now

- **The big number** is the estimate at the wall, with the likely range under it and the cost per
  hour, day, month and year **if the PC kept drawing this much** at your price.
- The line under it says how each part is known: **measured** (zenergy, RAPL), **reported by the
  driver** (amdgpu), or **estimated**.
- **Recording:** **Off** (nothing is saved; the live figure still works), **For a set time**
  (choose minutes, hours or days and press **Start**; it stops by itself), or **Always (forever)**
  (whenever SRS runs, also hidden in the tray; see the background recorder below for when SRS is
  closed).
- **The last 10 minutes:** the line is the estimate, the shaded band the likely range.
- **Where the watts go:** every part with its watts and where the figure comes from, the power
  supply's losses, and the total at the wall.

#### History

Pick a range (last 24 hours by hour; last 7 or 30 days by day; last 12 weeks by week; last 12
months or everything by month) and **Energy** or **Cost**. Bars are the estimate, the whiskers the
likely range. Hover over a bar for its numbers. The summary line gives the totals, how long SRS
recorded and how long the PC slept, the gaps that were not recorded, CO₂ if you turned it on, and
**busy vs idle**: the energy used while the processor or graphics card was busy (at or above the
Sessions tab's level, 50 % by default) against the rest.

- **Export CSV...** writes the history for a spreadsheet: one row per minute, hour, day, week,
  month or year, the shown range or everything, with a decimal point or a decimal comma (then
  columns are split by `;`). The file starts with `#` lines: the note above, your power supply,
  parts list and price. Columns: `period`, `start_utc`, `kwh_estimate`, `kwh_low`, `kwh_high`,
  `cpu_kwh_measured`, `gpu_kwh_measured`, `cost_<currency>`, `avg_w`, `max_w`, `hours_recorded`,
  `hours_asleep`, `hours_busy`, `kwh_busy`.
- **Re-price...** costs every recorded minute again with today's price settings. Normally each
  minute keeps the price that applied when it was recorded (so a time-of-use or tiered price is
  exact to the minute); use this after correcting a wrong price.

![Power & Cost, History tab (example data)](images/power-history.png)

*The history picture uses made-up example data.*

#### Sessions

A **session** is a stretch of heavy use, such as a game or a long render: the processor or the
graphics card busy at or above a level (50 % by default) for 2 minutes, ending after 3 quiet
minutes (all three adjustable). A short pause stays inside the session. Each session shows when it
started, how long it lasted, its energy, cost, highest draw and CO₂. These are **the whole PC's**
figures while the session lasted: Linux cannot split power by program.

#### Price

- **Currency:** pick one (its usual symbol, placement and decimals follow), or **Custom** and
  type your own.
- **Your price:**
  - **Flat:** one price per kWh, from your bill.
  - **Tiered:** up to six tiers ("the first 500 kWh a month at A, then B"). Because the PC is only
    part of your home's use, you can say how much the rest of the home uses a month; SRS counts
    that first, so the PC lands in the tier it really adds to. 0 = count the PC first.
  - **Time of use:** four price levels (names and prices editable) and a grid of 24 hours for
    weekdays and weekends: click an hour to change its level. Each minute is priced at the level
    of its hour.
  - **Taxes and levies** (%) that are not in the price, and a **standing charge** per day. The
    standing charge is off in the totals by default, because the PC does not cause it.
- **Typical prices for your area (offline):** if you don't know your price, pick your country and
  region; SRS fills in an average **from tables built into SRS. Nothing is sent anywhere.** The
  country is pre-selected from your time zone. For the United States, type a five-digit **ZIP
  code** and press Enter: SRS picks the state and shows the utility that probably serves it with its
  average residential price. **Use this price** copies it into "Your price". These are averages for
  an area, not your plan, and they may be out of date; the date of each table is shown. Your own
  bill's price is always better.
- **What if:** the cost a year if the PC were left on 24/7 at today's draw and at this month's
  recorded average, and this month's forecast from the recorded days.
- **CO₂ estimate:** off, or a country's (or the world's) average grid emissions per kWh. Grid
  averages only; your supplier's mix may be very different.

#### Setup

- **Power supply (PSU):** pick yours or the nearest **80 PLUS** level at 115 V or 230 V, and type
  its rating in watts. **I don't know my power supply** uses a wide range. Experts can type an
  efficiency curve as `load %:efficiency %` pairs (for example from the PSU's Cybenetics report)
  and press **Use curve**. The line under it shows the load and efficiency right now.
  - The **Montech CENTURY II 1200W** preset is certified **80 PLUS Gold** and **Cybenetics
    Platinum** (two different test schemes). Its curve is **derived, not measured**: the 80 PLUS
    Gold minimums, lifted to the Cybenetics Platinum average that HWbusters' review found, and that
    review's note that efficiency falls **under 70 % at 2 % load** (about 24 W). The exact
    percentages are only in the review's charts, so the range is kept wide.
  - Below 20 % load (where most PCs idle) the 80 PLUS tests say nothing, so SRS widens the range
    there.
- **Parts that cannot be measured:** SRS starts from what it finds on this PC (memory sticks,
  NVMe drives, hard disks, spinning fans, monitors, the motherboard) with typical low and high
  watts. Double-click a value to change it, untick a row to leave it out, **Add a part...** for
  typical parts (case fans, AIO cooler and pump, fan hub with lighting, LED strips, monitors, ...),
  **Reset to SRS's guess...** to start again. **Counts as:**
  - *Watts each*: low and high watts, times the number.
  - *% of CPU power* / *% of GPU power*: the processor's power stage losses (8-12 %) and the rest
    of the graphics card (5-30 %: the driver's number leaves out fans, memory and power stages).
  - *CPU / Graphics card (if not measured)*: used only when SRS cannot read that part.
  - *Beside the PC (at the wall)*: monitors and speakers; added to the wall figure, not through the
    PSU. Monitors are off by default; the energy label's "on mode" power is the best figure.
  - A fan hub on one motherboard header can drive several fans: SRS only sees one header, so set
    the number of fans yourself.
- **Sleep, off and recording:** the watts the PC draws asleep (default 3 W) and switched off
  (default 1 W), counted while recording; how often to read the sensors (every 2 s by default; the
  energy counters keep exact totals, so 1-10 s is plenty); **Keep recording when SRS is closed**
  (below); where the files are; **Delete all history...**.

#### Alarms

**Add an alarm...** offers: power right now over a limit for some seconds, the average over some
minutes over a limit, energy or cost today or this month reaching a limit, and this month heading
over a budget (a forecast from the days so far). Limits can be in W, kW or BTU/h (power) or in Wh,
kWh, MWh, kJ or MJ (energy); the line under the settings shows the same limit in the other units.
An alarm fires **once**: power alarms again only after the power drops clearly (5 %) below the
limit, day and month alarms once per day or month. They show as desktop notifications (through the
desktop's notification service; no sound from SRS), and on the tab. Energy and cost alarms need
Recording on. **Test notification** shows what one looks like.

#### Sources

What SRS can measure on this PC, in plain words, and the raw readings. **SRS never changes who may
read these files.**

| Source | What it is | Who can read it |
|---|---|---|
| zenergy driver (`Esocket`) | AMD's RAPL energy counter for the CPU package | normal users, by design. The driver is meant to make a new value only every 1 - 2 s (as the kernel's old amd_energy did), but its current code does not (the `cache_timeout` line in `zenergy.c`); SRS works either way (4.2.1) |
| amd_energy driver | the same counter (older driver) | normal users |
| powercap RAPL (`/sys/class/powercap/intel-rapl:*`) | the CPU package counter, Intel and AMD | **root only since Linux 5.10**: energy readings can leak secrets (PLATYPUS, CVE-2020-8694/8695/12912). SRS uses it only if it is readable. |
| amdgpu `power1_average` (PPT) | the graphics chip's power as the driver reports it | normal users |
| amdgpu `gpu_metrics` energy counter (`energy_accumulator`) | the card's own count of the energy it used (4.2.1); used in place of PPT once reported, moving and checked (below) | normal users (a plain file read) |
| Intel i915 / xe `energy1_input`, nouveau `power1_input` | graphics card energy or power | normal users |
| NVIDIA (proprietary driver) | not read yet: the graphics card row of the parts list is used | |

If the CPU cannot be measured, install the **zenergy** driver (AMD), or run SRS as root for a quick
check; SRS does not ship a rule that opens RAPL to everyone. On AMD the counter is a model inside
the chip, not a meter: good for changes, and it may read lower than a wall meter.

A driver that keeps each value for 1 - 2 s (what `zenergy` is meant to do, and the kernel's old
`amd_energy` did) gives no new value in some 1 - 2 s readings and two readings' worth in the next.
Since 4.2.1 Power & Cost keeps the last reading while no new value has come (marked as estimated),
adds a counter's energy up over at least 1.5 s once it has stood still, and shows 0 W only after
2.5 s without a new value - so no 0 W dips and no double-height spikes. No energy is dropped; it goes
into the next reading. Sensors > Power status, MSR Setup and AMD Telemetry follow the same rule
([Power status](SECTIONS/sensors.md#power-status), *Counters that hold their value*).

**The graphics card's energy counter (4.2.1).** An AMD card also keeps a running total of the
energy it has used, the **energy accumulator** in the driver's `gpu_metrics` file. A total is
better than `power1_average`: that is the power at one moment, sampled once per reading, so a short
burst between two readings is missed; the total counts every joule. SRS reads the file (a plain
read, nothing is written) and uses the counter for the graphics card's watts when:

- the card's firmware fills it in. A firmware that does not leaves it all ones (`0xFFFF...`), which
  SRS reads as "not reported". On RDNA4 cards (Radeon RX 9000) Linux fills it only for SMU 14.0.3
  cards with power firmware 104.80 or newer; older firmware does not report it;
- it is **moving**: it follows the same rules as the CPU counters above (the last reading is kept
  while it holds its value, at least 1.5 s per reading, "waiting" rather than 0 W). A counter that
  has not moved for 2.5 s is set aside and the sampled power is used until it moves again;
- it **agrees with the sampled power**: SRS compares the two all the time, over the last 20 s in
  which the card drew 5 W or more (time below 5 W, such as an idle desktop, does not count), and uses
  the counter only while its energy is within half and double of the sampled power's. A counter that
  agreed and then stops agreeing is dropped until a later 20 s agree again. While it does not agree,
  SRS keeps the sampled power and says why ("not used: it read 10 times the sampled power over the
  last 20 s checked"; a counter read in the wrong unit shows as something like 0.001 times).

SRS reads the counter in units of 2^-16 joule (15.259 microjoules). That is the unit AMD documents
for its data-centre cards. On consumer Radeon cards (such as the RX 9000 series) the unit is not
documented, and in tests on the author's RX 9070 XT the counter did not match the card's reported
power. This is why SRS uses the counter only after the check above, here and in the sensor log; if
your card's counter fails it, the sampled power is used, as before 4.2.1. A counter the firmware keeps in 32 bits starts again from 0 after 65,536 J (about 3 minutes
at 350 W); SRS counts that as a wrap, not as a drop.

**Sources** says which is in use for each card: **GPU energy counter** (with the file it reads), or
**sampled power** with the reason the counter is not used ("not reported by the card's firmware (all
ones)", "waiting for its first reading", "being checked against the sampled power", "not moving").
The line under the big number on **Now** names it too: *GPU energy counter (amdgpu)* or *sampled
power, amdgpu PPT (energy counter: ...)*.

#### Recording, sleep and restarts

- Recording writes one row per minute: seconds recorded, estimate with its low and high, the
  measured CPU and GPU energy, the cost at the price in force, the highest draw and the busy time.
  About 40 MB a year.
- Energy counters run round like an odometer (RAPL here after about 65 kJ: about 23 minutes at
  47 W). SRS reads them every few seconds and **unwraps** them; a reading after a gap too long to
  tell one wrap from two is skipped, not guessed. A counter that goes down without wrapping (a
  driver reload) starts a new baseline.
- **Sleep** is noticed from the clocks (Linux's boot-time clock keeps counting while asleep, the
  monotonic clock does not); the time asleep is counted at the "asleep" watts. **Shut-down to the
  next start** is noticed from the boot ID and counted at the "off" watts (up to 31 days). Time when
  SRS was not running is a **gap**, never made-up data.
- **Keep recording when SRS is closed** writes `~/.config/systemd/user/srs-power-recorder.service`
  and enables it: it runs `srs-gui --power-recorder` as you (not as root) and records only while
  Recording is **For a set time** or **Always**. Unticking it stops and removes the service. Only
  one SRS records at a time (a lock file next to the database); the other shows the same history.

#### Files

| Path | What |
|---|---|
| `~/.local/share/srs/power.db` | The history (SQLite; readable only by you). `power.db.lock` beside it. |
| `~/.config/srs/power.ini` | The page's settings: recording, power supply, parts, price, alarms, sessions. |
| `~/.config/systemd/user/srs-power-recorder.service` | Only when **Keep recording when SRS is closed** is on. |
| `/usr/share/srs-sysinfo/power-zip-rates.tsv` | The US ZIP code to utility table. |

#### Where the built-in figures come from

| Data | Source | Date in SRS 2.6.0 | Licence / terms |
|---|---|---|---|
| US average price by state | U.S. Energy Information Administration, *Electric Power Monthly*, Table 5.6.B (residential, year to date) | August 2026 YTD | U.S. government work (public domain); credit EIA |
| US utility by ZIP code, with its average residential price | NREL, *U.S. Electric Utility Companies and Rates: Look-up by Zip Code (2024)*, from EIA-861 data | 2024 | Creative Commons Attribution 4.0 (CC BY 4.0); reformatted by SRS |
| Europe, price by country | Eurostat, `nrg_pc_204` (households, 2 500-4 999 kWh a year, all taxes and levies) | 2026-S1 | Reuse with the source acknowledged (Eurostat copyright notice). SRS shows the figures unchanged. Eurostat is not responsible for SRS's use of them. |
| Great Britain, price cap | Ofgem, energy price cap (GB average, Direct Debit), unit rate and daily standing charge | 1 October to 31 December 2026 | Published figures, credited to Ofgem |
| CO₂ per kWh by country | Ember, *Yearly electricity data* (emissions intensity) | up to 2025 | CC BY 4.0 |
| 80 PLUS efficiency levels | Wikipedia, "80 Plus" (citing CLEAResult, the certifier) | | Facts, credited |
| Montech CENTURY II 1200W | HWbusters review (Cybenetics Platinum average, under 70 % at 2 % load); PCPartPicker (80 PLUS Gold) | 2026-10 | Facts, credited |

The tables are made by `tools/gen_power_rates.py` from the downloaded files (their addresses are in
the script); SRS itself never goes online for them. Australia (AER Default Market Offer) is not
included yet: type your price.

#### Words used on this page

| Word | Plain meaning |
|---|---|
| **W (watt)** | How fast power is being used *right now*. A 100 W PC uses 100 watts at this moment. |
| **kW (kilowatt)** | 1,000 W. |
| **Wh (watt-hour)** | Energy used *over time*: 100 W for one hour = 100 Wh. |
| **kWh (kilowatt-hour)** | 1,000 Wh: 1,000 W for an hour, or 100 W for ten hours. **Your bill counts kWh.** |
| **J, kJ, MJ (joule)** | Another energy unit: 3,600 J = 1 Wh, 3.6 MJ = 1 kWh. Linux counters count microjoules. |
| **BTU/h** | Heat per hour: 1 W ≈ 3.412 BTU/h. All the power a PC uses ends up as heat in the room. |
| **At the wall** | What the PC draws from the socket, including the power supply's losses. This is what you pay for. |
| **Inside the PC (DC)** | Power after the power supply, used by the parts. Always less than at the wall. |
| **PSU efficiency** | The share of the wall power that reaches the parts: 90 % means 10 % becomes heat in the PSU. |
| **80 PLUS / Cybenetics** | Two certifications of PSU efficiency. 80 PLUS tests at 20, 50 and 100 % load (Titanium also 10 %); Cybenetics tests many loads, light ones too. |
| **RAPL** | The processor's built-in energy counter ("Running Average Power Limit"). Intel measures; AMD models. |
| **PPT** | AMD's "Package Power Tracking": the chip's own power figure. For a graphics card it is not the whole card. |
| **Wrap-around** | A counter reaching its top and starting again from zero, like an old car's odometer. |
| **Tiered price** | The price per kWh changes after so many kWh a month. |
| **Time of use** | The price per kWh depends on the hour and the day. |
| **Standing charge** | What you pay per day whatever you use. |
| **Carbon intensity** | Grams of CO₂ released per kWh on your grid, on average. |

### 6.12 Memory Timings

**In plain words:** memory has a speed (like 6000 MT/s) and a long list of small waiting times, the
"timings", that say how many clock ticks the memory needs between steps. The BIOS sets them, usually
from a profile stored on the module (EXPO on AMD, XMP on Intel). The **Memory Timings** tab shows what
the memory really runs at right now, next to what each module's profiles say, so you can check that
the BIOS applied your profile and see what changed after you tuned it. Everything on it is only read.
New in 2.4.

Open: the **Memory** page -> the **Memory timings** tab (or search "memory timings", item
`mem-tweak`); in the classic view it is in the Menu's list of items.

**What it needs.** On **AMD Ryzen 7000 / 9000 desktop** processors the live timings need the
`ryzen_smu` driver (Arch: AUR `ryzen_smu-dkms-git`) and one **Menu > Run as root**. The clocks and
voltages need only the driver. The module profiles need nothing: they come from the kernel's `spd5118`
driver, without root, on any PC with DDR5. **Intel Core 6th gen to Core Ultra**: live speed and the
main timings after Run as root, **experimental** (not checked on a real Intel PC yet - please report
what you see and what your BIOS says). Other processors say "not supported yet".

What the parts of the page mean:

- **Clocks and voltages** - the memory speed and its clock (MEMCLK), the memory controller's clock
  (UCLK) with its ratio to MEMCLK (1:1 is fastest; 1:2 is usual above about 6000 MT/s), the
  Infinity Fabric clock (FCLK, the link between the cores and the memory controller), and the SoC
  voltages: VSOC (memory controller and fabric), VDDP (the memory interface), VDDG and VDD MISC.
- **Memory controller** - how many channels have a module, **Gear Down Mode** and **command rate**
  (1T / 2T: how the controller times its commands; GDM on with 1T is normal for DDR5), power down,
  bank groups, the refresh mode and Nitro mode.
- **BIOS memory settings (AMD AOD table)** - the electrical settings the BIOS chose: the processor's
  on-die termination (ProcODT), how hard the CPU and the memory chips drive their signals (drive
  strengths), the memory chips' own termination (the RTT values), and the DIMM and CPU memory
  voltages the BIOS set. These are what overclockers tune for stability. They come from a table the
  BIOS leaves in memory, which most kernels only let programs read when booted with `iomem=relaxed`
  or through QTuxTimings' `aod_voltages` module if you have loaded it
  ([5.4](#54-what-srs-root-reads-since-24-and-the-opt-ins)); SRS never asks you to change that. They
  are shown only when the table's own timings match the live ones, so values from a layout that does
  not fit your BIOS are never shown.
- **Timings** - one row per timing, one column per channel, with the time in nanoseconds for the
  main ones and a short meaning for each. The first ones are the familiar numbers: **tCL** (CAS
  latency: clocks from a read command to the first data), **tRCD** (opening a row before a read or
  write), **tRP** (closing a row), **tRAS** (how long a row stays open), **tRC** (a whole row cycle),
  and the refresh timings **tREFI** (time between refreshes) and **tRFC** (how long a refresh takes).
  The rest are the "secondary" and "tertiary" timings overclockers tune. Small differences between
  channels in the PHY and turnaround rows are normal: the memory training sets them per channel.
- **Modules (SPD)** - per module: slot, maker and part number, size and ranks, the maker of the
  memory chips, when it was made, its temperature, and its profiles: **JEDEC** (the standard speed
  every board can run), **EXPO** and **XMP** (the faster tested profiles), each with speed, main
  timings, refresh times and voltages. Compare the profile with the Timings above.

**How to read it.** Memory speed at the JEDEC speed (4800 MT/s on a 6000 kit) means EXPO / XMP is
off in the BIOS. Timings looser than the profile at the same speed mean the BIOS did not apply it (or
you changed them). With the PMIC opt-in on, **PMIC set VDD / VDDQ / VPP** shows what each module's
power chip is set to, and whether it is locked.

**Safety.** The page only reads. The memory controller registers are read the way
[5.4](#54-what-srs-root-reads-since-24-and-the-opt-ins) describes; the module profiles come from the
kernel's own copy of the SPD; the PMIC voltages are an opt-in that asks first. SRS never changes a
memory setting.

The register map and the table layouts follow ZenStates-Core / ZenTimings by Ivan Rusanov and
memtest86+ by Sam Demeulemeester (facts only, no code copied). Every field is described in the
[Section Reference](SECTIONS/machine.md#memory-timings).

<a id="gpu-top"></a>
### 6.13 The Big Top (live PC and GPU activity)

**In plain words:** The Big Top (new in 2.5) is a separate window that shows, live, what your PC and
each graphics card are doing right now. Its first tab, **Performance**, is a task manager for the
whole PC ([6.14](#614-the-performance-tab-a-task-manager)). The other tabs are a GPU view modelled on
**amdgpu_top** by Umio Yasuno: how busy each part of the graphics chip is, its memory, which programs
use it, clocks, power, temperatures and the driver's own tables. The GPU tabs only read; they never
change a clock, a voltage, a fan or a power limit.

**Open it:**

- the Big Top button in the main window's title bar (a monitor icon; hover for its name), between
  the search box and the menu button, or **Ctrl+G**;
- the search box: type "big top" (also "gpu top", "amdgpu_top" or "task manager");
- the **Tools** page: **The Big Top...**;
- in the classic view: **Menu -> The Big Top (Live GPU and System Activity)...**;
- a left click on a tray meter icon ([11.1](#111-live-tray-meters-and-the-task-manager-settings));
- at start: `srs-gui --gui-open=gputop` (or `SRS_OPEN=gputop`).

There is one Big Top window; opening it again brings it to the front. It opens on the Performance
tab. Without a graphics card it still opens: the Performance tab works and the GPU tab says that no
card was found. **Hide to Tray** hides The Big Top too, and **Show SRS** brings it back; closing or minimising the main
window to the tray leaves The Big Top open.

**Tabs:** **Performance** | **GPU** | **SMI** | **DRM Info** | **PowerPlay Table** | **NPU (XDNA)**.
A **Guide** button at the right end of the tab row (also **F1**) opens this guide at the section of
the tab shown; on the Performance tab, at the page shown in its side list.

**The top row** (shown on the GPU tabs; the Performance tab has its own controls):

| Control | What it does |
|---|---|
| Card name, or **Device:** list | With one card, its name and PCI address. With two or more, a list: `#0 name (PCI address)`. A card that is asleep (runtime suspended) is marked "- Suspended" and is not opened or read until you pick it - picking it wakes it up. The window starts on the first card that is awake. **Ctrl+1** ... **Ctrl+9** pick a card. |
| **Info** | Shows or hides the side panel with the card's details (on at start; **Ctrl+I**). |
| **Pause** | Freezes the numbers and graphs so you can read them. The cards are still read in the background, so the graphs carry on when you let go (**Ctrl+P**). |
| **Performance Counters (GRBM)** | **Off by default; turn it on when you need the GRBM panels.** On, it reads the card's GRBM / GRBM2 counters (100 register reads a second). Reading them can keep the card from dropping into its power-saving states, so it may draw a little more power while The Big Top is open. Off is the same as `amdgpu_top --no-pc`. AMD cards only. |
| **Update:** | How often The Big Top reads the cards for the GPU and SMI tabs: **Every 0.25 s**, **Every 0.5 s**, **Every 1 s (Normal)** (the default, as amdgpu_top), **Every 2 s**, **Every 5 s**. The graphs always show the last 30 seconds. Faster costs a little more CPU time (on the author's PC about 1.6 % of one CPU at 1 s, 2.4 % at 0.25 s). Saved; the same setting is **Big Top Update Speed** in the Task Manager settings. |
| **Settings...** | Opens the Task Manager settings ([11.1](#111-live-tray-meters-and-the-task-manager-settings)): every live-update setting on one page. |
| Status text (right) | The update interval and graph length, and "the card is asleep (D3), so some values are not read" while that is so. |

**When the card is idle.** A graphics card that **can** go to sleep - one whose power management lets
it (runtime power management set to `auto`) and that drives no monitor, typically the second card of
a laptop or a desktop - is left alone while no program uses it, so it can drop into its deepest
sleep state (D3). The Big Top then does not read the values that would wake it: the GPU Metrics panel
says "Not read while the card is idle, so it can go to sleep; it comes back when the card is used.",
and the status line says the card is asleep. As soon as a program uses the card the readings come
back. A card that drives your monitor, or whose runtime power management is off, never sleeps, so
it is always read in full (before this rule, those cards' panels went blank at the desktop). A
graphics chip built into the processor (an APU) is never put to sleep this way.

**NVIDIA cards** are read through NVIDIA's own library (NVML, `libnvidia-ml.so.1`), loaded only for
an NVIDIA card that runs on NVIDIA's own driver (`nvidia`) - not for one on `nouveau`, on `vfio-pci` (passed to a
virtual machine) or on no driver, and never for an AMD card (on an AMD PC that library can be ZLUDA's stand-in). Such
a card shows what the kernel's files offer. The card's unique id (UUID) is not shown, so a copy of Device Info can
be posted without it. GRBM, GRBM2, GPU Metrics and the PowerPlay Table say "Not available on
NVIDIA cards."; the process table shows Name, PID, VRAM, GFX, Decode and Encode. **Intel and other
cards** show what the kernel's files offer.

**Keys** (in The Big Top window): **Esc** or **Ctrl+W** close it; **F1** the guide; **Ctrl+P** Pause;
**Ctrl+I** side panel; **Ctrl+1** ... **Ctrl+9** pick a card. Tabs: **Alt+P** Performance, **Alt+G**
GPU, **Alt+S** SMI, **Alt+R** DRM Info, **Alt+W** PowerPlay Table, **Alt+N** NPU (XDNA). Top row:
**Alt+D** device list, **Alt+I** Info, **Alt+A** Pause, **Alt+C** Performance Counters, **Alt+U**
Update, **Alt+E** Settings; **Alt+L** Full List (process table).

The Big Top's threads and timers run only while its window is shown: minimised or hidden, it reads
nothing.

**Command line:** `sysreport-search gpu-top` (or `big-top`, the same command) prints the same GPU
data in a terminal: a live text view, one SMI table, the device info, the gpu_metrics table, JSON and
more. See the [CLI reference](CLI-REFERENCE.md#gpu-top--big-top---the-big-tops-gpu-view).

#### 6.13.1 The GPU tab

The GPU tab is one card in detail (pick the card in the top row).

**Left (the side panel, Info):** Device Info (the chip, its shader engines and compute units, clocks,
memory type and width, peak speeds, caches, power profiles ...), XDNA NPU Info (processors with an
NPU), Hardware IP Info, IP Discovery Table, Video Caps Info (which video formats it decodes and
encodes), VBIOS Info, Firmware Info, and Connector Info (which points to the DRM Info tab). Each part
folds open and shut.

**Right (live):**

| Panel | What it shows |
|---|---|
| **GRBM**, **GRBM2** | How often each block of the graphics engine was busy (shaders, texture units, colour and depth units, command processors, caches, DMA ...), in %, each with a 30-second graph. Shown only with **Performance Counters (GRBM)** ticked (off by default; AMD only). |
| **VRAM** | Video memory, the part of it the CPU can see directly, and GTT (system memory the card borrows): used / total (usable) MiB, with a graph. |
| **Activity** | GFX (the graphics engine), Memory and Media (video) busy %, with graphs. |
| **Processes (fdinfo)** | Every program that has the card open: Name, PID, KFD (compute), VRAM, GTT, CPU, GFX, Compute, DMA, Decode / Encode (or VCN Unified on newer cards), VPE. Click a heading to sort. **Full List** shows every process without a scroll bar. Programs of other users show only when SRS may look at them. |
| **Sensors** | GFX_SCLK (shader clock), GFX_MCLK (memory clock), FCLK, VDDGFX (voltage), Average and Input Power, Fan, Edge / Junction / Memory temperature and the CPU's Tctl, each with a graph; the PCIe link now and its range (for example "Gen4x16 (Gen1x16 - Gen4x16)"), the PCI power state, the power profile, the throttle status and the clock levels (DPM; `*` = the level in use). Temperatures in °C. |
| **PCIe Bandwidth** | Data sent and received, when the card reports it (for example through NVML). |
| **ECC Memory Error Count** | Corrected and uncorrected memory errors, when the card reports them. |
| **GPU Metrics vX.Y** | Every field of the driver's gpu_metrics table, with units, per-core arrays and a VCLK / DCLK (video clock) graph. A field the card leaves all ones (not supported) is not listed, except the energy counter (`energy_accumulator`), which then says "not reported" (4.2.1), as Power & Cost does. |
| **Throttling Log** | Folded at start: the last 30 samples in which a throttle reason was on. |

Panels that a card does not have stay hidden; until the first reading, a panel says "Reading...".

<a id="gpu-top-smi"></a>
#### 6.13.2 The SMI tab

One line per graphics card, all cards at once: number, name, target, PCI bus, VRAM, GTT, SCLK, MCLK,
VDDGFX, Power / Cap, GFX, UMC (memory controller), Media, GPU and memory temperature, fan and
throttle status. A sleeping card's line says "Asleep (runtime suspended) - not read until you pick it". Below it a Processes table of every card, with a GPU column. Like `amdgpu_top --smi`.

<a id="gpu-top-drm-info"></a>
#### 6.13.3 The DRM Info tab

The display side of each card, read through libdrm: every connector (DisplayPort, HDMI ...), whether a
monitor is connected, its modes (resolutions and refresh rates) and the connector's properties.
SRS does not force the monitors to be probed again to fill it.

<a id="gpu-top-pp-table"></a>
#### 6.13.4 The PowerPlay Table tab

The card's PowerPlay table, decoded: the limits and clock and voltage steps the card's firmware
starts with. Only Radeon RX 5000, 6000 and 7000 cards have one in a form SRS decodes; other cards say
"not available on this card". It is only read.

<a id="gpu-top-npu"></a>
#### 6.13.5 The NPU (XDNA) tab

The AMD XDNA NPU (the AI engine of Ryzen AI processors) from the kernel's `/sys/class/accel` files:
the device, its driver and firmware, and the programs using it. Without one it says "No XDNA NPU
(Ryzen AI) was found." Live NPU readings were not tested on real hardware.

### 6.14 The Performance tab (a task manager)

**In plain words:** the first tab of The Big Top shows the whole PC at a glance and lets you look
after the programs running on it, the way a task manager does. A list on the left picks the page:
**Summary**, **Performance**, **Processes**, **Startup Apps**, **Users** and **Services**. The window
follows your desktop's light or dark theme; the meters and graphs are dark instrument panels (CPU
green, kernel time red, memory magenta, power yellow, temperatures orange, disks green, network
and GPU cyan).

It reads the PC at the **Performance Update Speed** (every second by default;
[11.1](#111-live-tray-meters-and-the-task-manager-settings)) and only while the tab is shown and the
window is not minimised. Graphs cover the last 60 samples. A stretch while the tab was hidden shows
as a shaded gap with a dashed line (or is filled in, when the tray meters were reading meanwhile).
Which page opens first is **Default Start Page** in the settings (Summary at first).

Everything on Summary and Performance is read without root, except the CPU package power on PCs
where only the root-only RAPL counter exists ("n/a (needs root)"; the `zenergy` driver makes it
readable) and an NVMe drive's own power state (PS0, PS1 ...: the kernel lets only a program with
`CAP_SYS_ADMIN` ask the drive, so SRS asks through its GPU service since 4.2.2; without the service it
says "n/a (needs root)"). A graphics card that is asleep is not woken: it says "Suspended (not
woken)".

**The pages that change things** - Processes, Startup Apps, Users and Services - only act when you
click, and ask first for anything that ends, stops or turns something off.

<a id="perf-summary"></a>
#### 6.14.1 Summary

One screen: LED bar meters for CPU use, CPU clock, CPU temperature and GPU busy; **CPU Overview** (a
graph of CPU use as % of the whole CPU, kernel time, and the temperature on the right-hand scale);
**Top CPU Processes** (PID, Name, CPU, GPU, Memory; busy rows tinted; right-click a row for the
process actions of [6.14.3](#6143-processes)); **Memory Utilization** (used / total, available,
cached, swap; the graph zooms to its range); tiles for **System Pressure** (how often programs had to
wait for the CPU, memory or disks in the last 10 seconds: Low under 10 %, Moderate under 30 %, High
above), **Network** (receive / send, with a bar against the link speed), **Disk** (read / write and
the busiest disk's active time) and **GPU** (power of its limit, busy %, temperature). The status line
counts processes, threads and applications and shows the up time. **Settings...** opens the
Task Manager settings.

<a id="perf-performance"></a>
#### 6.14.2 Performance

A list of resources with small graphs: **CPU**, **Memory**, **Power Usage**, **Thermals**, every disk,
every network adapter and every graphics card. Pick one for its big meter, graphs and figures.

- **CPU:** one graph per logical CPU (user time green, kernel time red), Utilization, Speed,
  Processes, Threads, Up Time, Base and Maximum Speed, Sockets, Cores, Logical Processors,
  Virtualization, Governor, Frequency Driver, Temperature, Package Power, Kernel Time, Load Average.
  Base and Maximum Speed are shown at the measured base clock; on a PC with a raised BCLK or eCLK
  a **Base Clock** line (for example 104.0 MHz) says so (2.6.0).
- **Memory:** In Use, Available, Committed, Cached, Swap, Free, Buffers, Shared, Kernel Slab, Dirty,
  Memory Stalls, and a swap graph.
- **Power Usage** (4.2.1; called **CPU Power** before): what this PC's power really measures, added
  up. Its tile and big meter bar show the **measured total** now: the CPU package plus every graphics
  card SRS could read this time. The tile's second line says what is in the total ("CPU + 1 GPU"),
  and what is missing when a part cannot be read ("CPU only (1 GPU not read)" for a card that is
  asleep or unreadable, "1 GPU only (CPU n/a)" when the CPU's power is not readable): SRS never shows
  CPU-only watts as the total without saying so, and with nothing measured it says n/a, not 0 W
  (for the first second or two, until the CPU's first reading, it says "Waiting for the CPU reading"; if no
  reading comes in 10 samples, the total is the cards alone and says which source gave no CPU reading).
  An **integrated GPU** (the graphics inside an AMD APU) draws its power inside the CPU package, so it is
  not added again: its row says "inside the CPU package, not added to the total". A card whose read
  fails once keeps its last watts for that sample, in its row and in the total alike ("kept from the last
  reading"); after a second failed read it is left out of both and its row says "not read". A CPU
  counter that stopped moving shows as "CPU 0 W (its counter is not moving)" in the Included row. The
  meter bar is scaled the way the CPU bar was: against the highest total of the last 60 samples (at
  least 50 W), never as a % of a power limit. The graph shows the CPU package (filled, yellow), a
  **Total (measured)** line (light grey) and one line per graphics card (cyan). The figures:
  Measured Total, CPU Package, Graphics Cards, **Included** (what the total holds), CPU Source (the
  driver it comes from), each card's watts and power limit, and a note: the rest of the PC (board,
  drives, RAM, fans, PSU losses) is not measured. Each NVMe drive has a **Power State** row. Since 4.2.2,
  with SRS's GPU service set up (the service is what may ask a drive), the row names the drive's
  current power state and the most power the drive says that state may use: `PS0, up to 8.0 W`
  (PS0 is full speed; the higher numbers save power). A deep, sleeping state is marked
  `PS4, up to 0.0050 W (sleeping)`. **These watts are the drive's rated maximum for that state, read
  from the drive's own table - they are not measured.** They are never added to the measured total and
  never drawn in the graph (Linux has no live NVMe watts). The figure has as many decimals as the drive's
  table states (one, two or four); a drive that states no figure, or a state beyond its table, shows just
  `PS3`. SRS asks only while the Power Usage page is open, at most every 5 seconds (after a failed ask,
  such as a service that does not answer, it waits 30 seconds before asking again), and the service answers
  each user at most once in 5 seconds. The question only reads: the service never changes a drive. Without
  the service (not installed, not running, or one older than 4.2.2) the row says what it said before:
  "n/a (needs root)" (when SRS runs as root: "not read (SRS never sends the drive a command)"). When the
  service says you are not on its list of users, or it is not set up, SRS says the same and stops asking
  until you open the page again. A drive the service could not read says why, in short:
  `n/a (not live (resetting))` (the drive is being reset or is not working normally; SRS asks only drives that are),
  `n/a (not a PCIe drive (tcp))` (a network drive), `n/a (skipped for 10 minutes after a slow answer)` (the drive
  took more than a second; SRS leaves it alone for 10 minutes) or `n/a (still waiting for the drive's answer)` (the
  service waits at most 0.7 seconds for the drives; the next ask shows the slow drive's late answer once). The
  other drives keep their power state. When the service is busy reading the drives for another program, the rows
  keep what they showed and SRS asks again 5 seconds later. SRS never sets a shorter time limit than the
  kernel's own, so its question never makes the kernel reset a drive that is only slow. After the power state comes what a normal user can read - the drive's
  **PCI** power state (D0 = on, D3hot = asleep) and **APST** (the drive's own idle power saving): "APST
  allowed (wake-up up to 100000 µs)" when the kernel lets the drive use it, "APST off" when the kernel
  turned it off (`nvme_core.default_ps_max_latency_us=0`), "no APST" when the drive does not offer it.
  For example, on a PC with zenergy and one card the tile reads "Power Usage", "CPU + 1 GPU", "112.4 W";
  a drive row reads `nvme0 Power State: PS0, up to 8.0 W · PCI D0 · APST off` (without the service:
  `nvme0 Power State: n/a (needs root) · PCI D0 · APST off`). The system report's NVMe list shows the same
  power state (see [13.1](#131-save-report-and-save-all-items-siv-format-text)).
  Under the figures, one line sums up PCIe power saving (4.3), for example: "PCIe devices allowed to power down when
  idle: 29 of 56 (runtime power management); kernel ASPM policy: default. The links show no ASPM files, which usually
  means the BIOS kept ASPM control." Runtime power management lets the kernel power a device down when it is idle; ASPM
  lets the PCIe link between devices nap. They are two different savers, and either can explain idle power. Where the
  kernel shows each link's ASPM state, the line also says how many links use L1 (the deeper link nap). SRS only reads
  these settings, when you open the page and at most once a minute after that. The **Power policy** report item shows
  the same line.
- **Thermals:** every temperature sensor: CPU, GPU hotspot and edge, NVMe drives, hard disks.
- **Disks** (not loop, RAM, zram, device-mapper, RAID or optical devices, nor empty card readers):
  active time, average response, read / write speed, capacity, type, device and totals since start.
- **Network** (physical adapters, and virtual ones that are up, except container and bridge
  adapters): receive / send in bits per second, link speed, IPv4 / IPv6 addresses, hardware address,
  driver, totals.
- **GPU:** utilisation (graphics engine activity, without the performance counters), dedicated
  memory with a graph, power, temperature, hotspot, shader and memory clock, memory temperature,
  power limit, fan, GTT, memory type, PCIe link, power state, PCI bus and driver.

<a id="perf-processes"></a>
#### 6.14.3 Processes

Every running process, in two groups: **Applications** (programs with a menu entry running in your
desktop session; one started by another application is shown under it) and **Background
Processes**. Columns: Name, PID, Status, User, CPU, Memory (resident), Disk Read and Disk Write per
second, GPU (the busiest graphics engine it uses), Threads, Nice and Command. Click a heading to sort;
type in **Filter by name, user, or PID** to narrow the list. The pane below shows the selected
process in detail (parent, start time, CPU time, priority, memory, disk totals, video memory, systemd
unit, session, program file, command line). Other users' disk figures need root and show as a dash.

CPU % is a share of the whole CPU (all logical CPUs together = 100 %), or, with **Per-Core CPU Units**
on, one logical CPU = 100 % (16 busy threads = 1600 %).

**Process actions.** The toolbar has **End Task**, **Force Kill**, **End Process Tree**, **Suspend**,
**Resume**, **Priority**, **Affinity...** and **Properties...**. The right-click menu (or the Menu
key / Shift+F10) has the same plus **Open File Location** and **Copy Command Line**. **Delete** = End
Task, **Shift+Delete** = Force Kill. Alt keys: End Task **Alt+T**, Force Kill **Alt+K**, End Process
Tree **Alt+O**, Resume **Alt+M**, Priority **Alt+Y**, Affinity **Alt+F**. Select several rows (Ctrl or Shift click) to act on all of them
(not for End Process Tree or Properties).

| Action | What it does |
|---|---|
| **End Task** | Asks the program to close, politely (the signal SIGTERM): it can save and tidy up first. After 3 seconds a bar says "... ended." or that it is still running, with a **Force Kill** button. |
| **Force Kill** | Ends it at once (SIGKILL). It gets no chance to save. |
| **End Process Tree** | Ends everything it started (the children first), then itself. |
| **Suspend** / **Resume** | Pauses it (SIGSTOP) until you resume it (SIGCONT). Its Status shows "Suspended". |
| **Priority** | How much CPU time it gets when the CPU is busy: **Very High** (nice -15), **High** (-5), **Normal** (0), **Low** (10), **Very Low** (19), for every thread of it. Above Normal may ask for your password. |
| **Affinity...** (Set CPU Affinity...) | Which logical CPUs it may run on: a tick box per CPU, for every thread. |
| **Properties...** | Name, PID, parent, user, status, start time, CPU time, priority, threads, memory, CPU affinity, program file, working folder, unit / cgroup, session, how many environment variables, open files and the command line. |
| **Open File Location** / **Copy Command Line** | Opens the folder of its program file / copies its command line. |

**SRS always asks first** before End Task, Force Kill, End Process Tree and End Parent Process, naming
the program, its PID and its user, and saying that unsaved work in it is lost. It warns more strongly
for SRS itself ("it will close"), for the programs SRS was started from (your session), and for the
parts of the desktop: systemd, the Plasma session and shell, KWin, Xwayland, the login manager, D-Bus,
PipeWire, WirePlumber and polkit. Suspend asks only for those. Safety rules:

- PID 1 (systemd) and kernel threads are never touched: every action is greyed, the tooltip says why.
- SRS never suspends itself (nothing could resume it).
- A process is only signalled if it is still the same one: if its number was meanwhile reused by a
  new program, nothing happens.

**Zombies.** A zombie is a program that has already ended, but whose parent has not yet collected
its exit note, so it still has a line in the list. It uses no CPU and no memory, and it cannot be
ended - it is already gone. Selecting one shows a bar: "Zombie: *name* (*PID*) has already ended and is
waiting for its parent *name* (*PID*) to clean it up", with **End Parent Process...** (asks first,
like End Task). When the parent ends, the system cleans the zombie up. If the parent is PID 1 or a
kernel thread, it cleans the zombie up itself.

**Other users' and root's processes.** You can only signal your own processes. For anyone else's,
SRS runs the action through `pkexec` (`kill`, `renice` or `taskset`) and polkit asks for the
administrator password; the confirmation says so. A cancelled password or a refusal shows in the bar.

<a id="perf-startup-apps"></a>
#### 6.14.4 Startup Apps

**In plain words:** everything that starts when you log in, with a tick box to turn each one off or
on with one click. It only ever changes your own settings, in your home folder: it never writes to
`/etc` or any system folder and never needs the administrator password. (System services are on
the Services page, [6.14.6](#6146-services).) **Operating system -> Startup programs -> Manage**
opens this page too ([6.9](#69-startup-programs)).

It lists XDG autostart entries (yours first; a file of yours replaces the system one of the same
name), enabled systemd user services (and the ones SRS turned off, so you can turn them on again),
Plasma login scripts (`~/.config/plasma-workspace/env`) and `~/.config/autostart-scripts`.

| Column | Meaning |
|---|---|
| **Enabled** | Ticked = it starts. A dash = it is on, but will not start here (for example it is only for another desktop). Empty = off. |
| **Name** | With its icon. |
| **Command** | What it runs (a delay wrapper is left out). |
| **Delay** | Seconds after login. |
| **Source** | **User**, **System**, **System, changed for you**, **systemd (user)**, **Plasma login script** or **Autostart script**. |
| **Notes** | Why it is hidden or will not start: turned off (Hidden=true or X-GNOME-Autostart-enabled=false), NoDisplay (still starts), not for this desktop, a KDE setting it depends on (shown, not checked), the TryExec program missing, or **Program not found** in red. |

Click a heading to sort (Name A-Z at first; Enabled sorts off, then on-but-not-here, then on); the
selection stays when the list is read again. **Show Hidden** (on at first) also lists entries that
are hidden or turned off; the filter box narrows the list.

**Actions** (toolbar and right-click menu):

- **The tick box** - one click turns it off or on.
- **Add...** - a dialog "Add a Startup App" with three ways: **Installed Application** (search the
  list), **Program or Script** (a file; a script that is not executable runs with `sh`) or
  **Command** (type it). Then **Name**, **Delay Start By** N seconds (0-600) and **Start only in this
  desktop**. The delay is written both as `X-GNOME-Autostart-Delay` and as `sh -c "sleep N && ..."`,
  because KDE ignores the first. A command whose program cannot be found asks "Add this command
  anyway?".
- **Remove** - the button's name says what it does for the selected entry: **Remove** for your own
  entry (it moves to `~/.local/share/srs/autostart-removed`, from where **Restore Removed...** brings it
  back; 3.0: outside the autostart folder, so no security scanner takes it for an autostart entry. Entries
  removed with SRS 2.7 or older, in `~/.config/autostart/.srs-trash`, are moved there by themselves); **Disable for Me** for a system entry (a per-user copy turns it off for you only);
  **Disable** for a systemd user service or a script.
- **Properties...** (or double-click) - name, command, delay and **Start at login**. System entries
  are changed through your own copy.
- **Undo** - takes back the last change, also after SRS was restarted (the last 50 changes).
- **Restore Removed...** - brings back entries you removed, and the copies the old Startup manager
  of SRS 2.2-2.4 saved in `~/.config/srs/startup-backup` (listed under "Saved by the old Startup
  manager"; they come back as copies, never replacing an entry that is there, and nothing in that
  folder is deleted). The first time such copies exist, a bar says how many.
- **Restore Default** (asks first; Undo takes it back) - puts the selected entry back the way it was
  shipped: a system entry loses your per-user copy (SRS's or your own), your own entry gets its
  original back (its `.srs-bak` copy, or the old Startup manager's saved original), and a systemd user
  service is set the way its vendor preset says (`systemctl --user preset`). Greyed when the entry has
  no other default.
- **Open File Location** (folder icon) and **Copy Command** (copy icon), the refresh button, and
  **Run New Task...** ([6.14.7](#6147-run-new-task)).

Alt keys: Remove **Alt+V**, Undo **Alt+O**, Restore Removed **Alt+M**, Restore Default **Alt+F**, Show
Hidden **Alt+H**. The right-click menu has its own underlined letters.

**Asks first for parts of the desktop session.** Turning off or removing Plasma's shell, KWin,
ksmserver, PowerDevil, the polkit agent, KWallet, GNOME Shell, D-Bus, PipeWire, WirePlumber, the
desktop portals or accessibility asks: the next login may not start properly without it.

**How it changes files, safely:** a system entry is changed through a per-user copy marked
`X-SRS-Override=true` (turning it back on deletes that copy if it changes nothing else); every file is
written in full to a temporary file first and then put in place, keeping comments and translations;
the first change to a file you already had keeps the original once, as `<name>.desktop.srs-bak` in
`~/.local/share/srs/autostart-originals` (3.0; up to 2.7 it was kept beside the entry in `~/.config/autostart`, and SRS
moves it the first time Startup Apps lists or changes the entries - plain files only, never one whose name is
already there, nothing followed through a symbolic link); systemd
user services use `systemctl --user enable` / `disable` (from the next login); Plasma scripts move to
`env/disabled` (never deleted). After every action the list is read again and a bar says what really
happened - or that it did not take.

<a id="perf-users"></a>
#### 6.14.5 Users

Who is logged in: every login session (from `loginctl`, every 5 seconds) with its processes. Columns
User, Session, Type, Status, Processes, CPU, Memory and PID; the row "user service manager" holds a
user's processes outside login sessions. **Disconnect...** ends a session (`loginctl
terminate-session`) after a confirmation naming the session and the user (**Alt+O**). It is greyed for the session
SRS runs in ("This is your current session") and for the user service manager. For another user's
session, polkit may ask for the administrator password.

<a id="perf-services"></a>
#### 6.14.6 Services

The system's services (systemd units), or yours with **User Services** ticked (**Alt+V**). Columns Running (tick
box), Name, State, PID, Startup (enabled, disabled, static ...) and Description; a filter box.
**Start**, **Stop** (**Alt+O**) and **Restart** (and the Running box) ask first. Stopping or restarting a core
service warns what may break: systemd's own services, D-Bus, NetworkManager, the display / login
manager (SDDM, GDM, LightDM), polkit, `user@`, `getty@`, Plasma and KWin, PipeWire and WirePlumber,
the desktop portals, elogind, udisks2 and upower. A system service asks for your password (polkit);
a user service runs as you. Errors show in a bar at the top.

#### 6.14.7 Run New Task

**Run New Task...** (on Startup Apps, Users and Services) starts a program, a command, a folder or a
document, as you, with your normal environment; it keeps running when SRS closes. **Browse...** picks
a file.

<a id="ir-blaster"></a>
### 6.15 IR Blaster

**In plain words:** if you have a small USB infrared dongle of the ELK Smart / OCRUSTAR kind (sold as
"Smart IR Blaster"), SRS can use it as a TV remote: it **learns** a button from your real remote,
keeps it under a name, and **sends** it again - to a TV, a sound bar, a fan, anything with an
infrared remote. The codes are shared with the **IR Remote** app (same file), so a code learned in
one shows in the other. Without a dongle the tab is just greyed.

**Where:** **USB & PCI devices -> IR Blaster** (in the Enthusiast and Expert lineups; in Basic, add it
with **+** at the end of the tab row). On the command line: `sysreport-search ir`
([CLI reference](CLI-REFERENCE.md#ir---ir-blaster-learn-and-send-infrared-codes)).

**Supported dongles:** USB IDs `045c:0132`, `045c:0184`, `045c:0195` and `045c:0134`. Only the
**045c:0132** (OCRUSTAR / ELKSMART, which answers with the plain protocol) has been used for real so
far: with one TV, status, Test, Send, Repeat and Learn all worked. The other three models are untested.

**The tab checks for a dongle every 2 seconds** (it only looks at the USB device list): plug one in or
out and the tab and its buttons follow within 2 s. While none is plugged in, the tab label is greyed,
the status says "No ELK Smart / OCRUSTAR IR blaster found - plug one in. Supported: ...", and Learn,
Send, Test and Reset are greyed. You can still edit the codes and use Dry Run.

**The Remotes view** (opens first):

- **The status line** with **Test** (asks the dongle to identify itself - it shows that it answers and
  whether it uses the plain or the compressed ("Huffman") protocol; sends no infrared), **Reset
  Dongle** (a USB reset, for a dongle that stopped answering, for example one left waiting in learn
  mode; sends no infrared) and **Open IR Remote** (when that app is installed).
- **Remotes** (left): your remotes - TV, Soundbar ... - with **Add Remote...**, **Rename...** and
  **Delete...**.
- **The codes** of the remote you pick: Button, Type (Learned, NEC or Not learned), Bytes, Frequency and
  Shortcut (IR Remote's global shortcut, shown only).
- **Send** (or double-click a code) sends it. Point the dongle at the device first. **Repeat** (1-20)
  sends it several times, 0.1 s apart (for volume steps). **Dry Run** shows the USB packets it would
  write in the log below and sends nothing - it works without a dongle.
- **Learn Code...** - press it, then press the button on your remote within 1 cm of the dongle. A
  20-second countdown with **Cancel** waits for it; then you name the code and pick (or type) its remote.
  Cancelling resets the dongle so it leaves learn mode.
- **Type Code...** - save a code you have as text: a learned code in hex (as IR Remote stores it) or an
  NEC code (address + command pairs).
- **Rename...** and **Delete...** for codes (Delete asks first).
- **Import...** (add the remotes of a file, or **Replace All**) and **Export...** (save all remotes
  and codes to a file, in IR Remote's format).

**The Report view** is the IR Blaster item as text (for Copy and Save Report): the dongle's status,
the permission rule, whether IR Remote is installed, the codes file and a table of every code. A
report never sends anything.

**Permission ("Found, but no permission to use it").** Linux lets a normal user open the dongle only
with a udev rule, `70-elksmart-ir.rules`, that gives the logged-in user access (`TAG+="uaccess"`).
SRS looks for it in `/etc/udev/rules.d`, `/run/udev/rules.d`, `/usr/local/lib/udev/rules.d` and
`/usr/lib/udev/rules.d` (the `elksmart-comm-git` package and IR Remote install it in `/usr/lib`).

- **No rule found:** SRS shows the rule's line and a **Copy Install Command** button: it copies a
  command that writes the rule to `/etc/udev/rules.d` (it asks for your password in the terminal).
  After installing it, **unplug the dongle and plug it back in**.
- **The rule is there but access is still denied:** the dongle was plugged in before the rule
  existed. SRS names the rule it found and says to unplug and replug the dongle so it applies.
- **The device file is missing** (`/dev/bus/usb/...`): SRS says so ("is usbfs / devtmpfs mounted?")
  and suggests unplugging and replugging the dongle; a udev rule would not help there.

**The codes file** is IR Remote's `~/.config/irremote/remotes.json`. SRS:

- reads it fresh before every change, and reloads the view when IR Remote changes it;
- keeps every field it does not know, and writes the whole file safely (a temporary file first);
- keeps a one-time copy of the file as it was **before SRS first changed it**,
  `remotes.json.before-srs`;
- never overwrites a file it cannot read: it says so and writes nothing until the file is fixed.

**Safety.** Nothing is sent until you press Send (or Learn); the command line asks first. Test, Reset
and Dry Run send no infrared. SRS talks to the dongle through the kernel's own USB interface
(usbfs), so it needs no extra library.

The dongle protocol comes from elksmart-comm by Přemysl Eric Janouch (0BSD), the codes file and the
udev rule from IR Remote (see `CREDITS.md`). Every field of the report is described in the
[Section Reference](SECTIONS/buses-1.md#ir-blaster).

### 6.16 In a virtual machine or a sandbox

**In plain words.** SRS shows what the *machine it runs on* tells it. In a **virtual machine** that
machine is made up by another program, so many readings are the made-up hardware or missing. In a
**sandbox** (Flatpak, Snap) SRS sits behind a fence and cannot see all of the PC. Both look like
"SRS is broken" unless you know, so SRS says it in four places:

| Where | What you see |
|---|---|
| **Overview** (new main window) | A line above "Is my PC OK?", for example *Running in a virtual machine (QEMU / KVM): some readings show the virtual hardware or nothing*, with a **What is limited** button. A second line for a sandbox. |
| **Classic main window** | The same sentence as the first line, in orange. |
| **Processor -> Hypervisor** | **Where SRS is running**: *Virtual machine yes / no*, *Sandbox yes / no*, how SRS knows, and the list of what is limited. The button above opens this. |
| **Saved reports** (`-save`, Save Report) | The sentence right under the report's first line, so whoever reads the report knows. |

On a real PC with a normal install nothing is added except two lines in the Hypervisor item:
*Virtual machine: no* and *Sandbox: no*.

**How SRS knows it is a virtual machine.** Three signs; any one is enough, together they give the name:

| Sign | Where from | Example |
|---|---|---|
| The processor's **hypervisor flag** | `/proc/cpuinfo` (real processors never set it) | `hypervisor` among the flags |
| The hypervisor's **signature** | The processor's CPUID instruction, leaf 0x40000000 (x86 only, and only read when the flag is set) | `KVMKVMKVM`, `VMwareVMware`, `Microsoft Hv`, `XenVMMXenVMM`, `TCGTCGTCGTCG`, `bhyve bhyve` |
| The **machine's name** | `/sys/class/dmi/id/sys_vendor` and `product_name` | `QEMU Standard PC (Q35 + ICH9, 2009)`, `VMware, Inc. VMware Virtual Platform`, `innotek GmbH VirtualBox`, `Microsoft Corporation Virtual Machine` |

Names SRS gives: QEMU / KVM; QEMU, emulated processor; KVM; VMware; VirtualBox; Microsoft Hyper-V;
Windows Subsystem for Linux 2; Xen; Parallels; bhyve; Bochs; ACRN; Apple Virtualization; and the
cloud machines Amazon EC2, Google Compute Engine, Alibaba Cloud ECS, DigitalOcean, OpenStack and
Hetzner Cloud (as "Amazon EC2 on KVM"). A hypervisor SRS does not know is "unknown kind" with its
signature. A maker that also sells real PCs is only matched together with the product name (a
Microsoft Surface is not a virtual machine, and neither is a rented Amazon "metal" machine).
The machine's own name wins over the signature: VirtualBox and QEMU can show KVM's or Hyper-V's
signature to help the guest system. Xen's control domain (dom0) runs on the Xen hypervisor but owns
the real hardware, so it counts as the real PC: no notice, and the Hypervisor item says so.

**How SRS knows it is in a sandbox.** Flatpak: the file `/.flatpak-info` exists. Snap: `SNAP` and
`SNAP_NAME` are set *and* SRS's own program file is inside that folder (so a program merely started
from a snap's terminal is not mistaken for one). A snap with classic confinement is named but
counts as not sandboxed.

**What is limited in a virtual machine.**

| Area | What happens |
|---|---|
| **Sensors and temperatures** | Usually none. The Overview cannot judge temperatures. |
| **Stress & Burnin** | Without a temperature reading the temperature limit cannot stop a run. The load is real and heats the host PC. |
| **Drive health (SMART)** | Virtual drives have none; names and sizes are the virtual ones. |
| **Memory** | No modules, SPD or memory timings: only the amount the virtual machine was given. |
| **Processor** | Name, cores and features are what the virtual machine passes on; clocks, voltages and power are not readable. |
| **Machine, motherboard, BIOS** | The virtual machine's own names. |
| **Graphics** | An emulated or virtual card has no clocks, temperatures or tuning. GPU Benchmark and GPU Burnin then test that card or a software renderer. A card *passed through* to the virtual machine reads normally. |
| **SRS Burner (GPU Tuning)** | An emulated or virtual card has nothing to change. A card passed through to the virtual machine is changed like on a real PC, by SRS's GPU service installed *inside* the virtual machine (not tested). SRS does not block it; `burner status` adds one line about it. |
| **Power & Cost** | No power counters, so rough estimates only. |
| **Benchmarks** | Results also depend on what the host and its other virtual machines are doing. |

**What is limited in a sandbox:** see [3.7 Flatpak](#37-any-distribution---flatpak) and
[3.8 Snap](#38-ubuntu-and-others---snap). Inside one, **Run as root** explains why it cannot work,
the badge reads **Limited (sandbox)**, and **Refresh root data at boot**, **Start with the
desktop** and **Check each boot and tell me what changed** are greyed out. **SRS Burner changes nothing** inside a sandbox: its tab shows the card's
values and the line *GPU service: out of reach inside the Flatpak sandbox*; Try a setting and Find a
safe undervolt say *Nothing can be changed now: SRS runs inside the Flatpak sandbox ...* and their
buttons stay greyed. If you have not accepted the GPU tuning agreement (a Flatpak keeps its own
settings, so at first you have not), the page does not offer it: **Unlock GPU tuning...** is greyed
and the page says why instead. On the command line `burner apply`, `restore` and `search` send
nothing and say why, before any agreement question (exit 2).
The reason: every change goes through SRS's GPU service, a root service outside the sandbox, and a
sandbox can neither use it nor ask for the administrator password to set it up.

**Tested on made-up machines only.** The notice was checked with made-up processor, DMI and sandbox
files in the tests (67 checks, plus 27 for SRS Burner in a made-up Flatpak and virtual machine). Its
first, 2.7-based version was also seen in one real Flatpak sandbox. **Not tried:** a real virtual
machine, a real snap, and SRS 3.0 as a Flatpak. If SRS names your machine wrongly,
please open an issue with the Hypervisor item (`sysreport-search '-save=[hypervisor]'`).

**Options.** None: the notice cannot be switched off, it costs nothing (a few small files and one
processor instruction, read once at start) and it changes nothing on the PC.

**Not detected:** containers (Docker, Podman, distrobox, systemd-nspawn). SRS runs in them but does
not say so. Windows Subsystem for Linux 2 is a Hyper-V virtual machine and is named as that.

[Section Reference](SECTIONS/processors.md#hypervisor).

### 6.17 Problems and errors (3.1)

**In plain words.** Linux writes down every problem it notices: a USB device that did not answer, a drive that was
slow, a program closed because memory ran out, a service that failed. Those lines are in the *kernel log* and the
*system journal*, written for programmers. The **Problems and errors** tab (Operating system page, second tab) lists
this start-up's warnings and errors and explains each one in plain words: what it means, whether it matters, what you
can do, which device it is about, the words used and where the explanation comes from. You can also paste any log line
- from a forum post, another PC, a photo of a screen you typed out - and SRS explains it.

Nothing is changed and nothing is sent anywhere. The explanations come from a list that is part of SRS. A line SRS does
not know yet is marked **Unknown**, and says so.

**To explain one line straight away:** **Menu -> Explain an Error...** (Alt+X in the menu), the tray icon's menu, the
classic view's Menu (**Explain an Error (Kernel and Service Logs)...**), the **Explain an Error** action of SRS's entry in
the desktop's application menu, or `srs-gui --gui-open=explain`. Each opens this tab on its Problems page with the cursor
in the **Explain a line** box: paste and press **Explain** (Alt+X). From the classic view it opens the main window, as
the box is only there.

![Problems and errors: the list on the left, the explanation on the right](images/problems-page.png)

**The page, from the top.**

| Part | What it does |
|---|---|
| **Period** | *This start-up* (the default), *The start-up before*, *The last 24 hours*, *The last 7 days*. The last three need a journal kept on disk (many distributions keep one; when there is none, SRS says so). |
| **From** | *Kernel and services* (the default), *Kernel only* (drivers and hardware), *Services only* (the system's background programs). |
| **Hide known harmless lines** | On by default. Lines SRS knows are harmless (many PCs print them at every start) are left out; the count beside it says how many. |
| **Read the logs again** | Reads the logs again (read only). |
| **What the PC says** (left) | One row per problem: **Level**, **Count** (repeats are grouped: "3" means the same line three times), **Line**, **First** and **Last** time, **From** (kernel, or the service's name). The most serious lines come first; lines SRS does not know come last. |
| **What it means** (right) | The chosen line explained, always in the same order: *In plain words*, *Does it matter?*, *Detail*, *What you can do* (safest first), *Which device is it?*, *Words used*, *Sources*. |
| **Open device page** | Opens SRS's own page for the device the line names: the USB tree for a USB port, the PCI devices for a graphics card, the drives for an NVMe drive, the volumes for a partition. Greyed when the line names no device. |
| **Copy for a bug report** | Copies the line, how often it was seen and its explanation, **with identifiers removed** (host name, serial numbers, MAC and IP addresses, your user name) - ready for a forum post or a bug report. "Copied - identifiers removed" confirms it. |
| **Explain a line** | Paste one line or many (up to 200) and press **Explain**. They are added at the top of the list as *pasted*; choose one to see its explanation. Prefixes such as `[    3.141592]`, `Nov 28 10:00:00 MYPC kernel:` or a `/dev/kmsg` header are understood and removed. **Clear pasted lines** removes them again. |

![Explain a line: the author's boot line pasted](images/problems-explain-line.png)

**The levels.**

| Level | Means |
|---|---|
| **Harmless** | Printed on many PCs, nothing is wrong. Hidden unless you untick *Hide known harmless lines*. |
| **Worth a look** | Usually harmless, but if something does not work, this line is likely the reason. |
| **Fix soon** | Something is not working as it should; it can get worse. |
| **Serious** | Data or hardware is at risk. Only used where that is really so. |
| **Unknown** | SRS does not know this line yet. The log's own level is shown with it: *Unknown (error)*, *Unknown (warning)*. |

**An example: the line `usb 1-2: device descriptor read/64, error -71`.** In plain words: a USB device did not answer
properly when the PC tried to start it, on bus 1, port 2. Does it matter? Worth a look: harmless if all your USB
devices work (the PC usually tries again), and the reason if one does not show up. Detail: the PC first asks a new
device for its "device descriptor" (a short ID record); error -71 (EPROTO) means the answer was garbled or late, which
the kernel's USB documentation says normally points to the device, its cable, the port or power. What you can do:
another port (one on the back of the PC), another cable, no hub (or a powered hub). Which device: what is on bus 1,
port 2 now. Sources: the kernel's USB hub code and its USB error-code documentation.

**Where the lines come from.** All read only:

- Kernel lines of this start-up: the kernel log (`/dev/kmsg`), read as your user. On some systems only root may read
  it (`kernel.dmesg_restrict=1`); then SRS uses the copy that *Run as root* saved if it was saved after this start-up:
  `~/.cache/srs/root/dmesg-raw.txt` (since 3.1, every line with its level, so it is filtered like `/dev/kmsg`), or in a
  cache from an older SRS `dmesg.txt` - that copy has no levels, so only lines SRS knows and lines that look like
  problems are shown - and otherwise the journal's copy of the kernel log.
- Service lines, and kernel lines of earlier periods: `journalctl -o json --priority=warning` (warnings and worse, at
  most 20,000 entries), run with a fixed argument list. On a system without systemd's journal, kernel lines only.
- Information lines (not warnings) are left out unless SRS knows them as a real problem.
- The window reads the logs in the background, so it never stops answering while `journalctl` works: the page says
  *Reading the logs...*, and its **Report** tab (also an *Open in window* panel) says *Reading the kernel log and the
  journal (read only)...* until the lines are in. **Copy** pressed meanwhile copies the report once it is complete.

**The explanations.** A list that ships with SRS (`data/explain/` in the source, one file per area), each entry with
sample lines that the tests check, and with its sources. SRS 3.1 knows 211 kinds of lines: USB, drives (NVMe, SATA,
SCSI, the block layer, RAID), file systems (Btrfs, ext4, XFS, FAT / exFAT, NTFS3), graphics (amdgpu, i915, nouveau,
NVIDIA), firmware and PCIe (ACPI, AER, the IOMMU), processor and memory (machine checks, temperature, lockups,
crashes, out of memory), devices (firmware files, kernel modules, Bluetooth, Wi-Fi, Ethernet, audio) and services
(systemd, the journal, udev, AppArmor / SELinux). Each entry's message text was looked up in the Linux or systemd source
it names, and the source is linked so you can check it; an entry that has not been checked that way says so ("This
explanation has not been checked against its sources yet"). A wrong explanation is worse than none, so an entry goes
in only with a source.

**Suggest an explanation.** For an Unknown line, use **Copy for a bug report** and open an issue on SRS's GitHub page
with the **Suggest an explanation** form: the log line, what it means in your words, and a link to where that is
written (kernel documentation, a man page, the driver's source). To try an entry yourself first: write it in the
format of `data/explain/` into a folder and run `sysreport-search explain --data FOLDER --line "the line"`.

**From a terminal.** `sysreport-search explain` prints the same list; `sysreport-search explain --line "<the line>"`
explains one line (or `--line -` for lines from standard input); `--json` for scripts. Like a saved report, its output
has identifiers removed unless `--no-redact` is given. See the [CLI reference](CLI-REFERENCE.md#explain---problems-and-errors-31).

**Privacy.** On screen the lines are shown as they are (it is your PC). Everything that leaves the page - Copy for a
bug report, the Report tab's Copy and Save Report, the command line - removes identifiers by default.

**Words used on this page.**

- **Kernel log** - the Linux kernel's own diary of hardware and driver events (`dmesg`, `/dev/kmsg`).
- **System journal** - systemd's log of the whole system: the kernel and every service (`journalctl`).
- **Start-up (boot)** - one run of the PC from switching on to switching off; the logs are counted per start-up.
- **Priority (level)** - how bad the log itself says a line is: emergency, alert, critical, error, warning, notice,
  info, debug.
- **Service** - a program systemd runs in the background (a "unit").
- **Redaction (identifiers removed)** - host name, serials, MAC and IP addresses and the user name replaced by X.

[Section Reference](SECTIONS/linux-os.md#problems-and-errors).

### 6.18 Reset history: why did my PC restart? (4.2.1)

**In plain words.** When the PC restarted or switched off by itself, this item shows what the PC's own logs say about it.
For each of the last 20 start-ups: when it started, when its log ends, and how it ended - a clean restart, power off or
shutdown that the system logged, or a log that just stops (**Ended abruptly**: a crash, a reset or a power loss). On AMD
Ryzen PCs with Linux 6.16 or newer it also shows the chipset's **reset reason**, in the kernel's own words. It only reads:
nothing is changed and nothing is sent anywhere.

**Where to find it.** Operating system page -> **All N items** -> **Reset history**, or type "reset" into the search box
(Ctrl+F). From a terminal: `sysreport-search resets` ([CLI reference](CLI-REFERENCE.md#resets---reset-history-421)).
In the window the journal is read in the background (the window keeps answering): "Reading the systemd journal (read
only)..." shows for a moment, then the table. Refresh reads it again.

**What you see.**

- A summary: how many start-ups are shown (of how many the journal keeps), how they ended (4.3: with "N where a shutdown
  did not finish" when there are any), whether a logged reset reason points at a fault, machine checks, and pstore.
- The table, newest first: **Started**, **Ended** (the last line the journal kept; *running* for this start-up), **How it
  ended**, **Reset reason**, **Machine checks**, **pstore**. Under a row, in grey (red for a fault), the reset reason in
  the kernel's words; and when a shutdown began but the log went on for minutes after it, when it began.
- **How it ended:**
  - *Clean restart*, *Clean power off*, *Clean halt*, *Clean shutdown* - the PC logged that it was shutting down
    (systemd-logind's "System is rebooting." or "System is powering down.", systemd's shutdown targets, or the journal's
    own "Journal stopped" at the end), and then (4.3) that it finished: a disk unmounted or swap turned off, a final
    shutdown target, or the journal stopped. With no such line after it, on a PC where none of the five start-ups before
    logged a line that proves a good shutdown is recorded there, the row adds *(no 'finished' line logged)*, and names a service whose stop timed out if one did (*(no
    'finished' line logged; a stop job timed out: X.service)*): still clean, only less certain (many PCs log at a level
    that leaves those lines out).
  - *Ended abruptly* - the log just stops: nothing logged a shutdown.
  - *Shutdown began, log ran on* - a shutdown line, then more than 5 minutes of log with no finishing line after the last
    stop that timed out (a shutdown that stalled). 4.3: a slow shutdown that did finish is a clean one.
  - *Shutdown started but did not finish* (4.3) - a shutdown line with no finishing line after it, on a PC where one of
    the five start-ups before logged a line that proves a good shutdown is recorded there: a successful unmount or
    swapoff, a "Reached target" shutdown line or the journal's own last line. A "Failed unmounting" line is not such
    proof: PCs that log little store those and nothing else. A system service whose stop timed out is named (*waiting for X.service*): X is the
    place to look (a service that hangs on stop), and what ended the PC is not in the log (often the power or reset
    button). With none named, the system froze while shutting down. A user session's own timeouts never count.
  - *Not known* - this user cannot read that start-up's system lines (see below), or the shutdown lines could not be read.
  - *Still running* - the start-up SRS runs in.
- **Reset reason** - the value the kernel logged at the NEXT start-up ("x86/amd: Previous system reset reason
  [0x...]"), so each row shows what the start-up after it logged. *-* on the running start-up (it comes at the next one),
  *none logged* (an Intel PC, an older kernel or a virtual machine), *not known* (no kernel lines of that start-up).
- **Machine checks** - the CPU's own error reports in that start-up's kernel lines: *none*, *N corrected* (the hardware
  fixed it), *N not corrected* (uncorrected, deferred or not decoded). The **Machine Checks** item has this start-up's details.
- **pstore** - crash records the firmware kept (`/sys/fs/pstore`, which only root can list on most PCs: then *needs root*)
  or that systemd-pstore saved at the next start-up (`/var/lib/systemd/pstore`). They are listed with their date and
  size, never opened or removed. Most PCs keep none unless crash capture was turned on.

**How to read it.**

- *Ended abruptly* with no reset reason, or one that names no fault, usually means the power was cut (a tripped breaker,
  a power supply problem) or a hard hang that the reset button or a watchdog ended. SRS cannot tell these apart.
- A reset reason that names a thermal trip, an internal CPU shutdown event, the hardware watchdog, a sync flood or a
  parity error points at hardware, overclocking or undervolting. It is shown in red.
- 4.3: when the shutdown lines could not all be read, a note says "The shutdown lines may be incomplete (...), so a
  start-up may show "Ended abruptly" or "did not finish" though it was shut down cleanly." On a PC with a very large
  kernel log the reset reason is still found: the oldest kernel lines of a start-up, where it is, are kept.
- "software wrote 0xE to reset control register 0xCF9" (a restart) and "ACPI power state transition occurred" (a power
  off) are what normal restarts and power offs leave, so they show on clean rows too. Other words are shown as the
  kernel logged them; SRS reads nothing more into them.
- After a sudden end the last minutes of the log can be missing (the journal writes to disk every few minutes), so
  *Ended* can be a little early.
- A soft reboot (systemd's "System userspace is rebooting.") keeps the same start-up, so it is not shown as an end.
- SRS reads the kernel lines newest start-up first, 30 s in all. On a slow journal the oldest are left out and a note
  under the table names them (their machine checks, and the reset reasons they logged for the start-ups before them,
  are then not known). When `journalctl` ends with an error, or is stopped after some lines, a note says the list may
  be incomplete.

**Needs.** A systemd journal kept on disk (with a journal kept only in memory there is only this start-up). Reading the
system's lines needs the `systemd-journal`, `adm` or `wheel` group (most desktop users are in one of them) or root;
without it the rows say *Not known*.

**Words used here.**

- **Reset reason (FCH)** - why the PC last reset, kept by the AMD chipset (the FCH) across the reset; the kernel reads
  it once at start-up and logs it.
- **pstore** - a small store (in the firmware's memory) where the kernel can write its last messages when it crashes.
- **Start-up (boot)** - one run of the PC from switching on to switching off.

[Section Reference](SECTIONS/linux-os.md#reset-history).

### 6.19 Boot Check: what changed since my good settings? (4.3)

**In plain words.** A BIOS update, a CMOS reset or a failed memory training can quietly put your settings back to
factory: the memory runs slower, the Curve Optimizer is gone, the GPU's power limit is back to default. Boot Check
remembers the settings you mark as good and, after each start-up, tells you what is different, and how the last start-up
ended (a clean restart, or a shutdown that did not finish). It only reads: it never changes a setting.

**Where to find it.** Operating system page -> **All N items** -> **Boot Check**, or type "boot check" into the search
box (Ctrl+F). The notification's **Open Boot Check** button opens the same tab (`srs-gui --gui-open=bootcheck`). The tab
opens on its **Boot Check** page; its **Report** page is the item as text (what Copy and Save Report give). From a
terminal: `sysreport-search boot-check` ([CLI reference](CLI-REFERENCE.md#boot-check---boot-check-43)).

**How to start.**

1. Set up your PC the way you like it (BIOS, CO, GPU tuning) and check it is stable.
2. Open the Boot Check page and press **Mark as my good settings?** (from a terminal: `sysreport-search boot-check
   --accept`). This marks this start-up's settings as your good settings.
3. From then on, the page (or `sysreport-search boot-check`) lists what changed. With the Options switch *Check each
   boot and tell me what changed* on, the check runs at each login and shows one desktop notification when something
   changed.

**The login check (Options -> Check each boot and tell me what changed).** Ticked, SRS writes
`~/.config/autostart/srs-boot-check.desktop`. When you log in, your desktop runs `sysreport-search boot-check --notify`
from it: the sysreport-search of the same SRS install, by its full path (for example `/usr/bin/sysreport-search`), so it
also works when SRS is installed outside your PATH (in the AppImage: the AppImage file with `sysreport-search boot-check
--notify`). GNOME waits about 20 seconds first; KDE Plasma starts it at once. Either way the check waits until the
session has settled (at most 2 minutes): until LACT and SRS's own start-up GPU profile have been applied, and while
SRS's GPU service is still starting, so the stored values are the ones you actually run with. The entry is hidden from
the application menus. Untick the option to remove the file. When it comes on:

- **On a new install** the option turns itself on the first time srs-gui starts with **Refresh root data at boot** on,
  or when you turn that on. Without the boot unit it stays off until you tick it.
- **After an update from an older SRS** it stays off, and nothing is added to your autostart folder. The Boot Check page
  shows one grey line, once: "Check at login is off." with the button **Turn it on** and a small close button. **Turn it
  on** writes the login entry and ticks the option; the close button leaves it off. Either way the line does not come
  back (`Boot Check Login Hint` in SRSDEF.ini), and the switch stays in Options. If the entry cannot be written, the
  page says so and the check stays off.
- Once it is on or off, your choice is kept (`Boot Check At Login` in `~/.config/srs/SRSDEF.ini`). SRS never turns it on
  again by itself, even if you delete the file by hand.
- Inside a Flatpak or Snap sandbox it is greyed out with "(needs a session with root data)": SRS cannot collect srs-root's
  data from there.

**The page.** From the top:

- A line in orange when **Refresh root data at boot** is off: "Refresh root data at boot is off: BIOS, memory timings
  and the last start-up's ending need it". Turn it on in Options (one password prompt), or use Menu -> Run as root after
  each start-up.
- Once, after an update from an older SRS: "Check at login is off." with **Turn it on** (see above).
- **Boot settings**, **Login settings** and **Good settings**: when each was read or marked, or "not read yet".
- **How the last start-up ended**: one sentence, green for a normal end and red for one that was not. **The last
  warnings it logged** opens to show that start-up's last warning lines.
- **Changed since your good settings**: a table with the columns *Setting*, *Good settings*, *This start-up* and *Keep*.
  **Keep** on a row adds just that change to your good settings (the other rows stay). "Nothing changed since your good
  settings." when there is nothing to show.
- **These are my good settings** marks everything this start-up has as good (with no good settings yet the button reads
  **Mark as my good settings?**). If nothing of this start-up has been read yet, it says so and marks nothing; try again
  in a minute. If srs-root's data for this start-up arrived after the page was read, the button picks it up when you
  press it, so the BIOS and memory settings are marked too. If it is still not there, the page says so: press the button
  again once it is there.
- **Show older boots...** lists the stored start-ups by number and date (up to 30); pick one to see what changed against
  the start-up before it, and how that one ended.
- **Read again** reads this start-up again now. Opening the page or reading again stores nothing and never counts as
  being told: only the two buttons that mark settings as good store this start-up first, as `--accept` does.
- Two options for the login notification: **Also tell me after a normal shutdown** and **Also tell me about kernel and
  boot-option changes** (both off by default; saved in `~/.config/srs/boot-check.conf` when you click them).
- **Changed since the previous start-up** and, folded away, **This start-up's settings** (everything read).

Reading can take up to a minute when srs-root's boot data is not there (SRS then reads the system journal itself); the
buttons are greyed until it is done.

**On the Overview.** *Is my PC OK?* gets a **Boot Check** line once this start-up is stored and your good settings are
marked: "No changes" or "N settings changed since your good settings", followed by "the last start-up ended normally" or
"the last start-up did not end normally". Without good settings the line appears only when the last start-up did not end
normally. It uses only what is stored, so it adds no work to the Overview's refresh.

For the BIOS, memory and ending items Boot Check needs srs-root's data from this start-up: Options -> *Refresh root data at
boot* (the boot unit), or Menu -> Run as root once after each start-up. Without it those rows say "not read yet for this
start-up".

**What you see.**

- When this start-up's settings were read (at start-up by srs-root, after login) and when you marked your good settings.
- **How the last start-up ended**, in one sentence, with the last warnings that start-up logged.
- **Changed since your good settings**: each change with its old value, such as "GPU 1 power limit 304 W, was 374 W
  (setting)". Settings, identity (BIOS, board, CPU, memory modules, VBIOS), measured (the base clock, with a small
  tolerance: it is measured, so it reads "about 104 MHz" and differences under 0.5 MHz are ignored) and software (kernel, kernel command line, microcode, scheduler, amdgpu firmware, and the X3D cache preference switch on PCs whose kernel has it; other PCs have no such item).
- **Changed since the previous start-up**: the same against the start-up before.
- **This start-up's settings**: everything read, and for what cannot be read, why ("not readable here (no srs-burnerd)"
  for the Curve Optimizer without SRS's GPU service, "card asleep" for a GPU that is sleeping; SRS does not wake it).
  Two rows say "not readable here" on every PC, because SRS does not read them, and a change in them is never
  reported: memory interleaving and the boost clock limit (Fmax). **Mesa** (4.3.1) shows the installed driver library's
  version and, for a build from git, its commit (`27.0.0-devel (git-0123abcd45)`); it says "not readable here" with Mesa
  older than 24.2, with two versions installed side by side, and inside a Flatpak or snap. On AMD Ryzen CPUs memory
  interleaving can only be read by writing to the chip, and SRS never does that. If it is off, the Cache & Memory result's "much lower than your usual" line (for example "RAM copy
  speed is much lower than your usual 82 GB/s - check memory interleaving and channels in the BIOS"; see
  [9.11](#911-cache--memory)) is the sign to check.

**How the last start-up ended.** Boot Check also says how the start-up before this one ended: one sentence at the top
of the page, and the same sentence in the login notification when it is worth one. SRS reads the boot data that srs-root
saved at this start-up (the boot unit, or "Run as root"), but only when that data belongs to this start-up. Otherwise,
and when srs-root could not read the journal in time at start-up (its queries have a time limit), SRS
reads the journal itself, as you; that needs an account that may read the system journal (members of the
systemd-journal, adm or wheel group, or root). Times are your local time: "08:37" for today, "Sat 08:37" for another
day. SRS never claims more than the log shows.

| What the sentence says | What it means | Notification at login |
|---|---|---|
| *The last start-up ended normally: Plasma's Shut Down at 08:37.* (or *Plasma's Restart*, *GNOME's Power Off*, *GNOME's Restart*, *systemctl*, *a program (name)*; or just *ended normally at 08:37*) | You (or a program) shut down or restarted the PC, and the log shows the shutdown finished. The name is the program that asked for it, when the log names one (from the log's power-off or restart request; a suspend or hibernate request never counts). | Only with **Also tell me after a normal shutdown** ticked |
| *The last start-up ended normally at 08:37 (no 'finished' line was logged).* (may add *; a stop job timed out: X.service*) | A shutdown was asked for, but no line says it finished. None of this PC's five start-ups before logged a line that proves a good shutdown is recorded here (a successful unmount, a "Reached target" line or the journal's own last line; a "Failed unmounting" line is not such proof): many PCs log at a level that leaves those lines out. Counted as normal, only less certain. A named service timed out while stopping; worth a look, but not proof of a hang. | Only with **Also tell me after a normal shutdown** ticked |
| *The last shutdown started at 08:37 but did not finish: the last thing it was waiting for was X.service (last entry 08:39:02).* | The PC began to shut down and the last thing it was waiting for was that service, whose stop timed out (the service may already have been killed when the PC stopped); nothing finished after that. Something else ended it, often the power or reset button. The service is the place to look. Shown only on a PC whose earlier shutdowns logged a line that proves a good shutdown is recorded there. | Yes |
| *The last shutdown started at 08:37 but did not finish: the PC froze while shutting down (last entry 08:39:02).* | The same, but with no service named: the shutdown was logged and then nothing more. | Yes |
| *The last start-up ended after a kernel error (panic, Oops or BUG) at 08:37.* | The kernel logged a serious error near the end: a panic (it stopped itself), or an Oops or BUG report (after these it may have run on for a while), or it left a crash record in pstore at the end. A crash record counts only when it was written at the end of that start-up (or saved by systemd-pstore in the first minutes of the next one); an older record still shows on the page as "pstore records: N". | Yes |
| *The last start-up ended with a hardware error: ...* | The CPU or chipset reported an uncorrected or deferred error near the end (a machine check, a rasdaemon record), or the chipset's reset reason names a fault such as a sync flood. The words after the colon are what the log said. | Yes |
| *The graphics card reset at 09:31; settings on the card may be back to defaults.* | The graphics driver reset the card near the end of that start-up. A card reset can undo an overclock or undervolt, so check your GPU tool's settings. | Yes |
| *The last start-up ended after a watchdog fired at 08:37 (the kernel's hard-lockup watchdog).* (or *... fired (the chipset's hardware watchdog timer).*, which has no time of its own) | A watchdog fired near the end: the kernel's hard-lockup watchdog, or the chipset's hardware watchdog timer. | Yes |
| *The PC lost power or froze: no shutdown was recorded (last entry 14:49:08). A power cut, a tripped breaker, a freeze or a hard reset look the same from here.* | The log just stops, with no shutdown before it. SRS cannot tell which of these it was, so it does not guess. On a PC whose journal stores no shutdown lines at all every start-up would look like this, so when none of the last three or more start-ups has a shutdown line the sentence adds *This PC's journal recorded no shutdown for the last 5 start-ups either, so it may not record them at all.* and no notification is sent (a PC that really lost power three or more times in a row gets the same). | Yes (No with the added sentence) |
| *How the last start-up ended is not known: ...* | SRS could not tell. The words after the colon say why: for example *your account cannot read the system journal*, *the journal keeps only this start-up*, or *boot data not collected*. | No |

After a kernel error, a hardware error, a graphics card reset or a watchdog, when no shutdown at all followed, the
sentence adds "No shutdown was recorded after it (last entry 08:37:58).", so you can see that the PC went down right
there; when you shut down or restarted afterwards, it does not.

When srs-root's boot data is from an earlier start-up (the boot unit did not run this time), SRS does not use it and reads
the journal as you instead. The same when srs-root could not read the journal in time: SRS does not settle for "not
known". Only "the journal keeps only this start-up" is kept as the final answer. If SRS had to read the ending as you
because srs-root's data was not there yet, srs-root's answer replaces it when it arrives; you are told again only if the
answer changed to a different kind of ending. Reading the journal as you can take a while on a large journal. SRS reads
each part with a time limit, and only the newest lines of the previous start-up.

**The notification.** At most one per login, and each change is told only once. The title is *Settings changed since your
good settings* (or *The last start-up did not end normally*), the text names the changes, settings first: "Changed since
your good settings: memory speed 4800 MT/s (was 6000 MT/s), Curve Optimizer core 3 +5 (was -15). BIOS 1817 re-flashed
(same version, new date)." At most six are named, then "and N more". Its buttons are **Open Boot Check** and **Keep this
change** (adds those changes to your good settings). Kernel and boot-option changes, and normal shutdowns, are told only
when you tick **Also tell me about kernel and boot-option changes** / **Also tell me after a normal shutdown** on the
Boot Check page (both off). If the notification cannot be shown (no notification service), nothing is recorded and the
next login tries again. When srs-root's boot data arrives after the login check (the boot unit is still busy), a small
helper waits for it at idle priority, for up to 15 minutes, and tells only what that adds: so a second notification may
follow in the same login when the boot data came late.

**Keeping a change.** If a change is on purpose (a new BIOS, a new GPU limit), keep it: **Keep** on its row, or
`sysreport-search boot-check --keep bios.version,bios.date` keeps just those; **These are my good settings** (`--accept`)
keeps everything. The keys are listed in the CLI reference.

**Privacy.** The page masks identifiers (such as the disk UUID in the kernel command line) like a saved report; boot IDs
are never shown. The lines Boot Check quotes from the last start-up's journal (the ending's sentence, the last warnings)
hide IP addresses and your user name as well as serials, MAC addresses, UUIDs and the host name, for example "sshd:
Failed password for XXXXXX from XXX.X.X.XX port 22 ssh2"; `--no-redact` shows them. **Copy** on the Boot Check tab of **All N items** hides them too while Options > Redact is on (with Redact off it
copies the full text). One place does less: Copy on the Problems and errors tab hides serials, MAC addresses, UUIDs and
the host name, but not IP addresses or your user name in the log lines it quotes - for a forum post from that tab use
**Save**. A value too long to store (a long
kernel command line) is cut at a space and ends "... (cut, check 1a2b3c4d)". Everything stays on your PC: `~/.cache/srs/boot-check` (the last 30 start-ups) and
`~/.local/share/srs/boot-check` (your good settings).

How a start-up ended is read from the journal's shutdown lines, and any account on the PC can write such lines. Another
account that does so on purpose can make a crash read as a normal restart here and in Reset history; kernel lines and
crash records cannot be written that way.

**Words used here.**

- **Good settings** - the settings you marked as right for this PC; changes are measured against them.
- **Curve Optimizer (CO)** - per-core voltage offsets for AMD Ryzen CPUs, set in the BIOS.
- **Identity** - what the PC is (BIOS version and date, board, CPU, memory modules, GPU VBIOS), as opposed to how it is
  set.

[Section Reference](SECTIONS/linux-os.md#boot-check).

## 7. The panels and their buttons

In the classic view ([6.6](#66-classic-view-the-siv-style-windows)), and from **Open in window** on
any tab, each panel opens in its own window with its own button row, like SIV. Every panel has **OK**
(close) and **Copy** (copy all text). Live panels refresh on a timer; press **F5** to refresh now.

Every panel also has a **Guide** button (right end of the button row; also **F1**, and **Open guide
for this item** in the panel's right-click menu). It opens this guide at that panel's section of the
Section Reference: in the PDF viewer if it is Okular, Evince or Papers (they can jump to a section),
otherwise the HTML copy of the guide in your web browser. **Menu -> User Guide...** opens the start
of the guide. The guide files are `/usr/share/doc/srs-sysinfo/SRS-User-Guide.pdf` and
`/usr/share/doc/srs-sysinfo/html/SRS-User-Guide.html`; the menu entry **SRS User Guide (PDF)**
opens the PDF.

Below is what each panel's extra buttons do. For the meaning of every column and value, follow the
link to the Section Reference.

### 7.1 Linux (SIV's "Windows" panel)

The classic **Linux** button opens the **General Info** item (`windows`; called "Windows (OS)
panel" before SRS 2.0). In the main window it is the first tab of the **Operating system** page.
The operating system: distribution, kernel, boot, desktop session, directories, kernel command
line, per-CPU identification, time zone, up-time, user and locale, displays.
Buttons: Linux, Machine, Sensors, USB Bus, Processors, Volumes, PCI Bus, **ALL Dev** (every device),
**Graphics**.
Reference: [linux-os.md](SECTIONS/linux-os.md), [graphics.md](SECTIONS/graphics.md).

### 7.2 Machine

SMBIOS version, BIOS, system, chassis, board, CPU socket, boot status, memory array and every DIMM slot.

![Machine panel](images/machine.png)

*Machine panel (serial number and UUID blanked out in this picture).*

Buttons: Linux, Machine, **DIMMs** (memory stick details), **Status** (DIMM temperatures and status),
USB Bus, Volumes, PCI Bus, ALL Dev.
Reference: [machine.md](SECTIONS/machine.md).

### 7.3 Sensors

Every hardware monitoring chip the kernel knows (Super-I/O, CPU, GPU, drives, memory, others):
current, minimum, maximum, limits and a plain status for each reading.

![Sensors panel](images/sensors.png)

Buttons:

- **Zero** - resets the Minimum and Maximum columns to the current values (the "since" time on the
  second line resets too).
- **Status** - the hardware status summary.
- **Cooling** - fans and fan control.
- **Power** - power readings (CPU package, GPU, battery...).
- **Hide** - hides sensors that are unused or not connected; press again to show them.
- Linux, Sensors, Volumes.

The sensor log (**Log to file...**, 4.2.1) is on the main window's Sensor status tab
([6.3](#the-sensor-log-csv)), not in this panel.

Some motherboard inputs are not wired to anything and show nonsense values (for example 70-88 C,
or 0 C). SRS greys them out and labels them "not connected". The Section Reference explains why:
[sensors.md](SECTIONS/sensors.md).

### 7.4 USB Bus

The USB tree: each hub and port, device name, USB version, power draw (mA), class and speed.

![USB Bus panel](images/usb-bus.png)

Buttons: Linux, Machine, **Link Devices**, USB Bus, **USB Disks**, **HID Bus** (keyboards, mice,
game controllers...), PCI Bus, **USB Info**.
Reference: [buses-1.md](SECTIONS/buses-1.md), [buses-2.md](SECTIONS/buses-2.md).

### 7.5 Processors

Capabilities (packages, cores, threads), and for every logical CPU: IDs, APIC ID, affinity mask,
current clock, ACPI name.

![Processors panel](images/processors.png)

Buttons: Linux, Processors, **Features** (CPU feature flags), **Hypervisor** (virtualisation),
**Groups** (CPU groups / scheduling), **CPU-0, CPU-1, CPU-4, CPU-8** (one CPU's full details),
**Cache-0 ... Cache-3** (cache levels), **CPU Stress** and **CPU Burnin** (both open Stress & Burnin), **Benchmark**.
Reference: [processors.md](SECTIONS/processors.md).

**X3D V-Cache** (4.3, item `x3d`; a tab of the Processor page, after Processors): on AMD X3D chips, how many CCDs there
are, the L3 and cores of each, which CCD has the 3D V-Cache, and the kernel's cache preference switch (`amd_x3d_mode`:
`cache` = the scheduler prefers the V-Cache CCD, `frequency` = it prefers the faster CCD). On a one-CCD chip (7800X3D,
9800X3D) it says the switch has no effect; on a two-CCD chip with preferred cores off it tells you to set CPPC Dynamic
Preferred Cores to Driver in the BIOS. Read-only: SRS never changes the switch. On a CPU without 3D V-Cache (Intel, a
Ryzen that is not an X3D chip, a CPU with no L3 cache) the tab is not shown; **Tabs...** lists it greyed with the reason
"this CPU has no 3D V-Cache", and the item `[x3d]` still answers "This CPU has no 3D V-Cache." on the command line and
in a report (**Show hidden items**, Find or `srs-gui --gui-open=x3d` still open it). Up to 64 CCDs are listed; beyond
that the count reads "64 or more (SRS lists the first 64)". Boot Check records the switch where it exists
("X3D cache preference switch", a software setting). Two-CCD chips are untested on the author's PC; reports are welcome.

**Where interrupts land** (4.3, item `irqmap`; the next tab): for every device interrupt (graphics card, NVMe drive,
USB, network, audio), the cores it may run on, the cores the kernel sends it to now, how many it has had and which core
handled most of them. NVMe and network queues are shown as one row per device. The first line says whether irqbalance
is running. The 10 busiest are listed; tick **Show all** on the tab for the rest (on the command line:
`-save=[irqmap:all]`). The **Type** column says GPU, NVMe, USB, network, audio or other; common network names (`eno1`,
`ens3`, `enx…`, `wlo1`, `wlan0`, `wlx…`; the e1000, igb, ath and rtw drivers) and Intel graphics (`i915`, `xe`) are
known, server network drivers (mlx5, i40e, ice) are still "other". In Hyper-V and Xen guests the Device column shows the
device, not part of the interrupt chip's name (untested in a real guest). On a very large server (more than 1,024
device interrupts) SRS lists the first 1,024 by number and says so in a grey line: "This PC has more device interrupts
than SRS lists (the first 1024 by number); the busiest may not be shown." With **Options -> Redact** on, the tab's Copy
keeps only the maker's half of a network device named after its MAC address (`enx02005e123456` becomes
`enx02005eXXXXXX`). Read-only: SRS never moves an interrupt or changes irqbalance. The Core Cycler and the CPU checks
look at /proc/interrupts before and after each step: when the core under test handled at least 1,000 of one device's
interrupts a second over the step and more than half of that device's, the result gets a note such as "core 3 also handled
most of the NVMe interrupts during this test (41,000) - results on this core can be a little lower" (it names the device,
"most of nvme0's interrupts", when the PC has more than one of that kind; information only,
never a failure; timer and IPI interrupts never count; see [9.24](#924-core-cycler) and [9.27.3](#9273-checks)).

**amd-pstate extras** (4.3, in **CPU Table**, item `cpu`): **Dynamic EPP (amd-pstate)** - on or off; when on, the
amd-pstate driver picks the energy/performance preference by itself. **Floor frequency (amd-pstate)** - the floor clock
amd-pstate reports for each core, as one line when every core has the same value, otherwise per core. Both are shown
only when the kernel offers them (they are new kernel features, not yet in a released kernel); otherwise nothing is
shown. Tested on made-up /sys trees only; reports welcome.

### 7.6 Volumes

Every mounted file system: label, format, free, total, used percent, cluster size, type and volume ID.
Buttons: Linux, Machine, Sensors, USB Bus, Volumes, **Drive /** (details of the root file system),
**FS** (file-system statistics), ALL Dev.
Reference: [storage.md](SECTIONS/storage.md).

### 7.7 Adapters

Network adapters: name, driver, link, speed, addresses.
Buttons: Linux, Adapters, **Counters** (traffic counters), **Interface**, **ARP** (neighbour table),
**Routing**, **TCP V4** / **TCP V6** (open ports and connections), **Wi-Fi**, **Bluetooth**,
**Show DNS**, **Ping** (pings your default gateway), **Main** (brings the main window to the front).
Reference: [network.md](SECTIONS/network.md).

### 7.8 PCI Bus

Every PCI / PCI Express device: location, vendor and device name, class, driver, and the current
PCIe link (width and speed).

![PCI Bus panel](images/pci-bus.png)

Buttons: Linux, Machine, USB Bus, **Properties** (udev properties), **PnP Dev** (ACPI / Plug and
Play devices), Volumes, **Drives**, PCI Bus, **PCI Dev**, **UAA Dev** (audio devices), **ALL Dev**.
Reference: [buses-1.md](SECTIONS/buses-1.md), [buses-2.md](SECTIONS/buses-2.md).

**Tip:** in any panel, **double-click a line that contains a PCI ID** like `1002:7550` to open it in
Device ID Lookup. (USB IDs open on the PCI bus; switch the lookup to USB by hand.)

### 7.9 About and Help

**About** (the item **About SRS**) shows the program and version, build, the data files in use
(hwdata `pci.ids`, `usb.ids`, `pnp.ids` with their dates) and where settings live. Then who made SRS
("Created by Eugene Flanagin"), its licence ("Licensed under" GPL-3.0-or-later) and its home page
(<https://github.com/eugenesflanagin-spec/srs-sysinfo>), and last the statement of origin, credit
and disclaimer. In the main window: **Menu -> About SRS**, or the first tab of the **Tools** page.
The About tab and the classic About panel have a **Report a Problem...** button (4.2, [18.1](#181-reporting-a-problem-42)).
The licence in plain words: SRS is free software; you may use, study, change and share it under the GNU
General Public License version 3 or any later version (GPL-3.0-or-later), and it comes without any
warranty. That is the licence from SRS 3.0 on; SRS 2.7 and earlier releases were GPL-2.0-or-later.
Three files of SRS's GPU service `srs-burnerd` (`srs_burnerd.c`, `burnerd_req.c`, `burnerd_api.c`) are **GPL-3.0-only** - GPL version 3 only, not "or any later version" - because they are ported from PenguinBurner's daemon, whose own label (its `burnerd/Cargo.toml`) says GPL-3.0-only; so the program `srs-burnerd` as a whole can be shared under GPL version 3 only. They can become GPL-3.0-or-later like the rest of SRS if PenguinBurner's author confirms that licence for the daemon.
The full text is in the file `LICENSE`; the credits for the work of others are in `CREDITS.md`.
**Help** shows help text and the command-line qualifiers.
Their buttons: Linux, DNS Names, Lookup (data files), USB Dev, About, Help; the Lookup panel adds
Signature, SRS DLLs and ID Lookup.
Reference: [srs-items.md](SECTIONS/srs-items.md).

### 7.10 Every other item

Every other item opens in a window with **OK, Copy, Refresh, Menu, Help**.

## 8. The Menu

This is the classic view's Menu. Press **Menu** on the classic main window, press **Ctrl+M** in any
classic window, right-click the text of any panel and choose **SRS Menu**, or use **Menu ->
Classic Menu** in the main window. It has:

1. **Benchmarks & Stress** (a submenu): Stress & Burnin (CPU / GPU)..., Benchmark..., IPI Delay...,
   Latency..., SRS Pi..., Crypto Benchmark..., Prime Sieve..., Cache & Memory..., Storage
   Benchmark..., OS Latency..., CPU Compute..., Everyday Work..., Network Benchmark..., GPU
   Benchmark..., GPU Comparison (Vulkan, HIP, CUDA, OpenCL)... and SRS Burner (GPU Tuning)... (and SRS Burner: Power stages
   (VRM), expert... while the expert GPU pages are on); then **Device ID Lookup...**, **Find in
   Report...**, **The Big Top (Live GPU and System Activity)...**, **Explain an Error (Kernel and Service Logs)...** (3.1: opens the new main window on Problems and errors,
   [6.17](#617-problems-and-errors-31)), and **Classic view** (from the main window) or **Open the new main window** (when SRS
   started in the classic view). Every entry has its own underlined letter (Alt + letter).

   ![The classic Menu](images/classic-menu.png)

   *The classic Menu, opened with the Menu button on the classic main window.*

   ![The classic Menu, Benchmarks & Stress submenu](images/classic-bench-menu.png)

   *The Benchmarks & Stress submenu of the classic Menu.*

2. **Every item, grouped** (the same groups as the Section Reference):
   - Processors
   - Machine / BIOS / Memory
   - Sensors / Cooling / Power
   - Volumes / Drives
   - Network
   - Linux (SIV Windows items)
   - Graphics / Monitors / Audio
   - Buses / Devices
   - Tools
   - SRS (SIV items)

   Each entry shows the title and the item id in brackets, e.g. `Cache Levels [cache]`. Items for
   hardware most PCs lack are marked "(not present)"; Windows-only items are marked "(Windows-only)".
3. **Options** ([section 10](#10-options)).
4. **Save Report...**, **Save All Items...** ([section 13](#13-reports-and-exports)).
5. **Run as root (srs-root)...** ([section 5](#5-root-only-data-srs-root)).
6. **User Guide...**
7. **Exit.**

## 9. Tools

Nothing in this section ever starts by itself: not at launch, not from the menu, and not from a
saved report. You always press Start or Run, and **every benchmark asks before it starts**,
saying what it does, about how long it takes, how many CPU threads (or the GPU) it keeps busy and,
for SRS Pi, how much memory it needs. For GPU Burnin, the internet speed test and the heavy runs
of the CPU Benchmark, SRS Pi, Crypto and Prime Sieve (all CPU threads at once, SRS Pi from 8
million digits, Prime Sieve from 10 billion) **No** is the default answer, so pressing Enter does
not start them. On the command line the benchmarks ask the
same question (`Start now? [y/N]`); `--yes` starts them without asking, for scripts
([CLI reference](CLI-REFERENCE.md#load-and-benchmark-commands-make-the-cpu-busy)).

**What has and has not been tested.** I build and test SRS on one PC (a Ryzen 7 7800X3D with a
Radeon RX 9070 XT, on a wired connection), so anything that needs other hardware may have a bug or
two I haven't met yet. If you find one, please open an issue on
[GitHub](https://github.com/eugenesflanagin-spec/srs-sysinfo/issues) with your hardware and the
report SRS made, and I'll fix it. The release notes and the CHANGELOG (Known limits) say in detail
what was tried; in short, not tried on real hardware so far:

<!-- the list of untested areas: each benchmark adds its line; the GPU pass adds the GPU lines here -->
- GPU Benchmarks: Vulkan only on lavapipe (the Mesa software renderer, which runs on the CPU), with
  small sizes; ROCm/HIP, CUDA on NVIDIA and OpenCL only as far as loading their libraries and
  finding every function SRS needs - no HIP, NVIDIA CUDA or OpenCL work was run on a GPU. CUDA through
  ZLUDA: the GPU Compute comparison was run on the author's Radeon RX 9070 XT (2026-10-29), every CUDA
  row from the built-in kernels (PTX, new in 2.3) without NVRTC; only the cuBLAS FP64 row says "not
  available" (ZLUDA's cuBLAS has none). GPU Burnin's 2.4 matrix multiply ran on the author's RX 9070 XT
  with all four back ends, FP32, 0 errors: CUDA via ZLUDA about 17.2 TFLOPS, Vulkan 16.2, OpenCL 13.4,
  ROCm / HIP 13.0. The 2.6 GPU Compute comparison ran every back end on that card (2026-11-23, 10 s per
  test), every result checked. Untested:
  every other real GPU use (AMD, NVIDIA, Intel) and the temperature, power, clock and fan read-outs
  for NVIDIA and Intel. The built-in CUDA kernels were never run on NVIDIA hardware. The NVIDIA CUDA
  toolkit install (Options) was tested with fake package managers only, and its "not offered" case (a PC
  without an NVIDIA card) with made-up PCI lists only; the offer was not tried on a PC with an NVIDIA card.
- Memory Timings ([6.12](#612-memory-timings)): checked on one Ryzen 7 7800X3D with DDR5-6000 EXPO. The
  Ryzen 9000 PM table layout (clocks and SoC voltages) is not checked. **Intel memory timings are
  experimental**: no Intel PC was available, the decoding was checked with made-up register values only.
  The PMIC and embedded controller opt-ins were not checked on real hardware yet, nor the EBDA dump (the
  author's UEFI PC has no EBDA).
- ARM (aarch64) and 32-bit (i686) builds: compile-checked and, where noted, self-tested, not used day to day.
- OS Latency: run on Linux 7.x with the scx_lavd scheduler only; other schedulers (BORE, EEVDF) are
  recognised from the kernel's settings but were not run here.
- CPU Compute: the AVX-512 code has only run on a Zen 4 CPU (Ryzen 7000); the SSE2, AVX2 and plain C
  code was checked by forcing each one on that same CPU, not on older CPUs.
- Everyday Work: run with the compression libraries of one Arch Linux system (zlib-ng in zlib
  mode, zstd 1.5, lz4 1.10, xz 5.8); other versions should work but give different speeds. The
  CRC32C row that uses the CPU's own instruction is in the 64-bit x86 build only.
- Network: run on one wired Ethernet connection only; Wi-Fi, VPN and metered or mobile
  connections are untested. The internet speed test was run once on that connection, against
  Cloudflare, with sensible results (download several hundred Mbit/s, upload about 60 Mbit/s; the
  report showed no IP address, host name or MAC address). It uses Cloudflare's public speed test
  server, which is not a documented API and may change.
- The Big Top (2.5, [6.13](#613-the-big-top-live-pc-and-gpu-activity)): the GPU tabs were checked
  against amdgpu_top on the author's RX 9070 XT (list, device info, gpu_metrics, processes, SMI
  without counters); everything else on recorded test data only: NVIDIA cards (a stand-in library),
  Intel cards, other AMD generations (RX 5000-7000 PowerPlay tables, APUs), NPUs (XDNA), several
  cards in one PC, and the GRBM counters on real hardware. The Performance tab: Intel CPUs, NVIDIA
  cards, Wi-Fi details, HiDPI screens, remote and multi-seat sessions, desktops other than KDE Plasma
  for Startup Apps, and very many processes (over 2,000). The password (pkexec) path of the process
  actions, other users' processes, Disconnect and Start / Stop / Restart were not run for real. The
  tray meters were tried on a test tray, not yet on GNOME, XFCE or other trays, nor on HiDPI panels;
  the summon shortcut needs the real desktop and was not tried.
- IR Blaster (2.5, [6.15](#615-ir-blaster)): used for real with one dongle, an OCRUSTAR / ELKSMART
  `045c:0132` (plain protocol), and one TV: status, Test, Send, Repeat and Learn worked. The
  `045c:0184`, `045c:0195` and `045c:0134` models and the compressed (Huffman) protocol were checked
  against elksmart-comm's packets only, never on a real dongle.
- SRS Burner (GPU Tuning) (the read-only part, 2.6, [9.23](#923-srs-burner-gpu-tuning)) and `gpu-burn --json` / `--watch-kernel`
  ([9.18](#918-gpu-burnin)): built and tested on made-up system files, a stand-in for the GPU service,
  a software renderer, a fake GPU runtime and made-up kernel log lines. On a real card
  (Radeon RX 9070 XT) `gpu-tune status` was read and matched what LACT shows, and `gpu-burn --json
  --watch-kernel` passed one run; the watch has never seen a real GPU reset. NVIDIA,
  Intel, older AMD cards and laptops with two cards are untested.
- SRS's GPU service `srs-burnerd` (3.0, [9.23](#923-srs-burner-gpu-tuning)): tested only as
  its test build, on made-up system files and a made-up amdgpu driver that records every write, with its socket
  in a scratch folder, as a normal user, and against Tux Burner's service on the same requests. SRS Burner's
  **Try a setting** page and `burner agree / apply / restore` (3.0) were tested the same way, on a made-up card,
  against a stand-in service that records every request and the service's test build. **On a real card only once:**
  on the author's Radeon RX 9070 XT (LACT running, *Test anyway*), one manual change with **Try a setting** was set
  correctly, and the author checked the value in LACT; GPU Compute ran on that card on all 5 back ends. Apart from
  that one change, the GPU service has **not been used on a real PC**: the searches, the start-up profile, the fan
  controls, *Apply through LACT* and NVIDIA cards were **not tried on a real graphics card**.
- SRS Burner's **Find a safe undervolt** (`burner search undervolt`, 3.0): tested only on a made-up card, with a
  stand-in for GPU Burnin and one short run of the real GPU Burnin on a software renderer; it has **never searched
  a real graphics card**.
- SRS Burner's **Find a safe overclock** and **Find best efficiency** (`burner search overclock`, `burner search
  efficiency`, 3.0): tested only on a made-up card with a stand-in for GPU Burnin that reports made-up speeds and
  power draws. The real GPU Burnin was not run in these searches, and they have **never searched a real graphics
  card**. Whether real speed readings are steady enough for the 2 % speed rule is still to be checked. Also still
  to be checked on a real card: the power draw it reports under load, and how it behaves at and above +500 MHz.
- SRS Burner's **Find best VRAM speed** (`burner search vram`, 3.0): tested only on a made-up card with a stand-in for
  GPU Burnin that reports made-up bandwidths (also "no wrong values but falling bandwidth", which it judges a
  failure); it has **never searched a real graphics card**. GPU Burnin's **VRAM pattern** load (`gpu-burn --load
  vram`) ran only on a software renderer (lavapipe, 32 MiB of the PC's memory): two clean runs and one with three
  wrong values put in on purpose, which it found. Those runs were made before the latest changes: the stop at the
  first wrong value, the closing check and the first fill one part at a time have run only in a test that stands in
  for the GPU in the PC's memory, not yet on lavapipe or a real card. Still to be checked on a real card: how much
  video memory it fills and how long a pass takes, how much the bandwidth readings spread at one memory clock (not
  measured yet), whether they are steady enough for a 25 MHz step to show (if not, the search ends early, never
  late), how far a real card's memory clock really goes, what the desktop and other programs do while most of the
  free video memory is taken, whether the driver's free-memory figure is right on a real card, the memory error
  counters on a card that has them, and the stop at the memory's own temperature.
- SRS Burner on **NVIDIA cards** (3.0, [9.23](#923-srs-burner-gpu-tuning)): **untested - never run on any NVIDIA
  card.** The service, the command line and the page were tested only against a stand-in for NVIDIA's NVML and
  NVAPI libraries; the unit's NVIDIA drop-in was only parsed, never run, and `CAP_SYS_ADMIN` was never used. If you
  have an NVIDIA card, please report what you see.
- **NVIDIA's real libraries** (3.0): NVIDIA's own `libnvidia-ml`, `libcuda`, `libnvrtc` and `libcublas` were never
  loaded (only made-up stand-ins), and no real NVIDIA PC was used. The rule that SRS loads NVIDIA's CUDA libraries
  only on a PC with an NVIDIA card, and how it finds ZLUDA's CUDA library (LD_LIBRARY_PATH, /etc/ld.so.conf and the
  system folders), were tried on made-up folders and a made-up PCI list only: if SRS no longer finds ZLUDA on your
  PC, please report it.
- **GPU Burnin's 3.0 checks** ([9.18](#918-gpu-burnin)): the VRAM load's 512 MiB floor and its "only part tested"
  note, and the stop when a temperature sensor stops answering, ran only with made-up sensors and a stand-in for the
  GPU, not on a real card.
- **LACT and CoolerControl in real use** (3.0): a real LACT importing an entry SRS saved for it (*Save for LACT*;
  what LACT does with it was read in LACT 0.10.1's source, not tried), and SRS's fan and LACT rules beside a real
  LACT or CoolerControl, were not tried.
- **Core Cycler** (3.2, [9.24](#924-core-cycler)): the automated tests use made-up cores (2 cores x 2 threads) with
  made-up kernel logs and 1 second per load. On real hardware: Quick runs (one thread per core, all six loads) on a
  Ryzen 7 7800X3D, all 8 cores passed with 0 machine-check errors; Standard, Overnight and Custom runs, the other
  thread choices, a real failing core, a real machine-check error and a real crash with Resume were not tried. The
  core numbering against the BIOS's list on CPUs with two CCDs or disabled cores, and Intel CPUs, are untested. Its
  CO read (3.2): the automated tests run against a made-up ryzen_smu driver; on real hardware it was checked on a
  Ryzen 7 7800X3D (Zen 4 Raphael, one CCD) on 2026-12-05 against two real values - it read -25 while -25 was applied
  (by a boot-time SMU tool) and -10 after the BIOS was set to -10 (raw words 0xFFFFFFE7 / 0xFFFFFFF6). Both were
  all-core values, so a per-core setting was not tried. It is read only on Zen 4 Raphael; every other family shows
  "CO: not read on this CPU yet".
- **Memory Test** (4.0, [9.26](#926-memory-test)): the automated tests use small made-up areas (16 to 256 MB), made-up
  kernel logs and a fault layer that works only in SRS's own test mode, and 1 to a few seconds per step. On real hardware
  (a Ryzen 7 7800X3D, DDR5-6000, 2026-12-07): Quick, Light and Standard each ran once on auto-sized memory (13.5, 15.8 and
  17.0 GB, all locked) and ended PASS with 0 errors. **Not tried:** a real memory error, a real ECC (EDAC) report, a real
  crash with Resume, a TestMem5 profile, the Heavy and Extreme profiles and a second PC; the base amount of work of each
  test was calibrated on that one PC, and Heavy's and Extreme's times are estimates.
- **CPU Tuning** (4.0, [9.27](#927-cpu-tuning)): the automated tests use a made-up CPU, ryzen_smu driver, MSRs, EC and
  kernel log, and 1 second per check step. Checked on a real Ryzen 7 7800X3D (reads 2026-12-06 on a busy PC; the author's BIOS answers and Boost by
  core count 2026-12-07): the MSRs on all 16 threads, the memory controller's timings and clocks, the voltages, FCLK / UCLK /
  MCLK, the read-only EC reader (loaded, read and unloaded), the power, current and temperature limits and values, the
  Tctl-like index, the clock basis, and all four CPU checks (Boost by core count first, then Clock stretch & frequency, V/F
  picture and Efficiency, 0 machine-check errors). Its **live changes** on the same PC: a core's CO one step toward 0 and
  back and several cores' CO set by hand; PPT, TDC, EDC and Tctl each one step lower and back; boost off and on; one core's
  highest clock 100 MHz lower and back; a one-step profile with `cpu-tune profile` (save, compare, apply); Check this CO;
  each read back, the start values back when the session ended (details in [9.27.8](#9278-the-cpu-agreement-and-limits)).
  Not yet: the EPP (the `performance` governor locks it), raising a limit, the Profiles tab and Back to BIOS values in the
  window, the automatic returns after a hung window, a stopped or removed service, a crash or a kexec, the SoC VDDP voltage
  (the BIOS says Auto, so there is no number to compare with), per-core power and C0, Intel CPUs and other AMD families,
  and the `ec_sys` and MSR paths on a systemd older than 253.
- **Installing and removing the packages** (3.0): the removal steps that switch SRS's GPU service off and delete its
  list of allowed users were tried with copies of the hooks on made-up folders, not on a real system.

**Things to know about the GPU tests:**

- A back end that is not installed shows as "not installed" with a one-line hint (for example
  "install ROCm"); the others still run.
- If your CUDA library is really ZLUDA (CUDA calls translated to an AMD GPU), the column is
  labelled "CUDA (ZLUDA)".
- **Which CUDA libraries SRS loads (3.0).** The CUDA back end uses three libraries: the driver
  library `libcuda`, the runtime compiler `libnvrtc` (only a fallback) and the matrix library
  `libcublas`. On a PC **without an NVIDIA graphics card** SRS never loads NVIDIA's own copies of
  them (they can be installed next to ZLUDA, for example by `nvidia-utils` or the CUDA toolkit): it
  first finds the file each name stands for and loads it, by its full path, only when it is
  ZLUDA's (a ZLUDA copy in a later folder is found past an NVIDIA one). NVIDIA's are then simply not
  used: CUDA shows "not loaded - no NVIDIA graphics card, and NVIDIA's own libcuda is used only for
  one (ZLUDA's on any PC); found: ...", or, when only NVIDIA's NVRTC or
  cuBLAS is in the way, that row says "no NVRTC" / "not available". Opening GPU Burnin or the GPU
  Compute comparison only **looks** for the files; ZLUDA's `libcuda` is loaded when CUDA is used
  (the device list after your Yes, a run, `gpu-burn --list`). With an NVIDIA card in the PC the
  libraries load as before. Only a card that uses NVIDIA's own driver (`nvidia`) counts; one passed
  to a virtual machine (`vfio-pci`) or on `nouveau` does not. (This rule was tested with made-up libraries and a made-up PCI list;
  on a real NVIDIA PC it was not checked.)
- **NVIDIA's Vulkan and OpenCL drivers (3.0).** Without such an NVIDIA card SRS tells the Vulkan
  loader to skip NVIDIA's Vulkan driver (`VK_LOADER_DRIVERS_DISABLE=*nvidia*`, for SRS and the programs
  it starts; not when you set one of the loader's driver variables yourself), so a Vulkan run never
  maps NVIDIA's libraries there. **Known limit:** the OpenCL loader is not filtered - on an AMD PC with
  `nvidia-utils` installed (its `nvidia.icd`), an OpenCL run of GPU Burnin or the GPU Compute
  comparison lets the OpenCL loader map NVIDIA's OpenCL library too (it finds no NVIDIA device and
  is not used). Without `nvidia-utils` (the usual AMD set-up) nothing NVIDIA is there to load.
- Every OpenCL driver is its own column, for example "OpenCL (ROCm)" and "OpenCL (Rusticl)" on the
  same GPU; CPU drivers (PoCL) are marked CPU.
- Speeds are only comparable between matching SRS builds and the same GPU driver / runtime versions.
- GPU Burnin ends by itself on a driver error, a GPU that stops answering, a piece of work that
  takes far too long, or a temperature at the limit (default 100 °C). It never changes clocks,
  voltages or fans. It asks before it starts.
- Opening a GPU window's list of GPUs, or pressing Run, reads the list of GPUs through Vulkan, the
  way `vulkaninfo` does: the GPUs are named, but no work is sent to them until you answer Yes.
  ROCm / HIP, CUDA and OpenCL are started only after Yes.


### 9.0 Use at your own risk

Stress tests and benchmarks push the processor, the graphics card, the memory, the drives and the
power supply to their limits. That can bring out faults and cause crashes, freezes, lost or damaged
data, or overheating - more so with an overclock or undervolt. Save your work and close other
programs first.

SRS is provided as is, **without any warranty**, as its licence (the GNU General Public License)
says. The authors are not responsible for any damage, data loss or other harm that comes from using
these tools. This is a plain-English summary, not legal advice; the licence text is what counts.

- **The first time** you press Start or Run in any stress test or benchmark (new main window or
  Classic View), SRS shows these terms with **I Agree** and **I Disagree**. I Agree is remembered
  (`Accepted Load Test Terms=1` in `SRSDEF.ini`). I Disagree starts nothing, and every Start / Run
  asks again until you agree.
- A short notice with a **Terms...** link sits under every stress test and benchmark's controls.
- **Menu > Options > Load test terms (warranty)...** shows them again; I Disagree there withdraws an
  earlier agreement.
- **Command line:** the start question (`Start now (and agree)? [y/N]`) and `--help` of every load
  command carry the same notice. `--yes` starts without asking and counts as agreeing; `burn`, (3.2) `cycle`
  and (4.0) `memtest` start at once and print the notice (`memtest` asks only when it has a warning, a Resume
  included, or another benchmark holds the lock).
- **The SLC cache size test (4.2, Storage)** is a real write of tens of GB to one drive: a little SSD
  wear. It keeps 5 % of the file system free (20-50 GB), writes at most 512 GB, always asks first and
  leaves no file behind ([9.12](#912-storage)).

**Tools as tabs (new main window, 2.3.1).** On the **Benchmarks & Stress** page every tool is a tab
of its own - Stress & Burnin, SRS Burner (GPU Tuning), (3.2) Core Cycler, (4.0) CO Search and Memory Test, CPU Benchmarks, Cache & Memory, Storage, OS latency, CPU compute,
Everyday work, Network, GPU Benchmark, GPU Compare, SRS Pi, Crypto, Prime Sieve, IPI delay and
Memory latency - with its controls and live results in the page itself, no pop-up window. The small
sections at the top of the page (one line each) jump to a tool's tab. The controls are compact and
scroll sideways in a narrow window, so the results get most of the height. Only one test runs at a
time. Leaving a tab, the page or the window while a test runs asks: **Stop it** or **Keep running**
(and stay). Classic View keeps every tool in its own window.

**One load at a time (2.5).** Two loads at once skew each other's results, so while any benchmark,
Stress & Burnin or (3.2) the Core Cycler runs, the **Run** / **Start** (and **Run All**) button of every other page is greyed;
its tooltip names the running test ("Crypto Benchmark is running - wait for it or press Stop on its
page"). Browsing the other pages, The Big Top, reports and the tools that put no load on the PC stay
usable. Across programs SRS keeps a small lock file with the process number and the test:
`$XDG_RUNTIME_DIR/srs/bench.lock`, or `~/.cache/srs/bench.lock` when there is no runtime folder - never
in `/tmp`, only in a folder that belongs to you and that others cannot write, and never through a
symbolic link. When another SRS window or a `sysreport-search` benchmark is already running one,
Start asks "Another SRS benchmark (Crypto, PID n) is running - start anyway?" (No is the default). The
command line refuses without a terminal (exit code 2) and asks in one; `--yes` warns and starts. A
lock left by a program that is gone is ignored.

**Stop and Run All (2.5).** Every page that runs something has **Stop** (Alt+T): it stops at the next
measurement (CPU Benchmark: the next CPU or set of CPUs, IPI Delay: the next pair of CPUs, Latency: the
next block size, Crypto: the next measurement), the status says "Stopping..." and then "Stopped",
and what was measured so far is shown and marked as stopped (IPI Delay keeps the last full result:
half a matrix is not a result; a stopped Crypto run shows "-" for the cells it never measured, and a
stopped CPU Benchmark's total reads "Total (partial)"). Pages with tests to tick have **Run All**: Everyday Work ticks every
test group and compression library, the GPU Compute comparison every installed back end, then runs
(asking first, as Run does).

**All Cores (Max) (2.5).** A toggle button beside **Threads** on SRS Pi, Prime Sieve, CPU Compute,
Everyday Work, Cache & Memory and Crypto, and beside Select / Deselect All on Stress & Burnin (its
CPU list). Pressed (shown in your theme's selection colour), the next run uses **every logical CPU**:
Threads goes to the number of CPUs and is greyed, "1 thread only" is unticked and greyed (CPU
Compute, Everyday Work), and on Stress & Burnin every CPU is ticked. Let it go and the values the page
had before come back. It never changes a saved setting. Key: **Alt+X**. The CPU Benchmarks
(Dhrystone / Whetstone), IPI Delay, Latency, OS Latency, Storage and Network pages have no All Cores.
On the pages with a "1 thread" and a threads column - **Crypto**, **CPU Compute** and **Everyday
Work** - All Cores runs **only the all-threads pass**: the 1-thread cells say "skipped" (grey), the
result says "1-thread pass skipped (All Cores)", the run takes about half the time, and Benchmark
History stores "-" (not 0) for the 1-thread values with `all-threads-only` and `1-THREAD-SKIPPED`, so a
skipped value is never read as a result. SRS Pi, Prime Sieve and Cache & Memory have no separate
1-thread pass, so nothing changes there. Command line: `--all-threads-only` on `crypto`, `compute`
and `work`.

### 9.1 Stress & Burnin (CPU and GPU)

**In plain words:** one place to make the processor, the graphics card or both work at 100% so you
can see whether the PC stays stable and how hot it gets. Use it after building a PC, changing
cooling, or changing BIOS or GPU settings such as overclocks, undervolts (Curve Optimizer) or power
limits. Since 2.3.1 this one window replaces the separate CPU Burnin, CPU Stress and GPU Burnin
windows. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so. A green verdict then reads "... with the live CPU settings".

![Stress & Burnin tab](images/stress-burnin.png)

Open: the **Benchmarks & Stress** page -> the **Stress & Burnin** tab (or its section at the top of
the page), the menu entry "SRS Stress & Burnin", the tray menu, or in the classic view Processors ->
CPU Burnin / CPU Stress and Menu -> Benchmarks & Stress -> Stress & Burnin (CPU / GPU)... The old
entries still work: "CPU Burnin" opens it set to **Timed**, "CPU Stress" to **Until Stop**, "GPU
Burnin" with only the GPU ticked. In the new main window it is a tab of the page; Classic View
keeps it as its own window.

**Before the first run SRS asks once** whether you agree to use its stress tests and benchmarks at
your own risk ([9.0](#90-use-at-your-own-risk)). Until you click **I Agree**, Start asks again and
nothing starts.

The three parts, top to bottom:

| Control | Meaning | Default |
|---|---|---|
| **CPU load** | Make the ticked CPUs 100% busy. Untick it to test only the graphics card. | on |
| **Timed (burn / cool, Pass or Fail)** | CPU Burnin: run for the **Burn Time**, rest for the **Cool Time**, repeat for the **Cycles**, then Pass or Fail. | on |
| **Until Stop** | CPU Stress: keep the CPUs busy until you press Stop (safety cap 750 hours). | off |
| **Burn Time** + **Hours** | How long each burn lasts (minutes, or hours when Hours is ticked). | 15 minutes |
| **Cool Time** (s) / **Cycles** | Rest between burns, and how many burn + cool rounds. | 60 s / 1 |
| **CPU temperature limit C** | The run stops at once if the hottest CPU sensor reaches this. 50-110; over 100 asks once ([below](#stop-limits-over-100-c)). Remembered. | 90 C |
| **Same CPU** / **Swap CPU (affinity test)** | Workers stay on their CPU and give a score each, or move between CPUs to check the system places them correctly. | Same CPU |
| **CPU load** (2.7) | What each worker runs: **Whetstone**, **Matrix multiply**, **SHA-256** or **Square root** ([below](#cpu-loads-and-side-loads)). Remembered. | Whetstone |
| **GPU Burnin (built-in)** | Load the graphics card too, with SRS's own GPU Burnin ([9.18](#918-gpu-burnin)): large matrix multiplications that count every wrong result. | off |
| **Time (min)** | How long the GPU part runs, from Start. It always ends with the CPU run at the latest. | 15 |
| **Sync to CPU stress time** / **Sync to CPU burn time** | Run the GPU exactly as long as the CPU load: with Until Stop until you press Stop; with Timed during each burn phase, pausing while the CPUs cool. The Time box is greyed while it is ticked. | on |
| **GPU options** (folded) | Back end (Auto = Vulkan, ROCm / HIP, CUDA, OpenCL), which GPU (the first, all, or one from the list), FP32 / FP64, and the GPU temperature limit (50-110, default 100 C). Closed by default; SRS remembers whether you opened it. Even closed, its line shows what it holds, e.g. "GPU options: Auto (Vulkan), FP32, stop at 100 °C" (2.4), so the GPU's own limit is never hidden. | Auto, first GPU, FP32, 100 C |
| **Custom GPU command** | Instead of the built-in GPU Burnin, run your own GPU stress program (for example `gpu-burn-rocm 600`). SRS checks the program exists first. It pauses in each cool phase and stops with the run. Ticking it unticks GPU Burnin and the other way round. | empty |
| **Memory, sync and disk loads** (2.7, folded) | **Memory workers** x **MB**, **Sync workers**, **Disk write workers** x **MB** and the folder for the files ([below](#cpu-loads-and-side-loads)). All 0 = off. They run beside the CPU and GPU loads, or on their own. Remembered. | 0, 256 MB, 0, 0, 1024 MB, `~/.cache/srs` |
| **CPU-0 ... CPU-n**, **Select All / Deselect All**, **All Cores (Max)** | Which logical CPUs get a worker. All Cores (Max) (Alt+X, 2.5) ticks every CPU for this run and gives your own choice back when you let it go ([9.0](#90-use-at-your-own-risk)). | all |
| **Start / Stop** | Start (asks first) / stop everything at once. | |

The built-in GPU Burnin runs as its own small process (`srs-gui --gpu-burn-child`): if a GPU driver
hangs, the SRS window stays usable, Stop still works, and the GPU part ends when SRS ends. Its own
messages go to `~/.cache/srs/gpu-load.log`, its result to `~/.cache/srs/bench-gpuburn.txt`.

What you see while it runs, all in the results area under the controls:

- **Status** (Idle / Burning / Cooling / Pass / Fail / Stopped), **Elapsed**, **Remaining**.
- **Current, Overall Average, Rolling Average, Maximum** for CPU Load, CPU Frequency, Hottest Core
  Temp, Hottest SIO (motherboard) Sensor Temp, GPU Load, GPU Temp and GPU Frequency.
- The **GPU** line: GPU Burnin (built-in) running / finished / stopped / could not start, or the
  custom command's state (exit code, not found, killed).
- With GPU Burnin: its live page - per GPU the errors found, GFLOPS now and on average, edge /
  hotspot / memory temperature, power, clock and fan; when it ends, its full result.
- The **CPU Load** line: which load runs and its code path (for example "Matrix multiply (AVX-512),
  results checked: 0 wrong"), and one line for each side load that runs (**Memory Load**, **Sync
  Load**, **Disk Write Load**) with what it has done so far.
- A table per worker thread (CPU, where it runs now, user / kernel time, clock, the load's score -
  Whetstone in MWIPS, Matrix multiply in GFLOPS, SHA-256 in MB/s, Square root in millions per second
  - and **Affinity** ok / FAIL, or how many wrong results that thread found) and a graph: green CPU
  load %, red hottest core C, orange board sensor C, blue GPU C.

How to read the result:

- **Pass** - the run finished, no worker failed, no temperature limit was reached, and GPU Burnin
  (when it ran) found no compute errors.
- **Fail** - a CPU worker failed (affinity error), a checked CPU load got a wrong result, the memory
  load read back a wrong value, a temperature limit was hit, GPU Burnin found compute errors, or GPU
  Burnin ended early on a safety rule (GPU temperature, driver error, a GPU that stopped answering). A temperature stop means the cooling cannot keep up at this load. A
  worker failure, wrong GPU results, or a crash or freeze during the run point to instability
  (overclock, undervolt or memory settings too aggressive).
- Compare the scores per CPU: a CPU far below the others may be throttling or busy.

#### CPU loads and side loads

**In plain words:** since 2.7 you can choose *what* the CPU workers run, and add loads on the memory
and the disk. The ideas come from s-tui's stress options (and the `stress` tool it uses); SRS has its
own code for them, and most of them check their own results, so they can catch an unstable PC, not
just heat it up.

**CPU load** - what each worker thread runs:

| Load | What it does | Checks its results | Score |
|---|---|---|---|
| **Whetstone** | The classic floating-point benchmark (as before 2.7). | no | MWIPS |
| **Matrix multiply** | Multiplies two 288 x 288 matrices of double-precision numbers, over and over, with the widest vector units the CPU has (AVX-512 or AVX2, with multiply-add (FMA), or SSE2). The inputs are chosen so every answer is exact. | yes, every element | GFLOPS |
| **SHA-256** | Hashes a 64 KB block, with the CPU's SHA instructions when it has them (integer units). | yes, every digest | MB/s |
| **Square root** | Square roots of whole-number squares (the classic `stress -c` load). | yes, every result | millions per second |

Which one to use:

- **Matrix multiply** is the hottest and draws the most power. Use it to test a Curve Optimizer /
  undervolt or an overclock: a wrong result is the first sign of an unstable setting, often long
  before a crash. It is also the one most likely to reach the temperature limit.
- **SHA-256** and **Square root** are lighter and test other parts of the core (integer units, the
  square-root unit). A PC that passes Matrix multiply can still fail these, and the other way round.
- **Whetstone** gives the per-CPU scores of earlier versions, to compare with old runs.

**Side loads** (in the folded **Memory, sync and disk loads** line) - extra threads, not tied to a
CPU, that follow the burn / cool phases with the CPU load and stop with it (the CPU load stops at once; a disk or
sync worker first finishes the write or flush it is in, a moment on a fast SSD, longer on a slow drive):

- **Memory workers x MB** - each worker writes its own block of memory with a pattern that changes
  every pass, then reads it all back and checks it. A wrong value fails the run (the memory, or its
  settings such as EXPO / XMP timings, is not stable). All workers together may use at most 75 % of
  the free memory; SRS refuses to start above that. Use blocks bigger than the CPU's cache (256 MB or
  more) so the data really goes to the RAM. This is a single-pattern side load, not a memory test: for a
  thorough memory check use the **Memory Test** ([9.26](#926-memory-test)); `sysreport-search burn --help` says so too
  ("For a thorough memory check use Memory Test.").
- **Sync workers** - each rewrites 64 KB of a file and flushes it to the disk, over and over: a load
  on the file system's journal and the drive's cache flushes (like `stress -i`).
- **Disk write workers x MB** - each writes a file of that size over and over, with data that cannot
  be compressed, flushed to the disk every 16 MB (like `stress --hdd`). It needs that much free space
  plus 1 GB. **An SSD wears with every write:** a fast NVMe drive can take 1-2 TB in 15 minutes, a noticeable share of its rated life, so run the disk load briefly, or on a drive you do not mind wearing out. A folder in `/tmp` (memory on most systems) fills the RAM instead of testing a drive, and there is no drive-temperature cutoff.
- **in folder** - where the sync and disk files go, so you can pick the drive to test (default
  `~/.cache/srs`). The files have no name in the folder and are gone when the run ends, even if SRS
  is killed.

The side loads can run on their own: untick **CPU load** (and the GPU parts) and set a memory, sync
or disk load. **Timed** (Burn Time, Cool Time, Cycles) and **Until Stop** work for them as for the CPU
load. On the command line: `burn --load matmul`,
`--memory 2 --memory-mb 512`, `--sync 1`, `--disk 1 --disk-mb 2048 --disk-dir /mnt/data`, and
`--cpus none` for the side loads alone ([CLI reference](CLI-REFERENCE.md)).

Leaving the tab, the page or the window while a run is on asks whether to **Stop it** or **Keep
running** (and stay); closing the tab or the classic window stops it.

#### Stop limits over 100 C

**In plain words:** the stop limits are a safety net: the run stops when the CPU or the GPU gets that
hot. Since 2.4 both can be set up to 110 °C, for people who know their chips run hot by design (many
Ryzen CPUs hold about 89-95 °C under full load; AMD graphics cards' hotspot can reach 100-110 °C) and
want the test to keep going there.

- The first time you set either limit above 100, SRS asks once: **Stop limits over 100 °C: at your own
  risk**. Above 100 °C many processors and graphics cards are already at or near their own maximum
  (often 89-110 °C): the chip then slows itself down, and with poor cooling, worn thermal paste or an
  overclock a fault becomes more likely. The chip's own protection stays on; the burn-in never changes
  clocks, voltages or fans.
- **Yes, I accept the risk** is remembered for both limits (`Accepted High Temperature Limits=1` in
  `SRSDEF.ini`). **No** (the default) puts both limits back to 100.
- A limit over 100 in `SRSDEF.ini` without that yes is read as 100.
- Command line: `burn` and `gpu-burn` take `--limit` 50-100, and 101-110 only together with
  `--accept-high-limit` ([CLI reference](CLI-REFERENCE.md)).

**Saved results.** Every run that ends (Pass, Fail or Stopped) is saved to its own file,
`~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt` (the date and time it ended), the same text as **Copy**.
To compare two runs: `diff ~/.cache/srs/burnin-20261025-101500.txt ~/.cache/srs/burnin-20261025-113000.txt`
or open both in `meld`. SRS never deletes these files.

Full details of every column: [tools.md](SECTIONS/tools.md).

### 9.2 Benchmark (Dhrystone and Whetstone)

**In plain words:** two classic, small CPU tests. **Dhrystone** measures whole-number (integer)
work and reports **DMIPS** (Dhrystone millions of instructions per second). **Whetstone** measures
decimal (floating-point) work and reports **MWIPS** (millions of Whetstone instructions per second).
Higher is better. They are good for comparing the same PC before and after a change, less good for
comparing very different CPUs. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

![Benchmark window](images/benchmark.png)

Open: the **Benchmarks & Stress** page -> **Benchmark...**, the menu entry "SRS Benchmark", or in
the classic view Processors -> Benchmark or Menu -> Benchmarks & Stress. The page's **CPU Benchmarks** tab shows
the last results.

Controls: **Mode**, **Seconds per measurement** (0.1-60, default 1), **Run** (asks first: the
mode, about how long it takes and how many CPU threads are busy; for the modes that load many
threads at once - `ac`, `pc`, `lc` - **No** is the default answer), **Stop** (2.5: at the next CPU or
set of CPUs; the CPUs measured so far are shown, marked stopped). Command line:
`sysreport-search bench ac` (asks first; `--yes` starts at once).

**Run on** (4.3; only on AMD CPUs with two CCDs, such as a Ryzen 9 7950X3D, 9950X3D or 9950X): **whole CPU**
(the default) or **CCD 0** / **CCD 1** - the group of cores that shares one L3 cache; on X3D chips the CCD with the
stacked cache is marked "(V-Cache)", so you can compare the cache-rich CCD with the faster one. On one CCD the benchmark
runs only on that CCD's CPU threads (at most that many threads), and each of its threads is kept on one of them while it
runs; nothing else on the PC is moved or changed. The result says "Ran on: CCD 0 (V-Cache)", and Benchmark History
records `ccd=0` at the end of the settings. A CCD run is compared (vs last, vs best) only with earlier runs on the
same CCD - never with a whole-CPU run or the other CCD. On one CCD the question before the run counts that CCD's CPU threads ("on 8 CPU threads of CCD 1"). The page remembers the choice (SRSDEF.ini "Benchmark Run On"). On a CPU
with one CCD (for example a Ryzen 7 7800X3D), on Ryzen 1000 to 3000, on Threadripper and EPYC, and on Intel or Arm CPUs
the choice is not shown, and the benchmark always runs on the whole CPU: Run on is for AMD CPUs with two CCDs from the
Ryzen 5000 series on. SRS tells the CCDs apart by the CPU's L3 caches, which is right from Ryzen 5000 on; on Ryzen 1000
to 3000 one CCD can hold two L3 caches, so there SRS cannot tell the CCDs apart. One kind of chip is still mislabelled:
a Strix Point laptop chip (Ryzen AI 300: one CCD whose cores have two separate L3 caches) is offered "CCD 0" / "CCD 1"
too: the benchmark then runs on the cores of one L3 cache, which works, but the labels say CCD. Runs from before 4.3 are never
compared with a CCD run, so its first comparison appears with the second run on that CCD. If the chosen CCD cannot be used when you press Run (SRS may not use its
CPU threads: `taskset` or a cgroup keeps it off them), nothing starts and the status line says why ("Not started: ...").
Command line: `--run-on all|ccd0|ccd1` ([CLI reference](CLI-REFERENCE.md#run-on-one-ccd---run-on)). Untested on the
author's PC (one CCD; tested on made-up two-CCD CPUs): reports are welcome.

The modes, as in SIV:

| Mode | What runs |
|---|---|
| `ac` | All CPUs concurrently: Dhrystone then Whetstone on every logical CPU at once. |
| `as` | All CPUs sequentially: one logical CPU at a time. |
| `dd` | Per core D+D then W+W: both SMT threads of a core run Dhrystone, then both run Whetstone. |
| `dw` | Per core D+W then W+D: one thread runs Dhrystone while its sibling runs Whetstone, then swap. |
| `ec` / `ep` | Efficiency cores concurrently / one at a time (hybrid CPUs). |
| `lc` / `lp` | Logical (SMT sibling) threads concurrently / one at a time. |
| `pc` / `pp` | Performance (physical) cores concurrently (one thread per core) / one at a time. |

The window lists the last result of every mode. Results are kept between sessions.

Since 2.5 the ten "Benchmark: *mode*" items (`benchmark-ac` ... `benchmark-pp`) are no longer
listed in the window (tabs, Classic menus, search): they only showed the last result of one mode and
pointed here. Pick the mode in this tab's **Mode** list instead; it shows the last result of every
mode. `sysreport-search` and saved reports still have the ten items.

### 9.2.1 What hyperthreading (SMT) really does - a worked example

**In plain words:** most modern CPUs run two "threads" on every core. AMD calls this SMT
(simultaneous multithreading), Intel calls it Hyper-Threading. Linux shows each thread as its own
CPU, so an 8-core CPU appears as 16 CPUs. The two threads of a core are **not** two cores: they
share the same core and take turns using its parts. The benchmark modes let you see exactly what
that sharing is worth. This page walks through one real set of results.

**The PC.** One Ryzen 7 7800X3D: 8 cores, 16 threads. Linux numbers its threads so that CPU-0 to
CPU-7 are the first thread of cores 0 to 7, and CPU-8 to CPU-15 are the second thread of the same
cores (CPU-0 and CPU-8 share core 0, CPU-1 and CPU-9 share core 1, and so on). Your PC may number
them differently; the benchmark uses Linux's own list of which threads share a core.

> These numbers are one PC's example, measured on one day. Your CPU, cooling, BIOS settings and
> kernel will give different numbers. Some modes ran 5 seconds per measurement and some 20, and
> differences of 1-2 % between runs are normal noise. What carries over to other PCs is the
> **pattern**, not the exact scores.

**The results** (Total of each mode; higher is better):

| Mode | What ran | Threads busy at once | Dhrystone (DMIPS) | Whetstone (MWIPS) |
|---|---|---|---|---|
| `pp` | first thread of each core, one core at a time | 1 | 1,018,068 | 119,397 |
| `lp` | second thread of each core, one at a time | 1 | 1,012,772 | 118,632 |
| `pc` | first thread of all 8 cores at once | 8 | 971,275 | 112,851 |
| `lc` | second thread of all 8 cores at once | 8 | 967,107 | 112,073 |
| `ac` | all 16 threads at once | 16 | 1,611,893 | 197,840 |
| `dd` | both threads of one core run the same test, one core at a time | 2 | 1,772,110 | 214,340 |
| `dw` | one thread runs Dhrystone while its partner runs Whetstone, one core at a time | 2 | 1,899,990 | 227,781 |

What the numbers show, step by step:

1. **The "physical" and the "logical" thread are equally fast.** `pp` and `lp` differ by about
   0.5 %, and `pc` and `lc` by less than 1 %. That is noise. When a thread has a core to itself,
   it does not matter whether Linux calls it the first or the second thread of that core: it is
   the same core. There is no "real" core and "fake" core.

2. **Loading every core at once costs a few percent.** `pc` (8 cores busy) is about 5 % below
   `pp` (one core busy at a time): Dhrystone -4.6 %, Whetstone -5.5 %. That is not SMT at all. It
   is boost: a CPU runs its highest clock when only one or two cores are busy, and drops the clock a
   little when all of them are, to stay inside its power and temperature limits.

3. **The second thread adds a lot of work.** `ac` (all 16 threads) against `pc` (one thread per
   core, same 8 cores): **+66 % Dhrystone, +75 % Whetstone**. So a second thread did not double
   the work, but it added two thirds or more. Each thread in `ac` kept about 83 % (Dhrystone) and
   88 % (Whetstone) of the speed it had with the core to itself. This happens because one thread
   alone rarely keeps every part of a core busy; the second thread fills the gaps.

4. **The same gain shows on a single core.** `dd` (both threads of one core, one core at a time)
   against `pp` (one thread, one core at a time): **+74 % Dhrystone, +80 % Whetstone**. This is a
   little more than in step 3 because only one core is busy, so it keeps its highest boost clock
   (`dd` is about 10 % above `ac` for that reason).

5. **Mixed work shares a core better than identical work.** `dw` against `dd`: **+7 % Dhrystone,
   +6 % Whetstone**. In `dd` both threads want the same parts of the core (both doing whole-number
   work, then both doing decimal work). In `dw` one thread does whole-number (integer) work while
   its partner does decimal (floating-point) work. Those use mostly different parts of the core, so
   they get in each other's way less: each thread kept about 93-95 % of its solo speed.

6. **One core scores a little lower than the rest.** In the `pp`, `pc`, `ac` and `dd` runs, core 1
   (CPU-1, and its partner CPU-9) was the slowest, a few percent below the others. On this PC that
   core handles most of the hardware interrupts (network, disk and USB events), and every interrupt
   takes a little time away from the benchmark. It is not a faulty core. To see where interrupts land
   on your PC, look at the counts per CPU in `/proc/interrupts`.

**What this means for you:**

- Leave SMT on for work that uses many threads at once (compiling, video encoding, rendering,
  compression): here it gave 66-75 % more total work from the same 8 cores.
- A single thread gains nothing from SMT, and loses nothing either: one thread alone on a core runs
  at full speed.
- Turning SMT off in the BIOS mostly helps in special cases (some games that are sensitive to
  timing, or security settings that ask for it). Measure before and after: run `ac` and `pc` with
  SMT on, then `ac` with SMT off. With SMT off, `ac` should land close to the SMT-on `pc` result.
- To check your own PC, run `pp`, `pc`, `ac`, `dd` and `dw` back to back on an idle PC, two or
  three times, and compare the same steps as above. The [Tools reference](SECTIONS/tools.md)
  explains each mode in detail.

### 9.2.2 Reading the CPU IPI Delay table - a worked example

**In plain words:** the IPI Delay tool (Benchmarks & Stress > IPI Delay, section 9.3) times how long one
CPU takes to hand a small piece of data to another CPU, for every pair of CPUs. When two threads of
a program share data (a lock, a queue, a game engine's job list), this is the delay they pay each
time. The result is a big grid of numbers. This page shows how to read it, using one real result.

**The PC.** One Ryzen 7 7800X3D: one CCD (core complex die, the chip that holds the cores), 8 cores,
16 threads. As in 9.2.1, CPU-0 to CPU-7 are the first thread of cores 0 to 7, and CPU-8 to CPU-15
are the second thread of the same cores (CPU-0 and CPU-8 share core 0, and so on). The test ran
100,000 rounds per pair. Each number is in nanoseconds (ns, billionths of a second): the time for
one cache line (a 64-byte block of memory) to go there and back, divided by 2, so it is the one-way
time.

> These numbers are one PC's example. Other CPUs, BIOS settings and kernels give different numbers,
> and a difference of 1-2 ns between runs is normal noise. What carries over is the **pattern**.

**The result:**

```
From\To 0  1  2  3  4  5  6  7  8  9  10 11 12 13 14 15
CPU-0   -  28 30 29 30 32 34 33 25 28 30 29 30 31 34 33
CPU-1   28 -  30 28 31 28 33 34 28 23 30 27 31 28 32 31
CPU-2   30 30 -  31 29 31 29 31 29 30 23 31 29 32 29 31
CPU-3   29 28 31 -  31 27 30 29 28 28 31 23 31 27 30 29
CPU-4   30 31 29 31 -  29 29 29 29 31 29 32 23 30 29 29
CPU-5   32 28 31 27 29 -  31 27 29 28 31 27 30 23 32 28
CPU-6   34 33 29 30 29 31 -  31 32 32 30 31 28 32 23 30
CPU-7   33 34 31 29 29 27 31 -  33 31 33 29 29 27 31 24
CPU-8   25 28 29 28 29 29 32 33 -  27 29 29 29 30 32 32
CPU-9   28 23 30 28 31 28 32 31 27 -  31 28 31 28 32 30
CPU-10  30 30 23 31 29 31 30 33 29 31 -  31 29 31 29 32
CPU-11  29 27 31 23 32 27 31 29 29 28 31 -  32 27 30 28
CPU-12  30 31 29 31 23 30 28 29 29 31 29 32 -  28 29 29
CPU-13  31 28 32 27 30 23 32 27 30 28 31 27 28 -  32 27
CPU-14  34 32 29 30 29 32 23 31 32 32 29 30 29 32 -  30
CPU-15  33 31 31 29 29 28 30 24 32 30 32 28 29 27 30 -
```

**How to read it:**

- Each **row** is the CPU that sends, each **column** is the CPU that receives. Find the row of one
  CPU and the column of the other: the number where they cross is the delay in ns. Lower is faster.
- The `-` on the diagonal is a CPU paired with itself. That is not measured.
- Each pair is measured once, so the table is a mirror: CPU-3 to CPU-5 is the same number as
  CPU-5 to CPU-3.

What the numbers show, step by step:

1. **The two threads of one core are the fastest pair in every row: 23-25 ns.** CPU-0 and CPU-8
   (25), CPU-1 and CPU-9 (23), and so on up to CPU-7 and CPU-15 (24). Every row has its smallest
   number in the column of its partner thread (CPU n and CPU n+8). These two threads live on the
   same core and share its L1 and L2 caches, so the data never has to leave the core.

2. **Every other pair is 27-34 ns.** Two different cores do not share L1 or L2. The data travels
   through the L3 cache, which all 8 cores on the CCD share. That costs a few nanoseconds more.

3. **Distance on the chip still shows a little.** The highest numbers are core 0 to cores 6 and 7
   (CPU-0 to CPU-6: 34, CPU-0 to CPU-7: 33, and the same for their partner threads), and core 1 to
   cores 6 and 7 (33-34). The cores reach the L3 over a ring, and cores that sit farther apart on
   that ring take a little longer. The whole spread is only about 7 ns.

4. **The table is even.** Apart from the partner threads, no block of the table stands out. That is
   what a one-CCD CPU looks like: all cores are on the same die and share one L3.

**On a CPU with two CCDs** (for example a Ryzen 9 7950X or 9950X) the table typically looks
different. Pairs on the same CCD look like the table above, but pairs where one CPU is on the first
CCD and the other is on the second CCD show a second block of much higher numbers, typically around
70-80 ns. Those pairs do not share an L3: the data has to cross the Infinity Fabric link between
the two dies. The exact numbers depend on the CPU, the memory and fabric clocks, and the BIOS.

**What this means for you:**

- **Find partner threads.** The smallest number in each row tells you which two CPUs share one
  core, whatever numbering your PC uses.
- **See the CCD layout.** A block of much higher numbers shows where one CCD ends and the next
  begins, and which CPUs belong to which CCD.
- **Pin threads that talk to each other a lot.** Games, audio work (a DAW and its plug-ins) and other
  timing-sensitive programs run smoother when their busy threads stay on one CCD, and the lowest
  delay is on one core's two threads. Tools such as `taskset` can keep a program on chosen CPUs.
- **Do not expect it to change with tuning.** Curve Optimizer and voltage changes move the clock
  speed and temperature, but the delay mostly depends on how the chip is built, so this table stays
  about the same. Run it to learn your CPU's layout, not to measure a tweak.

### 9.3 IPI Delay

**In plain words:** measures how long it takes one CPU core to "ping" another and get an answer,
for every pair of CPUs. Shows as a table in nanoseconds and a colour heat map (green = fast,
red = slow). Cores that share a cache or a chip answer faster; cores on different chips
(for example two CCDs on a Ryzen 9) answer slower.
Open: the **Benchmarks & Stress** page -> **IPI Delay...**, or Menu -> Benchmarks & Stress -> IPI Delay... in
the classic view.
Controls: **CPUs** (how many to test), **Rounds per pair** (default 20,000), **Run** (asks first;
two CPU threads are busy at a time, for about a second at the defaults), **Stop** (2.5: at the next
pair; a stopped run has no result and the last full matrix stays). With **CPUs** at 1 there is
no pair to measure: nothing runs, the window says "Not started" and the last result is kept.
Command line: `sysreport-search ipi` (asks first; `--yes` starts at once; `--cpus 1` exits with 2
and keeps the last result).
For a step-by-step reading of one real result (partner threads, the L3, what a two-CCD CPU
looks like), see [9.2.2 Reading the CPU IPI Delay table - a worked example](#922-reading-the-cpu-ipi-delay-table---a-worked-example). When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

### 9.4 Latency

**In plain words:** measures how long one memory read takes, for blocks from tiny to large. Small
blocks fit in L1 and answer in about 1 ns; as the block grows past each cache, the time steps up:
L2, L3, then RAM. The steps in the graph show you your cache sizes. Since 4.2 it measures every
block twice: once on ordinary 4 KiB memory pages and once on 2 MiB pages.
Open: the **Benchmarks & Stress** page -> **Latency...**, or Menu -> Benchmarks & Stress -> Latency... in the
classic view.
Controls: **Largest block (MB)** (1-4096, default 256), **Run** (asks first; one CPU thread and
that much memory at a time, rounded up to whole 2 MiB; about 6 seconds at the default, twice the
time before 4.2 because the walk runs twice), **Stop** (2.5: at the next block size, in either
pass; the sizes measured so far are shown, and a block not measured on 2 MiB pages says "not run"). Command line: `sysreport-search latency` (asks
first; `--yes` starts at once). Results: a table (block size, time in ns on 4 KiB pages, time in ns on 2 MiB pages,
level) and a graph with two lines (blue 4 KiB pages, orange 2 MiB pages). When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

**Why two page sizes (4.2).** Programs use memory addresses, and the CPU must turn each one into
the place in RAM where the data is. Linux hands out memory in pages, normally 4 KiB each, and the
CPU keeps the newest page addresses in a small address cache, the **TLB** (translation lookaside
buffer). The TLB has a small fast part and a bigger, slower one, together a few thousand pages.
When a block spans more pages than the fast part holds, reads wait for the slower part; when a page
is in neither, the CPU first looks its address up in the page tables in memory (a **page walk**).
On 2 MiB pages one TLB entry covers 512 times as much memory, so far fewer look-ups are needed.
Small pages have a second cost: the cache files data by its place in RAM, and 4 KiB pages lie
scattered there, so some of them compete for the same spots in the cache and a block about the
size of the cache may not all fit at once. A 2 MiB page is one unbroken piece, so this goes away
too. The difference between the two columns is what the small pages cost.

**TLB-bound (page walks).** When a block larger than the L2 cache still fits in L3 but reads at
least 1.3 times as long on 4 KiB pages as on 2 MiB pages (and at least 1 ns longer), the Level
column says `L3, TLB-bound (page walks)`, and a note below the table explains it. The cache is not
slow: the extra time comes from the small pages (the address look-ups, and scattered pages that do
not all fit in the cache at once). Blocks in a large L3 show it: they span many pages, and near the
cache's size the scattered pages crowd each other out. Blocks that fit in L1 or L2 get no label,
even when the two columns differ: in so small a block the scattered pages can matter as much as
the TLB, so those rows just show both columns. SRS says this only when at least 90 % of the 2 MiB
pass's memory really was on 2 MiB pages.

**When the 2 MiB column cannot help.** Linux gives out 2 MiB pages (*transparent huge pages*)
only when they are switched on and whole free 2 MiB blocks of memory are there. A note under the
table says how many 2 MiB blocks of the test's memory were huge pages (from `/proc/self/smaps`).
When transparent huge pages are switched off (`enabled=never`), the 2 MiB column says "not run".
When fewer than 90 % were huge pages, a note says that the 2 MiB column ran partly or wholly on
4 KiB pages too, and no block is called TLB-bound. When few were huge, it also gives the likely
reason in the same words as OS Latency ([9.13](#913-os-latency)), for example "Few 2 MiB blocks were
truly free". That is how memory is laid out at that moment, not a fault. SRS only reads these
settings and changes none.

**Numbers changed in 4.2.** The 4 KiB column is now always measured on 4 KiB pages. Before 4.2 the
one column could already use 2 MiB pages when transparent huge pages were set to `always`, so on
such a PC older results for large blocks are closer to the new 2 MiB column, and the new 4 KiB
column can be higher than before.

For the **bandwidth** of the RAM and the caches, see [9.11 Cache & Memory](#911-cache--memory).
The newer benchmarks - SRS Pi, Crypto, Prime Sieve, the Benchmark History, Cache & Memory,
Storage, OS Latency, CPU Compute, Everyday Work, Network and the three GPU tests - are in
[9.7](#97-srs-pi) to [9.19](#919-gpu-compute-vulkan-vs-hip-vs-cuda-vs-opencl); the optional NVIDIA
CUDA toolkit is [9.20](#920-the-nvidia-cuda-toolkit-optional).

### 9.5 Device ID Lookup

**In plain words:** every PCI and USB device has a number pair: **vendor ID : device ID**
(for example `1002:7550` = AMD : Radeon RX 9070 series). This tool turns the numbers into names.

![Device ID Lookup](images/device-id-lookup.png)

Open: **Ctrl+L**, **Menu -> Device ID Lookup...**, the **Tools** page -> **Lookup...**, or
double-click an ID on any tab or panel. In the classic view also the Lookup
panel's ID Lookup button.

Controls:

- **ID** - type the ID and press Enter or **Lookup**. Formats:
  `VVVV`, `VVVV:DDDD`, `VVVV:DDDD:SSSS:ssss` (with subsystem vendor and device), and an optional
  `:RR` revision at the end, e.g. `1002:7550:1EAE:7550:C0`.
- **PCI / USB** - which list to search.
- **Mode** tick box - cycles through three modes, like SIV:
  - **Tree** - "bsearch() of a sorted table": loads the whole hwdata list once, then finds the ID
    instantly. Tries the most specific key first and falls back step by step.
  - **Scan** - reads the `.ids` file line by line. Slower, same answer; useful to check.
  - **Info** - asks the operating system's own device database (systemd-hwdb) instead of the file.

Output: each key tried (the matching one is marked `<`), then **Vendor**, **Subsystem** (if any),
**Stock** (the plain device name) and **Resolved** (the best name found), and how long it took.

### 9.6 Find (search a full system report)

**In plain words:** search a saved full system report (made by **SRS Full System Report**,
[13.3](#133-full-system-report-srs-sysreport)) for any text, like `grep`, with highlighting.

![Find window](images/find.png)

Open: **Ctrl+Shift+F** or **Menu -> Find in System Report...** in the main window, the **Tools**
page -> **Find...**, or the menu entry's "Find in System Report" action. In the classic view:
**Ctrl+F** or Menu -> Find in Report....

Controls:

| Control | Meaning |
|---|---|
| **Match** | What to search for. A regular expression (Python-style) unless Literal is ticked. Press Enter or **Find**. |
| **Ignore case** | Upper and lower case count as the same. |
| **Literal** | Search for the exact text; characters like `.` `[` `(` have no special meaning. |
| **Highlight Matches** | Colour each match (also **Ctrl+H** or the **Highlight** button). |
| **Max** | Show at most this many matches per report file (default 20). |
| **Report** | The report folder to search. Filled with the newest one in `~/sysreports`. |
| **Browse...** / **Latest** | Pick another folder / go back to the newest. |
| **Next / Prev** (or **F3 / Shift+F3**) | Jump between matches. |
| **Colour** | Choose the highlight colour (saved). |
| **Lookup** | Open Device ID Lookup. |

If there is no report yet, Find tells you to run SRS Full System Report first.

### 9.7 SRS Pi

**In plain words:** SRS works out pi to many decimal places and checks every digit. The time shows
how fast one core does heavy number work; a wrong digit means the PC made a mistake (often an
unstable overclock or memory).
Open: the **Benchmarks & Stress** page -> **SRS Pi...**, or Menu -> Benchmarks & Stress -> SRS Pi... in the
classic view. On the command line: `sysreport-search pi --digits 1m`.
Controls: **Digits** (128 thousand to 32 million; each choice shows the time it took on the
author's PC), **SuperPi sizes** (tick for SuperPi's power-of-two digit counts: 16K = 16,384 ...
1M = 1,048,576 ... 32M = 33,554,432), **Method** (Chudnovsky = fast, can use threads; Gauss-Legendre / AGM = the method
SuperPi uses, one thread), **Threads** (default 1, for a single-thread score; **All Cores (Max)**, Alt+X, uses every logical CPU for this run, 2.5), **Run** and **Stop**.
**Run asks first**, with the expected time, the threads and the memory it needs; from 8 million
digits, or with all threads, it warns about unstable overclocks and **No** is the default answer.
On the command line it asks the same; `--yes` starts at once.
While it runs the status line shows the time so far and the current step (series, division, square
root). Closing the window also stops it. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

Times are **SRS Pi** times, not SuperPi times. SuperPi's "1M" is 1,048,576 digits; SRS's 1 million
is 1,000,000 - tick **SuperPi sizes** for the same digit counts as SuperPi. 32 million digits takes several minutes and 1-2 GB of memory.

### 9.8 Crypto

**In plain words:** how fast the CPU encrypts (AES-128) and fingerprints (SHA-256) data, with and
without its built-in crypto instructions (AES-NI, SHA-NI).
Open: the **Benchmarks & Stress** page -> **Crypto...**. Command line: `sysreport-search crypto`.
Controls: **Threads** (right-hand column; the left column is always one thread; **All Cores (Max)**, Alt+X, 2.5: the threads
column only, the 1-thread column says "skipped"), **Seconds per
measurement** (up to 60, default 1; about 8 seconds in all, 4 with All Cores), **Run** (asks first; with all threads - the
default - every CPU thread is 100% busy, so **No** is the default answer), **Stop** (2.5: at the next
measurement; the cells not measured show "-" and the result says it was stopped). The official FIPS test
vectors are checked before every run. On the command line it asks the same; `--yes` starts at once. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

### 9.9 Prime Sieve

**In plain words:** counts the prime numbers up to 100 million, 1 billion, 10 billion or
100 billion and checks the count. Simple integer and cache work that scales with threads.
Open: the **Benchmarks & Stress** page -> **Prime Sieve...**. Command line:
`sysreport-search prime --limit 1e10`.
Controls: **Count primes up to**, **Threads** (default all; **All Cores (Max)**, Alt+X, 2.5), **Run** (asks first; from 10 billion
or with all threads - the defaults - it warns about unstable overclocks and **No** is the default
answer), **Stop**. On the command line it asks the same; `--yes` starts at once. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

### 9.10 Benchmark History

Every CPU Benchmark (4.2.2), SRS Pi, Crypto, Prime Sieve, CPU IPI Delay (4.2.2), Cache & Memory, Storage, OS Latency, CPU Compute, Everyday Work, Network, GPU Benchmark, GPU Burnin and GPU Compute comparison run adds a line to
`~/.cache/srs/bench-history.tsv`
(time, test, settings, result, build, and since 4.3 other_cpu_pct, busiest, busiest_core_pct, mem_mts, mb_bytes,
conditions). The **Benchmark History** tab on the Benchmarks & Stress
page shows it, newest first. Compare only lines with the same settings and the same **Build**: a
package built for any x86-64 CPU (`-march=x86-64 -O2`) can score well below a build made for your
own CPU (`-march=native -O3`) - for example SRS Pi 1 million digits 3.1 s vs 2.1 s on a 7800X3D.

**Colours on the page (4.3).** When a run ends, its page shows the result in colour: the **Compared with
earlier runs** title in teal; a **vs last** or **vs best** cell in green when this run is better, red when it
is worse, and grey when the difference is within normal variation (marked `~`) or there is nothing to compare
with (`-`); the notes about a busy PC, changed settings, run conditions or a RAM speed much lower than your
usual in orange. The saved file (`~/.cache/srs/bench-NAME.txt`) is plain text, so a page you open later, a
result from a command-line run, and the GPU Compute comparison and GPU Burnin results show it in black. The
words say the same either way.

**The 4.3 columns.** `other_cpu_pct` is the other programs' share of the whole CPU during the run (a whole number; `0`
on a quiet PC), `busiest` the busiest other program's name and `busiest_core_pct` its share of one core (both shares are
rounded down, so a stored 10 or 50 always means the result had the busy warning; see
[9.10.2](#9102-another-program-was-busy-43)). `mem_mts` is the memory speed of a Cache & Memory run in MT/s and
`mb_bytes` how many bytes one "MB" of its result is (`1000000`, or `1048576` with `--mib`); Cache & Memory uses them to
find "your usual" ([9.11](#911-cache--memory)), and every other benchmark keeps `-` in both. `conditions` is the run
conditions as one token, such as
`gov=performance;epp=performance;boost=1;min=426;max=5053;hwmax=5053;tuned=cachyos-gaming;sched=scx_lavd;thp=always;io=-`
([9.10.3](#9103-run-conditions-43)). `-` means not measured or not known: no field is ever empty, and a tab or line break
inside a field is written as `?`, so the columns never shift. Cache & Memory's settings name `mw=stream` and
`mem=<N>MiB` only when they are not the default, a run on one CCD ends its settings with ` ccd=0` or ` ccd=1`, and a
result with a RAM value that is not valid ends with `RAM-NOT-VALID`. On an Intel PC with the turbo switch the
`conditions` token ends in `;intel=1`. The settings of Storage Benchmark and the SLC cache test carry the kernel's name
for the drive next to its model (`drive=<model> dev=nvme1n1 fs=...`), so two drives of the same model are kept apart; if
the kernel gives a drive another name after a restart (it can, when drives are added or removed), that drive's
comparison starts fresh. A history file written before 4.3 (five columns) keeps
working: SRS goes on adding lines to it as it is (its first line is not rewritten), and a missing column reads `-`.

**The view (4.3).** The **Other programs** column says how busy the PC was, for example "6 % of the CPU, amiberry 58 % of
one core"; a run where another program was busy starts with **BUSY:** (in orange), and runs from before 4.3 show `-`. The
run conditions are shown where they change: on a line under the newest run and under each run whose conditions differ
from the run before it (a run without its own line ran under those of the nearest line below it; none for runs before
SRS 4.3). A run whose result a setting lowered has the warning under it. The page ends with **Newest run of each test,
compared with earlier runs**: each test's newest run, its **Options** (the settings the comparison matches on: the run's
settings without `full=` and `max=`), and every row with its value, vs last and vs best, with its "conditions differed"
note where there is one. `sysreport-search '-save=[bench-history:json]'` gives that part as JSON
([CLI reference](CLI-REFERENCE.md#bench-history-as-json-43)).

**CPU Benchmark and CPU IPI Delay (4.2.2).** Both used to leave nothing in the history. A CPU Benchmark run
now adds one line per run (the test is named after the mode, such as `benchmark-ac`; the settings are the mode,
the seconds and the number of CPUs measured), with the totals and the slowest and fastest CPU, for example
`... DMIPS, ... MWIPS; lowest CPU-3 ..., highest CPU-9 ...`. A kind the run did not measure is left out, never
shown as 0. A CPU IPI Delay run adds a line with the smallest, average and largest delay in nanoseconds
for sibling threads (two threads of one core) and for different cores: `sibling min/avg/max ... ns;
cross-core min/avg/max ... ns`. A PC without SMT has no sibling pair, so the line says `sibling n/a` (and
`cross-core n/a` when only sibling pairs were measured). A CPU Benchmark you Stop gets its line marked
`(partial)`; one stopped before it measured any CPU gets no line. A CPU IPI Delay you Stop, or one asked for
a single CPU (it needs a pair), gets no line either - and no result changes.

### 9.10.1 Compared with your last and best run (4.3)

Every benchmark result ends with a **Compared with earlier runs** table: **Row**, **This run**, **vs last** and **vs
best**, for example `+4.7 %` and `-2.1 %`. They compare this run with earlier runs of the same test that used the same
options (the same number of threads, the same seconds per measurement, and so on) and the same build flavour of SRS
(`x86-64-v4`, `x86-64-v3`, ...; a build without optimisation adds `-O0`). The percentage is (this run - that run) / that
run x 100, so `+4.7 %` means this run's number is 4.7 % higher. Whether higher is better depends on the row: more MB/s is
better, fewer nanoseconds is better. Green is better and red is worse; each row is named as in the result's own table,
and a row the run did not measure is left out. The first run of a test with given options says "Nothing to compare with
yet".

- **vs last** is the newest earlier run. If another program was busy during that run, the cell says `(busy)` and a line
  under the table says so in words.
- **vs best** is the best earlier run where no other program was busy. A row with no "better" direction has no best.
- **Within normal variation.** Every row has its own normal spread from run to run. Until a row has 5 earlier runs
  (where no other program was busy) the band is +/- 3 %; from then on it is three times the row's usual run-to-run
  spread over the last 20 of those runs, and never less than +/- 1 %. The spread is about how far a typical run lands
  from your middle result (exactly: the median absolute deviation x 1.4826, as a percentage of the median). For runs of
  100, 102, 98, 101 and 99 the band is +/- 4.4 %. A change inside the band is grey, marked
  `~`, and called "within normal variation"; a line under the table gives the band.
- **Settings changed since that run: FCLK, CO - see Boot Check.** When Boot Check has a snapshot of the settings for the
  start-up the compared run was made in and for the current one, and a setting differs (not software such as the
  kernel), the comparison says which ([6.19](#619-boot-check-what-changed-since-my-good-settings-43)). No snapshot, no
  note.
- **Conditions differed: tuned profile powersave → throughput-performance.** Every run also records the software
  conditions it ran under ([9.10.3](#9103-run-conditions-43)). When the compared run's conditions differ from this run's,
  a line under the table says which ones and how (a long list ends with `; ...`). It is a note: the cells keep their
  colours and the same runs are compared. There is no note when either run's conditions are unknown, for example runs
  saved before SRS 4.3 had this, or an "older run" from the Benchmark History. When both notes are there, the settings
  note comes first.
- **Older run.** Results saved before SRS 4.3 are only in the Benchmark History. When there is no newer run to compare
  with, SRS uses those older lines of the same test and row, and the result says **older run**. A line is used only when
  its settings are the same as this run's and it was made by the same build flavour (from its **Build** column); a very
  old line that has no settings, or a Build text SRS does not know, is matched on what it does have. Lines of a run that
  was stopped, or whose self-test failed, are never used. Only the CPU Benchmark totals, Crypto, CPU Compute, Cache &
  Memory, SRS Pi and OS Latency have such older lines; every other test is first compared at its second 4.3 run. For
  Cache & Memory only the four latency rows (L1, L2, L3 and Memory latency) use older lines: a line from before 4.3 does
  not record whether its speeds were in MB/s or MiB/s, so the read, write and copy rows show `-` until the second 4.3
  run.
- **A run on one CCD** ([9.2](#92-benchmark-dhrystone-and-whetstone), [9.11](#911-cache--memory)) is compared only with
  earlier runs on the same CCD. Runs from before 4.3 are never used for it, so its first comparison appears with the
  second run on that CCD.
- The run you just made is never compared with itself. A run that was stopped part-way, gave a wrong result or failed its
  self-test is never kept for later comparisons. Old runs are never deleted.
- **CPU Checks > Efficiency** shows the same two columns on its **Work per joule** row
  ([9.27](#927-cpu-tuning)); an Efficiency check during which another program was busy is not kept for later
  comparisons.

Where the numbers are kept: `~/.cache/srs/bench-rows.tsv`, one line per row of a run: time (to the millisecond), test,
options, build flavour, boot ID, busy (1 = another program was busy), row, value, direction (1 = higher is better, -1 =
lower is better, 0 = neither) and the run conditions (a short token such as `gov=performance;epp=performance;boost=1;...`,
`-` when not known). An empty field is written as `-`. A few hundred bytes per run. The comparison only reads these files; it changes nothing on
the hardware.

### 9.10.2 Another program was busy (4.3)

When another program was busy while a benchmark ran, the result has an orange line right under its title, before the
figures: for example "Warning: another program was busy during this run: amiberry used 58 % of one core (4 % of the whole
CPU): results will be lower", or "Warning: another program is using 12 % CPU (firefox 40 % of one core): results will be
lower". The rule: other programs together used 10 % or more of the whole CPU, or one program used 50 % or more of one
core. SRS's own programs and the kernel's own threads never count as "another program". A program's name is shown as
the kernel keeps it (15 bytes); a character that was cut off, or is not valid text, is shown as `?`. It is the same rule, measured
the same way, as the CPU checks use ([9.27](#927-cpu-tuning)). For the CPU and memory benchmarks the share of the whole
CPU comes from the CPU's own busy time (twice a second); for the storage, network and GPU tests it is added up from what
each program used.

The line is in the window, on the command line and in the saved result (`~/.cache/srs/bench-<name>.txt`); a run on a
quiet PC has no such line. Every benchmark does this: CPU Benchmark (every mode), CPU IPI Delay, Memory Latency, Cache &
Memory, CPU Compute, Crypto, Prime Sieve, SRS Pi, OS Latency, Everyday Work, Storage, Storage SLC cache, Network, GPU
Benchmark, GPU Burnin and GPU Compute comparison. **What to do:** close the other program and run the benchmark again
before you compare results. A busy run is never counted as your best ([9.10.1](#9101-compared-with-your-last-and-best-run-43)),
and the Benchmark History marks it **BUSY:**.

### 9.10.3 Run conditions (4.3)

Every benchmark result has one line `Run conditions: ...` under its title (and under the busy line when there is one):
the software settings the run used, read when it starts. For example: `Run conditions: amd-pstate active, EPP
performance on 16 of 16 CPUs, boost on, CPU clock range 426-5053 MHz, tuned cachyos-gaming, scheduler scx_lavd, THP
always`. That is the CPU driver and governor, the EPP and on how many CPUs, boost, the CPU clock range, the tuned profile
(while tuned runs), the sched_ext scheduler, THP and, for a storage run, the drive's I/O scheduler. Anything this PC does
not have (no tuned, no sched_ext scheduler) is left out; when nothing can be read there is no line. Programs such as
tuned, gamemode, power-profiles-daemon or SRS's own CPU Tuning change these settings, and they stay changed until
something sets them back.

When one of them lowers results, an orange warning follows: "Boost was off during this run", "The CPU governor was
powersave during this run" (only where no EPP is in use: with amd-pstate active or intel_pstate, powersave is the stock
governor and the EPP decides), or "The highest CPU clock was capped at 3000 of 5053 MHz during this run", each ending
"- results are lower than this CPU can do." On an Intel PC the first warning reads "Turbo was off during this run
(switched off, or this CPU has none) - results may be lower than with turbo.", because Linux shows a CPU without turbo
and a CPU with turbo switched off the same way. A clock pinned at full speed (the lowest raised to the highest, as some tuned
profiles do) is shown in the line but is not a warning, because it does not lower results. On the command line the
warning is also printed on standard error as the run starts, so you see it before a long run. If the settings changed
while the run was going, a line `Run conditions changed during the run: ...` says what changed (then → now). It is a
warning only; the benchmark still runs. Turn boost back on or raise the clock limit and run it again before you compare.
SRS only reads these settings; it never changes them. The Benchmark History keeps them with each run, and vs last / vs
best says which ones differed ([9.10.1](#9101-compared-with-your-last-and-best-run-43)).

### 9.11 Cache & Memory

**In plain words:** how fast the RAM and the L1, L2 and L3 caches read, write and copy, and how long
they take to answer. Use it after a BIOS, EXPO/XMP or memory-timing change.
Open: the **Benchmarks & Stress** page -> **Cache & Memory...**, or Menu -> Benchmarks & Stress -> Cache &
Memory... in the classic view. Command line: `sysreport-search cachemem`.
Controls: **Threads** (default all; the bandwidth results need all of them), **Seconds per test**
(up to 60, default 1), **Run** (asks first: every thread and the memory bus are busy for about 20 seconds),
**Stop**. The status line names the value being measured. A stopped run shows the values it
finished and says so. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

**Run on** (4.3; only on AMD CPUs with two CCDs, such as a Ryzen 9 7950X3D, 9950X3D or 9950X): **whole CPU**
(the default) or **CCD 0** / **CCD 1** - the group of cores that shares one L3 cache; on X3D chips the CCD with the
stacked cache is marked "(V-Cache)", so you can compare the cache-rich CCD with the faster one. On one CCD the benchmark
runs only on that CCD's CPU threads (at most that many threads), and each of its threads is kept on one of them while it
runs; nothing else on the PC is moved or changed. The result says "Ran on: CCD 0 (V-Cache)", and Benchmark History
records `ccd=0` at the end of the settings. A CCD run is compared (vs last, vs best, "your usual" RAM speed) only with earlier runs on the
same CCD - never with a whole-CPU run or the other CCD. Cache & Memory sizes its cache tests by that CCD's own caches (on a 9950X3D: 96 MB of L3 on CCD 0, 32 MB on CCD 1), and **Threads** is cut to the CCD's CPU threads. The page remembers the choice (SRSDEF.ini "Cache Memory Run On"). On a CPU
with one CCD (for example a Ryzen 7 7800X3D), on Ryzen 1000 to 3000, on Threadripper and EPYC, and on Intel or Arm CPUs
the choice is not shown, and the benchmark always runs on the whole CPU: Run on is for AMD CPUs with two CCDs from the
Ryzen 5000 series on. SRS tells the CCDs apart by the CPU's L3 caches, which is right from Ryzen 5000 on; on Ryzen 1000
to 3000 one CCD can hold two L3 caches, so there SRS cannot tell the CCDs apart. One kind of chip is still mislabelled:
a Strix Point laptop chip (Ryzen AI 300: one CCD whose cores have two separate L3 caches) is offered "CCD 0" / "CCD 1"
too: the benchmark then runs on the cores of one L3 cache, which works, but the labels say CCD. Runs from before 4.3 are never
compared with a CCD run, so its first comparison appears with the second run on that CCD. If the chosen CCD cannot be used when you press Run (SRS may not use its
CPU threads: `taskset` or a cgroup keeps it off them), nothing starts and the status line says why ("Not started: ...").
Command line: `--run-on all|ccd0|ccd1` ([CLI reference](CLI-REFERENCE.md#run-on-one-ccd---run-on)). Untested on the
author's PC (one CCD; tested on made-up two-CCD CPUs): reports are welcome.

Close other programs first and **never run another benchmark at the same time** (SRS lets only one
run; it cannot stop other programs). The base clock is measured, so boards with a raised reference
clock (for example 105 MHz) show the real value; the Infinity Fabric clock needs the `ryzen_smu`
driver (Ryzen 7000 desktop); memory speed and type need root data (Tools > Collect root data). The
engine is the one from Linux System Audit (LSA) 0.2.0, which is now part of SRS. x86-64 CPUs only.

**"not valid" (2.5).** A RAM result faster than your memory can possibly deliver is shown as
**not valid** in red, never as a number, with a **Check** line under the table saying why (for
example "RAM result faster than the memory can deliver (... MB/s at most) - run it again; pages were
probably merged (KSM)"). The most the memory can deliver is worked out from the speed, 8 bytes per
transfer and the number of channels in the srs-root data; without that data, a read far above the
copy speed is flagged.

**Much lower than your usual (4.3).** When RAM write speed or RAM copy speed is more than 30 % below what this PC
usually gets, the result has an orange **Check** line, for example "RAM copy speed is much lower than your usual 82 GB/s -
check memory interleaving and channels in the BIOS" (one line for write, one for copy, or both). It often means memory
interleaving or a memory channel is off in the BIOS. **What to do:** enter the BIOS, check memory interleaving and that
every memory channel and stick is detected, then run the benchmark again. "Your usual" is the median of your last 5 good
Cache & Memory runs measured alike: the same memory speed (MT/s), MB unit, number of threads, vector code (`--isa`), RAM
write method (`--mem-write`), RAM block size (`--mem-mib`) and CCD (see **Run on** above); how long each
test ran does not matter. A good run: no other program was busy ([9.10.2](#9102-another-program-was-busy-43)), it was not
stopped early, it ran every test, and none of its RAM results was "not valid". At least 3 good runs are needed, so the
first runs on a PC (or with new settings) never show the line. The check catches a sudden drop, not a lasting one:
after about three low runs in a row the low speed is your usual, and the line stops. A run where another program was busy, or with a "not
valid" RAM result, never shows the line and never counts. The line needs the memory speed from the root data (Tools >
Collect root data); without it there is none. The usual is always in GB/s (1 GB = 1,000,000,000 bytes), also with
`--mib`. The line is in the window, on the command line and in the saved result, never in the Boot Check notification.

**What KSM is, in plain words.** Linux can look for pieces of memory (pages of 4 KB) that hold exactly
the same bytes and keep only one copy of them: **KSM**, kernel same-page merging. It saves memory
for virtual machines, and some tools (ksmtuned and similar) turn it on for every program. A benchmark
that fills its memory with the same bytes everywhere can then be folded into one page, which sits in
the cache, and the "memory" speed comes out impossibly high (one long run here showed over
1,000,000 MB/s on DDR5). Since 2.5 every benchmark asks Linux not to merge SRS's memory before it
starts, Cache & Memory fills every page with different data, and before **every** test it switches
merging off again and splits any merged pages, because a KSM tool can switch merging back on while
SRS stays open. If you still see "not valid", run it again.

**All Cores (Max)** (Alt+X) beside Threads uses every logical CPU for the next run ([9.0](#90-use-at-your-own-risk)).

### 9.12 Storage

**In plain words:** how fast the drive that holds a folder you choose reads and writes - big files,
many small pieces at once, and one small piece at a time (how snappy it feels) - plus the response
time of single reads and writes. It uses its **own temporary test file only**; your files are never
touched, and nothing is left behind, even if SRS is stopped or crashes.
Open: the **Benchmarks & Stress** page -> **Storage...**, or Menu -> Benchmarks & Stress -> Storage Benchmark...
in the classic view. Command line: `sysreport-search storage --dir FOLDER`.
Controls: **Folder** (the line below it names the drive, its connection, the file system and the
free space - never the serial number), **Test file** (256 MB, 1 GB, 4 GB, 16 GB), **Seconds per
test** (1-60, default 5), **Standard / Light** (Light uses at most 4 threads), **Allow USB drives** (off
by default), **Run** (asks first), **Stop**, and (4.2, at the start of the second row) **Test**: **Read /
write speed** (the default) or **SLC cache size (one long write)** (below). With SLC cache size chosen,
**Test file**, **Seconds per test** and **Standard / Light** grey out (they belong to the speed test),
and the page shows the last result of the chosen test. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

Folders in RAM (`/tmp` on many systems is RAM, not a drive), on the network or on FUSE are refused,
as is a drive with too little free space. Drive health (SMART) is on the **Storage** page.

**SLC cache size (4.2).** Most SSDs first write into a fast part of their flash used as SLC (one bit
per cell: the *SLC cache*), then slow down to the speed they can write straight to the flash. This
test finds how much the drive writes at full speed before it slows down. In the window: **Test** ->
**SLC cache size (one long write)**, then **Run** (it asks first). Command line:
`sysreport-search storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]` (while it runs,
the command line prints a progress line such as `SLC cache test: 42.0 GB written, 1850 MB/s now` to
stderr about every 10 s; the report itself goes to stdout as usual). It writes one long new file in
the folder, 1 MiB at a time with 8 requests in flight, records the speed every second, and stops by
itself once the speed has stayed **below 60 % of the cache speed for 15 s** in a row (the cache speed
is the best 5-second average so far; each second is judged on the average of the last 3 seconds). If the run
ends first (the most it may write, Stop, the free-space margin) while the speed has already stayed below
that line for at least 5 s (judged the same way), the drop is still reported from where it began, marked **Less certain**. The data is random (a new seed every run, and each 4 KiB piece carries its own
place in the file), so the drive cannot compress it.

The safety rules, each checked by the run itself and not only by the question:
- It keeps **5 % of the file system's size free, at least 20 GB and at most 50 GB**. It writes at
  most the free space minus that margin, never more than **512 GB**, and never more than
  `--slc-max-gb N` (4-512) when you give it. With less than 4 GB to write it does not start and says how much free space it needs.
- Free space is read again **every second**, and the most it may still write is worked out again from
  it. If another program fills the drive at the same time, the test writes only up to the margin: it
  ends with "the most SRS may write here" (and the GB it wrote) when it cannot write more without going
  below the margin, and with "free space fell to ..." when free space is already below the margin.
- The file is new and is unlinked at once: it has **no name while the test runs**, and its space comes
  back at the end - also after a crash or a kill (Ctrl+C on the command line ends the run at once and
  saves no result). Your files are never opened.
- **Stop** is in the window only (the command line has none). It ends the run in a moment (the drive
  first finishes the writes already sent): the result so far is shown and saved, "Stopped because"
  says "you pressed Stop", the history line is marked ` STOPPED` (then the drive memory part), and the
  file's space comes back at once. The status line says "Stopped - the result so far is shown" (the other endings are
  "Finished", "Finished with an error: <why>" and "Not started: <why>"). Closing the Storage tab, switching tabs or quitting SRS while it runs
  first asks: **Keep running** (the default) or **Stop it**. Stop it stops the run the same way as Stop;
  when you were quitting SRS, the space comes back but the result may not be saved.
- **Direct I/O (O_DIRECT) is required**: a file system that refuses it is refused, with no buffered
  fallback. On **btrfs** the file must take the **NOCOW** flag (the same as `chattr +C`) or the test is
  refused, because btrfs compression or copy-on-write would fake the result.
- The speed test's refusals apply too: folders in RAM, on the network, on FUSE or read only; USB drives
  only with `--allow-usb`. A hard disk gets a warning (it has no SLC cache, so expect no drop), a USB drive
  a warning that some USB enclosures drop off under heavy load, and a USB hard disk both.
- It **always asks first** (No is the default): the question names the folder, the drive, the most it
  writes and the free space it keeps. `--yes` starts at once.
- It is a real write load: tens of GB written once mean a little SSD wear. Let the drive rest a few
  minutes afterwards; it moves the data out of its cache in the background.
- Until the next **TRIM** the drive still counts the deleted test file as used, so its cache can be
  smaller and a run soon after can find less. A file system mounted with `discard` trims as it goes;
  otherwise Linux usually trims once a week (`fstrim.timer`), or run `sudo fstrim -v MOUNT-POINT`
  yourself (the "mounted at" folder of the report). SRS never runs it.

**The report.** **Today's cache size**: "about N GB written before the speed dropped (at X % full)", or
"no drop found in N GB written" when the speed never dropped (then no size is shown). **Speed in the
cache** and **Speed after it** (writing straight to the flash) in MB/s. **Less certain** appears only for
a drop seen at the end of a run: "the slowdown was seen for only N s because the test reached the most
SRS may write here, so this size is less certain (a drop counts as sure after 15 s below 60 % of the cache
speed)". N counts the seconds judged below the line, as the 15-s rule does, so it is 5 to 14. The size is
where the slowdown began, but a run with more room to write would confirm it. With **no drop**, **Speed in
the cache** is the best 5-second average (the cache speed the drop is measured against) and **Speed at
the end** gives the last 5 s, so a slowdown that began too late to count still shows: below 60 % of the
cache speed it turns orange and says "slower than in the cache, but not for long enough to count as the
drop" (after an I/O error it only turns orange: those last seconds are left out on purpose, so no reason is
given). A run of fewer than 5 whole seconds shows its average instead and no Speed at the end. **File system full at start**
(percent, used, size and free GB). **Written** (GB and seconds, and the free space SRS kept, in whole GB rounded down).
**Stopped because**: the speed stayed below 60 % of the cache speed for 15 s; the most SRS may write
here (with the GB written); free space fell below the margin; you pressed Stop (in the window); an I/O
error (with an **Error** line); or the longest run SRS records (2 hours). **Drives under this folder** appears when the file system spans two
or more drives (for example a btrfs file system on two SSDs): it names their models and kernel names
(never a serial number), because the file system spreads its writes over all of them and the result
may mix them. Then the drive, **Drive memory (DRAM)**, connection, folder, the test file, the drive temperature (before and the
highest), a **Written | Speed** table and a note. Each row of the table is the **average speed since
the row before it**: a row every 5 s (more for long runs), one ending just before the drop and one for
the second the speed dropped; the run's last part, when it is shorter than 2 s, is added to the row
before it (never across the drop) rather than shown as a speed of its own; a part of a second never
counts toward the drop or the best 5 seconds. The last fraction of a second is timed to the
drive's last completed write; closing the file (and the final flush) is never counted as writing time. A dynamic SLC cache **shrinks as the drive fills**, so the size is **today's size**
at this fill level, not a fixed figure of the drive. A drop can also come from heat - compare the
highest temperature. A run that ends early (free space, Stop, an I/O error) shows what was measured so far.
A second in which SRS itself waited (to keep the free-space margin) is not counted as a speed sample.
Exit code: 0 when it ran to its end (the drop, the most it may write, the free-space margin or the
2-hour limit), 1 on an I/O error (the result so far is shown), 2 when it did not start (the message
says why).

**Drive memory (DRAM).** An SSD keeps a map of where its data sits, and it works fastest when that
map is in a small RAM chip on the drive itself (its *DRAM*). A *DRAM-less* NVMe drive has no such chip
and borrows a small part of the PC's RAM instead (the *Host Memory Buffer*, HMB). The NVMe drive says how
much it wants in a number called **HMPRE**, in 4 KiB units: HMPRE 16384 means 64 MiB. **HMPRE = 0**: the
line says "doesn't use system memory as a cache (HMB); likely has its own DRAM" (such a drive almost always
has a DRAM chip, but it does not say so directly). **HMPRE above 0**: "DRAM-less: borrows N MiB of the PC's RAM". DRAM-less
drives are often slower once their cache is full, so the line helps to read the result; it is not a fault.
SRS gets HMPRE only from the **Run as root** cache, file `nvme-idctrl-<dev>.txt` (the read-only
`nvme id-ctrl` command; install `nvme-cli`), and reads only its `hmpre` line: the file also holds the drive's
serial number, which SRS never shows or saves. With no such file the line falls back to the kernel log
("the kernel gave it N MiB", from `dmesg.txt` in the same cache), and without that it says "unknown
(needs root ...)": if your cache is from before 4.2, run **Run as root** once more. A drive that is not NVMe
says "not checked (only NVMe drives report it)". When the file system spans two or more drives, there is one
line per drive, starting with its kernel name. The question before the test shows the same line
(**Drive memory:**). Nothing is run for it and nothing is written to the drive.

The result is saved to `~/.cache/srs/bench-storage-slc.txt` (the speed test's result stays as it
was), and the **Storage Benchmark** item shows the last speed result and then the last SLC result. The
[Benchmark History](#910-benchmark-history) gets one line with the test `storage-slc`: settings
`drive=<model> dev=<kernel name> fs=... full=N% max=NGB` (4.3: `dev=`, such as `dev=nvme1n1`, keeps two drives of the
same model apart; a file system on more than one drive has `devices=N` and no `dev=`) and the result
`cache N GB, A -> B MB/s` (with `, slowdown seen only N s` for a drop seen only at the end) or `no drop in N GB, best A MB/s, end B MB/s` (a run of fewer than 5 whole seconds: `no drop in N GB, A MB/s`), then ` ERROR`, ` LOW SPACE` or ` STOPPED` when the run
ended that way, then the drive's memory: `, DRAM likely`, `, DRAM no (HMB 64 MiB)`, `, DRAM unknown` or `, DRAM not checked`. SRS's automated tests use a made-up speed trace that writes nothing, plus - only when
the tester asks for it - one real write of 64 MB; a full run on a real drive is never part of them.

### 9.13 OS Latency

**In plain words:** how quickly the operating system answers a program: how long a basic request
to the kernel takes (a *system call*), how fast it switches between two programs (a *context
switch*), how long it takes to start a thread or a program, how soon a sleeping program wakes up,
how late a timer fires, and what a new page of memory or a small file costs. **Lower is better.**
Steady numbers (95% and 99% close to the median) mean a smooth, responsive desktop.
Open: the **Benchmarks & Stress** page -> **OS Latency...**, or Menu -> Benchmarks & Stress -> OS Latency... in
the classic view. Command line: `sysreport-search os-latency`.
Controls: **Samples** (1,000-200,000, default 20,000; the slower tests use a tenth or less),
**Tick test (s)** (1-60, default 3: how long a 1 ms timer is watched), **Run** (asks first),
**Stop**. It takes about 6 seconds at the defaults and keeps only **one or two CPUs** busy, never
all of them. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

**What the numbers mean.** Each row is one test, measured many times: **Median** is the typical
time, **95%** and **99%** mean 19 in 20 and 99 in 100 tries were this fast or faster, **Worst** and
**Best** are the extremes, and the sample count is shown. Times are in ns (billionths of a second),
µs (millionths) and ms (thousandths). Below the table SRS names the **CPU scheduler** in use (for
example scx_lavd under sched_ext, BORE or EEVDF), the preemption mode, the timer tick (CONFIG_HZ),
the clock source, the timer slack, transparent huge pages, the CPUs used and the file system of
the test folder (with its mount point; a mount inside your home folder is shown as "your home
folder", so your user name is not in the result). Typical values on a current desktop: a system call 35-70 ns, a switch between
two programs 1-2 µs, starting a thread about 10 µs, starting a program about 150 µs, a wake-up
about 2 µs. Sleeps and the 1 ms tick run about 50 µs late, which is Linux's default timer slack.
Hundreds of µs or missed ticks point to deep power-saving states, heavy background work or a busy
scheduler.

**The 2 MiB huge-page row (4.2).** The row "Page fault, 2 MiB huge page" asks Linux for
huge pages (blocks of 2 MiB instead of 4 KiB) and says in its detail how many it got. When
transparent huge pages are on, four lines below the table explain the number, in plain words.
**Huge pages (2 MiB row)** shows the two settings: `enabled` (who may get huge pages) and `defrag`
(what Linux does when no free block is ready: `always` = every program waits while Linux makes
one, `madvise` = only programs that asked wait, `defer+madvise` = those wait and others get
small pages first, `defer` = nobody waits). **Free memory at the row's start** shows MemFree
(memory nothing uses) and MemAvailable (which also counts file cache that Linux can drop); that is
why MemAvailable is often far larger than the room for huge pages. **Free 2 MiB blocks then**
counts the whole free blocks from `/proc/buddyinfo` (Linux keeps free memory in blocks of
different sizes); a huge page needs one of them. **Huge-page faults in the row** shows how much
`thp_fault_alloc` (huge page given) and `thp_fault_fallback` (small pages given instead) grew
while the row ran; Linux counts these for the whole PC, so other programs can be in the numbers.
When fewer than a quarter of the pages were huge, one sentence says the likely reason, for
example "Few 2 MiB blocks were truly free". That is how memory is laid out at that moment, not a
fault of the PC. When the worst time of the row is 2 ms or more and `defrag` is `always`, `madvise` or `defer+madvise`, a **Hint** line says that
Linux was making a block free before it handed it out, and which `defrag` setting causes the
wait. SRS only reads these settings and changes none. The Benchmark History line shows the row as
`2M fault <median> (<got>/<tried> huge)`.

**Safety:** it only reads system settings - no root, and no scheduler, priority or timer change.
The file test works in its own temporary folder in `~/.cache/srs`, which is removed at the end,
after Stop, and (if SRS was killed) on the next run. The result is saved to
`~/.cache/srs/bench-os-latency.txt` and added to the [Benchmark History](#910-benchmark-history).
Tested on one PC only - see the note at the start of this chapter.

### 9.14 CPU Compute

**In plain words:** how fast the processor does floating-point number crunching - the kind of
maths in 3D, video, science and AI programs. Six kinds of work: **matrix multiply** (SGEMM in
single and DGEMM in double precision), **peak multiply-add** (the most sums the CPU can do),
**FFT** (splitting a signal into frequencies), **N-body** (gravity between 1,024 stars),
**Mandelbrot** (a fractal picture) and a small **ray tracer** (a picture with shadows and
reflections). Each runs on one thread and then on all threads at once. **Higher is better.**
Every answer is checked against a known result: a wrong answer is shown as **WRONG** in red
instead of a score, which points to an unstable overclock or undervolt.
Open: the **Benchmarks & Stress** page -> **CPU Compute...**, or Menu -> Benchmarks & Stress -> CPU Compute...
in the classic view. Command line: `sysreport-search compute`.
Controls: **Threads** (default all; **All Cores (Max)**, Alt+X, 2.5: the threads column only, about half the time), **Seconds per test** (up to 60, default 0.5), **Code** (the best
instruction set the CPU has - SSE2, AVX2 or AVX-512 - or a chosen one), **1 thread only** (skips
the all-threads column: light load, half the time), **Run** (asks first), **Stop**. It takes about
10 seconds at the defaults. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

**What the numbers mean.** **GFLOPS** = billions of floating-point operations per second (matrix
multiply, multiply-add, FFT, N-body); **Mpixels/s** = millions of picture points per second
(Mandelbrot, ray tracer). The left column is one thread, the right column all the chosen threads;
the **Code** column says which instruction set was used. FFT and the ray tracer are plain C. The
numbers compare PCs and settings with each other; they are lower than a tuned maths library
(BLAS) would reach.

**Safety:** with all threads, every CPU is 100% busy and gets hot, and AVX-512 draws a lot of
power: **an unstable overclock or undervolt can crash the PC** under this load. Tick **1 thread
only** (command line `--single`) to keep it light. It will not start while CPU Burnin or Stress
runs. The result is saved to `~/.cache/srs/bench-compute.txt` and added to the
[Benchmark History](#910-benchmark-history). Tested on one PC only - see the note at the start of
this chapter.

### 9.15 Everyday Work

**In plain words:** how fast the PC does the work it does all day: **compressing and unpacking
files** (with the zlib, zstd, lz4 and xz libraries your system has), **sorting** numbers and
words, **checksums and hashes** (CRC32, CRC32C, xxHash64, FNV-1a - the fingerprints used to spot
damaged files), **searching and checking text** (finding words, checking JSON and UTF-8 text) and
**running a small program in an interpreter** (like a script language does). Each test runs on
one thread and on all threads. **Higher is better.** Every result is checked (unpacked data must
equal the original, sorted lists must be in order and complete, checksums must match known
values), so a wrong answer is reported instead of a fast number.
Open: the **Benchmarks & Stress** page -> **Everyday Work...**, or Menu -> Benchmarks & Stress -> Everyday
Work... in the classic view. Command line: `sysreport-search work`.
Controls: **Threads** (default all; **All Cores (Max)**, Alt+X, 2.5: the threads column only, about half the time), **Seconds per test** (up to 60, default 0.5), **1 thread only**, the
test groups (Compression, Sorting, Checksums and hashes, Text processing, Bytecode interpreter)
and the compression libraries (zlib, zstd, lz4, xz) as tick boxes, **Run** (asks first, with the
expected time - about half a minute at the defaults), **Run All** (2.5: ticks every group and library,
then runs), **Stop**. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

**What the numbers mean.** **MB/s** for compression (million bytes of original data per second,
1 MB = 1,000,000 bytes) with the **ratio** (2.5 = the data became 2.5 times smaller) on text-like,
record-like and random data; **Mkeys/s** for sorting (million items per second); **GB/s** for
checksums and text (billion bytes per second); **Mops/s** for the interpreter (million
instructions per second). A library that is not installed shows "not installed"; the rest still
runs. The CRC32C row that uses the CPU's own CRC32 instruction (SSE4.2) is built into the 64-bit
x86 version only; the 32-bit (i686) and ARM (aarch64) versions show it as "not built into this
image", and a CPU without SSE4.2 as "the CPU has no CRC32C instruction".

**Safety:** the test data is generated by SRS from fixed seeds (every run and every PC does the
same work); none of your files are read or written, only the result is saved. With all threads
every CPU is 100% busy, and xz -6 and zstd -19 use about 100 MB of memory per thread (fewer
threads are used, with a note, when memory is short). **Stop** is checked between passes: with
the largest part size (`--part-kib 16384`) one xz -6 pass can take 10-20 seconds, so "Stopping..."
may show for that long (at the default size it is under a second). The result is saved to
`~/.cache/srs/bench-work.txt`, and each test group adds a line to the
[Benchmark History](#910-benchmark-history). Tested on one PC only - see the note at the start of
this chapter.

### 9.16 Network

**In plain words:** two separate tests. **On this computer** sends data between two programs on
your own PC through the loopback connection (127.0.0.1): it shows how fast Linux and the CPU can
move network data, and how long a message takes to go there and back. Nothing leaves the
computer, and the network card is not involved. **Internet speed test** (optional) measures your
real connection with Cloudflare's public speed test server (speed.cloudflare.com): how long a name
lookup takes (DNS), how long it takes to connect, and your download and upload speed with one and
with several connections at once.
Open: the **Benchmarks & Stress** page -> **Network...**, or Menu -> Benchmarks & Stress -> Network Benchmark...
in the classic view. Command line: `sysreport-search net` (loopback) and `sysreport-search net
--internet`.
Controls: **On this computer (loopback)** (ticked), **Internet speed test (asks first)** (not
ticked), **Streams** (connections at once for the "N streams" tests, default 4), **Seconds per
test** (1-60, default 5), **IPv4 or IPv6 / IPv4 only / IPv6 only** (internet test), **Run**, **Stop**.
The line under the controls names the connection (wired, Wi-Fi, VPN ...), its link speed and
whether libcurl is installed - never an address. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

**Asking first.** Run asks before the loopback test (about 20 seconds, a few CPUs busy). The
internet test **asks separately**, with No as the default answer, and says which server it
contacts, what it measures, how long it takes and **how much data it may use - up to about
1000 MB** with the standard settings (each of the four speed tests stops after 5 seconds or
250 MB; about 250 MB on a 100 Mbit/s line). **Do not run it on a metered or mobile connection.**
The server sees your public IP address, as with any web page; SRS does not show or save it. It
never runs without that Yes. The speed rows need libcurl (installed on almost every Linux system);
without it only the lookup and connect times are measured.

**What the numbers mean.** **Mbit/s** = million bits per second (internet speeds are sold in
Mbit/s; divide by 8 for MB/s). **Average** counts from the first byte received; **peak** is the
best half second. **ms** = thousandths of a second, **µs** = millionths. **Median** = the middle
value, **99% under** = all but the slowest 1%, **jitter** = how much the time changes from one try
to the next, **lost** = UDP packets that never arrived. Internet results vary with the time of
day, Wi-Fi, other traffic and the server.

**Safety and privacy:** no IP address, MAC address, Wi-Fi network name or host name is shown or
saved; only the IP version used. Extra hosts for the connect-time test (`--hosts` on the command
line) are shown by name; one typed as a numeric address is shown as "host N (a numeric address)",
so it never lands in the saved result. A speed test server given with a port
(`https://host:8443`) is timed on that port too. The result is saved to `~/.cache/srs/bench-net.txt` and added to
the [Benchmark History](#910-benchmark-history). Tested on one PC on a wired connection only - see
the note at the start of this chapter.

### 9.17 GPU Benchmark

**In plain words:** how fast your graphics card (GPU) does sums and moves data. It runs short
pieces of work on the GPU through **Vulkan** (the graphics and compute interface that every modern
Linux GPU driver offers - the same one many games use) and checks every answer, so a wrong answer
is reported instead of a fast number. **Higher is better**, except for the latency row, where
lower is better.
Open: the **Benchmarks & Stress** page -> **GPU Benchmark...**, or Menu -> Benchmarks & Stress ->
GPU Benchmark... in the classic view. Command line: `sysreport-search gpu`.
Controls: **GPU** (Default = the first discrete graphics card; open the list to pick another - SRS
reads the list only when you open it: like `vulkaninfo`, opening the list names your GPUs through
Vulkan, and no work is sent to a GPU until you answer Yes), **Seconds per test** (up to 60, default 1),
**Memory test size** (0 = auto, 256 MiB on most cards; a bigger size is lowered to a quarter of the
video memory and of the PC's memory, and the result says so), **Run** (asks first), **Stop**. The line under the controls
says whether Vulkan is installed. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

**What it measures.**

- **FP32, FP16, FP64 multiply-add** - floating-point maths (numbers with a decimal point) at
  three precisions: FP32 (single precision) is what games and most GPU programs use, FP16 (half
  precision) is used by AI and some effects, FP64 (double precision) by science programs. In
  **GFLOPS** - billions of operations per second. Most gaming cards do FP64 at only a small
  fraction of their FP32 speed; that is normal. A card or driver without FP16 or FP64 says "not
  supported". FP16 is measured two ways (4.1):
  - **FP16 multiply-add (packed pairs)** - two FP16 values per instruction
    ([packed maths](GLOSSARY.md)). This is the FP16
    test SRS has always had (only the name is new in 4.1), so older results compare with it.
  - **FP16 multiply-add (one value at a time)** (test word `fp16s`) - the same work with one FP16
    value per instruction. Next to the packed row it shows what working on pairs gains on your card
    (on the tester's Radeon RX 9070 XT little: one value at a time came out at 0.95x packed).
    Before adding it, the machine code the Radeon Vulkan driver (RADV) makes for an RX 9070 XT was
    checked (without running anything on the card): the packed test uses the packed instruction and
    this one really stays one value at a time.

  On Radeon RX 7000 and 9000 cards packed FP16 is expected to come out at about the FP32 speed, and
  a note under the result says so: on the author's Radeon RX 9070 XT it measured about 1.04x the FP32
  speed. Working on pairs does not double FP16 there. On these cards FP16 is faster mainly through
  the card's [matrix units](GLOSSARY.md), which this page does not use (see the matrix-unit rows of
  [GPU Compute](#919-gpu-compute-vulkan-vs-hip-vs-cuda-vs-opencl); on the RX 9070 XT, with the
  tester's everyday GPU tuning, the vendor-library row measured about 148 TFLOPS at 4096 x 4096; on Vulkan the other row is SRS's own kernel). The note also shows on Radeon graphics with the same
  graphics core built into a processor (for example the Radeon 780M); only the RX 9070 XT was
  measured.
- **INT32 multiply-add** - whole-number maths, in **GIOPS** (billions per second).
- **Video memory read, write and copy** - how fast the GPU uses its own memory, in **GB/s**
  (1 GB = 1,000,000,000 bytes).
- **Upload and Download** - how fast data moves between the system memory and the graphics card,
  over the PCIe slot, in GB/s.
- **Dispatch latency** - how long the GPU takes to answer an empty piece of work, in **µs**
  (millionths of a second); lower is better.

On a GPU built into the processor (integrated graphics) the memory rows measure the system RAM it
shares, and the page says so.

**Reading the result.** Compare runs on the same PC, with matching SRS builds and the same graphics
driver version: a driver update alone can change the numbers, and the page says which driver ran.
Much lower numbers than last time usually mean heat, a power-saving setting or another program
using the GPU. Upload / download well below what the slot should give can mean the card sits in a
slot with fewer lanes or its link has dropped to a slower speed. A **WRONG RESULT** means the GPU
computed something wrong - usually too much overclock or undervolt, too much heat, or a faulty
card; run [GPU Burnin](#918-gpu-burnin) to check. FP16 packed pairs at about the FP32 speed is
no fault on Radeon RX 7000 / 9000 (measured on a Radeon RX 9070 XT: about 1.04x; see above). In the [Benchmark History](#910-benchmark-history) `fp16` has always meant packed
pairs; the new test writes `fp16s` (4.1), which older lines never contain.

**Safety:** Run **asks first**, naming the GPU and the time (about 18 seconds at the defaults),
and says that the GPU works at full load and that an unstable GPU overclock or undervolt can crash
the PC or the display driver under that load. The work is cut into pieces of about 25 ms, one at a
time, so the desktop stays usable; a GPU that stops answering ends the run cleanly with the results
so far; Stop ends it at once. The benchmark never changes clocks, voltages or fans, and keeps Vulkan overlays
such as MangoHud out of the run. Vulkan is loaded when needed: without it the window says "not
available" and the rest of SRS works as before. The result is saved to
`~/.cache/srs/bench-gpu.txt` and added to the [Benchmark History](#910-benchmark-history). Tested
on a software GPU only - see the note at the start of this chapter.

### 9.18 GPU Burnin

**In plain words:** a stress test for the graphics card, like the CPU part of Stress & Burnin is for the processor. It
keeps the GPU as busy as it can be with large matrix multiplications (big blocks of sums) for as
long as you choose, and checks every single result. A healthy card gets the same answer every
time; a card that is pushed too far (overclocked, undervolted, too hot, short of power) sooner or
later gets one wrong. **0 errors = PASS.** While it runs you see the temperatures, power, clock
and fan speed live.
Open: since 2.3.1 GPU Burnin is part of **Stress & Burnin** ([9.1](#91-stress--burnin-cpu-and-gpu)):
tick **GPU Burnin (built-in)**, untick **CPU load** to test only the GPU, and set its time or **Sync to
CPU stress time**; the old "GPU Burnin" entries open it that way. Command line (unchanged):
`sysreport-search gpu-burn`.
Controls (under **GPU options** in Stress & Burnin): **Back end** (see below; Auto = Vulkan), **GPU** (the first GPU, All GPUs, or one from
the list; the list always comes from Vulkan, like `vulkaninfo`: it names your GPUs and sends them no
work. With ROCm / HIP, CUDA or OpenCL as the back end, SRS starts that runtime only after you
answer Yes and then finds the GPU you picked in its own list by its PCI address), **Precision** (FP32, or FP64 for the double-precision units), **Seconds** (default 60;
600-1800 s, 10-30 minutes, checks an overclock or undervolt properly), **Stop at °C** (default
100; up to 110 after the one-time question in [9.1](#stop-limits-over-100-c)), **Run** (asks first), **Stop**. The line under the controls says which back ends are
installed. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

**The four back ends, in plain words.** A program can talk to a GPU in several "languages". SRS
can use four of them, and you choose which:

- **Vulkan** - the modern graphics and compute interface that every current GPU driver on Linux
  speaks (AMD, Intel and NVIDIA). Nothing extra to install. The default, and the right choice for
  most people.
- **ROCm / HIP** - AMD's own compute platform, used by AI and science programs on AMD cards. Only
  there if you installed ROCm.
- **CUDA** - NVIDIA's compute platform, used by most AI programs. Needs the NVIDIA driver. If your
  "CUDA" is really **ZLUDA** (a translation layer that runs CUDA programs on an AMD card), SRS
  notices and calls it **CUDA (ZLUDA)**. SRS's CUDA tests are built in, so the NVIDIA CUDA toolkit
  is not needed ([9.20](#920-the-nvidia-cuda-toolkit-optional)).
- **OpenCL** - the older compute interface that works across makers. Every OpenCL driver you have
  (ROCm, Mesa Rusticl, NVIDIA, PoCL on the CPU ...) shows as its own choice.

**A harder load since 2.4.** GPU Burnin now uses a faster, "register-blocked" matrix multiply on all
four back ends: each thread works out 16 results at once from data kept in its own registers, which
keeps the card's arithmetic units much busier. On the author's Radeon RX 9070 XT (FP32, 0 errors):
CUDA via ZLUDA 5.3 -> 17.2 TFLOPS, Vulkan 6.2 -> 16.2, OpenCL 3.4 -> 13.4, ROCm / HIP 3.4 -> 13.0 - the card draws more power
and gets hotter, as a burn-in should make it. The summing order is unchanged, so every result is
still checked the same way. The result's **Kernel** line says which matrix multiply ran; if the new
one cannot be used, the older one runs (on HIP then hipBLAS). `SRS_GPUBURN_SIMPLE=1` forces the older
one for comparing. The GPU Compute comparison ([9.19](#919-gpu-compute-vulkan-vs-hip-vs-cuda-vs-opencl))
keeps the older kernel, so its numbers stay comparable with 2.3.

**A second load for the video memory: VRAM pattern (new in 3.0).** `sysreport-search gpu-burn --load vram` tests the
graphics card's **memory** instead of its arithmetic. It fills most of the free video memory with changing patterns
(an address hash, its inverse, a checkerboard, a walking one), reads every value back and compares it with what was
written there. **It stops at the first wrong value: FAIL.** A run passes only after at least one whole pass over the
filled memory and then the *closing check*: every part is read back once more, without a new pattern. Then it ends
with a **bandwidth probe**: seven timed runs of copies inside the video memory, and their middle value in GB/s. Only
the copies are timed; the last copy of each run is then compared with its source. A run too short to read all of
the filled memory back ends early, without a verdict.

How much it fills: on a graphics card 70 % of what the driver reports free, or half of the video memory when the
driver gives no free figure. On an integrated GPU (its "video memory" is the PC's RAM) at most 512 MiB. On a software
renderer 32 MiB. A driver that says nothing is free: the run does not start. A graphics card with less than 512 MiB to
fill (for example while a game holds nearly all of its memory): the run does not start either, because so small a fill
can sit in the GPU's own cache and the memory chips would not be checked (3.0). From 512 MiB to 1 GiB it runs, but the
result says plainly that **only part of the video memory was tested**, and how much (for example "PASS (only 700
MiB)" and "700 MiB of 16304 MiB"); the same note is in Benchmark History and in the VRAM search's step results. If the driver refuses the bandwidth
probe's 256 MiB buffer and only a smaller one fits, the report gives no bandwidth for the same reason (the verdict
stands). The first fill goes to the GPU one part
at a time, so the desktop is not held up by one long piece of work.

Why the bandwidth matters: graphics memory re-sends data that arrived wrong without telling anybody, so memory
clocked too fast can pass with 0 wrong values and only get **slower**. Compare the bandwidth between memory clocks
(SRS Burner's *Find best VRAM speed* does exactly that, [9.23](#923-srs-burner-gpu-tuning)). It runs on the
**Vulkan** back end only, and it is in the command line and the VRAM search only: the GPU options of Stress & Burnin
still run the matrix load. The temperature limit watches the hotspot (or edge) and, when the card has one, the
memory's own sensor too. Other programs that need video memory while it runs, the desktop too, can become slow,
stutter or fail. Tested so far only on a software renderer (lavapipe) and, for the stop at the first wrong value,
the closing check and the fill one part at a time, only in a test that stands in for the GPU in the PC's memory.
It has not run on a real card.

A back end that is not installed says "not installed" with a hint about what to install; the
others still work (the window checks which are installed in the background when it opens, since
ROCm's libraries are large). Testing through more than one back end tells you whether a problem is
the card or one particular driver. A software renderer such as **llvmpipe** (Mesa's Vulkan driver
that runs on the CPU, installed on many desktops) is never burned as if it were a GPU: Auto, The
first GPU and All GPUs skip it, and picking it says it is not a GPU. On the command line,
`sysreport-search gpu-burn --list` lists the devices of every back end - that starts each runtime
(ROCm / HIP, CUDA, OpenCL) but runs no work on a GPU; `--list --backend vulkan` reads only Vulkan's
list. On a PC with an RDNA4 card (4.0) ROCm's HIP and CUDA through ZLUDA are not started for the list unless you add
`--allow-rocm-rdna4`: they say "not started (ROCm on RDNA4: use --allow-rocm-rdna4 to list it)". ROCm's OpenCL devices are
listed by name (nothing is opened); a listed device that the ROCm question covers - on such a PC every ROCm OpenCL device, and
with `--allow-rocm-rdna4` every HIP and ZLUDA device, whichever card it is on - ends in "ROCm on RDNA4: asked before use"
("allowed (your choice)" with `--allow-rocm-rdna4`, "skipped (your choice)" with `--skip-rocm-rdna4`).

**Reading the result.** **PASS** = no wrong result in the whole run. **FAIL** = at least one
wrong result: errors usually mean too much overclock or undervolt, too high a temperature, a weak
power supply, or a faulty card or video memory - undo the overclock or undervolt and run it again.
**Ended early** = a safety rule stopped it (see below); the page says which. **Stopped** = you
pressed Stop (no errors so far). The page also shows the highest edge, hotspot / junction and
memory temperatures, power, clock and fan speed, the average speed in GFLOPS, the number of
multiplications, the matrix size, the back end and the driver version. "not available" means the
card or driver does not report that sensor (for example NVIDIA's own driver gives Linux no
temperature). When the card reports **no temperature at all**, the temperature limit cannot work:
the live readout says "no temperature sensor: limit not active" and the result says the same, so
watch the card yourself (or use a back end and driver that report it).

**Safety - what stops it by itself.** Run asks first, and **No** is the default answer. The
question says that the GPU will draw a lot of power and get hot, that a bad overclock or undervolt
can crash the PC or the display driver, and that a weak power supply or poor cooling can make the
PC shut down. For the VRAM pattern load the question also says how much video memory it fills and that the
desktop can stutter. GPU Burnin then ends by itself when:

- the GPU reaches the **temperature limit** (default 100 °C, 50-110; the hotspot / junction temperature
  when the card reports one, else the edge temperature; with the VRAM pattern load also the memory's own
  temperature, when the card reports one);
- a temperature sensor that could be read **stops answering** (4 reads in a row, about 1 second): the limit cannot work
  without it, so the run ends the same way as at the limit (3.0) - the result says "a temperature sensor stopped
  answering (the GPU was not reported too hot)", so you can tell the two apart. A sensor that cannot be read when the run starts (a
  card that is asleep can refuse at first) is still watched as soon as it answers;
- the driver reports **any error**, or the GPU **stops answering** (device lost);
- one piece of work takes **more than 2 seconds** (each should take about 20 ms);
- you press **Stop**.

If a GPU driver call never comes back at all (a hung driver), SRS waits 15 seconds after the end,
then ends the run with "the GPU driver did not come back" and leaves the GPU alone; restart SRS
(or the PC) before the next GPU test; until then the next GPU test, and CPU Burnin, say so ("a GPU
call did not return earlier; restart SRS"). With **All GPUs**, a card that cannot start (for example
it cannot do FP64, or with the VRAM pattern load it has no free video memory to fill) is marked **COULD NOT START** in the table and the others go on; the verdict
(PASS / FAIL) comes from the cards that ran, with a note saying how many could not start (if none
could start, the run says that); a bigger matrix that does not fit in a small card's
memory just keeps the size that worked. **Wrong results always win (3.0):** a card that got a wrong result
makes the whole run FAIL and stays FAIL in the table, also when another card (or the same one) ended the run first,
for example at the temperature limit.

**GPU Burnin never changes clocks, voltages or fans** - it only reads them (only SRS's GPU service changes GPU
settings, [9.23](#923-srs-burner-gpu-tuning)). GPU Burnin does not start
while Stress & Burnin or another benchmark runs, and Stress & Burnin does not start until it has finished (its status line says "not started" and why).
The result is saved to `~/.cache/srs/bench-gpuburn.txt` and added to the
[Benchmark History](#910-benchmark-history). The idea of comparing every result with the first
one comes from gpu-burn by Ville Timonen; the code is SRS's own. Tested on the author's real card with
all four back ends (CUDA through ZLUDA; NVIDIA's own driver was not tried) - see the note at the start
of this chapter.

**For other programs (2.6).** A program that wants to use GPU Burnin as its test - for example a tool that
searches for the lowest stable voltage one step at a time - can run
`sysreport-search gpu-burn --yes --json`: the result then comes as one line of JSON (a plain-text format
programs can read), and the exit code says exactly what happened (0 PASS, 10 stopped, 11 wrong results,
12 could not start, 13 ended early or no verdict - with the VRAM pattern load also a run too short to read all of the
filled memory back; with the matrix load also a run whose set-up (opening the GPU, sizing the work) took more than
half of its time, so less than half of it was real load (3.0); a run that would have passed while the kernel-log
watch lost lines (below) - 14 a GPU reset, 15 the temperature limit or a temperature sensor that stopped answering). Add **`--watch-kernel`** and
SRS also watches the kernel log (the system's own diary) while the test runs and for 5 seconds after it.
That matters because a GPU that is pushed too far often does not fail *inside* the test: the driver notices
that the GPU stopped answering, restarts it (a *GPU reset*), and the program that crashes is the desktop,
while the test's own numbers look fine. With the watch on, such a reset fails the run. (A line *Failed to
initialize parser* is only listed: it is a program still using what an earlier reset took away, not a reset of this
run.) With **All GPUs** a reset of any of the run's GPUs fails it. If the kernel wrote faster than SRS could read
(the log *overran*), SRS says how many lines it lost - a reset among them would not have been seen - and a run that
would have passed then has **no verdict** (exit 13; *kernel log lines were lost - a GPU fault could have been missed*),
never a PASS (3.0). SRS masks the
PC's name and anything that looks like a UUID in the kernel lines it keeps. If the kernel log
cannot be read on your system, SRS says so instead of pretending that nothing happened (the JSON then has
`"kernel_watch":"unreadable"` and the exit code is the test's own: treat such a run as not watched). A run
that fails on the kernel log is also saved as FAIL in the report file and in Benchmark History. `--pci 0000:03:00.0`
picks the card by its PCI address. Without `--json` the command behaves exactly as before. Details and the
JSON fields: [CLI reference](CLI-REFERENCE.md#gpu-burn---gpu-burnin). This part was tested on a software
renderer, a fake GPU runtime and made-up kernel log lines, not with a real GPU reset.

### 9.19 GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL

**In plain words:** the same GPU work, run through every way of programming your graphics card
that you have installed (the four back ends explained in [9.18](#918-gpu-burnin)), on the same
card, and shown side by side. It tells you which one is fastest on your PC, and how much faster
the maker's own tuned library is than a plain program.
Open: the **Benchmarks & Stress** page -> **GPU Comparison...**, or Menu -> Benchmarks & Stress ->
GPU Comparison (Vulkan, HIP, CUDA, OpenCL)... in the classic view. Command line:
`sysreport-search gpu-compare`.
Controls: **GPU** (the card, picked by its Vulkan device; the other back ends find the same card
by its PCI address), a tick box per back end (only installed ones can be ticked; the tooltip of a
greyed one says what to install), **Seconds per test** (up to 60, default 1), **Large matrices**
(4.1: Off, 4096, 8192 or Auto (by video memory); SRS remembers your choice - see "Large matrices" below), **Run** (asks first),
**Run All** (2.5: ticks every installed back end, then runs), **Stop**.

**If a GPU runtime crashes (2.6.0).** The comparison runs in a separate SRS process, so a crash inside a
GPU driver or runtime no longer closes SRS. The status line says the test process crashed and names the
step it was on. If a back end crashes while it is *starting* - on an RX 9070 XT, ROCm 10.1's HIP crashes
as soon as ZLUDA's CUDA starts - SRS runs the comparison once more without it and says which one was left
out, so the other back ends still get compared. Nothing is wrong with SRS when this happens; the fix is
an update (or a rollback) of that runtime.

**Reading the table.** Each row is a test, each column a back end:

- **Own kernel** rows: SRS's own plain matrix multiplication - the same work on every back end,
  so these rows compare the back ends fairly.
- **Vendor library** rows: the maker's tuned library - hipBLAS for ROCm, cuBLAS for CUDA, CLBlast
  for OpenCL. Vulkan has none, so it says "not available". These rows show what real programs
  that use the libraries can get. The matrices are 1024 x 1024: enough to compare the back ends,
  but small for a big card, so these rows can come out well below the card's rated peak. The
  size is not the whole story, though (4.1): a library can only use the card's
  [matrix units](GLOSSARY.md) if it ships matrix-unit kernels for that card. A note under the table says
  which of the two applies (see the next two items).
- **FP16 matrix multiply, vendor library, matrix units** (4.1): the same FP16 multiply through the
  library made for the matrix units - **hipBLASLt** for ROCm / HIP, **cuBLASLt** for CUDA (with ZLUDA,
  cuBLASLt runs on hipBLASLt). It takes FP16 numbers in and out and adds up in FP32, as programs that
  use the matrix units do. Vulkan says "not available: Vulkan has no vendor library; its matrix-unit
  row is SRS's own kernel ("FP16 matrix multiply, own kernel, matrix units")" (4.2: see the next item),
  OpenCL "not available: OpenCL has no access to the matrix units", and a column without the library
  says it is not installed ("not available: hipBLASLt is not installed"). When the library offers
  nothing for this multiply on your card the cell says "hipBLASLt has no algorithm for this FP16
  matrix multiply on this card"; like the hipBLAS rows, the check of its result needs ROCm's runtime
  compiler (hipRTC). Like every row it is checked against the reference result. On ROCm it runs
  behind the same ROCm-on-RDNA4 question as the rest of the column (see below): the library is
  loaded only when this row runs, after your choice, never for the device list. Under ZLUDA the CUDA
  column's cuBLASLt runs on hipBLASLt, and its cuBLAS (the vendor library rows) on rocBLAS.
- **FP16 matrix multiply, own kernel, matrix units** (4.2): the same FP16 multiply again, this time
  with SRS's own program for the matrix units, on **Vulkan**. Vulkan has no vendor library, so SRS
  reaches the matrix units itself, through the driver's cooperative matrices (`VK_KHR_cooperative_matrix`,
  Vulkan's standard way to them). It takes FP16 numbers in and out and adds up in FP32, like the
  vendor-library row. The multiply is cut into tiles of the shape the driver offers, and the **how it
  ran** line under the Vulkan column names it, for example "FP16 matrix units: SRS's own kernel through
  VK_KHR_cooperative_matrix, tiles of 8 x 8 x 8 (FP16 in, FP32 sums), 32 threads per workgroup in
  subgroups of 8 (a software renderer: the matrix units are emulated on the CPU)" on lavapipe. On a
  graphics card the part in brackets says instead what SRS knows and does not know: "(the Vulkan driver
  decides how it runs them; SRS checked the machine code only of RADV for a Radeon RX 9070 XT, gfx1201,
  where it uses the matrix units. On other drivers and cards SRS cannot tell whether the driver uses the
  matrix units or ordinary vector instructions)". On a Radeon RX 9070 XT with RADV the line starts
  "FP16 matrix units: SRS's own kernel through VK_KHR_cooperative_matrix, tiles of 16 x 16 x 16
  (FP16 in, FP32 sums), 128 threads per workgroup in subgroups of 32", then that part in brackets
  (seen on the author's card; see "Tested on a real card" below). The checks are exact: the first result against SRS's
  own sums (entries spread over the matrix, two whole rows and every position of one tile block - the
  piece of the result that one workgroup works out, 4 x 4 tiles: 64 x 64 values at 16 x 16 x 16, 32 x
  32 on lavapipe; those positions are taken from blocks spread over the matrix), then every value of
  each timed result against that first one. A wrong one is WRONG RESULT, never a speed. When the Vulkan
  driver cannot run this kernel the cell says "not
  available" and the line under the column says why - one of: "this Vulkan driver has no
  VK_KHR_cooperative_matrix, Vulkan's way to the matrix units"; "this Vulkan driver lists
  VK_KHR_cooperative_matrix but does not offer it for compute shaders"; "this Vulkan driver lacks 16-bit
  storage, which SRS's matrix-unit kernel needs" (or "the Vulkan memory model", "full subgroups (subgroup
  size control)", "FP16 shader arithmetic" in place of "16-bit storage"); "the driver offers no FP16
  matrix-unit shape (FP16 inputs, FP32 sums, 8 or 16 wide)"; "the driver's subgroup sizes do not fit
  SRS's matrix-unit kernel"; "the Vulkan driver refused to switch on its cooperative matrices (creating
  the device with them failed)" (then the other Vulkan rows still run). Then nothing runs in this row:
  SRS never puts a plain vector-unit kernel under the matrix-unit name. The other columns say why they have no such row,
  and start nothing for it: ROCm / HIP "not available: SRS's own matrix-unit kernel is for Vulkan; this
  back end reaches the matrix units through hipBLASLt (the vendor-library matrix-unit row)" (CUDA:
  "... through cuBLASLt ..."), and OpenCL "not available: OpenCL has no access to the matrix units" (said
  once for both matrix-unit rows). Only GPU Compute switches the cooperative matrices on; GPU Benchmark
  and GPU Burnin run as before. On a software renderer (lavapipe, Mesa's Vulkan driver that runs on the
  CPU) the "matrix units" are emulated on the CPU, so that column's number says nothing about a
  graphics card; the how-it-ran line says so. **What SRS knows and does not know:** the Vulkan driver decides how it runs cooperative
  matrices. SRS checked the driver's own machine code for this kernel only for RADV (Mesa's Vulkan
  driver for AMD cards) on a Radeon RX 9070 XT (gfx1201): there it runs on the matrix units (WMMA
  instructions, tiles of 16 x 16 x 16). That check was made offline, by building the kernel with RADV
  without using the card; on the author's card the row then ran with those tiles and every result was
  right (see "Tested on a real card" below). On other drivers and cards SRS
  cannot tell whether the driver uses the matrix units or ordinary vector instructions for it.
- **FP16 library** (4.1, a line under a ROCm / HIP or CUDA (ZLUDA) column): SRS reads the names of
  rocBLAS's kernel files and the kernel names listed in them (it only reads files; no GPU work, no
  library is loaded for it) and, when **every FP16 file for your card is one of rocBLAS's generic
  "fallback" files and none of their kernels uses the matrix units**, says so - for example "rocBLAS has no matrix-unit kernels for
  gfx1201 (only generic fallback kernels), so the FP16 vendor-library row runs on the vector units only, far below what matrix
  units can do; hipBLASLt has them (see the vendor-library matrix-unit row)". ZLUDA's cuBLAS runs on rocBLAS, so the line shows under
  CUDA (ZLUDA) too. How that row compares with FP32 depends on the size: on the author's Radeon RX 9070 XT it measured 0.8x
  the FP32 library row at 1024 and at 8192, and 1.6x at 4096 - every time far below the vendor-library matrix-unit row (at 4096 about
  25.6 against 147.7 thousand GFLOPS). When the files show matrix-unit kernels, when they are tuned files without matrix
  units (a card that has none), or when SRS cannot read them, nothing is said. The line says only what
  the files show, never why. The "small size" note under the table is shown only when no column has
  this line.
- **"this OpenCL runtime is built with extra checks"** (3.1.1): shown under an OpenCL column whose
  platform version contains ".dbg", such as Arch's ROCm OpenCL ("OpenCL 2.1 AMD-APP.dbg (3686.0)").
  ROCm adds ".dbg" when its runtime was built with its extra checks switched on, as Arch's normal
  package is. Builds without them may be a little faster; SRS has not measured how much.
- **Multiply-add chain**, **video memory copy**, **upload / download** and **kernel launch round
  trip** (lower is better) work as in the [GPU Benchmark](#917-gpu-benchmark).
- **FP16 multiply-add chain, packed pairs (peak)** (4.1): FP16 multiply-adds that work on **pairs**
  of FP16 numbers at once ([packed maths](GLOSSARY.md)), between the FP32 and FP64 chains. On
  Radeon RX 7000 and 9000 cards packed FP16 is not expected to be twice as fast as FP32. How the FP16
  chain compares with the FP32 chain **of the same column** depends on the back end and its compiler:
  on the author's Radeon RX 9070 XT, in three runs, it was 1.06x on Vulkan (the GPU Benchmark, also
  Vulkan, measured about 1.04x) but 0.9x to 1.4x on ROCm / HIP, 1.3x to 1.4x on OpenCL (ROCm), 1.5x on
  OpenCL (Rusticl) and 2.4x to 2.8x on CUDA through ZLUDA. Those back ends run the FP32 chain more
  slowly than Vulkan, while their FP16 chains mostly came out close to Vulkan's, so a column whose FP32 chain is
  slow shows its FP16 chain well above it - that is no fault. FP16 is faster mainly through the
  card's matrix units (the matrix-unit rows: SRS's own kernel on Vulkan, hipBLASLt / cuBLASLt on ROCm and CUDA; the
  vendor-library row measured about 148 TFLOPS at 4096 x 4096 on the RX 9070 XT). A note
  under the table says so whenever this row ran (a note of its own: the GPU Benchmark's note speaks
  of about 1x FP32, which is right for Vulkan only). On ROCm / HIP and OpenCL SRS compiles this
  small FP16 program on your PC; on CUDA it is built in (no compiler needed) for cards of compute
  capability 5.3 and newer (ZLUDA reports 8.5 unless its `ZLUDA_CC` setting says otherwise, as its
  source code shows: ZLUDA v7-preview.23, `zluda_common/src/constants.rs`). It is a program of its own, so a driver or compiler
  without FP16 costs only this cell, which says why ("this OpenCL driver has no FP16 (cl_khr_fp16)",
  "hipRTC refused the FP16 kernel (...)", "FP16 arithmetic needs compute capability 5.3 or newer (this
  one: 5.0)"); the other rows run as before. The ROCm OpenCL upload and download stay plain read /
  write calls (4.1 checked: on a quiet PC they measured 98-99 % of Vulkan).
- **how it ran** (a line under the table, new in 2.6): shown when a back end's kernels were built,
  or its copies made, in a special way so that the comparison is fair. A graphics card runs its
  threads in groups called *waves*. The Vulkan driver builds its programs for 64 threads per wave,
  AMD's own compiler (ROCm / HIP and ROCm's OpenCL) for 32 unless it is asked, and on Radeon RX 7000
  and 9000 cards 32 uses only half of the card's arithmetic unit in these tests. So SRS asks for 64
  there too, and the line says "FP32 own kernels built for 64-wide waves ... (set SRS_GPU_WAVE=32 to use the
  compiler's default, 32-wide waves, instead)". On OpenCL (Rusticl) the
  line says that the run is timed on the host (Rusticl's own timing makes it wait after every
  command, which halved some rows) and that upload and download are copied by the GPU from a buffer
  in system memory, as in the Vulkan test, because Rusticl's plain read and write calls copy on the
  CPU and are slow. The work and the checks are the same either way. If a compiler or driver
  refuses one of these, SRS falls back to the plain way and the line says what was refused.
  `SRS_GPU_WAVE=32`, `SRS_CL_TIMING=events` and `SRS_CL_XFER=plain` switch the three off, to
  compare with older SRS versions. If a column built for 64-wide waves ever shows WRONG RESULT, run
  it once more with `SRS_GPU_WAVE=32` before suspecting the card. GPU Burnin does none of this: it
  runs exactly as in 2.5. What it brought, measured on my Radeon RX 9070 XT (10 s per test, the build
  before and the build after in one session, Vulkan = 100%): the FP32 multiply-add chain on ROCm / HIP
  went from 38% to 78% and on OpenCL (ROCm) from 38% to 75%; the launch round trip from 105 to 17
  millionths of a second on ROCm / HIP and ZLUDA, 106 to 21 on OpenCL (ROCm) and 310 to 40 on Rusticl;
  Rusticl's upload from 25.9 to 53.0 GB/s and its download from 5.25 to 52.6 GB/s. It did not help
  everywhere: the own-kernel FP32 matrix multiply on ROCm / HIP and OpenCL (ROCm) stayed near 60%, and
  the multiply-add chain on ZLUDA near 40%. Other graphics cards were not measured.
- **Kernel launch round trip** needs a quiet PC: it measures a few tens of millionths of a second,
  and other programs using the CPU make it look slower.
- `*` marks the fastest in each row. **(85%)** after a number means that column reached 85% of
  Vulkan's speed in that row (above 100% = faster than Vulkan).
- **CUDA (ZLUDA)**: your CUDA library is really ZLUDA, which runs CUDA programs on an AMD card.
  Since 2.3 SRS's CUDA kernels are **built in** (pre-compiled as PTX), so every CUDA row runs
  without the NVIDIA runtime compiler (NVRTC), which ZLUDA does not have. The CUDA column's
  **software** line says "own kernels built in (PTX)". Only when the graphics driver refuses the
  built-in kernels do the CUDA rows say "not available": on a PC with an NVIDIA graphics card they point to
  [Options -> NVIDIA CUDA toolkit](#920-the-nvidia-cuda-toolkit-optional); without one (ZLUDA) the toolkit is
  not offered and would not be used, so update ZLUDA (either way, please report your driver or ZLUDA version). ZLUDA's cuBLAS has no FP64 matrix multiply, so with ZLUDA the **FP64
  matrix multiply, vendor library** row says "not available: cuBLAS on this driver does not support
  FP64 matrix multiply" - expected, not a fault. On the author's Radeon RX 9070 XT with ZLUDA every
  other CUDA row ran (2026-10-29: own-kernel FP32 matrix multiply 5377 GFLOPS, cuBLAS FP32 16392, cuBLAS FP16 77046, own-kernel FP64 860 GFLOPS).
  Note (2026-12-11): on the same card the cuBLAS FP16 row now measures about 11,000 GFLOPS. ZLUDA
  7-preview.21 and .23 pass cuBLAS's FP16 multiply to rocBLAS, and rocBLAS has only its generic
  fallback kernels for this card (gfx1201), both in the installed rocBLAS 10.2 and in the earlier
  10.1 package (checked in the Arch Linux Archive). Which ZLUDA version gave the 2026-10-29 figure is
  not known, so that figure is not explained yet.
- **ROCm / HIP** still needs its runtime compiler (hipRTC, part of ROCm) for its own-kernel rows
  and, for the error check, its library rows; without it they say so and are not run.
- **FP64 on OpenCL**: some OpenCL drivers (often Mesa's Rusticl) have no double precision. The
  FP64 rows then say "not available: this OpenCL driver has no FP64 (double precision)".
- Every **OpenCL driver** is its own column, for example "OpenCL (ROCm)" and "OpenCL (Rusticl)" on
  the same card. Drivers that run on the CPU (PoCL) are marked CPU.
- **not installed** means that back end is not on this PC; the line under the table says what to
  install. The other columns still run.
- **not run** means that test did not run because the GPU hung or stopped answering earlier in
  the run: after that, SRS does not touch the GPU again through any back end (a GPU that is having
  trouble should be left alone), and the line under the table says what happened.

Compare results only between matching SRS builds and the same driver and runtime versions; the page
lists each column's version.

**Large matrices (4.1).** Off by default, so a result stays comparable with every earlier one. With
**4096** or **8192** (command line: `--matrix-large 4096`, `8192`, `auto`) six more rows run after the
1024 rows in each column: FP32 own kernel, FP32 vendor library, FP16 own kernel (Vulkan), FP16 vendor
library, FP16 matrix units and (4.2) FP16 matrix units, own kernel (Vulkan), each titled with its size ("FP16 matrix multiply, vendor library, 8192 x
8192"). FP64 stays at 1024 (gaming cards run it slowly). **Auto** picks 8192 when the card is a graphics
card of its own with 8 GB of video memory or more, 4096 with 3 GB or more, and no large rows on an
integrated GPU, a smaller card or when SRS cannot tell (only Vulkan says whether a card is one of its
own); the **Sizes** line says what Auto chose and why. Before anything is sent to the card at a new
size SRS checks two things, and a cell it leaves out says why ("not available: ..."):

- **Time.** The size goes up one doubling at a time (1024, 2048, 4096, 8192), and the next size is tried
  only when eight times the time of one multiply at the size before, plus half again, stays under half
  a second - so no single piece of GPU work can take long enough to look like a hung GPU (the 5-second
  watchdog is not changed) or freeze the desktop. Example: "not run at 8192: one multiply at 4096 already
  took 0.05 s here, so 8192 would take about 0.40 s, 0.60 s with SRS's 1.5x safety margin; SRS keeps
  each piece of GPU work under half a second". The check uses the time with the margin, so a size
  whose plain estimate is a little under half a second (here 0.40 s) is still left out. On Vulkan the
  same check runs once more inside the back end, with the time of one multiply at the size itself
  ("not run at 8192: one multiply took 0.40 s here, 0.60 s with SRS's 1.5x safety margin; ...").
  The in-between sizes cost one multiply each and are not shown.
- **Memory.** The cell runs only when about six matrices plus 256 MiB fit in half of the card's video
  memory and twice the system memory it needs is free (at 8192: about 1 GiB of video memory for FP16,
  1.75 GiB for FP32). When the card's video memory is not known, 8192 is not tried (4096 only when you
  asked for it).

The Vulkan column checks once more on its own before a large multiply: the four matrices must fit in the free
video memory the driver reports, and its first multiply at that size is timed; a size that would not fit or
would make one piece of GPU work longer than half a second is "not run at ..." with the reason, never an error.
A back end may round the size or cap it (FP16 stays exact up to 8192 with SRS's test pattern); a line
under the column then says the size it really ran at. The percentages compare cells of the same size
only. A large row costs about its seconds plus its preparation (about 1 s at 4096, 3 s at 8192: the
matrices are filled, uploaded and multiplied once for the reference), and the time in the start question
counts it. The history line gets `large=` and the large results (see below).

Bigger is not always faster: on the author's Radeon RX 9070 XT the FP16 vendor-library and matrix-unit
rows gave their highest figures at 4096 (matrix units about 148 TFLOPS), not at 8192 (about 103 TFLOPS),
although Auto picks 8192 on that card. So the note under the table says that at the large size the vendor
libraries *can* come closer to the card's rated peak, not that they will.

**Tested on a real card (4.2).** The new Vulkan matrix-unit row ran on one card: the author's Radeon RX 9070 XT
with RADV, the card at its default settings except a raised power limit (374 W), so these are not stock numbers
(the 4.1 figures above were measured with an overclock and undervolt). GPU Compute ran twice with all five back
ends (ROCm allowed), 20 seconds per test, once with Large matrices on Auto (8192) and once with 4096. The
how-it-ran line read "FP16 matrix units: SRS's own kernel through VK_KHR_cooperative_matrix, tiles of 16 x 16 x 16
(FP16 in, FP32 sums), 128 threads per workgroup in subgroups of 32" and then the part in brackets; there was no
WRONG RESULT, no hang and no GPU reset. The FP16 matrix multiply on the matrix units, in TFLOPS (thousand GFLOPS):

| Size | SRS's own kernel (Vulkan) | hipBLASLt (ROCm / HIP) | cuBLASLt (CUDA through ZLUDA) |
|---|---|---|---|
| 1024 x 1024 (first run / second run) | 60.5 / 60.5 | 51.7 / 50.7 | 60.0 / 59.0 |
| 4096 x 4096 | 78.8 | 137.8 | 136.8 |
| 8192 x 8192 | 61.7 | 99.1 | 99.0 |

In plain words: at 1024 SRS's own kernel was the fastest of all back ends in both runs (only just ahead of
cuBLASLt); at the large sizes the vendor libraries, tuned by the card's maker, were well ahead - SRS's kernel
reached about 57 % of hipBLASLt at 4096 and 62 % at 8192. Against SRS's own FP16 kernel on the ordinary vector units
(the row "FP16 matrix multiply, own kernel" on Vulkan) the matrix units were about 8.7x faster at 1024, 11.4x at
4096 and 12.2x at 8192. Other cards and drivers will give other figures.

**History (4.1).** The comparison's line in the [Benchmark History](#910-benchmark-history) also records
`fma16` (the packed FP16 chain), `gemm16lib` (FP16 vendor library), `gemm16mx` (FP16 matrix units) and,
since 4.2, `gemm16ownmx` (FP16 matrix units, SRS's own kernel; 0 where it is not available) per column,
and with large matrices `large=8192` in the settings (`large=auto:8192` when Auto chose it) and "large
8192: gemm32 ..., gemm32lib ..., gemm16 ..., gemm16lib ..., gemm16mx ..., gemm16ownmx ..." per column.
Lines from older versions have none of these, so they are never mistaken for one another.

**ROCm (HIP and OpenCL) on an RDNA4 card (4.0).** On RDNA4 cards (the Radeon RX 9000 series, "gfx12xx") ROCm compute has
hung the graphics card on the author's Radeon RX 9070 XT: first through ROCm's OpenCL platform (the "OpenCL (ROCm)" column),
then through ROCm's HIP (the "ROCm / HIP" column) in a run where the OpenCL column had been left out. The screen goes black for
a moment, the card is fully reset and what is in video memory is lost. So whenever ROCm - HIP or ROCm's OpenCL - would run on an
**RDNA4** card, SRS **warns you before it opens anything on it** and lets you make one choice for every ROCm path on that card:
"On RDNA4 cards (Radeon RX 9000), ROCm compute has hung the GPU and caused a full GPU reset on the author's PC (the screen goes black for
a moment and what is in video memory is lost). The Vulkan back end runs the same work safely on these cards." The window's
dialog, "ROCm (HIP and OpenCL) on this graphics card", has two buttons. **Skip ROCm on this card** leaves both ROCm columns out
("not run"; HIP is not even started) and the run goes on with Vulkan, and with another OpenCL platform for the same card such as
Rusticl, or CUDA, where there is one; GPU Burnin with the HIP or OpenCL back end then runs on the Vulkan back end instead (an
OpenCL run first takes another OpenCL platform's entry for that card when there is one). If nothing else was ticked, nothing
runs. **Carry on anyway** runs ROCm as before. Either way the saved report has a "ROCm on RDNA4" line saying which you chose
and naming the RDNA4 card that caused the question ("... asked because of the card at PCI 0000:03:00.0 (RDNA4)").
SRS tells the card from the kernel's graphics generation (read only:
`/sys/bus/pci/devices/<address>/ip_discovery/die/0/GC/0/major`, 12 = RDNA4): for HIP it reads that before HIP is started,
so asking or skipping never starts ROCm's HIP; for OpenCL it asks the OpenCL drivers for their names and the card's PCI
address. So the choice comes before HIP or ZLUDA is started and before any ROCm OpenCL context; the OpenCL platform and device
names (ROCm's too) are read before it, through the OpenCL loader's platform query. The system report follows the same line
without asking: on a PC where an AMD card is RDNA4 (or cannot be told) its **OpenCL** page runs only `clinfo -l`, the
platform and device names, because a full `clinfo` creates OpenCL contexts on every platform, ROCm's included; the page says
so ("ROCm on RDNA4: the full clinfo output is not read here, ..."), and you can run `clinfo` yourself to see the rest. If the kernel does not say, the card's name decides (gfx12xx, RX 9070 / 9060), and **a card SRS cannot classify is
treated as RDNA4 and warned about** (an AMD card, or one whose maker cannot be read) - a needless question is better than a
missed one. Rusticl, Mesa Clover and other makers' drivers are not asked, and cards the kernel says are older are not asked
unless an RDNA4 card is also in the PC (see below); CUDA through ZLUDA
(which runs on ROCm's HIP: its start is a HIP start) on such a card is held back the same way - SRS knows the CUDA library is
ZLUDA's from the file alone and tells the card from /sys before ZLUDA is started. ROCm - HIP, ZLUDA and ROCm's OpenCL
alike - starts on every AMD card in the PC, not only the tested one, so SRS asks whenever **any** AMD card in the PC is RDNA4 (or
cannot be told) - also when you test another card, such as an integrated GPU - and the question names that card ("ROCm starts
on every AMD card in the PC, so it would also start on the card at PCI 0000:03:00.0 (RDNA4)"; on a PC with one AMD card,
"ROCm would start on the card at PCI 0000:03:00.0 (RDNA4)"). With **Carry on anyway** ROCm
starts on every AMD card in the PC. For OpenCL the window looks by starting a small helper program that lists the platforms; if it has not answered after 10 seconds (a stalled OpenCL driver) SRS stops that helper and, because it could not check, **shows the warning as if ROCm on an RDNA4 card were there** - SRS waits up to 10 seconds for the check and the window is greyed meanwhile. On the command line, when you work at a terminal and give no flag, `gpu-compare` and `gpu-burn` ask
(after their normal start question): type `CARRY ON` to use ROCm, or `SKIP` (or just Enter) to skip ROCm on that card;
`--yes` does **not** answer this question. Without a terminal (a script, a pipe) they refuse with exit 2 unless you
pass `--allow-rocm-rdna4` (carry on) or `--skip-rocm-rdna4` (skip ROCm on that card); the earlier names
`--allow-rocm-opencl-rdna4` and `--skip-rocm-opencl-rdna4` still work and mean the same, now for HIP too. GPU Burnin with the
HIP or OpenCL back end - also with the **Auto** back end when Vulkan finds no GPU, so HIP or OpenCL would be used - asks the
same way: a window dialog in Stress & Burnin, and the same flags on `gpu-burn`. Your answer belongs to that one run only; the
next run asks again. SRS Burner's searches (`burner search ... --backend hip` or `opencl`) take the same two flags and pass
them to every step's `gpu-burn`; without one, the first step is refused and the search stops (the Burner window searches on
Vulkan, so it never asks).

**Safety:** Run asks first, naming the back ends, the GPU and the time (about 26 seconds per back
end at the defaults, more with large matrices) and that the GPU works at full load; an unstable GPU overclock or undervolt
can crash the PC under that load. ROCm / HIP, CUDA and OpenCL start only after your Yes. The work
is cut into short pieces, a GPU that fails ends its column cleanly, Stop ends the run at once, and
this benchmark never changes clocks, voltages or fans. The result is saved to
`~/.cache/srs/bench-gpucompare.txt` and added to the [Benchmark History](#910-benchmark-history).
HIP, CUDA on NVIDIA and OpenCL were not run on real hardware by the author (CUDA through ZLUDA was,
on one card) - see the note at the start of this chapter. Which CUDA libraries SRS loads, and when,
is under "Things to know about the GPU tests" at the start of this chapter (3.0: on a PC without an NVIDIA card only ZLUDA's).

### 9.20 The NVIDIA CUDA toolkit (optional)

**In plain words:** the NVIDIA CUDA toolkit is NVIDIA's free set of developer tools for running
programs on NVIDIA graphics cards. SRS only needs one small part of it: the **runtime compiler
(NVRTC)**, which turns SRS's test code into instructions the graphics card understands while SRS
is running. Since SRS 2.3 the CUDA tests come **pre-built**, so most people do not need the
toolkit: GPU Burnin and every CUDA row of the GPU Compute comparison run without it. SRS only
uses the compiler when the graphics driver refuses the pre-built tests. The toolkit can be large
(on Arch Linux about 2.4 GB to download and 5.2 GB on disk), and on AMD computers that use ZLUDA,
installing it can break or remove ZLUDA.

**When SRS asks.** The first time you press **Run** in GPU Burnin (back end CUDA) or the GPU
Compute comparison (CUDA ticked) - and only when it matters: there is an NVIDIA graphics card and
NVRTC is not installed. **Without an NVIDIA card it is not offered at all (3.0):** SRS never uses
NVIDIA's NVRTC there, and with ZLUDA, ZLUDA provides its own CUDA libraries - the Options window then
says "not offered" and why, its button is greyed (labelled **Install...**, never "Install anyway..." there), and `cuda-toolkit --install` does not start. Only a card that uses NVIDIA's own driver counts as an NVIDIA card here and for GPU Burnin's CUDA (not one on `vfio-pci` for a virtual machine, or on `nouveau`). The question explains the above, shows what was
found, the exact install command and its size, and has three buttons:

- **Install...** - see "Installing" below. The question still counts as asked: if you then cancel,
  SRS does not ask again until it is restarted.
- **Not now** - not asked again until SRS is restarted. The run goes on with the built-in tests.
- **Don't ask again** - never asked again (stored as `Ask CUDA Toolkit=0` in SRSDEF.ini).

After **Not now** or **Don't ask again** SRS says once: *You can install it later from Options >
NVIDIA CUDA toolkit for GPU tests...*. With ZLUDA on a PC that also has an NVIDIA card the question says the toolkit is **not
recommended**, shows the warning in red, and the button reads **Install anyway...**.

**Options -> NVIDIA CUDA toolkit for GPU tests...** shows the same explanation and the state:
NVIDIA card found or not, the CUDA library (NVIDIA's, ZLUDA, or none), NVRTC installed (with its
version and file) or not, and the install command for your Linux. Buttons: **Install...** (greyed
when NVRTC is already there or your Linux has no command), **Ask me again** (undoes "Don't ask
again") and **Close**. After an install the window checks again at once; no restart is needed.

![Options -> NVIDIA CUDA toolkit for GPU tests... on a PC with ZLUDA and no NVIDIA card: not offered](images/cuda-toolkit.png)

**Installing.** Nothing is installed without your click, and SRS shows the exact command first:

| Linux | Command SRS offers | Size |
|---|---|---|
| Arch Linux and Arch-based (CachyOS, EndeavourOS, Manjaro ...) | `sudo pacman -S --needed cuda` (the whole toolkit; Arch has no smaller package) | about 2.4 GB download, 5.2 GB on disk |
| Debian 13, Ubuntu 24.04 | `sudo apt-get install libnvrtc12` (only the compiler library) | about 20 MB download, 70 MB on disk |
| Debian 12, Ubuntu 22.04 | `sudo apt-get install libnvrtc11.2` | similar |
| Debian / Ubuntu without those | `nvidia-cuda-toolkit` if apt knows it; otherwise instructions: turn on Debian's contrib / non-free or Ubuntu's multiverse, then `sudo apt-get update` | several GB |
| Fedora, openSUSE, others | no command: instructions to add NVIDIA's CUDA repository from <https://developer.nvidia.com/cuda-downloads> and install only its `cuda-nvrtc` package | |

The Debian package names come from Debian's package archive; the Ubuntu ones are inferred from the
CUDA version of Ubuntu's `nvidia-cuda-toolkit` source and were not looked up one by one. That is why
SRS first asks apt (`apt-cache show`, read-only) which of them exists, and offers only that one.

SRS opens a **terminal window** (Konsole, GNOME Terminal, Xfce Terminal, kitty, Alacritty, foot,
xterm ...) and runs the command there with `sudo`, so you type your password and answer the
package manager's questions yourself. Without a terminal program it uses `pkexec` (the system's
password window) and the package manager's "no questions" switch. Then nobody answers the
questions, so they get their default answers: with pacman's `--noconfirm` that is yes to "Proceed
with installation?", the first package where it offers a choice, yes to "Replace X with Y?" and
**no** to "remove the conflicting package?" - so a conflict stops the install and nothing is removed
without you; apt-get's `-y` answers yes (apt still stops for a held or essential package). With
ZLUDA SRS never uses `pkexec`: it needs a terminal window. SRS waits for the result (**Stop
waiting** lets you go on), then says whether it worked and checks for NVRTC again.

**Only system programs.** SRS runs the package manager, `sudo` and `pkexec` only from `/usr/bin`,
`/usr/sbin`, `/bin` or `/sbin`, by their full path (the confirmation shows them as *Programs used*).
A program of the same name anywhere else - for example in `~/.local/bin`, which is often first in
`PATH`, or the current folder - is never used: it could be anything, and it would run as
administrator after your password. If they are not in those folders, SRS does not start the install
and shows the command to type yourself.

It refuses, with the reason, when: a benchmark or burn-in is running; the package database is
locked by another update (pacman's `db.lck`); the computer has no network connection; there is no
`sudo` or `pkexec` in a system folder to ask for the password. Afterwards it explains a cancelled password prompt,
a refused one, or an error of the package manager (no internet, a locked database, a conflict with
an installed package, a "no" answer).

**ZLUDA (AMD cards).** On a PC with only AMD cards SRS does not offer the toolkit (see above). On a PC with an
NVIDIA card too, installing NVIDIA's toolkit is still **not recommended** with ZLUDA: on Arch the
`cuda` package puts NVIDIA's own cuBLAS on the library path, where it can take the place of
ZLUDA's (and NVIDIA's cuBLAS does not work on an AMD card), and anything that brings NVIDIA's
driver libraries (`nvidia-utils`) removes ZLUDA, which conflicts with them. SRS's built-in CUDA
tests already work with ZLUDA. If you still go on, SRS asks twice (Cancel is the default) and
always uses a terminal window, so you can answer **no** if the package manager offers to remove
ZLUDA.

**Command line:** `sysreport-search cuda-toolkit` shows the same explanation, state and command;
`--install` runs it after you type `yes` (in a terminal only; twice with ZLUDA);
`--never-ask` / `--ask-again` set the "Don't ask again" choice. The command line never asks on its
own: after a CUDA run without NVRTC it prints a one-line note with the menu path and the command
(only on a PC with an NVIDIA graphics card, and not after "Don't ask again").

**GPU words used in 9.17-9.20.**

- **GPU** - graphics processing unit: the graphics card, or the graphics part of the processor.
- **Back end** - the "language" a program uses to talk to the GPU: Vulkan, ROCm / HIP, CUDA or OpenCL.
- **Kernel** - a small program that runs on the GPU, many copies at once.
- **Matrix multiplication (GEMM)** - multiplying two big tables of numbers; the core of AI and
  many science programs, and a hard, steady load for a GPU.
- **FP32 / FP16 / FP64** - numbers with a decimal point stored in 32, 16 or 64 bits (single, half,
  double precision). **INT32** - 32-bit whole numbers.
- **GFLOPS** - billions of floating-point operations per second; a multiply-add counts as two.
- **Hotspot / junction temperature** - the hottest point measured on the GPU chip, usually 10-20 °C
  above the **edge** temperature.
- **ZLUDA** - a layer that lets CUDA programs run on AMD graphics cards.
- **CUDA toolkit** - NVIDIA's free developer tools for NVIDIA graphics cards. SRS can use one part
  of it, NVRTC; optional since 2.3 ([9.20](#920-the-nvidia-cuda-toolkit-optional)).
- **NVRTC** - NVIDIA's runtime compiler: it turns GPU program text into GPU code while a program
  runs. SRS used it for its CUDA tests before 2.3; now only as a fallback.
- **PTX** - NVIDIA's portable GPU code. SRS 2.3 carries its CUDA tests as PTX, and the graphics
  driver (or ZLUDA) finishes it for the card when the test starts.
- **Lavapipe** - Mesa's software Vulkan driver that runs on the CPU; used to test SRS without a
  real GPU.
- **Device lost** - the GPU stopped answering and the driver reset it.

### 9.21 Update hardware lists

**In plain words:** SRS turns ID numbers into names ("1002:7550" into "Radeon RX 9070 XT") with three
lists that come with Linux: `pci.ids` (PCI devices), `usb.ids` (USB devices) and `pnp.ids` (monitor
and PnP device makers). A very new device may be missing from your distribution's copy and show as
"unknown". **Update hardware lists** fetches the newest lists from their official sources, only when
you ask. New in 2.4.

Open: the **Tools** page -> **Update hardware lists** -> **Update...**; command line
`sysreport-search update-lists` (`--list` shows the copies in use, `--yes` downloads without asking).

- The question shows each list, the version in use now and where it comes from: `pci.ids` from the
  PCI ID Repository (pci-ids.ucw.cz), `usb.ids` from the Linux USB ID list (linux-usb.org), `pnp.ids`
  from hwdata. **OK** downloads them in the background (with `curl`, or `wget`); a message then says
  how each one went.
- They go to `~/.local/share/srs/lists` - your own folder, no root, nothing in the system changes.
- Each download is checked first (it must start like the real list and have enough entries); a failed
  or odd download changes nothing, and the copy in use stays. The previous copy is kept as `.old`.
- From then on SRS uses the **newer** of your copy and the system's (hwdata) copy, by the list's own
  version (by the number of entries for `pnp.ids`, which has no version). So a later hwdata update that
  is newer still is used automatically. Pages show the new names the next time they are opened or
  refreshed; the Lookup item shows which file is in use.
- SRS never downloads these by itself.

### 9.22 ACPI method evaluation (experts)

**In plain words:** your BIOS contains small programs, ACPI "methods", that the operating system calls
to switch devices on and off, read their status, set fans or power modes and so on. This tool runs
**one method you type** and shows what it returned - useful to experts who debug a BIOS or a laptop.
**Unlike the rest of SRS it is not just reading: a method can change hardware state.** New in 2.4.

Open: the **Tools** page -> **ACPI method evaluation** -> **Evaluate...**, or **Menu -> ACPI method
evaluation (experts)...**. It needs the `acpi_call` kernel module (Arch: `acpi_call-dkms`) and the
root password for every call.

- **The first time** a warning explains the risk: the method runs as root, through `acpi_call`, and can
  switch devices on or off, change fan, power or performance settings, write to the BIOS settings, or
  make the PC hang or reboot. Evaluate only methods you know, for example from the ACPI methods item
  (`acpi-methods`) or your board's documentation. The authors of SRS are not responsible for any damage
  or data loss (GNU GPL, no warranty). **Yes, I understand** turns the tool on and is remembered
  (`Accepted ACPI Evaluation=1`); you are asked only once.
- **Method**: an ACPI name path, e.g. `\_SB.PCI0.GPP0._STA`. **Arguments**: none, or up to 7 of: numbers
  (`1`, `0x1`), simple `"strings"` (letters, digits, space, `. _ -`) and buffers written `b` plus hex
  bytes (`b0102`).
- **Evaluate** asks for the root password and runs `srs-root --acpi-eval`, which checks the method name
  and every argument again as root (anything else is refused and nothing runs), loads `acpi_call`,
  evaluates the method once and shows the **Result** as `acpi_call` returns it.
- **Every call is logged** with the time, the call and the result in
  `~/.cache/srs/root/acpi-calls.txt`. The **ACPI method evaluation** item (`acpi-eval`; type its name
  in the search box) shows whether `acpi_call` is loaded and the last 30 calls.

A safe first try is a status method such as a device's `_STA` (it only reports whether the device is
present and on). If you are not sure what a method does, do not run it.

### 9.23 SRS Burner (GPU Tuning)

**In plain words:** one tab for your graphics card's **tuning settings** - how much voltage is taken off, how much
speed is added, the top memory speed and the most watts it may draw. It has eight views, and two things that are on
one or on every one of them (the Fan box and the live strip):

- **Quick tune** (where the tab opens - with an NVIDIA card the tab opens on Try a setting, as Quick tune is for AMD
  cards in this version; new in 3.0 - **start here**): one screen with the card now on the left and
  your plan on the right - one row per setting, each with **Test...** (try one value under load) and **Find best...**
  (let SRS search for you), plus Preview, Apply, profiles and LACT. It uses the views below, so every warning and
  every question stays the same (see *Quick tune (start here)* below).
- **Try a setting** (new in 3.0): change one or more of these settings and go back again -
  **at your own risk**, after a one-time agreement, with a warning for every change. Nothing changes until you press
  **Apply** and confirm.
- **Find a safe undervolt** (tab **Undervolt**, new in 3.0): SRS finds out for you how far the voltage can go down on *your* card -
  step by step, with a stress test at every step - and suggests a value with a safety margin. **This search can
  crash the PC or the graphics driver: save your work first.** It stops at −110 mV unless the administrator moved
  SRS's floor deeper; then the window searches further after you type the last value, and the suggestion follows
  that floor.
- **Find a safe overclock** (tab **Overclock**, new in 3.0): the same search upward on the clock offset. It
  changes only the clock - never the power limit, never the voltage - stops when the card gets slower instead of
  faster, and **pauses at +500 MHz** until you type a number. **It can crash the PC, and overclocking can void the
  warranty.**
- **Find best efficiency** (tab **Efficiency**, new in 3.0): a table of a few **lower** power limits with the
  work your card does per watt at each. It only lowers the power limit; SRS never suggests more power.
- **Find best VRAM speed** (tab **VRAM speed**, new in 3.0): the memory clock goes up step by step; at every step
  GPU Burnin fills most of the video memory with patterns, checks every value it reads back, and measures how fast
  the memory is. It ends at the first wrong value or when the memory stops getting faster, and suggests one step
  below the fastest. It changes only the memory clock. **It can crash the PC, memory clocked too fast can give
  wrong data without any message, and overclocking the memory can void the warranty.**
- **The fan** (on Try a setting, new in 3.0): the card's fan curve and whether the fans may stop when it is cool -
  inside SRS's safety rules, with a large warning, and **never while LACT runs or is set to start, or while
  CoolerControl's settings control a graphics card's fan**.
- **The live strip** (under every page, new in 3.0): the card's clock, voltage, temperatures, power, fan and **what
  holds it back now** ("limited by"), with a voltage / clock chart and a CSV export. It only reads.
- **Profiles** (new in 3.0): named sets of values for your card - from a search result, from the card's values, or
  imported from Tux Burner - to apply again later (with the same warnings), to hand to LACT as a new file, or to use
  at start-up (off unless you choose it; only a checked profile), or to put into a game's launch options (SRS only shows
  the text).
- **Limits and LACT...** (in the Limits box of Try a setting, new in 3.0): see SRS's safety limits and, with the
  administrator password, move them or allow *Test anyway* while LACT runs (see *Limits and LACT...* below).
- **Report**: what the card is set to right now, with its limits, SRS's own GPU service (`srs-burnerd`) and
  **LACT**, the program many people use for these settings. It only shows (new in 2.6).
- **Expert pages** (new in 3.0, off until you turn them on in Options): **Power stages (VRM)** - detection only,
  with a large warning every time you open it -, **Exact clock floor / ceiling** and **Driver power details**. They
  only read (see *Expert pages* below).
- **Programs that conflict with GPU tuning** (new in 3.0): when you unlock GPU tuning, SRS names the programs that
  must not change the card at the same time (Tux Burner's service, CoreCtrl's helper, GreenWithEnvy) and, after I
  ACCEPT, switches Tux Burner's service off with one administrator password (its files are kept); CoreCtrl and
  GreenWithEnvy it only names - you quit them yourself (see *Programs that conflict with GPU tuning* under step 1
  below).

On the command line (`sysreport-search burner search ...`), the report of a search ends with a line saying so when live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks).

**SRS's window never writes to a graphics card itself.** A change goes to SRS's small GPU service, which checks it
again against every safety limit and only then writes it. An orange **MODIFIED FROM STOCK** bar tells you whenever
the card is not at its factory settings - whoever changed it.

> **GPU tuning is at your own risk.** Changing a card's voltage, clocks, power limit or fan curve can freeze the screen,
> crash programs and games, restart the PC and lose unsaved work; results of calculations can be wrong without
> any error message. A raised power limit, a fan curve that is too slow, or any setting that makes the card draw more power or run hotter, can
> **overheat or permanently damage the graphics card, its power cables and connectors, and the power supply**.
> The maker of your card may refuse warranty for damage caused by running it outside its factory settings. SRS
> is free software with **no warranty** (GNU GPL version 3, sections 15 and 16): you decide, and you alone are
> responsible for what happens. **To undo:** *Go back to how it was* or *Go back to factory settings* on the
> tab, or switch the PC fully off and on - the card then starts at factory settings, unless you chose a start-up
> profile (it is applied again after login) or another program such as LACT applies its own.

Open: **Benchmarks & Stress -> SRS Burner (GPU Tuning)** (the tab right after Stress & Burnin), Menu -> Benchmarks &
Stress -> **SRS Burner (GPU Tuning)...**, or `srs-gui --gui-open=gputune`. Command line: `sysreport-search burner
status`, `burner agree`, `burner apply`, `burner restore`, `burner plan`, `burner events`, `burner search undervolt`,
`burner history`, `burner profile ...`, `burner startup ...`, `burner fan ...`, `burner live`, `burner csv`,
`burner launch-options`, `burner expert ...` and `burner vrm` (`gpu-tune` is the same command)
([CLI reference](CLI-REFERENCE.md#burner---srs-burner-gpu-tuning)).

**Quick tune (start here)** (new in 3.0).

![Quick tune on a made-up card: the card now on the left, the plan on the right with Test... and Find best... on every row, the buttons, the output and the history](images/burner-quick.png)

*In plain words:* Quick tune puts everything on one screen, the way Tux Burner's tuning page did. On the **left** you
see what the card runs now. On the **right** is **your plan**: one row for each setting - **Voltage offset (mV)**,
**Core clock offset (MHz)**, **VRAM speed (memory clock, MHz)** and **Power limit (W)**. For each row you can:

- type a value and tick **change** to make it part of the plan (like Tux Burner's *[set]*);
- press **Test...** to try just that value under load, for the *Stress test* time, and then go back;
- press **Find best...** to let SRS search for the best value, starting from the value in the box (the VRAM speed
  row always starts from the card's memory clock **now** and only goes up - see below).

Nothing changes on the card until you press a button **and** confirm its dialog. Quick tune is a front for the other
views: Apply uses Try a setting's Apply dialog, Test and Find best use the search views' own Start dialog, and the
profile and LACT buttons use the Profiles view's dialogs. **The warnings, the typed numbers and the safety limits are
exactly the same.** The *Test anyway while LACT runs* tick counts for one test or search, as on the search views.

*In more detail.*

- **Card now** (it only reads): the voltage offset, the core clock offset, the highest memory clock, the power limit
  with the factory limit and the card's maximum, the fan, the temperatures and a live line (clock, voltage, power).
  Then one line each for SRS's GPU service, LACT, CoolerControl, programs that conflict with GPU tuning, and SRS's
  limits (the undervolt floor and the clock ceiling).
- **Each row** has a box that only goes as far as SRS's limits and the driver's range allow: the voltage to the floor
  (−110 mV unless the administrator moved it), the clock to the ceiling (+1000 MHz), the memory clock in the driver's
  range, the power limit up to the card's own maximum.
- **Under each row** a line says what *Find best...* would do ("Find best: −40 mV to −110 mV, 60 s per step, 10 min
  final check"). **When it cannot start, the line says why in orange and shows the one button that fixes it** -
  for example *Tick "I have saved my work"* (the button says which box it ticks), *Limits and LACT...*, or *Unlock
  GPU tuning...*. No button is greyed without a reason.
- **Find best...** starts the matching search with sensible defaults: it starts at the value in the box and goes to
  the far end SRS allows - the voltage down to −110 mV (or the administrator's deeper floor once you ticked *Allow
  values past the suggested floor*), the clock up to the suggested cap (+500 MHz), the memory clock up to the driver's
  highest, the power limit down to about half of factory. **The VRAM speed row is the exception (3.1.0):** its search
  always starts at the memory clock the card has **now**, whatever the box says, and only goes up - the line under the
  row shows it before you press anything ("Find best: 1375 MHz to 1500 MHz"). *Changing the VRAM speed can freeze the
  whole PC on some cards - save your work first.* The search view's own Start dialog shows the warning; one
  confirmation and it runs. The voltage row uses *Find a safe undervolt*, the clock row *Find a safe overclock*, the
  memory row *Find best VRAM speed*, the power row *Find best efficiency*.
- **Test...** runs the same search with one value only (no final check): the card gets that value, GPU Burnin loads
  it with every check a search has, and afterwards the card goes back to what it had. A memory clock test steps from
  the card's memory clock now up to your value (at least three steps); a power limit test never tests more than the
  card's present or factory limit.
- **While a test or search runs** Quick tune shows the step (for example "Step 3 of 7: −60 mV - about 4 min 10 s
  left. Passed so far: 2, failed: 0. Hottest: 71 C") and **Stop**. One test or search at a time.
- **At the end** one plain sentence says what came out ("Find a safe undervolt suggests −50 mV (it passed the final
  check). The card is back on the values it had before."), with **Use in plan**, **Apply now...**, **Save into
  LACT...** (while LACT runs) and **Save as profile...**.
- **History** (bottom right): every test and search, newest first; a test is listed as *Test* with its value and
  whether it passed. Double-click a search with a suggestion, or a test that passed (or press Enter on it), to put its
  value into the plan. A test is never offered as a search result: Profiles' *Import a search result* and the search
  views' own history leave it out (it has no suggestion of its own), and `burner history` calls it a Quick tune test.
- **Output** (bottom left): plain messages of what Quick tune did, with the time.

*The buttons and ticks.*

| Control | What it does |
|---|---|
| **Preview** | Shows exactly what SRS's GPU service would write for the ticked rows. **Nothing is sent.** |
| **Apply...** | Puts the ticked rows on Try a setting and opens its Apply dialog: every warning, the typed number past a rated limit, Cancel the default |
| **Stress test the plan...** | After Apply: loads the card as it is, with all its values, for the stress test time (GPU Burnin, every check of a search), then leaves it on those values |
| **Save as profile...** | The ticked rows as a profile of yours (the Profiles view's dialog). A search result saved from the end of a search stays *checked* when its final check passed |
| **Export to LACT...** | A new file with a LACT profile of the ticked rows (Save for LACT). LACT's own file is never written |
| **Apply through LACT...** | Only while LACT runs: LACT takes the ticked rows and keeps them; it applies all four values again (see *Working with LACT* below) |
| **Load current values** | Puts the card's values now into the boxes and unticks every row |
| **Go back to how it was... / Go back to factory settings...** | Try a setting's own buttons, with their own dialogs |
| **Allow values past the suggested floor (your floor: X mV)** | Only when the administrator moved the floor below −110 mV: you type the floor once, then the voltage box goes down to it. Every search and Apply past −110 mV still asks again |
| **Test anyway while LACT runs** | Only while LACT runs **and** the administrator allows it. The next test or search may then change the card although LACT controls it; the tick counts for that one run and is cleared when it starts |
| **I have saved my work and closed other programs** | Needed for Test..., Find best... and Stress test the plan... |
| **Limits and LACT...** | Try a setting's dialog for SRS's limits (administrator password) |
| **Durations** | *Stress test* seconds (Test... and Stress test the plan..., default 60 s), *Search* seconds per step (default 60 s), *Final check* minutes (default 10; 0 = none, the result then says "not checked") |

**Working with LACT: test anyway, apply through LACT, export.** LACT keeps its own values and puts them back whenever
it applies its settings. So there are three ways to work with it:

- **Test anyway while LACT runs** (only when the administrator allows it): SRS changes the card *for a test*. **LACT
  puts its own values back at its next apply** - a test result is not kept by LACT. Use it to try values; keep the
  good one with *Apply through LACT...* or *Export to LACT...*.
- **Apply through LACT...** (new in 3.0): SRS asks LACT itself to take the ticked rows, so **LACT owns and keeps
  them** - no conflict and no *Test anyway*. First SRS checks the values against its own limits, as for Save for LACT:
  the card's ranges, the undervolt floor, the clock ceiling, no raised voltage, **no power limit above factory** and
  no clock offset above the suggested cap (a value past them is refused before LACT is asked). **LACT applies all
  four values to the card again** - the ticked ones with their new values, the others as LACT has them - so the
  dialog shows **all four**, LACT's value now and the new one ("Voltage offset: −40 mV -> −60 mV", "Power limit:
  290 W -> 290 W (unchanged, LACT re-applies it)", with "the card has X now" where the card differs). SRS refuses,
  sending nothing, when the voltage offset, core clock offset or memory clock - also one of LACT's own that you did
  not tick - is outside its limits ("LACT would apply its own voltage offset again (−150 mV, a row you did not tick)
  ..."): those are the values that can crash the PC. **LACT's own power limit is kept as LACT has it** when the
  power row is not ticked, even above factory - it is LACT's setting re-applied, not SRS raising it - and the power
  line says so ("Power limit: 374 W (unchanged: LACT's own setting, above the factory 304 W; SRS does not change
  it)"). **When the card's power limit is not LACT's value just now** (you changed it with Try a setting, or went
  back to factory settings), the click makes LACT set the card to its own value, and the power line says it plainly:
  "Power limit: LACT will set the power limit to 374 W (the card has 290 W now; factory 304 W). This is LACT's own
  setting, not SRS's." When that **raises the card above factory**, the dialog has one more tick, **"I know LACT
  raises the power limit above factory"**: Apply through LACT stays greyed until you tick it, it is never ticked for
  you, and it counts for that one dialog only. *Put the old ones back* cannot bring the card's earlier power limit
  back in that case: LACT's old values have the same power limit as its new ones, so LACT's revert leaves the card
  at LACT's value, and SRS says so afterwards ("The card's power limit is now 374 W, not the 290 W it had before
  ..."). To keep the card's lower value, cancel and tick the power row (at most factory), or change the power limit
  in LACT first. When LACT's value is lower than the card's, the line says so too, with no extra tick. If the card's
  power limit changes while the dialog is open, nothing is sent. When you tick the power row, SRS sets it at most to the factory limit, also when that is below LACT's own
  value ("SRS only sets a power limit up to the factory 304 W; leave the power row unticked to keep LACT's own
  374 W"). Save for LACT (the file export) keeps its own rule: no power limit above factory in the file. The dialog also
  names the LACT profile they go into (the one LACT has in force, or its main settings) and shows the same warnings
  as Apply. After you confirm, LACT applies them and starts its own timer: SRS asks **"Keep these settings?"** with
  the seconds left, and keeps them **only when you click Keep these settings and LACT answers "ok"**. *Put the old
  ones back*, closing the dialog or letting the time run out puts LACT's old values back. If LACT does not take the
  confirmation (or the revert), SRS says so, waits until LACT's own timer has ended and then says what LACT really
  shows. Just before LACT is asked, SRS reads LACT once more: if its profile or settings changed while the dialog
  was open, nothing is sent. Afterwards SRS reads LACT and the card again, shows both, and says plainly when they do
  not show the values you kept (or LACT's old ones after Put the old ones back). SRS changes only these four fields
  in LACT's settings; the fan and all other LACT settings stay exactly as they were, and SRS never writes LACT's
  settings file or restarts LACT. If LACT cannot be reached, does not let you in (LACT allows the users of its
  `admin_group`), switches profiles by itself, is not version 0.10, has its confirmation timer off
  (`apply_settings_timer: 0`), or has an unconfirmed change of another program waiting, SRS says so and changes
  nothing; it also refuses, as SRS's own changes do, while another user's tuning session is open, after a GPU reset,
  while SRS's GPU service puts a session's start values back, while a change of Try a setting is still on its way,
  and when the card is no longer in SRS's reading (asleep or removed). **Apply through LACT was tested only against a
  stand-in that follows LACT 0.10.1's source** (it reads every request the way LACT's own types do), not yet
  against a real LACT: the first real use is yours, with LACT's own revert timer as the backup.
- **Export to LACT...**: a new file of SRS's own with a LACT profile of the ticked rows, to add to LACT yourself (see
  *Save for LACT* under Profiles).

*Words.* **Plan**: the ticked rows of Quick tune, the values you want. **Test...**: one value under load, then back.
**Find best...**: the matching search, from the value in the box. **Apply through LACT**: LACT takes the values and
keeps them; SRS confirms only on your click.

**The words first.**

| Word | Meaning |
|---|---|
| **Undervolt** | Giving the GPU a little less voltage than the factory set. Less heat, less power, less fan noise; too much makes it unstable |
| **Voltage offset** | How many millivolts are taken off, at every speed at once. `-110 mV` = 0.110 V less |
| **Overclock** | Letting the GPU run faster than the factory setting |
| **Core clock offset** | How many MHz are added to the GPU's top speed |
| **Power limit** | The most watts the card may draw. The **factory power limit** is the one it comes with |
| **OverDrive** | The AMD driver's switch-board for these settings (one text file in `/sys`) |
| **SRS Burner** | SRS 3.0's own GPU tuning: this tab, its GPU service, its searches and profiles, the fan, the live strip and the launch options |
| **GPU service (`srs-burnerd`)** | SRS Burner's small helper that runs as root in the background. The tab asks it about the cards and sends it your changes. It is the only part of SRS that writes to a card, and it holds the safety limits |
| **Agreement** | The "GPU tuning is at your own risk" text. You accept it once for yourself (Unlock GPU tuning...), and an administrator accepts it once for the service |
| **Staged change** | A value you set on a row but did not apply yet. Nothing is written until Apply |
| **Rated limit** | Power: the factory power limit. Clock: the suggested cap (+500 MHz). Voltage: the undervolt floor. Past one, you type the new number to confirm |
| **Floor / ceiling** | The deepest undervolt (**-110 mV** unless an administrator moved it) and the highest clock offset (+1000 MHz unless moved) the service will write |
| **Modified from stock** | The orange bar: the card's voltage offset, clock offset or power limit is not at the driver's default |
| **LACT** | The usual Linux program for everyday GPU settings and fan curves |
| **Fan curve** | The fan speed (%) the card's firmware gives at each hotspot temperature: a few points, with straight lines between them |
| **Zero RPM** | The fans may stop while the card is cool, below the *stop temperature* |
| **Limited by** | What the card's firmware says holds it back right now: power, current, temperature, other - or nothing |
| **CoolerControl** | Another Linux program that can drive fans, also a graphics card's. SRS leaves a card's fan to it only when its settings control a graphics card |
| **Tuning session** | While the window changes your card, the GPU service remembers what the card had before (the *start values*). If the window dies, the service puts them back by itself |
| **Quiet wait** | Before the service writes anything after a crash or a GPU reset, it waits until no GPU reset has been reported for 15 s (the card may be busy meanwhile: this is not a wait for an idle card) |
| **GPU reset** | The driver noticed the GPU stopped answering and restarted it. Programs using the GPU (games, the desktop) may crash. A sign that a setting went too far |
| **Reset watch** | The GPU service listens for the kernel's "this card was reset" messages, so it never writes to a card that was just reset |
| **Search** | *Find a safe undervolt*, *Find a safe overclock*, *Find best VRAM speed*: SRS tries one value after another and tests each one, until one fails (or stops getting faster). *Find best efficiency* tests a few lower power limits and compares them |
| **Speed drop** | A step of the overclock search that passes but is slower than the step before: the card is past its useful point, and the search ends |
| **Suggested cap** | +500 MHz: the overclock search pauses there and goes on only when you type a number |
| **Work per watt** | Speed divided by the power the card draws: what *Find best efficiency* compares |
| **Bandwidth** | How many gigabytes per second the video memory moves (GB/s): what *Find best VRAM speed* compares from step to step |
| **VRAM pattern** | GPU Burnin's memory test: patterns written into most of the free video memory and every value read back and compared |
| **Step** | One value of a search and its stress test (60 s of GPU Burnin by default) |
| **Safety margin** | How far the suggestion stays back from the deepest value that passed (20 mV for the undervolt; 50 MHz below the highest value that passed for the overclock; one step below the best bandwidth for the VRAM search) |
| **Final check** | A longer test of the suggestion (10 minutes of load in on / off cycles) before it counts as *checked* |
| **Step that never finished** | A step during which the PC locked up or restarted, or after which the card was not confirmed back on its start values. SRS remembers it for that kind of search, and the next search of the same kind stops one step before it (above it for the undervolt and efficiency, below it for the overclock and the VRAM search) |
| **Checked with** | The other values the card had while a search found a profile's value (for example voltage offset 0 mV, power limit 290 W). *Checked* holds only with those values on the card |

**Try a setting, step by step.**

1. **Unlock (once).** Until you accept the agreement, the page shows the card, the badge and **Unlock GPU
   tuning...**. That button shows the agreement: what can go wrong, warranty, your responsibility, how to undo.
   Tick *I have read this and I accept the risk* **and** type `I ACCEPT` exactly, in capital letters; only then can
   you press **Unlock GPU tuning**. **Cancel** is the default button. Enter in the I ACCEPT field unlocks too, but
   only once the box is ticked and the words are right - otherwise it never cancels: it says what is missing ("Not
   yet: tick the box above and type I ACCEPT exactly (capital letters) ..."). Enter anywhere else cancels. On a
   screen too low for the whole text, the agreement's text scrolls (Page Up / Page Down work too) and the tick box,
   the field and the buttons stay below it, always in view (4.0.1). On the command line: `sysreport-search burner agree`.

   ![The agreement (Cancel is the default; Unlock stays grey until the box is ticked and I ACCEPT is typed)](images/burner-agreement.png)

   **Programs that conflict with GPU tuning** (new in 3.0).

   *In plain words:* a few other programs change graphics card settings too. Two such programs must never change
   one card at the same time, so SRS's GPU service refuses every change while one of them runs. When you unlock
   GPU tuning, SRS names them above the tick box and, once you type I ACCEPT, switches Tux Burner's service off for
   you; CoreCtrl and GreenWithEnvy you quit yourself.

   - **Which ones:** Tux Burner's service `tux-burnerd` (SRS 3.0 replaces Tux Burner; found when its service runs,
     or its unit file is installed and enabled), CoreCtrl's helper and, with an NVIDIA card, GreenWithEnvy (or
     nvidia-settings). The dialog says "To tune your graphics card, SRS needs these programs switched off: ..." with
     what each one is.
   - **What happens after I ACCEPT:** the agreement is saved first. Then SRS runs **one** `pkexec systemctl disable
     --now` with the services found (for Tux Burner `tux-burnerd.service`, and `tux-burnerd.socket` if it has one) -
     the normal administrator password prompt - and says per service whether it is off. CoreCtrl and GreenWithEnvy
     have no service SRS can switch off: quit them yourself. If the password is not given, the agreement stays
     saved, and SRS says plainly that the programs still run and that changes stay refused until they are off.
   - **SRS looks again afterwards.** When systemctl says the service is off but Tux Burner is still there, SRS does
     not say it is off: a `tux-burnerd` process that systemctl did not start (and so did not stop) - *Tux Burner
     still runs ... Quit it (sudo pkill -x tux-burnerd)* -, or only its socket file `/run/tux-burnerd.sock` left
     behind with no process - it goes at the next restart of the PC, or remove it with `sudo rm
     /run/tux-burnerd.sock`. Until then SRS's GPU service still refuses every change. `srs-burnerd --setup
     --accept-agreement=1` says the same.
   - **Their files are kept.** Only `disable --now`: nothing is deleted, and Tux Burner's profiles stay where
     *Import from Tux Burner...* reads them. To switch one on again: `sudo systemctl enable --now tux-burnerd.service`.
   - **Switch them off...** - once GPU tuning is unlocked, while such a service is still enabled or running, the Try a
     setting page shows an orange line with this button. It does the same one step on its own, after a question
     (Cancel is the default). Before the agreement is accepted the line is not shown: Unlock GPU tuning... names the
     programs and switches them off after I ACCEPT.
   - **LACT and CoolerControl are not switched off:** SRS works alongside them, and the dialog only names them
     when they run. While LACT runs, SRS changes nothing on a card unless an administrator allows *Test anyway*
     (**Limits and LACT...**); *Save for LACT...* hands your values to LACT as a profile. CoolerControl also drives
     the case fans, so switching it off would stop them; SRS leaves a graphics card's fan to CoolerControl while
     CoolerControl's settings can control it. The CoolerControl line gives the answer of SRS's GPU service (only it
     can read CoolerControl's settings): "It does not control this card's fan" (it does not keep SRS off the fan), or "It
     controls a graphics card's fan (device settings for amdgpu): SRS leaves that fan to CoolerControl" (see *SRS
     and CoolerControl*).
   - **On the command line:** `sysreport-search burner agree` shows the same text, and after I ACCEPT runs the same
     one call (pkexec asks for the password in the terminal). An administrator's `srs-burnerd --setup
     --accept-agreement=1` switches Tux Burner's service off too and prints one line per unit.

   ![The agreement with a program that conflicts with GPU tuning (Tux Burner, made-up)](images/burner-agreement-conflicts.png)

2. **Stage a change.** Each setting has a row: what it does in one line, a slider with its range printed at both
   ends, a number box, the value **now** and the **new** one (orange, with a star). Move a slider or type a number.
   The sliders stop at SRS's limits: the voltage at the floor (-110 mV) and 0 (no positive offset), the clock at the
   ceiling (+1000 MHz, the suggested +500 MHz marked), the memory clock inside the driver's range, and **the power
   limit at the card's own maximum** - there is nothing above it, and SRS never suggests more power (*F* marks
   the factory limit). The line under the rows counts what is staged. The **Limits** box (the floor, the suggested
   floor, the suggested cap, the ceiling, the factory and highest power limit) sits **below** the settings.

   **Apply this value** (voltage, clock and memory rows): moving a control ticks it. Tick it **without** moving the
   control to send the value the row shows. Why: the card's file shows the driver's *staged* values, and another
   program may have staged one without committing it, so "the file shows it" does not always mean "the card runs
   it". With the box ticked, Apply sends that value and the service commits it. Untick it for "no change" on that
   row. Every value that goes with Apply gets its warning and, past a rated limit, its typed number - also one the
   card already shows. The power-limit row has no such box: the power limit is the firmware's own value, and an
   unchanged one is never sent.

   ![Try a setting on a made-up card: -80 mV staged, nothing applied yet](images/burner-try.png)

3. **Look first (optional).** **Show what would change** shows exactly what SRS's GPU service would write for
   the staged values, in its order and by its checks - or why it would refuse. It writes nothing. With nothing
   staged it says *Nothing would change*. **Cancel changes** puts every row back.
4. **Apply...** First SRS runs the service's own checks; a change the service would refuse is not sent, and you
   see why in plain words. Then comes **one dialog with a warning for every change**, each time (there is no "do
   not show again"):
   - what can go wrong (freezes, crashes, restarts, lost work, silently wrong results),
   - what can be damaged (the card, its power cables and connectors, the power supply),
   - warranty, and that it is your decision and your responsibility,
   - how to undo.

   ![The power-limit warning: the cable ratings, and the new number typed before Apply can be pressed](images/burner-warning-power.png)

5. **Type the number when asked.** Above a rated limit the dialog asks you to type the new value, and **Apply**
   stays grey until it matches: a **power limit above the factory limit** (every time, also when you lower a
   value that is still above factory), a **clock offset above +500 MHz**. **Cancel is the default** in every
   dialog, so Enter never applies anything.
6. **The answer.** After you press **Apply** the change goes to the GPU service, which checks it again, writes it
   and reads every value back. SRS shows what the card reads now, or - if the service said no - why, in plain
   words, with the service's own sentence under it. The page then reads the card again. While one of the page's
   dialogs is open, the page does **not** read the card again - not even when a search ends or SRS's GPU service gave
   the window's tuning session up meanwhile; it does so once the dialog is closed. So a change you confirmed goes only
   to the card it was confirmed for, also on a PC with several cards.

   ![A refusal, in plain words (here: LACT's undervolt below SRS's floor sits in the card's table)](images/burner-refused.png)

**If the window closes unexpectedly: the tuning session** (new in 3.0).

*In plain words.* A setting that goes too far can freeze the desktop or crash SRS's window. Then nobody is left to
put the card back - so SRS's GPU service does it. Before your first change, the window tells the service "I am
changing this card now"; the service notes what the driver's table showed at that moment. While the window is open it
says "still here" every 5 seconds. If that stops for 20 seconds, the service waits until no GPU reset has been reported for
another 15 seconds, and then puts those values back by itself - if its own safety checks allow it. When they would
not, SRS tells you **before** your first change and asks you to type NO RETURN.

*In detail.*

- The service keeps one **tuning session** at a time. It begins with the window's first change and ends when you
  close the window **normally - then the card keeps what you applied**. While it is open, only this window may
  change the card: `burner apply`, another SRS window or another user are refused and told why (`session-active`).
  The page shows a line: *Tuning session: open. If this window closes unexpectedly ...*. This also covers a
  logout: the window is ended without a normal close, so its values are put back.

  ![A tuning session is open (made-up card): the line under the badge says what happens if the window closes unexpectedly](images/burner-session.png)
- **The automatic return** comes when the window sent no heartbeat for **20 s** (a crash, a freeze, `kill -9`).
  The service then waits the **quiet wait**: 15 s after that, 15 s after the service itself started, and 15 s after
  the last GPU reset the kernel reported for this card. Then it reads the card and writes back the values that
  differ from the session's start values.
- **It is one attempt, through every safety check** - the same as a change you make: inside the driver's range and
  SRS's limits, nothing else in the card's table outside them, a sleeping card is not woken, and **not while LACT
  runs** - unless you ticked *Test anyway* for the window's first change (then the session began with it, and the
  return uses it too). If any check says no, or the card is gone or another card, **the service writes nothing,
  leaves the card as it is and says so loudly**: an error line in its log, and **Last Automatic Return: FAILED, CHECK
  THE CARD** in the Report, in `burner status` and on the page. Then look at the card and use one of the ways back
  below.
- **A reason that passes by itself does not use up that attempt.** If the service cannot write at that moment - the
  card is asleep, the GPU was just reset, LACT is running, another change is in progress, NVIDIA's library (NVML)
  does not answer for a moment - it writes nothing and
  **tries again after each quiet wait, for at most 1 hour** (then FAILED, as above). Meanwhile nothing else may
  change the card, and `burner status` says what the return waits for.
- **No automatic return for this card?** Before the window's first change the service checks that it *could* put
  the start values back. Sometimes it could not: the most common case is LACT's undervolt below SRS's floor (for
  example -121 mV under the -110 mV floor) sitting in the card's table - a commit would carry it, so no voltage or
  clock value could be written back. Then the page says *No automatic return for this card now: ...* before you
  change anything, and the first Apply asks you to **type NO RETURN**; Cancel sends nothing. If you go on, the page
  shows *Tuning session: open WITHOUT an automatic return* in orange: if the window then dies, the card keeps what it
  was last set to.
- Above the factory power limit the card keeps whole percent of its firmware's limit, so a power limit there may come
  back one step (about 1 %) lower - as with every change.
- **The reset watch.** The kernel tells the service when amdgpu has recovered a card from a reset (a "device wedged"
  message: after a reset of one queue, of one part of the chip, or of the whole card). For **15 seconds after a
  reset the service changes nothing on that card** (`reset-wait`, *The GPU was just reset*), and the page says so; a
  reset reported in the middle of a change stops the rest of it. `sysreport-search burner events` lists the resets it
  has seen. It cannot see a hang the driver settled without a reset, a recovery that failed, a reset on a kernel
  whose driver does not send that message yet, or anything before the service started - which is why the return
  always waits the quiet time anyway.
- **"How it was" is kept by the service** (the values right before SRS's first change since the PC started) and,
  like the open session, in its own folder `/var/lib/srs-burnerd` with the boot's id - so a restart of the service
  loses neither. After the PC restarts both are gone: the card then starts at factory settings, or at LACT's. A
  session whose service was stopped for more than 10 minutes is dropped too (said in its log), not put back later.
- **LACT's settings file is watched too.** Before a change SRS keeps a copy of LACT's file
  (`/etc/lact/config.yaml`) in `~/.local/share/srs/lact-backups/`. If the file changes after SRS's last change, a
  **red line** on the page and in the Report says so, names the copy and shows the lines that differ. SRS still never
  writes LACT's file: if you did not change it in LACT, compare the two files.

*Options.* None to set: the waits (20 s, 15 s) are fixed in the service. A window you close normally keeps its
changes; *Go back to how it was* before you close it, if you do not want them.

**The three ways back.**

| Button | What it does |
|---|---|
| **Go back to how it was...** | Puts back the values the card had right before SRS's first change since the PC started (SRS's GPU service notes them then, per card, and keeps them until the PC restarts). Greyed until SRS has made a change: before that there is nothing to go back to. It sends every noted value, also one the card's file already shows (only an unchanged power limit is left out), with the same warnings as Apply. A value outside SRS's limits - for example LACT's -121 mV below the -110 mV floor - cannot be written back; the dialog says so and puts the others back |
| **Go back to factory settings...** | The driver's own reset (voltage, clock, memory clock and the card's own fan settings), then the factory power limit. While LACT or CoolerControl controls the fan: the voltage and core clock offsets to 0 and the factory power limit only - the fan and the memory clock are not written (said; on Linux before 7.3.9 that commit can still put the memory clock back to factory while the file shows the old value). Asks first; never undone by SRS |
| **Go back to LACT's settings...** | Only while LACT runs. SRS runs LACT's own command as you (`lact cli profile set -- NAME`, NAME = the profile LACT's file names as in force), so LACT applies its profile again. When LACT's file names no profile (its base settings apply), the button is greyed and the reason is shown beside it: SRS never guesses a profile name. SRS never edits LACT's file and never restarts its service |

While LACT runs, the GPU service refuses **Go back to how it was** and **Go back to factory settings** like any other
change, unless the administrator allowed tests while LACT runs (then you tick *Test anyway*).

**The warnings, in short.**

| Change | What you see | Typed? |
|---|---|---|
| Voltage offset (any change) | *Lower the GPU voltage by 120 mV?* - instability, damage through higher clocks at the same power, warranty, responsibility, how to undo (hold the power button if the screen freezes), and a last line: "This value has not been checked on your card." - or, when the values come unchanged from a checked profile, "From a checked profile. Checked: ..." with how it was checked | No. Below *your* suggested floor (only if an administrator moved the floor deeper): a box to tick |
| Core clock offset up to +500 MHz | *Change the core clock offset to +300 MHz?* - the same four parts | No |
| Core clock offset above +500 MHz | *+650 MHz is above the suggested limit (+500 MHz).* - "offsets this high have frozen and reset cards in testing" | **Yes**, the number |
| Memory clock | *Set the video memory speed to 1400 MHz?* - too fast often gets slower, not faster; artefacts | No |
| Power limit raised | *Raise the power limit to 374 W?* (factory 304 W, how far above it) - the cable ratings: PCIe 8-pin (6+2) 150 W, slot 75 W, 12V-2x6 600 W (two 8-pin plugs = 375 W in all; count the cables on your card, one cable per plug, fully pushed in), warranty, responsibility, undo; "the card's firmware allows no more than ... W" | **Yes** whenever the new value is above factory |
| Power limit lowered | *Lower the power limit to 250 W?* - "slower and cooler; this direction is safe" | Only if it stays above factory |
| While LACT runs | *LACT is running and controls this card. This is a test only: LACT puts its own values back at its next apply.* and a **Test anyway** box, ticked each time, never remembered - offered only when the administrator allows it; otherwise Apply stays grey and the text says how it is allowed | - |

![The warning past the suggested clock cap: the typed number again](images/burner-warning-clock.png)

**When the service says no** (shown in plain words; the service's code in brackets). SRS runs the service's own
checks before it sends anything, so most refusals come before a request is even sent:

![Refused before sending: a clock change while LACT's -121 mV sits in the card's table](images/burner-presend.png)



| What you see | What it means, and what to do |
|---|---|
| *Another value in the card's table is outside SRS's limits* (`foreign-value`) | The driver's commit sends its whole table to the card. A value you did not set - usually LACT's undervolt below SRS's floor - would go along, so SRS committed nothing. Include that value, inside the limits, in the same change (the row offers *Stage -110 mV (nearest allowed)*), or go back to factory settings. A power-limit change alone is refused too while it is there |
| *LACT is running and controls this card* (`lact-running`) | Quit LACT's service first, or - if the administrator allows tests while LACT runs - tick *Test anyway*. The administrator allows them with **Limits and LACT...** (Allow testing while LACT runs) |
| *The card is asleep* (`asleep`) | The kernel powered it down to save energy; SRS never wakes a card to change it. Use the card (start a program on it) and try again |
| *The GPU service's changes are locked* (`no-agreement`) | The administrator has not accepted the agreement for the service: `pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1` (1 = the agreement's version) |
| *Outside what the card's driver accepts* (`out-of-range`) | The value is outside the driver's own range for this card |
| *Below SRS's undervolt floor* / *above SRS's clock ceiling* (`below-floor`, `above-ceiling`) | Moving a limit needs the administrator password and a strong warning: **Limits and LACT...** (below) |
| *Another GPU tuning program is running* (`other-service`) | Tux Burner's service or CoreCtrl's helper; two programs must not change one card. Tux Burner: **Switch them off...** on the Try a setting page (or `pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1`) switches its service off and keeps its files; CoreCtrl: quit it. For a fan change also CoolerControl (running, its window open, or set to start) when its settings control a graphics card's fan or cannot be read ("SRS could not read CoolerControl's settings ..."), or a fan program that holds an RDNA 3 card's fan at a fixed speed (hwmon `pwm1_enable` not automatic) |
| *LACT controls this card's fan* (`lact-fan`) | LACT runs or is set to start: SRS never changes the fan then, also not with *Test anyway*. Change the fan in LACT, or see *If LACT or CoolerControl own the fan* below |
| *SRS does not set this fan curve / zero RPM* (`fan-unsafe`) | It breaks one of SRS's fan rules (below), or zero RPM would be on with a stop temperature above 50 C or not known. Nothing was changed; the answer names the rule |
| *The fan curve was not confirmed* (`not-confirmed`) | The typed full-speed temperature does not match the curve. Type the temperature where the curve reaches 100 % |
| *A fan change did not finish* (`fan-staged`) | Fan curve points or zero-RPM values may wait in the driver; a commit would send them, so SRS commits no voltage or clock change (and changes no power limit) on this card. Use *Fans back to automatic* or *Go back to factory settings*; while LACT or CoolerControl controls the fan neither clears it, so quit that program first (or use its own reset). A tuning session's automatic return of a power limit alone still goes ahead. Also shown when the curve the driver shows is outside SRS's fan rules |
| *Another change is still in progress* (`busy`) | Try again in a moment |
| *Another tuning session is open on this card* (`session-active`) | Another SRS window (or a search) is changing this card; only it may change it now. Change it there, or close it. Right after a window crashed, wait until its start values are back (about 35 s; longer while the service cannot write them - at most 1 hour) |
| *The tuning session is being given up* (`session-returning`) | A window stopped answering; the service is about to put its start values back (or waits until it can: LACT runs, the card sleeps, a GPU reset). Wait for it; `burner status` says what it waits for |
| *No automatic return* (`no-auto-return`) | The service could not put this card's values back by itself if the window died (a value outside SRS's limits in the card's table). Type NO RETURN in the question to go on, or put the card inside the limits first (for example *Go back to factory settings*) |
| *This tuning session has ended* (`no-session`) | The service ended this window's session (it did not answer in time, or the values were put back). Nothing was changed; the next Apply begins a new session |
| *The GPU was just reset* (`reset-wait`) | The kernel reported a reset of this card less than 15 s ago. Wait, and check whether the last setting went too far |
| *Not known whether the card changed* (`timeout`) | The service gave no answer in 30 s. Press Refresh and look at the values before you try again |

**The "Modified from stock" badge.** An orange bar at the top of Try a setting and an orange dot on the tab, as
long as the card's voltage offset, core clock offset or power limit differs from the driver's defaults - whoever
set it (SRS, LACT, another program); *(set by LACT)* when LACT's saved values are on the card. SRS reads it from the
card itself, so it is right even after a crash, and **no option hides it**. At factory values it reads *Factory
settings* in the normal colour. The same line is at the top of `burner status`, in the Report and in the GPU
Information item of saved reports. (The factory memory clock is not shown by the driver, so it is not judged.)

**On a card tuned with LACT** (an example: an RX 9070 XT at -121 mV, +300 MHz, 374 W): the badge says *MODIFIED
FROM STOCK ... (set by LACT)*, **Go back to LACT's settings** appears, and the voltage row says the card runs
-121 mV, **outside SRS's limits** (below the -110 mV floor), set by another program. SRS stages nothing there by
itself; *Show what would change* shows nothing. While that -121 mV sits in the card's table, the service refuses
every voltage, clock or memory change that leaves it there - use *Stage -110 mV (nearest allowed)* to include the
voltage in your change - and power-limit changes still work. The power slider already sits at its top (374 W, the
card's maximum): there is no more.

![A card tuned with LACT: -121 mV is outside SRS's limits, the power limit at the card's maximum](images/burner-lact.png)

(The Fan box there is greyed because that made-up card has no fan files; the Fan box greyed because LACT runs is shown
under *The fan* below.)

**From the command line.** `sysreport-search burner apply --voltage-offset -80` prints the same warning, checks
the change the service's way first, and asks on the terminal (type `yes`). Past a rated limit it asks you to type
the number; scripts pass `--yes` and one `--confirm WHAT=VALUE` per item that needs it (for example
`--power-limit 330 --confirm power=330 --yes`, `--sclk-offset 650 --confirm clock=650`): each number confirms only its
own item. Without a terminal and without those, nothing is sent (exit code 2, also when the service would refuse the
change). Every value you name is sent, also one the card already shows; only an unchanged power limit is left out. `burner restore start | stock | lact` are the three ways
back (`restore start` ends with exit code 1, *Not fully back*, when a start value outside SRS's limits - such as
LACT's -121 mV - could not be written back). Your agreement first: `burner agree`. Details: [CLI reference](CLI-REFERENCE.md#burner---srs-burner-gpu-tuning).

**The Report view** shows, for every graphics card in the PC:

1. **The card**, **Modified From Stock** (the badge line), and one line each for the **GPU Service** (not
   installed? not set up? running? are its changes allowed or locked? does it serve you?) and **LACT** (running?
   which profile is active?).
2. **Now On The Card** - voltage offset, core clock offset, highest memory clock and power limit as they are
   at this moment, and, when LACT runs, whether these are LACT's saved values.
3. **Readings Right Now** - temperature, power draw, clock, voltage, fan, as they were when the page was read
   (press **Refresh** or F5 to read again; the page does not refresh by itself).
4. **Limits** - with the GPU service running: the deepest undervolt it will write (its *floor*, -110 mV), the
   deepest a search will suggest (-110 mV, or the floor when the administrator moved it deeper), the highest clock offset it will write (its *ceiling*, +1000 MHz)
   and the point past which a change needs your confirmation (+500 MHz). Always: the ranges the card's driver
   accepts. The driver's range is **not** a safe range: a card can freeze far inside it.
5. **LACT's Saved Values** for this card, with anything the card is not at marked in orange.
6. **Changing Settings** - whether the GPU service can change this card now, whether you accepted the agreement,
   and what is missing, in plain words; **How It Was**, the **Tuning Session**, the **Last Automatic Return** and the
   **Reset Watch**, as the service reports them; and a red line when LACT's settings file changed after SRS's last
   change.

The [Section Reference](SECTIONS/tools.md#srs-burner-gpu-tuning) explains every line.

**What works with which card.**

| Card | What you get |
|---|---|
| AMD, RDNA 4 (RX 9000) with OverDrive switched on | Everything, read straight from the kernel's files - no other program needed; the limits too when the GPU service runs. The service can change all four values |
| AMD, RDNA 3 (RX 7000) with OverDrive switched on | The same, except that these cards have no core clock offset: the page shows their highest core clock instead. The service changes their voltage offset, memory clock and power limit; their highest core clock is refused for now |
| AMD, older generations | The card is named and marked "not supported yet" (these cards use a different table) |
| AMD with OverDrive switched off | "No OverDrive controls": the driver shows a tuning table only with the kernel option `amdgpu.ppfeaturemask` |
| NVIDIA (untested: no NVIDIA card was ever used) | Through SRS's GPU service and NVIDIA's own library (NVML): the core and memory clock offsets, the power limit (never above factory), a clock lock, and the voltage / clock curve shown read only - see *NVIDIA cards* below. Without the service, or without NVML, a plain note says why |
| Intel and others | A read-only "not supported yet" note |
| A second card that is asleep | Named, not read: neither SRS nor its service wakes a card just to look at it (`burner status --wake` does) |

**Without the GPU service** the page works as it did in 2.6 and 2.7: reading needs no other program. It
says whether the service is missing (the AppImage has none) or installed but not set up, and gives the one
command that sets it up.

**Inside a Flatpak or a snap** (see [6.16](#616-in-a-virtual-machine-or-a-sandbox)) the page only shows: the
line reads *GPU service: out of reach inside the Flatpak sandbox*, and *Nothing can be changed now: SRS runs
inside the Flatpak sandbox ...* says why. The GPU service is a root service outside the sandbox, the Flatpak and
the snap do not contain it, and a sandbox cannot ask for the administrator password to set it up, so no set-up
command is offered. For Try a setting and the searches, install the SRS package for your distribution.
**In a virtual machine** the page works as on a real PC: an emulated card has nothing to change, a card passed
through to the virtual machine is a real card (not tested).

**With LACT running** an orange line says so: LACT owns the card's settings, and SRS will never change what
LACT has saved. If the page says the card is *not* at LACT's saved values, something else changed the card
after LACT applied its profile; switching the profile in LACT, or a reboot, puts LACT's values back.

**SRS's GPU service (`srs-burnerd`), step by step.**

*In plain words.* Changing a graphics card's voltage or clocks needs root. SRS keeps its window and command
line as your normal user, and gives that one job to a small, separate service: the window asks, the service
checks and writes. That way every safety limit lives in one place that no other program can skip.

*Setting it up* (optional):

1. Install SRS from a package (Arch, Debian / Ubuntu, Fedora / openSUSE). The package puts the service on the
   disk but **switches nothing on**.
2. In a terminal, as yourself: `pkexec /usr/lib/srs/srs-burnerd --setup`. Enter the administrator password
   once. This writes you onto the service's list of allowed users, switches the service on and **shows the
   agreement**. The service now reads; its **changes stay locked**.
3. Only if you want SRS to be able to change settings: read the agreement (`/usr/lib/srs/srs-burnerd
   --agreement`), then accept it: `pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1`. Until you do this the service
   only reads. (3.0) When Tux Burner's service (`tux-burnerd.service`, and its `tux-burnerd.socket` if it has one) is
   enabled or running, this also switches it off (`systemctl disable --now`) and prints one line per unit, for example
   "Tux Burner's GPU service was switched off (systemctl disable --now tux-burnerd.service): SRS 3.0 replaces it.
   Tux Burner's files are kept." Without `--accept-agreement` it only says so. Nothing of Tux Burner's is deleted.
4. Press **Refresh** on the SRS Burner (GPU Tuning) tab: the **GPU Service** line says *running (changes allowed, inside its
   limits)* or *running (changes locked: ...)*, and **Limits** shows the floor and ceiling.

To switch it off again: `pkexec /usr/lib/srs/srs-burnerd --remove`. To let another user in, that user runs
the set-up command too; `--remove --user NAME` takes one user off the list. A user added later works under the
administrator's acceptance of the agreement that is already there (the service has one acceptance for every listed user);
SRS's window and command line still ask that user to accept the agreement for themselves.

*What it does before every change* (in this order; the first check that fails refuses the whole change, and
nothing is written):

1. The agreement is accepted, and its limits file (if there is one) can be trusted.
2. Tux Burner's service and CoreCtrl's helper are not running at the same time (two programs must not change one
   card).
3. **The right card:** the service finds the card itself by its PCI address, holds its folder open and compares its
   four PCI ids with the ones the request names - once at the start and again right before the change takes
   effect. It checks before every single write that the card is not going to sleep. A request can never name a
   file, a command or a limit.
4. **LACT:** while LACT runs, a change is refused. A change asked as a test ("Test anyway"; LACT puts its own
   values back at its next apply) goes ahead only if the administrator allowed such tests: **Limits and LACT...** on
   *Try a setting*, or `pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk` (off by default). A search
   asks for it with the page's **Test anyway while LACT runs** box ([While LACT runs](#searching-while-lact-runs)).
5. **The driver's own range** for the value. If the driver does not report a range, the change is refused.
6. **The floor:** no voltage offset below -110 mV, and never a positive one (no overvolt).
7. **The ceiling:** no core clock offset above +1000 MHz; above +500 MHz only when you confirmed it.
8. **The power limit:** never above the card's own maximum - there is no setting for more. Above the factory
   power limit only when you confirmed it (you type the number). Lowering it is the safe direction.
9. **The memory clock** not below the card's lowest memory clock (the driver would refuse it, but only after
   keeping it in its staged values).
10. **Everything else the commit sends.** The driver's commit sends its *whole* table of staged values to the card,
   not only the ones you change. So every other value in it must be inside the same limits, or the service does not
   commit (`foreign-value`) - it checks again right before the commit, in case another program staged something
   meanwhile. **What this means for you:** while a value outside SRS's limits sits in the card's table - on my card,
   LACT's -121 mV, below the -110 mV floor - SRS refuses every voltage, clock or memory-clock change that does not
   set that value too. Set the voltage offset inside the limits in the same change, or use back to factory
   settings. **A power-limit change alone is refused too** while such a value is there: it needs no commit, but on some kernels a power-limit write may also send the driver's staged values
   to the card (Linux 7.4 sends only the committed ones; other kernels were not checked), and SRS cannot tell a value
   another program only staged from one the card already runs. So on a card where LACT keeps -121 mV, change the
   power limit in LACT, or bring the voltage inside SRS's limits first. (A tuning session's *automatic return* is not
refused this way: putting your start values back must always work.) A successful answer lists the other values
   that went along. **The card's OverDrive fan settings** (fan curve, minimum fan speed, zero RPM and the others) are
   part of the same table and go to the card with every commit too. SRS never changes them, so it reads them at the
   start of a change and again right before the commit; if another program changed one in between (or one cannot be
   read), SRS does not commit and names the setting with its old and new value. A fan setting another program
   changed *before* the change started cannot be told apart from the one the card runs (the driver only shows the
   staged values), so it would go along: close fan tools while you change a card's settings.

*How it writes.* One change at a time; the kernel's own commands in a fixed order - memory clock, core clock
offset, voltage offset, then the power limit, then the commit.

*Why the power limit comes before the commit (4.2.1).* In plain words: on Linux before 7.3.9, raising or changing
the power limit **after** an undervolt was committed could make the card's firmware silently forget the undervolt -
the card ran at full voltage again while the driver's file still showed the offset, so nothing looked wrong (amdgpu
issue 5935, fixed in Linux 7.3.9 and 7.4). So since 4.2.1 SRS's GPU service writes the power limit **before** the
commit, and stages the card's other values (voltage offset, core clock offset, memory clock - as they are) again
with it, so the firmware gets all of them together. On those older kernels every upload to the card (a commit, and a
power-limit write too) puts back to factory each value that was not staged since the last upload, so **every
voltage, clock, memory clock or power-limit change** stages the card's other values again: a clock change alone is
written as "s 200", "vo -50", "m 1 1375", "c", and the answer says it stages them again "so the card keeps its other
values". When **only the power limit** changes on a card that has a voltage or clock offset or a memory clock line,
the service does the same: the card's values staged again, the power limit, then a commit (a *re-commit*); the
answer says so. The values staged again are the ones the driver's file shows, so a value another program staged and
did not commit goes to the card with that commit too. A card with none of those gets the power limit alone, as
before. **Not yet for fan changes:** a fan curve, zero RPM, *Fans back to automatic* and the factory reset done line
by line (while LACT or CoolerControl controls the fan) commit without staging the other values again. On a kernel
before 7.3.9 they can put the undervolt, core clock offset and memory clock back to factory while the file still
shows them; their answers say so. After such a change on an older kernel, set those values again (see [Known
limits](#16-known-limits-and-differences-from-siv)). If another program changes one of the values being staged
again while the service writes, it stops before the commit and says so. On some cards a
commit puts a raised power limit back to the factory one: the service checks it after the commit and puts the
earlier one back by staging the values again, writing the limit and committing once more; only if that does not
hold does it write the limit alone and say that on an older kernel this can drop the undervolt. On a newer kernel
either order is fine; the new one costs one extra commit and a few writes at most. **What it cannot prove:** reading the values back
shows the driver's file, not what the card runs, so after a change that leaves an undervolt the answer says that
the file's value cannot prove the card runs it - *Find a safe undervolt* measures it (see *Did the undervolt take
effect?* below). The driver first *stages* the three OverDrive values and only the
commit puts them on the card - and the driver's file shows the staged values, not what the card runs. So the
service stages and commits every value you ask for. If the driver refuses a value before the commit, **nothing
reached the card**; the service puts the staged values back to what they were (without committing; also a refused
one - the driver can keep part of a refused memory clock), so its values do not wait in the driver for somebody
else's commit, and tells you if that did not work. It puts back exactly what the driver held before, even LACT's
-121 mV on my card (below the floor): that is only staged, never committed, so nothing new reaches the card. Only
SRS's own values are put back; if another program changed one of them in the meantime, putting it back replaces
that program's value too, and the answer says so. **If the driver reports an error for the commit itself**, the
change **may have reached the card anyway**: the amdgpu driver sends the table to the card first and can report an
error of the step after that, and its file shows the same staged values either way. So SRS treats it as a change
that reached the card: it puts the earlier values back **with a commit** and reads them back (only values inside its
limits - LACT's -121 mV would not be written back, and the answer says so), keeps the note of how the card was, and
the answer says that the commit's result is not known. A commit can also move the power limit (on my card the
driver can put it back to its factory value): after putting the values back SRS reads the power limit again and
writes the earlier one back if it moved - the answer says "put back" only when the power limit reads as before too,
and otherwise says what it reads now. The same holds for a fan commit. If the card is asleep (or
cannot be read) by then, nothing more is written to it and the answer says the earlier values were not put back.
For the tuning session's **automatic return** "the earlier values" would be the values you were trying, so SRS
never puts those back: while the card still shows your start values staged it commits them once more, and if that
fails too it writes nothing more and the outcome says your start values may or may not have reached the card. If the driver refuses a **power limit**, SRS reads the power limit again - the driver sets the
card's own firmware limit before the step that can fail, so it may have moved - and if it moved, SRS writes the
earlier value back and tells you what the card reads now. Then it **reads every value back** (above the factory power limit the driver keeps whole
percent of the firmware's own limit, which it does not show - often the factory limit - so 330 W on a 304 W card can
read 328 W; up to one such step lower counts as taken, never more than asked). If one does not read as written, the change fails ("another program may be
changing this card") and the earlier values are put back - but never a value outside SRS's limits. Example: my
card ran at -121 mV set by LACT, which is below SRS's -110 mV floor; if a change failed, SRS would not write
-121 mV back, and it says so. **Back to factory settings** uses the driver's own reset (which also resets the
card's OverDrive fan settings) and then the factory power limit; it is never undone - if part of it fails, the
answer says what the card shows. If the service is stopped in the middle of a change, it finishes that change
first.

**Limits and LACT...** (new in 3.0)

*In plain words:* SRS's GPU service has three safety settings that only an administrator may move. The button
**Limits and LACT...** in the *Limits* box of *Try a setting* shows them, says where they come from (the service, its
limits file, or the defaults) and lets you change them. You need the administrator password; SRS never stores it.

| Limit | What it means | Default | Can be set to |
|---|---|---|---|
| **Undervolt floor** | The deepest voltage offset the service ever writes; a search never goes past it | -110 mV | -500 .. 0 mV (-500 mV is the hard stop) |
| **Core clock ceiling** | The highest core clock offset the service ever writes | +1000 MHz | 0 .. +5000 MHz |
| **Allow testing while LACT runs (Test anyway)** | Whether *Test anyway* may change a card while LACT controls it (LACT puts its own values back at its next apply) | off | on / off |

*How it works:* change the values (each number has a **Default** button) and press **Next...**.
- **Past a default** - a floor below -110 mV, a ceiling above +1000 MHz, or Test anyway switched on: SRS shows the
  service's own strong warning for each one (the same text as `srs-burnerd --set-limit` prints), then asks you to tick
  *I have read this and I accept the risk* and type **I ACCEPT** exactly, in capital letters. Enter in that field
  works only when both are right; otherwise it says what is missing. Cancel is the default.
- **Stricter, or back to the default:** a normal confirmation.
- Then the system's own password prompt (pkexec) appears once for each changed limit. If you close it, the dialog
  says "not changed: the administrator password was not given" and tries no further limits. The page reads the
  limits again afterwards; the service uses them from its next request.
- **Back to the defaults:** press **Default** for each number, untick Test anyway, then **Next...**.
- The window never writes the limits file itself: it runs `srs-burnerd --set-limit` (when SRS itself runs as root,
  without pkexec). Inside a Flatpak or Snap the button is greyed (there is no administrator prompt there).

![Limits and LACT... (the limits now and where they come from; a Default button for each number)](images/burner-limits.png)

![Past a default: srs-burnerd's own warning, then the tick and the typed I ACCEPT (Cancel is the default)](images/burner-limits-warning.png)

*In a terminal:* `pkexec /usr/lib/srs/srs-burnerd --set-limit voltage-floor=-130 --i-accept-the-risk` (also
`sclk-ceiling=MHZ`, `allow-lact-override=1`, or `NAME=default`; see the table below).

*Options* (administrator):

| Command | What it does |
|---|---|
| `pkexec /usr/lib/srs/srs-burnerd --setup [--user NAME]` | Lets a user ask the service, switches it on; changes stay locked |
| `pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1` | Accepts the agreement (version 1): unlocks changes |
| `pkexec /usr/lib/srs/srs-burnerd --set-limit voltage-floor=MV` | Moves the floor (-500 .. 0 mV). Past -110 mV: a strong warning, and nothing changes without `--i-accept-the-risk` |
| `pkexec /usr/lib/srs/srs-burnerd --set-limit sclk-ceiling=MHZ` | Moves the ceiling (0 .. 5000 MHz). Past +1000 MHz: the same |
| `... --set-limit voltage-floor=default` (or `sclk-ceiling=default`) | Puts a limit back |
| `pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1` | Allows "Test anyway" while LACT runs (off by default). A strong warning, and nothing changes without `--i-accept-the-risk` |
| `/usr/lib/srs/srs-burnerd --limits` / `--agreement` | Shows the limits in force / the agreement |
| `pkexec /usr/lib/srs/srs-burnerd --remove` | Switches the service off and removes its list of allowed users with the accepted agreement and the start-up profile it kept (after it, `--setup` and the agreement are needed again). Removing the package does the same. With `--user NAME`: only that user, and that user's start-up profile (the running service drops it too). If a tuning session was still open (a window or a search was trying a setting), it says so in a WARNING: the card keeps the values that were being tried and they are **not** put back - restart the PC to get the card back to its factory settings. Close SRS's window or let the search end first |

*Seeing a plan without changing anything:* `sysreport-search burner plan --voltage-offset -100` (or `--sclk-offset`,
`--mclk`, `--power-limit`, `--factory`) prints exactly what the service would write, in its order and by its
checks, with the warnings - and writes nothing. It is what *Show what would change* shows.

*What it cannot do yet:* change RDNA 3's highest core clock, older AMD tables or Intel cards. NVIDIA cards: see
*NVIDIA cards* below (untested).

*Who may ask.* It answers only the users on its list (in `/etc/srs-burner/srs-burnerd.conf`); with nobody on the
list it answers nobody, not even root. It looks at the list again before every answer, so taking a user off works
at once. Removing the SRS package switches the service off (and removes the NVIDIA drop-in, if any); the list stays
in `/etc/srs-burner/` until you delete it. It never wakes a card the kernel has powered down - not to look at it, and not to change it (a change to a
sleeping card is refused). It runs as root with **one capability**, `CAP_SYS_ADMIN` (since 4.2.2, only so that it can
ask an NVMe drive which power state it is in). That is a wide power - see *NVIDIA cards* and *What this costs* below for
what it would allow if someone broke into the service (since 4.3 that part also says why it could freeze a file system,
and why that is accepted). Beyond it the service has a read-only `/dev` and a read-only view of the disk except the card's device files
and its own folder `/var/lib/srs-burnerd`, and no network (it only hears the kernel's own device messages, for the reset
watch). On a PC with an NVIDIA card set-up adds the NVIDIA device files. If an NVMe drive hangs while the service asks it
for its power state, stopping or restarting the service can take up to the kernel's limit for the drive's command (60
seconds by default): that command cannot be interrupted, and systemd waits up to 90 seconds. Full details: `man 8 srs-burnerd`.

*If something is wrong,* the **Changing Settings** part says what, in plain words (not set up, not allowed,
changes locked, the service is from another SRS version and needs a restart, ...); the
[Section Reference](SECTIONS/tools.md#srs-burner-gpu-tuning) lists every message with what to do.

*Tux Burner.* SRS 2.6 and 2.7 asked Tux Burner's service here. SRS 3.0 brings its own instead (SRS Burner
replaces Tux Burner), so the page no longer asks Tux Burner at all. If Tux Burner's service is still
enabled or running, the agreement step switches it off once you type I ACCEPT (see *Programs that conflict with GPU
tuning* above; also **Switch them off...** on the page and `srs-burnerd --setup --accept-agreement=1`); until then the
service refuses every change. Tux Burner's files and profiles are kept, so *Import from Tux Burner...* still reads them.

**Find a safe undervolt** (new in 3.0).

*In plain words:* every graphics chip is a little different. Many run happily with less voltage than the factory
gives them - cooler, quieter, often faster at the same power limit. How much less, only a test on **your** card can
tell. This page does that test for you: it takes a little voltage off, runs a hard stress test, and if all is well
takes a little more off - until something goes wrong. Then it goes back to the last value that worked, adds a
safety margin and suggests that.

> **An undervolt search can crash the PC or the graphics driver.** It is *meant* to find the point where your card
> stops working correctly, so it will usually get there. When it does, the screen can freeze or go black, the
> graphics driver can reset, programs and games can crash, the PC can restart or lock up, and **unsaved work can be
> lost. Save your work and close other programs before you start.** The card runs at full load for the whole
> search (heat, fan noise, high power draw). An undervolt by itself rarely harms hardware, but crashes and hard
> resets are not free of risk for your data and your system. Running outside factory settings is at your own risk;
> no test proves that a value is stable in every program or game.

![The Find a safe undervolt page: the card, what the search will do (filled in with the numbers) and the start of the warning](images/burner-search.png)

(The pictures use short test numbers on a made-up card.)

*Step by step.*

1. Open **Undervolt** beside *Try a setting* (the page is headed *Find a safe undervolt*). The page names the card and fills in the numbers: which
   values it will try (by default 0, −10, −20 ... −110 mV: 12 steps), how long each step runs (60 s of GPU Burnin),
   the safety margin (20 mV), the final check (10 minutes) and the most minutes of full load (the whole search
   takes somewhat longer: pauses and waits come on top).
2. Read the warning. Under **Options** you can change the seconds per step, the final check's minutes (0 = none:
   the result then says *not checked*), the first and last value, and (4.2.1) tick **Pulsed load** (see below). The last value goes down to the GPU service's
   floor: **−110 mV** unless the administrator moved it (see *Searching past −110 mV* below).
3. Save your work, close other programs, tick **I have saved my work and closed other programs**, and press
   **Start the search...**. The warning comes once more; **Cancel** is the default (Enter cancels). **Start the
   search** starts it.

   ![The warning before the search (Cancel is the default)](images/burner-search-warning.png)

4. Watch it run: the line on top says which step runs, the table fills in (value, result, seconds, hottest
   temperature, power, speed) and the plot draws the value (orange) and GPU Burnin's speed (blue). **Stop** ends it
   at any time: SRS ends the step at once and the search's tuning session puts the card back on the values it had
   when the search began. (SRS does not wait itself: if the GPU service saw a GPU reset a moment ago, the service
   waits its 15 s of quiet first, because it never writes to a card during that wait.) The search runs as its own
   program, so you can close the window and open it again: the page finds the search and follows it again. While
   it runs, *Try a setting* is locked and says why. While a search runs, the page's header names the value the card
   **started at** and the one the search has it on **now** (for example *voltage offset: started at −110 mV, now
   −130 mV (final check)*); after the search it reads the card again (*voltage offset now ...*). *Quick tune* says
   the same while its run goes on: its card values are those *read before this run began*, and its rows say *at the
   start* instead of *now* until the run ends.

   **The final check takes a while** (10 minutes of load by default: 10 loads of 60 s with a 15 s pause between two
   loads, and a few seconds to start and end each load - about 13 minutes in all), and the
   page shows how far it is: the line on top says, for example, *Final check at −130 mV: load 4 of 10 - 3 passed -
   about 9 min left*, and between two loads *load 3 of 10 passed (3 passed so far) - pause 15 s, load 4 of 10 next*;
   the running row says *final check: load 4 of 10: 20 s of 60*. Its length is the **Final check (minutes)** box under
   **Options** (0 = none: the result then says *not checked*).

   ![A search running](images/burner-search-running.png)

5. The result: **Suggested: −30 mV (checked by the final check)**, the deepest value that passed, and that the card
   is back on the values it had when the search began. SRS keeps the result: on the **Profiles** page, **Import a
   search result...** saves it as a profile (only this value) that you can apply again, save for LACT or - when it
   is checked - use at start-up. To try it now: *Try a setting*, voltage offset −30 mV, **Apply**.

   ![The result: the table, the plot and the suggestion](images/burner-search-result.png)

*What happens at every step.* SRS asks its GPU service to set the value - inside the search's **tuning session**,
through every check of the service (the floor, the driver's range, LACT, the card's identity, the read-back), as for
any change. Then it starts **GPU Burnin** on that card as a separate program, for the step's seconds, and watches.
The search changes **only the voltage offset**: never the power limit (it never raises it), the clocks or the fans.

*What counts as a failure* - the first one ends the search:

| Seen by | What |
|---|---|
| GPU Burnin | Wrong results (the same calculation gave a different answer); the GPU stopped answering; *device lost*; a GPU runtime error; a GPU reset or ring timeout in the kernel log during the test |
| The search itself | The test did not finish in time (the planned seconds + 35 s: it hung, and is ended); the test did not end even when it was killed (*stuck* in the graphics driver: the GPU hung); the test program crashed; the card disappeared from the system (during a step, or between two steps); a GPU reset or ring timeout for this card in the kernel log (its own reader) |
| SRS's GPU service | A GPU reset the kernel reported for **this** card, or a lost kernel event (it could have been this card's). On a PC with **one** graphics card, a reset SRS cannot pin on a card is this card's |

*No verdict* (the search ends and nothing is marked bad; nothing is suggested, except a labelled *partial
suggestion* after Stop or the temperature limit, see below): the temperature limit (95 °C by
default, measured at the card's **hotspot (junction)** when the card has that sensor, else at its edge: that is a
cooling limit, not a sign of a bad value; 3.1: you can set it, see *The temperature limit* below), **Stop**, a test that could not start or did not run as asked, the GPU
service ending the session, **a GPU reset of another card** (a second graphics card's trouble says nothing about
this card) or, on a PC with two or more graphics cards, one SRS cannot pin on this card (the service's list of recent
resets was full, it gave back fewer resets than it had counted, or it did not answer), and the GPU service restarting
or stopping during the step. If the card reports no temperature at all, the page says so: the limit then cannot stop
a step, so watch the card yourself.

*A pass is checked once more* (new in 3.0). A value counts as passed only when, after its test ended, the GPU
service still answers that the search's session is open, its reset watch could be read, and the card still reads
that value. The card's **other** values must also still be the ones it had when the search began (voltage offset,
core clock offset, highest memory clock, power limit; the power limit may read one percent step off, as the driver
keeps such limits). If one of them changed, another program changed it or staged it in the driver, and the next step
would send it to the card along with the search's own value. When any of this does not hold, the step has no
verdict: for example, the PC
was so busy (or the search was paused with Ctrl+Z) that the service gave the session up and put the card back in the
middle of the step, or another program changed the card's voltage offset during the step. One thing SRS cannot see:
a value another program staged *before* the search began looks the same as a value on the card, because the driver
shows only its staged values. The search never
sends a value without its session, so nothing reaches the card once the service has given the session up; at the
end it says whether the service's own return put the card back, and if it cannot tell, that nothing else will. Two
more endings have no verdict: SRS could not read the card's folder (not "the card is gone"), or a file of the search
could not be written during it (the marker before a step, the event log, the run record) - then nothing is
suggested at all, not even a partial suggestion.

*When the search does not start* (nothing is changed). Besides the usual reasons (no agreement, another search, LACT,
no automatic return for the card): the GPU service's reset watch does not listen (`burner events` shows it; on the
command line `--without-service-watch` searches anyway, *less safely*, and says so - the page never offers that),
the service could not note the search's session on its disk (a restart of the service would forget it), or the
search's own folders (`~/.local/state/srs`, its `burner-runs`, `~/.local/share/srs/burner-results`) cannot take a
file. The page then says *The search did not start* and why.

*When the search reaches SRS's floor* (new in 3.0). A search never goes past SRS's undervolt floor (-110 mV unless
the administrator moved it). When it gets there - the last value it may test passed, or the next one was refused as
below the floor - the result says so plainly, for example *it reached SRS's floor of -110 mV (the deepest undervolt
SRS's GPU service writes), so it went no deeper*. That is the end of the range, not a fault. An administrator can move
the floor with **Limits and LACT...** on *Try a setting* (or `pkexec /usr/lib/srs/srs-burnerd --set-limit
voltage-floor=MV`), with a strong warning first. Find a safe overclock says the same about SRS's clock ceiling.

*The temperature limit (3.1).* **In plain words:** GPU Burnin ends a step when the card gets this hot. It is 95 °C
unless you change it, and that is right for most cards - but many AMD cards are built to run their hotspot well above
95 °C (their own *critical* point is often 105-115 °C), so on such a card every search could stop at the limit without a
verdict. **Where:** *Temperature limit (°C)* under **Options** on each search page and in Quick tune's *Durations*:
one setting for all of them, remembered for you (SRSDEF.ini, `Search Temperature Limit`). **The range:** 70 °C up to the
card's own critical temperature of the sensor GPU Burnin watches (hotspot / junction, else edge; the driver's
`tempN_crit` file) **minus 5 °C**, at most 110 °C; a card that reports no critical temperature allows at most 100 °C.
The line beside the box says the range and the card's critical point. **Above 100 °C** a dialog explains the risk -
the card is near its own throttle and critical point, and SRS only stops at the value you set - and you type the value
to confirm it (OK stays greyed until then; Cancel puts the box back). **The memory:** the VRAM speed search also watches
the memory's own sensor; above 100 °C its limit follows the same rule against the memory's own critical temperature (for
example a memory critical at 106 °C gives 101 °C; never below 100 °C), and the plan says so. **From a terminal:** `--limit C`, above 100 °C
with `--accept-high-limit`; `--plan` shows the card's critical temperatures and both limits. **Example (made-up card):**
hotspot critical 112 °C, memory critical 106 °C: the box goes up to 107 °C; at 105 °C the memory's limit is 101 °C.

*A partial suggestion.* After **Stop** or the temperature limit, the result may show a **partial suggestion**: the
deepest value that passed plus the 20 mV margin (never deeper than −110 mV, or than the floor when the administrator
moved it deeper), labelled *partial - not checked by the
final check*. That is so also when you press Stop after the steps - in the wait after a failure or during the final
check - before the final check has passed, and when the GPU service ended the search's session (or stopped
running: then there is none at all) before the final check could pass. It is not the search's suggestion: the search did not finish, so no value was proven to be the
limit, and SRS's profiles do not take it. Use it only with care; a whole search is safer. When you stop the final
check itself, the result says how far it got - for example *the final check did not finish: 5 of its 10 loads at
−180 mV passed before you stopped it (the whole check takes about 13 min; its length: Options, Final check
(minutes))* - also when the steps had ended on a value that failed, the result names your Stop (or the temperature
limit), not that step's failure - and, as SRS keeps no search result for a partial suggestion (**Import a search result...** cannot take
it), how to use it anyway: *Try a setting*, set the value, **Apply**, then **Save current values as...** on the
**Profiles** page (a profile that is *not checked*). If you set the final
check to 0, there is no final check to wait for: Stop after the failing step still gives the suggestion, marked *not
checked*.

*When SRS's GPU service stops running* during a search (it crashed or was stopped), the search notices within about
15 s, gives GPU Burnin up to 15 s more to end, and so ends within about 30 s. It asks the service to put the card back
once more; if the service still does not answer, it says so plainly: **nothing can put the card back until the
service runs again**. Start the service again,
then press *Go back to how it was...* on *Try a setting* (or `sysreport-search burner restore start`). Or restart
the PC: the card then starts on its factory values (or LACT's, if LACT applies its own at start-up). *A limit* (the GPU service refused the value because of the floor or
the driver's range) ends the search like reaching its last value: the suggestion comes from the values that passed.

*The kernel log.* GPU Burnin and the search read `/dev/kmsg`. A normal user may read it only when the system allows
it (`kernel.dmesg_restrict = 0`; some distributions set it to 1). Otherwise the search says so at the start, and
GPU resets are seen through the GPU service's reset watch and the test's own checks. A line *Failed to initialize
parser* in the kernel log is shown but does not fail a step, a pause or the quiet wait: after a real GPU reset, a
program you left open keeps writing it until you close it, and that is no new reset. A reset or ring timeout that
the kernel logs while a value is being set counts for that value's step. When SRS's reader lost lines of the
kernel log during a step (the log overran it), or GPU Burnin's own watch did, the step gets no verdict: a reset may
have been among them. A step whose GPU Burnin set-up took more than half of its time (opening the GPU, sizing the
work) gets no verdict either - too little real load (*load-too-short*): make the steps longer.

*Another program changes the card during the search.* After each step SRS checks that the card's **other** values
(the ones the search does not change) still read what they read at the start. When another program changed or
*staged* one (set it without applying it yet), the step gets no verdict and the search ends. SRS then does **not**
step back to the last value that passed: every commit sends the driver's whole table, so a step back would send the
other program's value to the card too. The search's tuning session puts every start value back instead.

*After a failure.* Nothing is written until both reset watches were quiet for 15 s (SRS waits at most 5 minutes;
the GPU service never writes inside its own 15 s quiet wait). When they are still not quiet after 5 minutes - the card
keeps resetting or timing out - SRS writes nothing more: no step back and no final check (the result says the final
check was not run), **the suggestion is withdrawn** (SRS cannot tell whether that value is stable; nothing is
suggested, also when no final check was asked for), and the tuning session puts the start values back. Otherwise the card goes back to the
**last value that passed**; the **suggestion** is that value plus the **20 mV** margin (toward factory), never
deeper than **−110 mV** and never above 0 mV; the **final check** runs the suggestion for 10 minutes of load in 60 s
load / 15 s pause cycles (the moment a card goes from load to idle is a known moment for hangs). Only after the final
check passed does the result say *checked*; if it fails, nothing is suggested. The same goes when the final check
sees a GPU reset SRS cannot pin on this card, or the GPU service restarts during it (SRS cannot rule out that this
card was reset): the suggestion is withdrawn and the result says so. Only another card's reset keeps the suggestion,
marked *NOT checked*. At the end the tuning session puts the
card back on **the values it had when the search began**. If SRS itself dies during a search, the GPU service does
that by itself after its quiet wait.

*Start values that crashed the card are never put back* (new in 3.1.0, found by the author's hands-on test: a stress
test at −150 mV ended in a GPU reset, the search put −150 mV back, the next search began there, found and checked
−140 mV - and at its end put −150 mV back again, and the card crashed a third time). At the end of every search (and
of Quick tune's *Test...* and *Stress test the plan...*) SRS first asks: did the start voltage offset or core clock
offset crash this card (the memory clock is put back as before: a VRAM search never lowers it) -
in this run, or in a run of the last 24 hours (a GPU reset, a hang, the GPU no longer answering, wrong results, at a
value as deep or as high), or is a step that never finished noted there? If so it does **not** put that value back.
Instead, in this order:

1. this search's own suggestion, when it **passed its final check** just now (−140 mV in the author's case);
2. else **the last value SRS checked** on this card for that setting (a search result whose final check passed, from
   any earlier search, that never crashed the card since, and that was checked **with the same other values** the
   card would keep now - as a checked profile holds only for those);
3. else **factory settings** (*Go back to factory settings*) - also when SRS's GPU service does not take the values
   chosen in 1 or 2 (for example below a floor the administrator moved meanwhile). A *Find best VRAM speed* search
   puts only the crashed offset at 0 (factory) instead, the memory clock and power limit as they were: its session
   never goes back to factory settings, which could lower the memory clock.

An offset of 0 is factory: when the card crashed at 0 mV or 0 MHz there is nothing safer to put there, so it is put
back as it is (and no search asks you to set a safer value first). Since 3.1.1 a crash at 0 mV or 0 MHz also blames no
other value: before, a step at +0 MHz that crashed the card made every overclock "as high as" it for 24 hours, and a
reset with the core clock at +0 MHz made SRS's GPU service put any later core clock offset back at 0.

And when the value chosen in 1 or 2 is the start value itself (for example an overclock search that began at
+450 MHz, stopped at the cap and checked +450 MHz, while an older run crashed the card at +50 MHz), nothing is
replaced: the search simply puts its start values back, as before, and says nothing extra.

The other start values stay as they were. (3.1.1: a memory clock the search never changed is not written again - the start memory clock is sent back only when the card reads another one than at the start, i.e. after a VRAM search raised it. Every memory clock write is a small risk of its own, so SRS makes none it does not need.) Only if SRS's GPU service takes neither does the search's tuning session
put the start values back after all, as before 3.1.0 - and the search says so in capitals: set a safe value yourself
NOW. The window's result line never says "back on the values it had" then: it shows what was put back and why. The search says it plainly, in its window, on the command line and in its
record, for example: *The start values were NOT put back: −150 mV crashed the card at 12:17 (GPU reset in the kernel
log; run undervolt-plan-...). So SRS put back −140 mV, the value this search just checked, and the other start values
as they were.*

*Before the first step* a search on a card that sits on such a value warns you, in the plan and in the Start dialog:
*CAUTION: the card is on a value that crashed it: −150 mV crashed the card at 12:17 ... Set a safe value first?* -
Cancel, then *Try a setting* or *Go back to factory settings*. If you start anyway, that value is not put back at the
end - except a memory clock: the warning names it too, but it is put back as it was (a search never lowers the
memory clock by itself, as lowering it is the change that can freeze the PC), so set a lower one yourself first. *Try a setting* itself stays free: you can set any value within SRS's limits by hand (with its warnings and
typed numbers) - only the **automatic** put-back of a search avoids a value that crashed the card. (When SRS itself
dies during a search - a GPU reset often takes the desktop and SRS with it - SRS's GPU service puts the start values back
by itself after its quiet wait. New in 3.1.0, it too never puts back a voltage offset or core clock offset that crashed
the card: it remembers, for 24 hours, the values a card had when the kernel reported a GPU reset of it during a tuning
session (never an offset of 0, which is factory: 3.1.1), and puts such an offset back at 0 mV / 0 MHz (factory)
instead, the other start values as they were - and says so in *burner status* and the system journal. It does not read the search's records, so it knows only the resets the
kernel reports while it runs, and no value SRS checked.)

*A step that never finished.* Before every step SRS writes a small note to disk (the *marker*). It stays until the
card is confirmed off that value: the step passed, or after a failure the card went back to a value that passed, or
the search's end put the start values back. So if the PC locks up or restarts during the step - or in the wait after
a failure - the note is still there: the page shows in red *The last search did not finish: the step at −70 mV was
running* and every later undervolt search **stops one step above it** (each kind of search keeps its own note:
the overclock and the VRAM search stop one step *below* their own, the efficiency search one step above its own). If the search itself ended but the card was not
confirmed back on its start values (you pressed Stop while the GPU service was not running, or the card disappeared),
the note says that instead (*The last search ended while the card was on −70 mV ... The search was stopped ...*). If SRS cannot read the note (the file is damaged, or holds a value no search writes), it
says *at a value SRS cannot read*, and **no search starts until you forget it** - a damaged marker blocks every kind
of search, and it is forgotten once per search (forgetting it on one page keeps it for the other three). A search also
does not start when an earlier search's marker could not be turned into its note, so a step that never finished is
never lost. **Forget this step...** removes the
note - only if you know the lock-up had another cause: that value was **not** proven safe. While a search runs, it
removes nothing. While a search runs, its
run record already says *not finished* (it is rewritten after every step), so a lock-up also shows in the history.

![A step that never finished, and Forget this step...](images/burner-search-crash.png)

*When a search does not start* (nothing is changed): you have not accepted the agreement; another search runs (one
at a time); a tuning session holds the card (an SRS window's *Try a setting* - the page ends its own window's
session first, the card keeping its values; if the search then does not start, the page says which values the card
is on now and how to put it back: *Go back to how it was...* or *Go back to factory settings...* on *Try a setting*,
or `burner restore start` / `restore stock` - or another user); the GPU service could not put the card back by itself
(for example while LACT's −121 mV sits in the driver's table: go back to factory settings first); LACT runs and the
administrator does not allow tests while it runs (see *While LACT runs*, below); the values are outside the limits.
Whenever **Start the search...** is grey, the page says why - in the orange line above it, in the numbers (*This search
cannot run with these numbers*), or by the box beside it that is not ticked yet; changing a number never turns Start on
past that line.

<a id="searching-while-lact-runs"></a>

*While LACT runs.* LACT controls the card's voltage, clocks and power, so SRS's GPU service changes nothing while it
runs - unless the administrator allows tests then (**Limits and LACT...** on *Try a setting*: *Allow testing while LACT
runs*; or `pkexec /usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk`).

- **Not allowed** (the default): the page says *LACT is running and controls this card, so SRS's GPU service refuses
  every change while it runs, and a search does not start* and names **Limits and LACT...** on the *Try a setting*
  page, where the administrator can allow it. Or quit LACT's service first.
- **Allowed:** the page shows the same warning as *Try a setting*'s *Test anyway* - *This is a test only: LACT puts
  its own values back at its next apply* - and a box **Test anyway while LACT runs**. **Start the search...** stays
  grey until you tick it; the Start dialog says once more that this search is a test while LACT runs. The search then
  runs with "test anyway" (on the command line: `--override-lact`): its tuning session is begun with it, so the
  automatic return uses it too, and SRS's GPU service decides again at every request. The tick counts for this one
  search and is never remembered.
- After the search LACT may put its own values back at its next apply; the search's result is still kept.

<a id="searching-past-110-mv"></a>

*Searching past −110 mV (the suggested floor).*

*In plain words:* by default a search stops at −110 mV, and SRS suggests nothing deeper. Only when the
administrator has moved the GPU service's floor deeper can you search further - and then you type the last value
to confirm it. With the default floor nothing changes.

- **What you need first:** the administrator moves the floor (`pkexec /usr/lib/srs/srs-burnerd --set-limit
  voltage-floor=-150`, with its strong warning and `--i-accept-the-risk`). Until then the page offers nothing past
  −110 mV.
- **In the window:** set **Last value** deeper than −110 mV (it goes no further than the floor; a deeper number is
  held at it). The numbers above Start then say that Start asks for the typed value. In the confirmation, type the
  last value (for example `-150`): **Start the search** stays greyed until it matches exactly. **Enter** in that
  field starts the search only when the value is right; otherwise it says what is missing ("Not yet: type -150
  exactly ...") and never cancels. **Cancel** stays the default button.

  ![Start the search with a last value past −110 mV: the floor was moved to −150 mV, and −150 is typed to confirm (made-up card)](images/burner-search-deep.png)

- **On the command line:** `burner search undervolt --to -150 --confirm to=-150` (without `--confirm` it exits 2
  and changes nothing).
- **The suggestion and the start-up profile follow the moved floor.** The suggestion is still the deepest value
  that passed plus the margin (20 mV), and now it may be deeper than −110 mV - never deeper than the floor. A
  start-up profile may hold a voltage offset down to the floor, and nothing deeper. SRS's GPU service works this
  out from its own limits and reports it (`burner status`: *Deepest Suggested Voltage Offset*). If the
  administrator later moves the floor back up, a deeper start-up profile is turned off at its next apply, with the
  reason.
- **With the default floor** (−110 mV, or a stricter one) everything stays as before: no search past −110 mV, no
  suggestion and no start-up value deeper than −110 mV.
- *Try a setting* still asks for its tick ("below my suggested floor") for any value deeper than −110 mV.

*Options (Find a safe undervolt).*

| Option | Default | What |
|---|---|---|
| Seconds per step | 60 | GPU Burnin's load at every value. Longer is more careful and slower |
| Final check (minutes) | 10 | The suggestion's final check (60 s load / 15 s pause). 0 = none: *not checked* |
| First value | 0 mV | Where the search begins |
| Last value | −110 mV | Where it ends at the latest: down to the GPU service's floor; past −110 mV only with the value typed at Start ([Searching past −110 mV](#searching-past-110-mv)) |
| Step, margin, back end | 10 mV, 20 mV, Vulkan | Command line only: `--step`, `--margin`, `--backend` |
| Temperature limit | 95 °C (hotspot / junction) | Options > Temperature limit (3.1; shared with every search and Quick tune, remembered); `--limit` |
| Pulsed load (4.2.1) | off (a steady load) | 2 s of full load, then 2 s idle, again and again, for every load of the search; `--pulse ON:OFF` (1 to 30 s each) |

*Pulsed load (4.2.1).* In plain words: some cards do not fail under a long steady load but on a **sudden change**
from idle to full load - the moment a game or a program starts drawing, the chip's power jumps and the voltage
dips for an instant; with an undervolt that dip can be too deep, and the card hangs or resets (amdgpu issue 6122).
A steady load goes through that change only once per step. With **Pulsed load** every load of the search - each
step and each load of the final check - is switched on and off: 2 s of full load, then 2 s idle, again and again,
so each 60 s step has about 15 such changes. It is the same GPU Burnin load, only on a schedule; each step still
lasts its seconds, idle parts included. Everything that watches a step goes on during the idle parts too (the
kernel log, the GPU service's reset watch, the card's presence, the temperature limit), and a GPU reset during an
idle part fails that step. The plan (`--plan`), the run record, the result and `burner history` say *pulsed load*.
A pulsed search can find a shallower undervolt than a steady one: that is the point - it is the value that also
survives the changes.

*Did the undervolt take effect? (4.2.1)* The driver's file shows the value SRS wrote whether or not the card really
runs it (see *Why the power limit comes before the commit* above), so SRS measures it with the load the search runs
anyway. GPU Burnin reads the card's core voltage (*vddgfx*) under load. When the search begins at 0 mV, its first
step is the measurement without an offset, and after every later step that passed one line in the log compares
them **at the same core clock** (a card held by its power limit may run a higher clock with an undervolt instead, so
SRS never compares voltages across clocks): *the undervolt took effect* (at least half the offset measured), *may
NOT be active* (about the same voltage as at 0 mV - then use a newer kernel, or go back to factory settings and set
it again), *unclear*, or why it **cannot tell** (the search did not begin at 0 mV, the card reports no core voltage,
too few readings at the same clock, or an offset under 20 mV, which is smaller than the reading varies). It never
makes a step fail and adds no load of its own. The run record keeps the deepest step's result (`undervolt_check`).

*From the command line:* `sysreport-search burner search undervolt --plan` shows the values and the limits and
changes nothing (it makes no file or folder, and it also works while a search runs). `burner search undervolt`
prints the same warning and asks you to type yes (`--yes` for scripts; the warning is printed either way);
`--events` prints one JSON line per event (the lines the window reads; the warning then goes to standard error);
`burner search stop` stops a running search; `burner search forget-crash` forgets a step that never finished;
`burner history` lists the searches (each range in its own unit; for the efficiency search the last planned row; the VRAM search in MHz).
`forget-crash` asks once per search that has a note and exits 2 when you kept one. Exit codes: 0 a suggestion and the card back on its start values, 1 none (or
only a partial one, or the card is not confirmed back on its start values: the page and the summary then say so in
orange - check the card), 2 not started.

*Files:* every search keeps its run record, its event log and GPU Burnin's messages in
`~/.local/state/srs/burner-runs/`, and a result that was found in `~/.local/share/srs/burner-results/` (the card,
the value, whether and how it was checked; `burner profile import-result RUN` makes a profile of it). The marker and
the note of a step that never finished are in
`~/.local/state/srs/`.

**Find a safe overclock** (new in 3.0; the tab is called **Overclock**).

*In plain words:* many graphics chips can run a little faster than the factory lets them. How much faster, only a
test on **your** card can tell - and "faster on paper" is not always faster: past a certain point a card computes
wrongly, resets, or quietly gets *slower*. This page does the test for you. It adds a little speed (25 MHz), runs a
hard stress test, and if all is well adds a little more - until something goes wrong **or the card stops getting
faster**. Then it goes back to the last value that worked, takes a safety margin off (50 MHz) and suggests that.

> **An overclock search can crash the PC or the graphics driver, and overclocking can harm hardware.** It is
> *meant* to find the point where your card stops working correctly, so it will usually get there. When it does,
> the screen can freeze or go black, the graphics driver can reset, programs and games can crash, the PC can
> restart or lock up, and **unsaved work can be lost. Save your work and close other programs before you start.**
> The card runs at full load for the whole search (heat, fan noise, high power draw). **Overclocking runs the card
> outside what its maker tested: it can shorten the card's life and can void its warranty.** Running outside
> factory settings is at your own risk; no test proves that a value is stable in every program or game.

**What this search never does.** It changes **only the core clock offset**. It **never raises the power limit**
and **never raises the voltage** - it does not touch them at all - and SRS **never suggests more power**. (Raising
the power limit is the main way overclocks damage cards, cables and power supplies, so this search leaves it alone.
The card's own power limit still applies, but a higher clock keeps the card at that limit for longer: more heat, and
the power stages and cables work just as hard.)

![The Find a safe overclock page: the card, what the search will do with its numbers, and the pause at the suggested cap](images/burner-overclock.png)

(The pictures use short test numbers on a made-up card.)

*Step by step.*

1. Open **Overclock** beside *Try a setting*. The page names the card and fills in the numbers: the values it
   will test (from the clock offset the card has now - 0 if it has none - up to the clock ceiling of SRS's GPU
   service, +1000 MHz unless the administrator changed it), how long each step takes, the speed rule (2 % slower
   than the step before, or 4 % slower than the fastest step) and where it will pause (it waits 10 minutes there).
2. Read **Before you start**, tick **I have saved my work and closed other programs**, press **Start the
   search...**. A dialog shows the warning once more; **Cancel** is the default button.
3. The search runs like *Find a safe undervolt*: a live table (one row per value, with the speed), a plot, and
   **Stop**. Every value goes through SRS's GPU service and all its checks.
4. A step **fails** when the stress test finds wrong results, the GPU resets or stops answering, the test hangs or
   crashes, or the card disappears - the same list as for the undervolt.
5. A step also **ends the search** when it passes but is **slower than the step before** (more than 2 %), or more
   than 4 % slower than the fastest step so far. The table says *ENDS HERE: the speed dropped (past the useful
   point)*. A faster clock that gives a lower speed means the card is stretching its clock or throttling: more
   offset would only make it worse. (A step that reports no speed at all - or a speed that is not a real number, or
   above 100 million (10^8) GFLOPS - gets *no verdict*: SRS cannot apply the rule, so it suggests nothing.) The first step is the
   clock offset the card has now, so it is the first speed compared: a card that is *already* past its useful point
   there cannot show it. For a full comparison start from 0 (*First value* 0, or `--start 0`).
6. **The pause at the suggested cap (+500 MHz).** Before the first value above +500 MHz the search **stops and
   asks**. See the next part.
7. At the end the card goes back to the last value that passed, the suggestion (that value minus 50 MHz) gets its
   **final check** (10 minutes of load in load / pause cycles), and the card ends **on the values it had when the
   search began**.

**The pause at the suggested cap.** Clock offsets above **+500 MHz** have frozen and reset cards in testing. So the
search never goes past +500 MHz by itself:

![The pause: the search has reached the suggested cap and asks for the typed number](images/burner-overclock-pause.png)

- It waits, with the card on the last value that passed, and asks you to **type a number**: the search's own last
  value (for example `1000`). This is the same typed confirmation that *Try a setting* asks for a clock offset
  above the cap. **Go on past the cap** stays grey until the number matches.
- **Decide later** (the default button) closes the question without answering; **Answer the pause...** on the page
  opens it again. **End the search here** ends the search at the cap now.
- **Nothing you did before the pause answers it.** Not the tick box, not the Start dialog, not `--yes` on the
  command line. The question is asked when the search has reached +500 MHz, so you can see how the card did up to
  there before you decide.
- With **no answer in 10 minutes** the search ends at the cap - with the suggestion from the values up to there and
  its final check. That is the normal, careful ending.
- While it waits, SRS keeps watching the card. A GPU reset during the wait counts as a failure of the value the
  card was waiting on. If SRS cannot read the card's folder for a moment during the wait, the search ends with **no
  verdict** (*SRS could not read the card's folder*) - not as if nobody had answered.
- On the command line the search asks on its own terminal - only when both its input and its output are the
  terminal it runs in the foreground of (with its output going to a file it prints the hint below instead). Anything
  typed before the question is thrown away right before it is asked. Type the number and Enter to go on; **Enter
  alone** (or `no`) ends the search at the cap. A line longer than 79 characters is not the number (the whole line
  is thrown away). Ctrl-D: the search says the terminal gave up; then only the command below or the window can
  answer (or the wait ends at the cap).
- From another terminal: `sysreport-search burner search continue --confirm to=1000` (the number typed), or
  `... continue --no` to end it at the cap. It says **Sent**, waits a few seconds for the search's own answer and
  prints it (*The search took the typed number: it goes on past the suggested cap ...*, or *The search ends at the suggested cap
  ...*). If the search has not answered yet it says so; look at the search's terminal or page.
- **The first confirmation stands**: a second one is not taken (*... was already sent (the first one stands); this one was not sent*). **A decline always
  wins** over a confirmation the search has not read yet (from `continue --no` or **End the search here**). The
  window's dialog says *Sent* too, and the page then shows what the search did. The dialog closes by itself when the
  search ends.
- If the PC locks up, or the search is killed, while it waits, the card was on the last value that passed: the note
  of the step says so (*... while it waited at the suggested cap with the card on that value (it had passed its
  step)*), and the next overclock search stops one step below that value until you forget it.

**A suggestion above +500 MHz** is only possible when you typed the number at the pause of *that* search. SRS says
so plainly in the result, and such a value stays special afterwards: applying it (from *Try a setting* or a
profile) **asks for the typed number again**, and it can **not** be used at start-up and can **not** be saved for
LACT.

![The result of an overclock search (here after going past the cap was confirmed)](images/burner-overclock-result.png)

*What the result says.*

| Result | Meaning |
|---|---|
| *Suggested: +250 MHz (checked by the final check)* | The highest value that passed, minus the margin, and it passed the final check |
| *... (NOT checked)* | No final check ran (you set it to 0) |
| *... It is ABOVE the suggested cap* | You confirmed going past +500 MHz at the pause; see above |
| *ended at the suggested cap (going past it was not confirmed)* | The pause got no answer, or you ended it there |
| *... it reached SRS's ceiling of +1000 MHz* | The search got to SRS's clock ceiling (new in 3.0): the end of the range, not a fault. An administrator moves it with **Limits and LACT...** |
| *No suggestion: ... leaves no overclock to suggest* | The highest value that passed, minus the margin, is 0 or less |
| *Partial suggestion* | The search was stopped or reached the temperature limit: PARTIAL, not checked |
| *No suggestion* with a reason | The search ended without a verdict (same list as for the undervolt) |

*A step that never finished* (the PC locked up, or the search was killed) is remembered for this search too: the
next overclock search stops one step **below** it until you forget it (**Forget this step...**, or
`burner search forget-crash overclock`). Each search keeps its own note: an unfinished overclock step does not
limit an undervolt search, and the other way round.

*If it goes wrong* - the screen freezes, the driver resets, the PC restarts: the same as for the undervolt (see
*Find a safe undervolt* above). The search ends on the values the card had when it began; if SRS itself dies, SRS's
GPU service puts them back after its quiet wait; after a hard restart the card starts at factory settings (or
LACT's), and the next overclock search stops below the step that was running.

*The page and the command line.* The page follows a search that was started from the command line while the page
is open, and says which search runs when it is another kind.

*Options (Find a safe overclock).*

| Option | Default | What |
|---|---|---|
| Seconds per step | 60 | GPU Burnin's load at every value |
| Final check (minutes) | 10 | The suggestion's final check. 0 = none: *not checked* |
| First value | the card's offset now, or 0 MHz | Where the search begins (never below 0) |
| Last value | the clock ceiling (+1000 MHz) | Where it ends at the latest - and the number you type at the pause |
| Step, margin, speed drop, back end | 25 MHz, 50 MHz, 2 %, Vulkan | Command line only: `--step` (10 to 100), `--margin` (25 to 200), `--drop` (1 to 10), `--backend` |
| Temperature limit | 95 °C | Options > Temperature limit (3.1, shared); `--limit` |

*From the command line:* `sysreport-search burner search overclock --plan` shows the values, the pause and the
number to type, and changes nothing. `burner search overclock` prints the warning and asks you to type yes.
`--confirm` is **not** taken by this search (the pause asks while it runs). `burner search continue` exit codes: 0
the search did what was sent; 1 no search waits, the answer could not be written, the search did the other thing, or
it has not answered within the wait; 2 a wrong option.

**Find best efficiency** (new in 3.0; the tab is called **Efficiency**).

*In plain words:* a graphics card at full power is often past its sweet spot: the last watts buy very little speed.
This page finds the power limit where your card does **the most work per watt** while still keeping most of its
speed. It tries a few **lower** power limits, measures the speed and the power the card really draws at each, and
shows you the table.

**This search only lowers the power limit.** By default every value it tests is at or below **both** the power
limit your card has now **and** its factory power limit. It never goes above the limit the card has now, and SRS
**never suggests more power than factory**. It changes nothing else: not the voltage, not the clocks, not the fans.
(3.1.0: on a card whose limit now is *above* factory you can choose to start there - see *Start at your present
limit* below.)

> **It is still a long full-load test.** Every row loads the card fully with GPU Burnin (heat, fan noise, high
> power draw); save your work first. A lower power limit makes a card slower, not less stable - but if the card is
> *already* unstable as it is set now (an undervolt or a clock offset from before), a full load can show that: the
> screen can freeze, the driver can reset, the PC can lock up. Running outside factory settings is at your own risk.

![The Find best efficiency page](images/burner-efficiency.png)

*Step by step.*

1. Open **Efficiency**. The page shows the rows it will test: from the lower of *the limit now* and *the
   factory limit* down to the higher of the card's own lowest power limit and half of its factory limit, about six
   rows (each step a fifth of the way).
2. Tick **I have saved my work...**, press **Start the search...**, read the warning, confirm (Cancel is the
   default). No number has to be typed: this search only lowers.
3. **Every row runs** - this is a table, not a hunt for a failure. Each row shows the speed (GFLOPS), the power the
   card drew (W) and the work per watt.
4. SRS suggests the row with **the most work per watt** among the rows that kept **90 %** of the first row's
   speed. The suggestion gets the same final check, and the card ends on the values it had before. Only a whole
   table gives a suggestion.
5. *Readings SRS does not trust.* A row has **no verdict** (*the power readings do not fit the row's power limit*)
   when the card's mean power draw in it is below 30 % or above 110 % of the row's power limit, or when its power
   readings cover less than half of the row's samples or stop before half of the row. The search then ends with no
   suggestion: a table built on such readings would not be worth checking.

![The efficiency table and its suggestion](images/burner-efficiency-result.png)

*What the result says.*

| Result | Meaning |
|---|---|
| *Suggested: power limit 250 W (checked ...)* with the numbers | The best row; the numbers compare it with the first row |
| *No suggestion: no lower power limit kept 90 % of the speed* | Every lower limit was too slow for the share you asked for |
| *No suggestion: no lower power limit did more work per watt* | The card draws the same anyway: nothing to gain |
| *No suggestion: a row failed ...* | A row found wrong results or a reset. Lowering power does not cause that: the card is not stable as it is set now. Check its voltage and clock offsets |
| *No suggestion: ... a table that is not whole* | Stopped, ended without a verdict, or ended at a limit of SRS's GPU service. A half table gives no suggestion, not even a partial one |

*A card whose power limit is above factory* (another program raised it, for example LACT set 374 W on a card whose
factory limit is 304 W): by default the table starts at the **factory** limit, not at the higher one, and the share
of full speed is measured against the factory row (304 W), not against the 374 W the card ran at - so a suggestion
that keeps 90 % can keep less than 90 % of what the card did before. The plan, the start message, the page and the
result say so in one line. At the end the tuning session puts the card back on its start values - here the higher
limit it had. That is a write above the factory limit, made by SRS's GPU service as the normal return, never a value
the search chose; the limit may then read up to one percent step lower. To avoid it, set the limit to factory before
the search.

*Start at your present limit* (new in 3.1.0, the author's request: "I wish I could test over 304"). On such a card the
page shows a tick: **Start at your present limit, 374 W (above the factory 304 W) - Start asks you to type 374**.
It is never ticked by itself, and it is only there when the card's limit now is above factory.

1. Tick it. The *First power limit* (in Options) moves to 374 W; you can also type any value between factory and
   374 W there. It never goes above the limit the card has now (a search never raises it), and never above the
   card's own maximum.
2. The plan says plainly that it starts **above the factory limit** and that Start asks for the number.
3. **Start the search...** shows the same warning as a power limit above factory in *Try a setting* - it can
   overheat or damage the card, its power cables and connectors, and the power supply; warranty; your decision and
   your responsibility; how it is undone - and **Start the search stays greyed until you type the first power limit**
   (374).
4. The table then runs from 374 W **down**, one row after another. The rows above 304 W are sent with SRS's
   "above factory" confirmation (SRS's GPU service refuses them without it). The first row (374 W) is the reference
   for the speed, so "keeps 90 %" means 90 % of the speed at 374 W.
5. **Only a row below the factory limit is suggested.** A row above factory can show the best work per watt in the
   table - you can see it there - but SRS never suggests more power than factory; set such a value yourself with
   *Try a setting* (it asks for the typed number too).
6. At the end the card is back on its start values (374 W, read back up to one percent step lower).

![Start at your present limit: the typed number in the Start dialog](images/burner-efficiency-above.png)

Quick tune's power row does the same: **Find best...** or **Test...** with a value above factory (at most the limit
the card has now) opens this page's Start dialog, which asks for the number typed. **Test...** of one power limit
(new in 3.1.0: before, a test of one power limit could never run) measures that one row - speed, power drawn, work
per watt - and suggests nothing.

*If it goes wrong:* as for the undervolt (see *Find a safe undervolt* above) - the search ends on the start values,
SRS's GPU service puts them back if SRS dies, and after a hard restart the card starts at factory settings (or
LACT's).

*Options (Find best efficiency).*

| Option | Default | What |
|---|---|---|
| Seconds per step | 60 | GPU Burnin's load in every row |
| Final check (minutes) | 10 | The suggestion's final check. 0 = none: *not checked* |
| First power limit | the lower of the limit now and the factory limit | Never higher than that - except with the tick *Start at your present limit* (3.1.0, a card above factory only): up to the limit the card has now, typed to confirm it at Start |
| Last power limit | the higher of the card's lowest power limit and half of its factory limit | Never lower than the card's lowest limit, never below 1 W (`--to` on the command line can go lower than half) |
| Step, share of speed to keep | a fifth of the way; 90 % | Command line only: `--step` (5 to 200 W), `--keep` (50 to 100) |

*From the command line:* `sysreport-search burner search efficiency --plan`, then `burner search efficiency`. It
prints the table at the end. A card that reports no power draw is not searched (work per watt cannot be measured).
A start above factory (3.1.0, a card above factory only): `burner search efficiency --start 374 --confirm start=374`
- the same number typed twice; without `--confirm` it is refused and says so; never above the limit the card has
now.

*Results as profiles.* Both searches keep a result like the undervolt's. **Import a search result...** on the
Profiles page (`burner profile import-result RUN`) makes a profile that sets **only the value the search found** -
the clock offset, or the power limit - and is *checked* only when the final check passed. A power-limit result is
imported only when it is at or below the factory power limit **of the card itself**, read from the card at that
moment. Like every search result, it keeps the other values the card had during its search as *checked with* (see
*Profiles* below).

**Find best VRAM speed** (new in 3.0; the tab is called **VRAM speed**).

*In plain words:* your graphics card's memory (VRAM) can often run a little faster than it does out of the box, and
faster memory makes many games and programs faster. This page raises the card's **highest memory clock** step by
step and finds the step where the memory is fastest - and it watches for the moment the memory stops getting
faster, because that is where it starts to go wrong. It always starts at the memory clock the card has **now** and
only goes **up**: it never lowers the memory clock.

> **Changing the VRAM speed can freeze the whole PC on some cards - save your work first.** Every change of the memory
> clock - up or down, even to a speed the memory handles - makes the card retrain its memory while the screen is on,
> and on some cards (an RX 9070 XT in the author's test) that alone locks the PC up. So the first step of the search
> measures the card **as it is, without any change**; the first change is one step up. (3.0.99 could start below the
> card's memory clock when a lower value was in the box: its first change lowered the memory clock and froze the PC.
> Fixed in 3.1.0.)

*Why it needs two tests.* Graphics memory checks the data on the wire between the chip and the memory, and when
something arrives wrong it simply **sends it again - without any error message**. Memory clocked too fast therefore
often shows **no wrong value at all**: it only gets slower, because it spends its time sending things twice. A test
that only looked for wrong values would call it fine. So every step runs:

1. GPU Burnin's **VRAM pattern** test: most of the free video memory is filled with changing patterns, every value is
   read back and compared - the first wrong value fails the step at once. Every part of the filled memory is read
   back at least once, and at the end once more (the *closing check*); a step too short for that has no verdict;
2. a **bandwidth probe**: seven timed runs of copies inside the video memory, and their middle value in GB/s. From the
   second step on, every step uses the same probe (the same buffer size and the same number of copies in each run),
   so the bandwidths can be compared.

A step **fails** when it finds a wrong value, when the card resets, **or when its bandwidth is not clearly higher than
at the best step before** - also when nothing else went wrong. *Clearly higher* means **more than 0.5 % faster** than
the best step before, or more than a quarter of the memory clock's own rise when that is more: a 100 MHz step at
1375 MHz raises the clock by 7.3 %, so it must be more than 1.82 % faster. A smaller rise is inside the probe's noise
and counts as *stopped rising*. So a step must be big enough to show such a rise: at least 1 % of the first memory
clock (at 1375 MHz at least 14 MHz); a smaller step is refused, and the message names the smallest one. So the
**default step** is the smallest that works: 25 MHz, or - on a card whose memory clock is above 2500 MHz - 1 % of the
first memory clock, rounded up to 5 MHz (30 MHz at 2518 MHz, where 25 MHz would be only 0.99 %). The
suggestion is **one step below the step with the best bandwidth**: a little room below the edge. If the best was the
memory clock the search started from (or one step above it), nothing is suggested.

> **This search can crash the PC or the graphics driver.** It raises the memory clock until the memory gives a wrong
> value, stops getting faster, or the card stops working correctly - so it usually gets there. The screen can freeze,
> flicker or show coloured blocks, the driver can reset, programs and games can crash, the PC can restart or lock up,
> and unsaved work can be lost. **Memory clocked too fast can also give wrong data without any message** (wrong
> results, broken pictures, damaged files a program writes). Every step keeps most of the free video memory filled
> and under load for the whole step: the memory chips get hot, the fans get loud, and other programs that need video
> memory meanwhile, the desktop too, can become slow, stutter or fail. A weak power supply or poor cooling can make
> the PC shut down. The temperature limit watches the hotspot (or edge) and, when the card has one, the memory's own
> sensor. Overclocking the memory runs it outside what its maker tested: it can shorten the card's life and **void
> its warranty**. This is your decision and your responsibility: SRS stops at the first wrong value and when the
> bandwidth stops rising (a step must be clearly faster than the best before it), and suggests one step below the
> best, but no test proves that a memory clock is stable in every program or game. Save your work and close other
> programs first.

**It changes only the memory clock** - inside the driver's range, never past the driver's highest value. It never
raises the power limit, never changes the voltage or the core clock, and does not touch the memory *timings* (Linux
has no way to change them). Every value goes through SRS's GPU service and all its checks, like every other change.

![The Find best VRAM speed page](images/burner-vram.png)

*Step by step.*

1. Open **VRAM speed**. The page names the card and its memory clock now, and fills in the numbers: from the memory
   clock the card has **now** up to the driver's highest, in 25 MHz steps (above 2500 MHz in steps of 1 % of it,
   rounded up to 5 MHz: 30 MHz at 2518 MHz; the **Step** field under *Options* can make them larger, never smaller
   than that). SRS cannot read the card's factory memory
   clock: if another program (LACT) raised it, go back to factory settings first, so the search starts there. The
   first memory clock is **always the one the card has now** (3.1.0: the box shows it and cannot be changed): never
   lower, because the search only goes up, and never higher, so the first step is never a jump and its bandwidth is a
   clean reference for every later step. That first step changes nothing on the card. The numbers say it before you
   start: for example, on a card at 1375 MHz whose driver allows up to 1500 MHz, with a 50 MHz step, *Memory clocks:
   1375 MHz to 1475 MHz in 50 MHz steps* - 1375 MHz as the card is, then 1425 and 1475 MHz (1500 MHz is less than a
   whole step above 1475 MHz, so it is not tested; with 25 MHz steps the search reaches 1500 MHz). A card whose driver
   does not show its present memory clock is not searched.

   *If it does not start:* the same reasons as for the undervolt (*When a search does not start*, above). The most
   common ones: LACT runs (a search while LACT runs needs *Test anyway while LACT runs* ticked, which the page offers
   only when the administrator allows it: *While LACT runs*, above); or another program left a value outside SRS's limits in the card's table (for example LACT's −121 mV,
   below the −110 mV floor) - then SRS's GPU service could not put the card back by itself if the search died. Either
   way the search does not start and changes nothing. Go back to factory settings (or bring that value inside the
   limits on *Try a setting*) first.
2. Tick **I have saved my work...**, press **Start the search...**, read the warning, confirm (Cancel is the
   default). No number has to be typed: the memory clock stays inside the driver's range.
3. Each step shows its result and its **bandwidth** in the table, and the plot draws the bandwidth over the memory
   clocks - it should keep rising. Where it stops rising or falls, the search ends (*ENDS HERE: the bandwidth
   fell (no wrong values)*), goes back to the last step that passed, runs the final check at the suggestion (the
   VRAM pattern test again) and puts the card back on the values it had before.

![A VRAM search: the bandwidth at each memory clock, and the suggestion](images/burner-vram-result.png)

*What the result says.*

| Result | Meaning |
|---|---|
| *Suggested: memory clock 1283 MHz (checked ...), one step below the step with the best bandwidth. Best bandwidth: 625.0 GB/s at 1308 MHz.* | The best step and the suggestion one step below it |
| *ENDS HERE: the bandwidth fell (no wrong values)* / *... stopped rising ...* | The memory got no faster at that step (fell: more than 1 % below the best step before; stopped rising: anything up to the needed rise): past its useful point |
| *FAILED: wrong values read back from video memory* | The VRAM pattern test found wrong data: that memory clock is too high |
| *FAILED: the card's memory error counters rose* | Only on cards whose driver counts memory errors (most desktop cards do not): the memory found or corrected errors, during the step or while the card was set to it. The counters are compared over the whole search |
| *No suggestion: ... is not above the start* | The memory was fastest at (or one step above) the memory clock the search started from: nothing to gain |
| *the test reported no bandwidth, so the bandwidth rule cannot be applied (no verdict)* | The probe gave no bandwidth, or did not say its buffer size and its copies: the search ends without a suggestion |
| *the bandwidth probe used another buffer size than before, so it cannot be compared (no verdict)* | The probe was not the same as in the steps before (another buffer size or another number of copies): no suggestion |
| *the VRAM pattern load did not read all of the filled memory back (no verdict)* | The step was too short to read every part back and do the closing check: no finding about the card. Use longer steps |
| *the memory error counters could not be compared (no verdict)* | The counters could be read before and not now, appeared in the middle of the search, or went down: SRS cannot tell whether the memory found errors |
| *the card reached the temperature limit ...* (no verdict) | The hotspot, the edge or, when the card has one, the memory's own sensor reached the limit: a cooling limit, not a verdict |

*If it goes wrong:* as for the undervolt (see *Find a safe undervolt* above) - the search ends on the start values,
SRS's GPU service puts them back if SRS dies, and after a hard restart the card starts at factory settings (or
LACT's). A step that never finished is kept for the VRAM search, and the next VRAM search stops one step below it
(**Forget this step...** or `burner search forget-crash vram`). The suggestion needs at least three memory clocks
(the start, the suggestion and the best), so a card already near the driver's highest is refused; so is a search that
such a note would leave with fewer than three ("Forget that step first ... or use a smaller step"). *After the 3.0.99
freeze:* the note of the step that froze the PC (for example 1259 MHz, below the card's 1375 MHz) stays until you
forget it - **Forget this step...** on the page, or `burner search forget-crash vram`. If the card disappears
before a step, the step before it is withdrawn and is no longer named as the best bandwidth.

*Options (Find best VRAM speed).*

| Option | Default | What |
|---|---|---|
| Seconds per step | 60 | The VRAM pattern test in every step (the bandwidth probe is its last fifth, at most 5 s) |
| Final check (minutes) | 10 | The suggestion's final check (the VRAM pattern test). 0 = none: *not checked* |
| First memory clock | the memory clock the card has now | Always the one the card has now (3.1.0): never below it, never above it. The box shows it and cannot be changed; `--start` on the command line must be that value |
| Last memory clock | the driver's highest | Never higher |
| Step (MHz) | 25 MHz; above 2500 MHz 1 % of the first memory clock, rounded up to 5 MHz (30 MHz at 2518 MHz) | 5 to 100, never below that default on the page: the smallest step whose bandwidth rise can be told from the probe's noise (it follows the First memory clock). On the command line `--step` takes any step of at least 1 % of the first memory clock (26 MHz at 2518 MHz). The step is also the margin: the suggestion is one step below the best |
| Temperature limit | 95 °C | Command line only: `--limit`. It watches the hotspot (or edge) and, when the card reports one, the memory's own temperature: a step that reaches it ends the search without a verdict. The plan says whether the card reports a memory temperature |

*From the command line:* `sysreport-search burner search vram --plan`, then `burner search vram`. The plan says
whether the card reports a memory temperature and what "faster" means (*faster means: more than 0.5 % above the best
step before (or a quarter of the memory clock's rise, if more)*). It prints each memory clock with its bandwidth at
the end. GPU Burnin's memory test also runs on its own: `sysreport-search gpu-burn --load vram` (Vulkan only; see the
CLI reference).

*Results as profiles.* **Import a search result...** makes a profile that sets **only the memory clock**, and only
when it is above the memory clock the search started from and exactly one step below the step with the best
bandwidth, as the search writes it; like every search result it is *checked with* the other values the card had
(voltage offset, core clock offset, power limit). Note: the **Modified from stock** badge does not judge the memory
clock (the driver does not show the factory value), so a card left on a raised memory clock does not show *MODIFIED
FROM STOCK* for it.

*Tested how.* The search ran only against a made-up card with a stand-in for GPU Burnin that reports the bandwidths
a test asks for, and GPU Burnin's VRAM pattern test ran only on a software renderer (in the PC's main memory); its
newest parts (the stop at the first wrong value, the closing check, the first fill one part at a time) ran only in a
test that stands in for the GPU in the PC's memory. **It has never searched a real card.** How much the bandwidth
spreads at one memory clock on a real card is not measured yet. On a real card it may end too early (if the
bandwidth readings are not steady enough for a 25 MHz step to show) - never later. If something looks wrong, please
open an issue with what the page showed and which card it was.

**What SRS does and does not do here.**

- The window **reads** the kernel's files, asks the GPU service two read questions ("what is your status?"
  and "what can these cards do?") and reads LACT's settings file. `burner plan` and *Show what would change* do
  the same. (3.2: the Core Cycler asks it one more read question, each CPU core's Curve Optimizer value - read only,
  without the agreement; [9.24](#the-co-read-from-the-cpu). 4.0: the CO Search asks it for a CPU session that sets one
  core's CO at a time, after the separate CPU agreement; [9.25](#925-co-search).)
- The window **never writes to the card itself.** A change is **one request** to the GPU service, sent only after
  you accepted the agreement and confirmed the warning for that change; the service checks everything again.
- SRS never contacts LACT's service and never edits LACT's file; *Go back to LACT's settings* runs LACT's own
  command as you. It never changes CoolerControl or its settings either: it looks whether it runs or is set to
  start, and SRS's GPU service (root) reads CoolerControl's settings file to see whether it controls a graphics card's
  fan.
- The live strip, *limited by*, the chart, the CSV export and *Launch options...* only read; they never ask the GPU
  service to change anything. SRS never edits Steam's or a launcher's files.
- SRS writes small files of its own in your home folder: your agreement (`~/.config/srs/SRSDEF.ini`), before a
  change a copy of LACT's settings file (`~/.local/share/srs/lact-backups/`, only when it differs from the last
  copy), and for the searches (*Find a safe undervolt*, *Find a safe overclock*, *Find best efficiency*, *Find best VRAM speed*) their run records, the marker and the lock in `~/.local/state/srs/` and its
  result records in `~/.local/share/srs/burner-results/`, and the chart's kept sample sets in
  `~/.local/share/srs/burner-samples/` (a CSV you export goes where you choose). *How it was* and the tuning session are kept by the GPU service (`/var/lib/srs-burnerd`); a
  `~/.local/state/srs/burner-start-*.txt` file left by a development build of 3.0 is not used.
- A value it cannot know is left empty ("not available", "kept by SRS's GPU service"), not guessed.

**Options** (everything else is decided by the service and its administrator):

| Where | What |
|---|---|
| Unlock GPU tuning... / `burner agree` | Accept the agreement for yourself; `burner agree --withdraw` takes it back |
| `pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1` | The administrator's acceptance for the service |
| `pkexec /usr/lib/srs/srs-burnerd --set-limit ...` | Move the floor or the ceiling, or allow *Test anyway* while LACT runs (a strong warning first) |

**Profiles** (new in 3.0). A **profile** is a named set of values for one card - any of voltage offset, core clock
offset, highest memory clock and power limit - with a **tier** label (Efficiency, Balanced or Performance: a label
only) and how it was **checked**. Each profile is a small file of yours in `~/.config/srs/gpu-profiles/`. Nothing on
the card changes until you apply one, and a value a profile does not name stays as the card has it. **Checked**
means: the profile came from a search result (*Find a safe undervolt*, *Find a safe overclock*, *Find best
efficiency* or *Find best VRAM speed*) whose final check passed, and the list shows how. It holds only for the values the card had during
that search (*checked with*, below). It is
a mark in a file of yours - SRS cannot tell whether the file was edited afterwards. The list shows up to 200
profiles and says so when the folder holds more.

| Button on the Profiles page | What it does |
|---|---|
| **Apply...** | Puts the profile's values on **Try a setting** (any other change you had there is dropped) and opens its **Apply** dialog: the same warning for every change, the typed number past a rated limit, the LACT question. **Nothing is sent before you press Apply there**; Cancel sends nothing. A profile is never applied to another card (the card's PCI address and its four ids must match); a value outside what Try a setting allows now is refused, never cut to fit. For a *checked* profile the dialog's last line says how it was checked ("From a checked profile. Checked: ... No test proves a value stable in every program.") - but only while the values are exactly the profile's; move a slider afterwards and it is "not checked" again. It
also says *not checked*, with the reason, when the card's other values are not those the profile was checked with
(see *Checked with* below); the apply itself is still allowed, with every warning of an unchecked change |
| **Save current values as...** | A new profile from the values the card has right now - all four, also a power limit another program raised (applying it later asks for the typed number). *Not checked* |
| **Import a search result...** | A search result (**Find a safe undervolt**, **Find a safe overclock**, **Find best efficiency**, **Find best VRAM speed**) becomes a profile. It shows exactly what it sets - **only the value the search found**; the other values the card had during the search (for example a power limit LACT had raised) are **not** set by it, but they are kept and shown as what it was *checked with*. *Checked* when the search's final check passed. A result that names a value its search does not find is refused, and so is an undervolt deeper than −110 mV; a VRAM result is taken only when its memory clock is above the one its search started from and exactly one step below the step with the best bandwidth |
| **Rename...**, the tier list, **Delete...** | Only the profile's file changes. Renaming or deleting your start-up profile turns the start-up profile off first (the page asks the service again right before, and a rename onto a name that exists is refused before anything is turned off) |
| **Save for LACT...** | Writes a **new file of SRS's own**, `~/.local/share/srs/lact-export/NAME.yaml`, with a LACT profile of these values (default name `srs-<profile>-<date>`). The dialog shows the path and every line first. **SRS never writes LACT's own settings file and never restarts LACT**: a name LACT's file already has is refused (Write this file stays grey; every name is compared, and LACT's file is read again right before writing), and so is a LACT file that cannot be read or is not written the way LACT writes it (SRS could not tell its names then). **SRS tests every value first, as if LACT did not run**: a value outside the card's ranges or SRS's floor and ceiling, a raised voltage, **a power limit above factory and a clock offset above the suggested cap (+500 MHz) are refused** - a file cannot carry a typed confirmation, and SRS never hands another program more power. A card that is asleep or not in this PC cannot be tested, so nothing is written; and while the card's table holds a value outside SRS's limits that the profile does not name (SRS does not know whether the card keeps it beside the profile's own when LACT switches to it), nothing is written either. The entry is under this card's own key (its four ids and its PCI address); an entry LACT keeps for another card that was once in the same slot is never used (the dialog says so). Its comment says whether the profile passed SRS's final check and **only together with which other values** (*checked with*): with other values in LACT it is not checked. **While that profile is chosen, LACT uses only these values for the card** (in LACT 0.10.1 a profile's `gpus:` replaces the main one; not tried with a real LACT): your other LACT settings for the card (its power limit, for example) are not taken over unless you add them to the entry. **The fan settings of LACT's main settings for this card** (`fan_control_enabled`, `fan_control_settings` with its mode and curve, `pmfw_options` with the zero-RPM values) **are copied into the entry unchanged**, so choosing the profile keeps the fan as it is; SRS never makes up fan values and does not check them. When LACT's main settings have none for this card, the entry has none, and the dialog and the file say that LACT then leaves the fan to the card (its own automatic fan curve). Another card's fan settings are never copied. To use it: keep a copy of `/etc/lact/config.yaml`, add the lines under `profiles:` to it as the administrator, then choose the profile in LACT (the file's comments say the same). **Not yet tried with a real LACT: keep the copy, and if LACT does not start or does not show the profile, put the copy back.** SRS keeps a copy of LACT's file first, as before every change |
| **Use at start-up...** / **Stop using at start-up** | The start-up profile, below |
| **Import from Tux Burner...** | Reads Tux Burner's saved profiles (`~/.config/TuxBurner/auto-uv-profiles/`, or the older `PenguinBurner` folder) and shows what it would import: each **AMD** profile becomes an SRS profile with its voltage offset, core clock offset and memory clock, its tier, and Tux Burner's own words as a note. It is **not checked** (SRS did not check it), and its power limit is **not** taken over (the note says what it was). **Skipped:** a profile made for another card model than the one at its PCI address now (Tux Burner's file names the model; one that does not is skipped too), and one with a raised voltage. A number with a fraction is cut toward 0, never to a deeper undervolt. NVIDIA curve profiles cannot be imported yet. Nothing in Tux Burner's folder changes; Tux Burner's own limits are shown, not taken over. At most 200 files per folder are read (the first by name); the dialog says how many more were not read, a value below SRS's undervolt floor gets a note, and a profile that could not be saved is named with the reason |

![The Profiles page: a checked search result and a typed profile](images/burner-profiles.png)

**Checked with.** A search tests one value while the card's other values stay as they are, so a profile made from
its result keeps those other values: *checked with* (for example voltage offset 0 mV, memory clock 1375 MHz, power
limit 290 W). They are in the profile's file (`checked_with`) and its note, and `burner profile show` and the import
dialog show them. *Checked* holds only with them. Two checked profiles can otherwise add up to something no search
tested: apply an undervolt of −90 mV, then an overclock of +300 MHz that was found at 0 mV, and the card runs both at
once. So when you **apply** a checked profile, SRS compares the card's values that the profile does not name with
its *checked with* values. If the card's voltage offset is **lower** (a deeper undervolt), its core clock offset or
its memory clock **higher**, or its power limit **different**, SRS says so plainly and that apply counts as **not
checked**. At **start-up** SRS refuses such a profile: **Use at start-up...** (`burner startup on`) compares its
*checked with* values with what the card has right after a start (its factory values: voltage offset 0 mV, clock
offset 0 MHz, the factory power limit; the memory clock is not compared there, because SRS does not know the
factory memory clock), and at login `burner startup run` compares again with the card as it is then and skips the
apply (it says why) when they differ - or when the profile's file is gone or has other values than the start-up
profile the service keeps. A checked profile made by an earlier SRS 3.0 test build has no *checked with* values: it
counts as not checked when applied, and it cannot be a start-up profile. A value its search could not read (empty in
*checked with*) is not known either: while the card shows that value now, the profile counts as not checked; only a
card that cannot show it now either (no such control) passes. These checks are made by SRS's window and
command line; SRS's GPU service itself is unchanged.

**Apply...** opens Try a setting's own warning dialog:

![Apply... from a profile: Try a setting's warning, Cancel the default](images/burner-profile-apply.png)

![Save for LACT: the new file, every line shown first, and the Fan line (here: LACT has no fan settings for the card)](images/burner-profile-lact.png)

**The start-up profile** (new in 3.0, **off** unless you choose it). **Use at start-up...** makes SRS's GPU service
apply one profile again **after every start of the PC - once, after you have logged in and the desktop is up**,
never while the PC starts. It first shows a large warning (what can go wrong, warranty, your responsibility, how to
undo) with a tick box; Cancel is the default. Then the service keeps the profile (resolved numbers, in its own folder
`/var/lib/srs-burnerd`), and SRS writes the autostart entry `~/.config/autostart/srs-burner-startup.desktop`, which
asks the service about 30 s after login (`sysreport-search burner startup run`; if the service is not there yet,
it asks again for about 30 s). (Not from an AppImage: its program file is only there while it runs, so SRS refuses
and keeps nothing.) **Choosing it changes nothing on the card now; it is first applied after the next start of the
PC.** There is one start-up profile per PC; another user's can only be changed by that user or the administrator.
The rules (the first is kept by SRS's window and command line, the rest by the service itself):

- **Only a checked profile** (the service cannot see how a value was found) whose *checked with* values match the
  card's values right after a start (see *Checked with* above), and **none past a rated limit**: no
  power limit above factory, no core clock offset above the suggested cap (+500 MHz), no voltage offset deeper than
  the suggested floor (−110 mV, or the floor when the administrator moved it deeper: [Searching past −110
  mV](#searching-past-110-mv)) - so no typed confirmation is ever implied. The service tests the limits again at
  every apply.
- **At login, SRS checks again**: `burner startup run` compares the profile's *checked with* values with the card
  as it is then; when they differ (or the profile's file is gone, or has other values than the start-up profile)
  it does not ask the service and says *skipped* with the reason.
- **At most once per boot**, as an ordinary change with every check of the service; never "test anyway". Values
  lost later in that boot (a GPU reset, hibernate, another program) are not put back until the next start.
- **Skipped while LACT runs or is set to start** (LACT owns the card then). **On a PC where LACT is installed and
  starts with the system, the start-up profile is therefore skipped every time: use Save for LACT... and let LACT
  apply the values instead** (the page, the dialog and `burner startup status` say so). Skipped, too, while the card
  is asleep, right after a GPU reset, while a tuning session holds the card or another GPU tool runs - and while the
  agreement is not accepted, the limits file cannot be used, the service's own folder cannot be written or the card is
  marked `fan-staged` (until *Fans back to automatic*): it then
  stays on and is skipped until that is put right (`burner startup status` shows the last outcome). A skip is tried
  again at the next login of the same boot.
- **Skipped once after the PC went down without shutting down** (a freeze, a hard reset, a power cut) after SRS had
  changed the card: the next start does not apply it, and the Profiles page and `burner startup status` say why
  ("This boot: SKIPPED once"). It **stays on**: the start after that applies it again when the one before it shut
  down cleanly. A start in which SRS changed no card does not count, however it ended. So a profile whose values
  freeze the PC after every apply freezes it **every second start** until you turn it off: if the PC froze, turn it
  off (see *To undo*) unless you know the freeze had another cause.
- **Turned off by itself** - nothing is applied until you choose **Use at start-up...** again, and the Profiles page
  and `burner startup status` say why - when the kernel reports a reset of the graphics card (or a card that needs
  recovery) in a start of the PC in which the profile had been applied, when an earlier start-up apply began and
  never finished, when an apply failed
  or was refused for a reason that would not pass by itself (a value outside the limits now, a value another program
  left in the card's table), or when another card is at the profile's PCI address. After a failed apply the reason
  also says what became of the card (*the earlier values were put back*, *nothing was committed*, or *NOT put back*
  with what to do) and the service's log lists what was written and set back; `burner startup run` then exits 1.
  Choosing **Use at start-up...** again shows first why it was turned off. A reset later in a boot in which the
  profile was applied still turns it off when it was chosen again in that boot (a rename, Stop using / Use at
  start-up), also after a restart of the service in that boot (not after a restart of the PC). Only resets the kernel reports, and the service sees, count: a screen
  that froze without such a report and was ended with a normal shutdown does **not** turn it off.
- **While it is on**, the service must be able to note in its own folder that it changes a card (that note is how a
  freeze is found at the next start). If it cannot (a full or read-only disk), it refuses every change except *Go
  back to factory settings* and *Fans back to automatic* (they only put the card's own settings back).
- **To undo:** **Stop using at start-up** (or `sysreport-search burner startup off`): the service forgets it and the
  autostart entry is removed (the entry also when the service cannot be asked). **This does not change the card:**
  to get the card back at once, use *Go back to factory settings* (`burner restore stock`) or restart the PC. If the
  PC froze and you had to **hold the power button or press reset**, the start-up profile is skipped at the next start
  (only that one: it stays on). If you could still shut down or restart normally (also with a short press of the power button), it is **still
  on**: turn it off yourself before you log in to the desktop - from a text console (Ctrl+Alt+F3, log in,
  `sysreport-search burner startup off`) - or remove `~/.config/autostart/srs-burner-startup.desktop`. With
  automatic login you have only the delay after login (about 30 s) to do this. Until the profile is applied, the
  card runs at its factory settings (or LACT's).

![Use at start-up: the warning and its tick box](images/burner-profile-startup.png)

On the command line: `burner profile list`, `show`, `save NAME --from-card`, `save NAME --voltage-offset MV ...`
(typed values, command line only; `--replace` over your start-up profile turns it off first), `import-result RUN`, `apply NAME`,
`rename`, `tier`, `delete`, `save-for-lact NAME`, `import-tux-burner`, and `burner startup status | on NAME | off`
([CLI reference](CLI-REFERENCE.md#burner---srs-burner-gpu-tuning)).

**The fan** (new in 3.0; on Try a setting, under the go-back buttons).

**In plain words:** the **Fan** box shows the card's **fan curve** - at which temperature the fans run how fast -
whether the fans may **stop when the card is cool** (zero RPM), and how fast they spin now. Three buttons change
it: **Fan curve...**, **Fans may stop when cool...** and **Fans back to automatic...**. SRS only sets curves that
keep its own safety rules, which are made so that a card is not left without cooling. How a real card's firmware
follows a curve between and above its points, and when the fans start again after a zero-RPM stop, have not been
checked on a real card yet. The firmware's table also holds a sixth fan curve point that the driver does not show
(it shows and accepts five); what it holds and whether the firmware uses it is not known. **SRS never touches the fan
while LACT runs or is set to start, or while CoolerControl controls a graphics card's fan** - they may drive the same
fan.

*SRS and CoolerControl.* In plain words: SRS works alongside CoolerControl. Most people let CoolerControl run their
CPU and case fans and use the graphics card only as a temperature source; then SRS can still set the card's fan.
SRS leaves a graphics card's fan to CoolerControl **only when CoolerControl's own settings control a GPU device**:
SRS's GPU service reads `/etc/coolercontrol/config.toml` (only root can read it) and looks for a device setting
(`[device-settings.<id>]` with a fan or other channel) of a device CoolerControl lists as a graphics card (`amdgpu`,
an NVIDIA or Radeon name, or a device it does not list). CoolerControl's settings do not say which card such a device
is, so with more than one graphics card such a setting keeps SRS off the fans of **all** of them. When the settings
cannot be read (no file, no permission, a newer layout SRS's small reader does not take - also a channel setting
written right under a bare `[device-settings]` heading or as `device-settings....` at the top of the file, which
CoolerControl itself does not write, or a file with no `[devices]` list, such as an empty or cut-off one), SRS cannot
tell, so it leaves the fan alone and says "SRS could not read CoolerControl's settings (...)" with the reason. SRS never switches
CoolerControl off and never changes its settings - CoolerControl also runs your case fans. `burner status` shows a
**CoolerControl** line: "running, does not control this card's fan (it only reads its temperature)" or "running,
controls a graphics card's fan (device settings for amdgpu)". SRS reads CoolerControl's **saved settings file**, not
the running program, so a hand edit of the file while CoolerControl runs is seen only after CoolerControl saves it:
change the card's fan in CoolerControl's own window (it saves at once), or restart CoolerControl after a hand edit.

![The Fan box on Try a setting (made-up card)](images/burner-fan.png)

> **A fan curve that is too slow can overheat the graphics card.** The fans decide how hot the card gets. SRS
> checks every curve against its own rules before anything is written, and the card's firmware still protects
> itself (it slows down, and at its limit it switches off) - but a curve slower than the card's own lets the card
> run hotter, and hotter chips age faster: a card that runs hot for a long time **can be damaged** (its chip, its
> video memory, its power stages, and the parts near it that take its heat). Dust, a blocked case or a fan that has
> failed make every curve less safe: check that the fans really spin. **Warranty:** the maker of your card may
> refuse warranty for damage caused by running it outside its factory settings, and a fan curve of your own is
> outside them. **This is your decision and your responsibility:** SRS cannot see your case, the room temperature
> or the state of your fans. **To undo:** *Fans back to automatic* (or `sysreport-search burner fan auto`); *Go
> back to factory settings* puts the card's own fan settings back too (not while LACT or CoolerControl controls the
> fan: then it leaves the fan alone); switching the PC fully off and on starts the
> card with its own fan control (unless another program, such as LACT, sets its own).

*Step by step (the fan curve).*

1. Press **Fan curve...**. The dialog shows the warning above first (Cancel is the default; Enter cancels), then the
   curve the card's file shows now, the driver's range and SRS's rules.
2. Each **point** is a hotspot temperature and a fan speed. The dialog starts from the curve the card's file shows now when that
   keeps SRS's rules, else from a curve SRS suggests. Change the numbers; the line under them says at once whether
   SRS would set the curve, and if not, which rule it breaks.
3. Type the temperature from which the curve asks for **full speed** (the curve's first 100 % point, for example `80`).
   Only then can you press **Set this fan curve**. SRS's GPU service checks everything again and writes all the
   points, then commits them; it reads the curve back.

![The fan curve dialog: the large warning, the points, the typed full-speed temperature (Cancel is the default)](images/burner-fan-curve.png)

**SRS's fan rules** (the GPU service refuses a change that breaks one, code `fan-unsafe`):

| Rule | Why |
|---|---|
| Every point at least **15 %** (and inside the driver's range) | A safe minimum (15 % is also the lowest the driver allowed on the one card this was read from) |
| Every point **on or above a line** that is 15 % up to 40 C and rises straight to **100 % at 85 C** | A curve can never be "quiet until it is too late": at 60 C at least 53 %, at 70 C at least 72 % |
| The **first point at 40 C or lower** (or at the driver's lowest temperature, when that is higher) | What a card's firmware does below a curve's first point is not known, so the curve itself covers the card from idle up |
| The **last point is 100 % at 85 C or lower** | The hard fallback: from there up the curve asks for full speed. It lives in the curve the card's firmware runs, not in SRS |
| Temperatures rise from point to point, speeds never fall | Hotter never means slower |
| Every point of the card's curve is given (five on current cards) | No half curve is ever sent |
| A zero-RPM stop temperature of **50 C or lower** (inside the driver's range) - also the card's own one when zero RPM is turned on without a new one | Below the stop temperature the fans may stop; a low one keeps that to a cool card. When they start again is decided by the card's firmware (it has a start temperature of its own that the driver does not show and SRS cannot set; not checked on a real card). A card that shows no stop temperature (or whose file cannot be read) cannot have zero RPM turned on; off always works |
| **No curve while zero RPM is on** with a stop temperature above 50 C, or one that is not known | The fans could stand still while the curve asks for its safe minimum. Turn zero RPM off, or set its stop temperature to 50 C or lower, first |

**Fans may stop when cool...** turns zero RPM on or off (when on, the fans may stand still while the card is cooler
than the stop temperature: quiet when the card has little to do, warmer then; when they start again is decided by
the card's firmware, which has a start temperature of its own that SRS cannot set - not checked on a real card), and
can set the stop temperature. When the card's own stop temperature is above 50 C (another program may have set it),
the dialog ticks *Set the stop temperature* and shows 50, and says so: that number goes with "on". **Fans back to
automatic...** puts the card's own fan curve and zero-RPM setting back (the values the driver started with). Both
show their short warning first; Cancel is the default.

*If it does not work.* The buttons are greyed, with the reason beside them, when: **LACT runs or is set to start
with the PC** (LACT controls the fan then; there is no *Test anyway* for the fan), **CoolerControl runs or is set to
start and its settings control a graphics card's fan, or cannot be read** (see *SRS and CoolerControl* above; also an
open CoolerControl window counts as running), the card's driver offers no OverDrive
fan curve (amdgpu has one on RDNA 3 and RDNA 4 cards), the card is asleep, or SRS's GPU service cannot change
anything now (as for every change). Only **Fan curve...** is greyed ("Fan curve is greyed: ...") while zero RPM is on
above 50 C, or when a fan program holds an RDNA 3 card's fan at a fixed speed (hwmon `pwm1_enable` is not 2,
automatic: the card's firmware does not follow a curve then; SRS only reads that file, never writes it). The GPU
service also refuses a fan change while another program left a value outside SRS's limits in the card's table
(`foreign-value`; a fan change is committed with the driver's whole table - on Linux before 7.3.9 that commit can
put your undervolt, clock offset and memory clock back to factory, so set them again after; see [Known
limits](#16-known-limits-and-differences-from-siv)), or when the curve was not confirmed with
the typed temperature (`not-confirmed`). It checks LACT and CoolerControl again right before every commit: if one
of them starts in the middle, nothing is committed and SRS writes nothing more to the fan (not even the earlier
values). Tux Burner's service and CoreCtrl's helper are checked again there too, as for every other change (not for
*Fans back to automatic*, which only moves the fan back). Zero RPM is handled as carefully as a curve: SRS stages the
stop temperature before "on", so a change cut off in the middle never leaves "on" waiting beside an older, warmer
stop temperature; right before its commit it reads both values again (another program's value there: nothing is
committed); and a zero-RPM change that is cut off, or whose earlier values cannot be staged back, marks the card as
below. If a curve does not reach
the card as asked, the service puts the card's own automatic fan control back; when even that is not possible (the
card went to sleep or was reset in the middle), it puts the earlier points back where it can and **commits no
voltage or clock change on that card, and changes no power limit** (`fan-staged`; raising or lowering: on some
kernels a power-limit write may send the staged values too) until you use *Fans back to automatic* or *Go back to factory settings* (while LACT or
CoolerControl controls the fan neither clears it: quit that program first, or use its own reset). Only a tuning
session's automatic return of a power limit alone is still written on such a card, because putting start values
back must always work. The service keeps
this mark in its own folder, so a restart of the service keeps it; a restart of the PC clears it (and the driver's
staged values with it). When the service starts it also looks at each card's fan curve once (a card that is asleep then: at its first
change, a fan change included): a curve outside SRS's fan rules marks the card the same way (the service cannot tell a curve another program set from points left
staged), until *Fans back to automatic* or *Go back to factory settings*. The curve a card shows right after SRS put its own automatic fan back is noted as that card's
own (kept across restarts of the PC) and never marks it again, so a card whose factory curve is outside the rules
needs *Fans back to automatic* once; a curve SRS cannot judge (no range shown) does not mark it. On a card marked because a change of
SRS's did not finish, a tuning session's automatic return first puts the card's own automatic fan back, by itself,
as soon as the card is awake, LACT and CoolerControl do not run and its table may be committed (it waits and tries
again meanwhile); that commit can move the power limit on some cards, so SRS checks it right after and writes the
earlier value back. A fan commit is also refused while the card's OverDrive table cannot be read: SRS must see
everything that commit would send.

*If LACT or CoolerControl own the fan.* If LACT sets your card's fan, or CoolerControl's settings control a graphics
card's fan, the Fan box stays greyed. That is intended: leave the fan to that program and set the curve there. For
CoolerControl it is enough to remove the graphics card's fan settings in CoolerControl (its case fans stay as they
are). Only if you want SRS to set it instead: stop that program and turn it off at start-up (`sudo systemctl disable --now lactd.service` or
`sudo systemctl disable --now coolercontrold.service`) and close CoolerControl's window. Be aware that this also
ends everything else that program did - LACT's own voltage, clock and fan settings for the card, CoolerControl's
control of your CPU and case fans. There is no *Test anyway* for the fan. SRS counts LACT as running when its
socket is there or a program whose name starts with "lact" runs, and as set to start when a link to its service is
in a `*.wants` folder under `/etc/systemd/system`, `/run/systemd/system` or `/usr/lib/systemd/system`; the same for
CoolerControl (any program whose name starts with "coolercontrol"). A service file that is merely installed does not
count.

![The Fan box greyed because LACT runs (made-up card)](images/burner-fan-lact.png)

*Good to know.*

- **Go back to how it was and the tuning session's automatic return do not change the fan** - with one exception: on
  a card marked `fan-staged` (a fan change of SRS's that did not finish), the automatic return first puts the
  card's own automatic fan back, because it could not commit anything otherwise. Putting start values back must
  always work, so the automatic return is exempt from two refusals: a power-limit change alone while another
  program's value outside SRS's limits is in the card's table, and a power limit alone on a card marked
  `fan-staged` (a return that commits a voltage or clock value is still refused there). *Go back to factory settings*
  puts the card's own fan settings back too - **except while LACT or CoolerControl controls the fan** (running or
  set to start): SRS changes a fan only when neither does, so then it does not use the driver's own reset (which
  resets the fan as well). It sets the voltage offset and the core clock offset to 0, writes the factory power
  limit, leaves the fan as that program set it, and does not write the memory clock (only the driver's own reset
  knows its factory value; on Linux before 7.3.9 that commit can still put it back to factory while the file shows
  the old value). The answer says plainly what was **not** reset (the fan, the memory clock - on RDNA 3
  also the core clock limits) and why. To reset those too: quit LACT or CoolerControl (and turn its service off),
  then use *Go back to factory settings* again. Profiles and the start-up profile carry no fan settings. Save for LACT
  copies the fan settings LACT already has for the card, unchanged, and adds none of its own.
- **Fans back to automatic** resets each fan file the card has with "r". A zero-RPM file that is there but cannot
  be read is left alone and named in the answer - it never says "the card's own fan settings are back" then.
- The driver shows the curve's points, but **not whether the card's firmware runs that curve or its own automatic
  control** - SRS says what the file shows and nothing more. The orange *MODIFIED FROM STOCK* bar does not judge the
  fan.
- SRS writes only three of the card's fan files (the curve, zero RPM and its stop temperature) and **never** the
  fan speed file `pwm1` (on RDNA 4 cards, the RX 9000 series, it is read-only for every program) or `pwm1_enable`,
  nor the "minimum fan speed" and "target temperature" settings (writing them switches the card back to its
  automatic mode).
- The curve is on the **hotspot** temperature, as the card measures it.

On the command line: `burner fan status`, `burner fan curve 35:30,47:34,60:58,72:81,85:100 --confirm fan=85`,
`burner fan curve --suggest`, `burner fan zero-rpm on|off [--stop C]`, `burner fan auto`
([CLI reference](CLI-REFERENCE.md#burner-fan---the-fan-curve-and-zero-rpm-30)).

*Options (the fan).*

| Option | Default | What |
|---|---|---|
| Fan curve points | the card's curve (or SRS's suggestion) | Temperature (C) and speed (%) of every point, inside the driver's range and SRS's rules |
| Full-speed temperature | - | Typed to confirm: the curve's first 100 % point |
| Fans may stop when cool | as the card has it | Zero RPM on or off |
| Stop temperature | as the card has it (50 when the card's own is higher) | 50 C or lower, inside the driver's range (30 to 80 C on an RX 9070 XT) |

**The live strip, "limited by", the chart and the CSV** (new in 3.0; read only).

**In plain words:** a line under every page of the tab shows the card **now** - clock, voltage, hotspot (edge on a
card without one) and memory temperature, power, fan speed - and **what holds the card back** right now. A fold
under it draws the voltage against the clock, keeps sets of these readings to compare, and saves them as a CSV
file. None of it changes the card.

![The live strip and its chart fold: live samples and a kept set (made-up card)](images/burner-live.png)

- **The live strip** reads the chosen card's sensor files once a second while the tab is on screen - that card
  only, and only its sensors (no other card, not its OverDrive table; all cards are looked at once, when the tab opens). A card that is asleep is not read (and not
  woken): the strip says so. Every reading keeps an awake card from going to sleep for a few seconds, so a card that
  **may sleep** (its power control is "auto" and no screen is connected to it, as a second card or a laptop's
  graphics card often is) is read only every few seconds - its sleep delay plus one second - and the strip says
  *Now: paused so the card can sleep (no screen on it): read once every N s* in between; once it sleeps it is not
  read at all. Nothing is read while the tab is not on screen, or while the window is minimised where the desktop
  tells programs so (X11 does; Wayland does not tell a program that it is minimised). A reading that a sensor
  cannot mean (a broken value) is not shown. A card that cannot be read for a moment (for example during a GPU reset)
  shows *Now: the card cannot be read at the moment (PCI ...) - SRS tries again*; the strip keeps trying at the same
  pace and shows the values again once the card answers. A card that comes back at a **different** PCI address (on a
  PC with several cards) is not picked up by the open strip: close the SRS Burner tab and open it again.
- **Limited by** is what the card's firmware reports in its metrics file: **power** (a power limit), **current**,
  **temperature** (also a hot power stage), **other** (the firmware's own reasons), or **nothing holds it back**.
  When the card does not report it (no metrics file, a layout SRS does not know, one without that field, or one
  whose size does not match what it says) the strip says **not reported** - never "nothing". It answers "would more
  watts even help?". Hold the mouse over the line for the firmware's own names (for example `PPT0, TEMP_HOTSPOT`).
- **The chart** (*Voltage and clock chart...*): one dot per reading, the core clock across, the GPU voltage up. The
  driver shows no voltage / clock curve of AMD cards, so this is the card's own behaviour under the load it had.
  **Keep these samples as...** saves this window's readings under a name, as a new file of yours
  (`~/.local/share/srs/burner-samples/NAME.csv`); **Compare with** draws a kept set in orange beside the live dots -
  for example before and after an undervolt, under the same load. Only a plain file is read back as a set.
- **Export CSV...** saves this window's readings (time, clock, voltage, temperatures, power, fan, limited by) into a
  new file you choose. A file that exists is never written over, and a text that a spreadsheet would read as a
  formula (starting with `=`, `+`, `-`, `@`, a tab or a line break) is written so that it stays text. A search's
  steps go to CSV on the command line: `burner csv RUN`; a run record that is not whole is refused before anything
  is written.

![The live strip alone (the fold closed)](images/burner-live-strip.png)

On the command line: `burner live [--seconds N] [--interval-ms MS] [--csv FILE]` and `burner csv RUN [--out FILE]`
([CLI reference](CLI-REFERENCE.md#burner-live-burner-csv---live-values-limited-by-and-csv-30)). Both end with exit
code 2 when the file or standard output cannot be written (a full disk, for example).

*Options (live strip and CSV).*

| Option | Default | What |
|---|---|---|
| Compare with | (none) | A sample set kept earlier |
| `burner live --seconds N` / `--interval-ms MS` | 1 s / 1000 ms | How long, and how often (100 ms to 60 s; a card that may sleep: at most every sleep delay + 1 s) |
| `burner live --csv FILE` / `burner csv RUN --out FILE` | - / standard output | A new file (never written over); `-` = standard output |

**Launch options** (new in 3.0). **Launch options...** on the Profiles page shows the text to put into a game's
launch options so that the chosen profile is on the card **while the game runs** and the card goes back afterwards.
For Steam (the game's *Properties > Launch options*):

    sysreport-search burner profile apply 'NAME' --until-exit --yes -- %command%

and for other launchers (a wrapper or command prefix before the game's command) the same without `%command%`.
**SRS only shows the text** (*Copy the Steam line* puts it on the clipboard): it never edits Steam's or any
launcher's files - you paste it yourself.

![Launch options...: the text to copy; SRS edits no launcher's files](images/burner-launch.png)

What the line does: it applies the profile exactly as `burner profile apply` does (the same checks) in a tuning
session of its own, starts the game, keeps the session open while the game runs, and when the game ends puts back
what the card had before. If the line itself is killed, SRS's GPU service puts that back by itself after its quiet
wait. **The game always starts:** when the profile cannot be applied - LACT runs, a value is past a rated limit
(that needs the typed number, which a launch line cannot give), the agreement is missing, the service is not there -
the game runs on the card's present values and the reason is printed on standard error (it lands in the game's
log). Everything the line prints goes to standard error, so the game's own output stays its own. The game's own
exit code is passed on. Everything after `--` belongs to the game: its own options, even `-h` or `--help`, go to the
game and never to SRS. A signal sent to the line alone (Steam stopping the game) is passed on to the game; Ctrl-C
in a terminal reaches the game once. A profile whose name starts with `-` or `.` cannot be used in a launch line
(other unsafe characters cannot be in a profile name at all). From an AppImage the line starts the AppImage itself
(only when SRS runs from inside that AppImage); a path that is not a plain word is put in single quotes, so a
folder such as `R&D (x)` works - only a path with a single quote, a `%` or a control character is refused.

*Good to know (launch options).*

- **A launcher that starts the real game and ends at once** ends the session at once too: the card goes back to
  how it was while the real game still runs. Put the line in front of the game's own program, or use a wrapper
  that waits for the game.
- **A second game while the first runs** gets *NOT applied* (one tuning session at a time): it runs on the first
  game's values until the first game ends, then on the card's values from before.
- **After the game ends** the line can wait up to the quiet wait plus 60 s for the card to be put back, so Steam may
  show the game as running a little longer.
- **If SRS's GPU service is gone while the game runs**, the card may still run the profile when the game ends: when
  the service runs again within 10 minutes it puts the card back after its quiet wait; later it does not. Check
  with `burner status`, and use `burner restore start` to put back how it was.
- **If the service answers that putting the card back failed**, the line says *putting the card back FAILED* with
  the service's own words. The service does not try again then: the card may still run the profile, so put it back
  with `burner restore start` (how it was) or `burner restore stock` (factory settings).

Command line: `burner launch-options NAME` prints the same text, and `burner profile apply NAME --until-exit --yes --
COMMAND...` is the line itself ([CLI reference](CLI-REFERENCE.md#burner-launch-options---the-launch-option-helper-30)).
**Not tried with a real Steam yet** (only with a shell): if the game does not start, remove the launch options.

**NVIDIA cards (new in 3.0, untested).**

*In plain words.* On an NVIDIA card SRS Burner can change four things: the **core clock offset** (how much faster
or slower the card clocks at each voltage), the **memory clock offset** (the video memory's speed), the **power
limit** - only lower than factory, or back to factory, never above it - and a **clock lock** (the card keeps its
core clock between two numbers). It **shows** the card's **voltage / clock curve** but cannot change it. As for AMD
cards, every change goes through SRS's GPU service, with the same warnings, the same one-time agreement and the
same ways back.

**This part of SRS is untested: no NVIDIA card was ever used to build or test it.** Everything was tested
against a stand-in library that behaves like NVIDIA's own (see *Tested on* below). The page says so in a yellow
line under the card's name, every warning says so in its last line, and so does every answer of the service. If
you have an NVIDIA card and try it, please open an issue with what you saw - which card, which driver, what the
page showed and what happened. Until somebody has, treat it as a test.

![The NVIDIA panel on a made-up card: the yellow untested line, the rows, the NVIDIA limits, the clock lock and the curve](images/burner-nvidia.png)

*Step by step.*

1. Set up the GPU service once, on the PC with the NVIDIA card (the same command as for AMD:
   `pkexec /usr/lib/srs/srs-burnerd --setup --accept-agreement=1`). On a PC with an NVIDIA card set-up also adds a
   small drop-in to the service's unit (below, *What set-up adds*). If you set the service up before you put the
   NVIDIA card in, run set-up again (an accepted agreement is kept).
2. Open the **SRS Burner** tab, **Try a setting**. Pick the NVIDIA card in the card list if the PC has two cards.
   The rows are: core clock offset, memory clock offset, power limit (the voltage offset row says NVIDIA cards
   have none). The **Limits** box shows SRS's NVIDIA limits.
3. Move a row (or type a number), then **Apply...**. The warning shows what can go wrong, what can be damaged, the
   warranty, that it is your decision, and how to undo - the same as for AMD - and the untested line. Past
   **+150 MHz** on the core clock offset you type the number to confirm it.
4. **Lock the core clock...** asks for the lowest and the highest core clock (inside the clocks the card
   supports), then shows its warning. **Remove the lock...** gives the card its own clock control back.
5. **Voltage / clock curve...** draws the curve (read only; it needs the accepted agreement too, because the service
   reads it through the driver's undocumented calls, as root).
6. **Go back to how it was** and **Go back to factory settings** work as for AMD (below).

![The warning past the suggested limit: the typed number, the untested line (made-up card)](images/burner-nvidia-clock.png)

*SRS's NVIDIA limits* (new and conservative; they are fixed in this version - the limits file cannot loosen them):

| Value | SRS allows | Past this |
|---|---|---|
| Core clock offset | inside NVML's range for the card, at most **+300 MHz** | above **+150 MHz** you type the number (`--confirm clock=N` on the command line) |
| Memory clock offset | inside NVML's range, at most **+1000 MHz** | a warning every time |
| Power limit | from the card's lowest to its **factory** limit | never above factory: SRS refuses it on NVIDIA cards |
| Clock lock | inside the graphics clocks the card supports | never above the card's own highest clock |
| Voltage / clock curve | shown only | SRS has no way to change it in this version |

A lower clock ceiling in the limits file (`srs-burnerd --set-limit sclk-ceiling=MHZ`) makes the NVIDIA core clock
limit stricter too; nothing makes it looser.

*The ways back.* **Go back to factory settings** asks NVIDIA's driver to remove the clock lock (and a memory clock
lock another program set), to set both offsets to 0, and then sets the factory power limit (exactly the number NVML
gives, read again right before that step) - each step on its own, so one that is refused does not stop the others.
If the card has no clock lock that NVML can reset (it answers that it does not support one), that step is *nothing
to remove*: a note, not a failure - unless SRS itself set a lock on the card, then it is a failure. **Go back to how
it was** puts back the values the card had before SRS's first change since the PC started (the offsets, the power
limit) and removes a clock lock SRS set since. A start power limit **above factory** (another program set it) is
not written back, because SRS never sets one above factory on an NVIDIA card; SRS says so and puts the rest back.
The removal of SRS's clock lock is sent even when the other values were refused. **If the window or the command
line stops answering** during a tuning session, the service puts the start values back by itself after the quiet
wait, as for AMD - also its clock lock. If the card's factory limit changed during the session so that the start
power limit is above it now, that one value is left out (the service says so: *the power limit of X W was left out:
it is above this card's factory limit now*) and the rest goes back. A card whose start power limit is already above
factory when the session begins gets no automatic return unless you type NO RETURN, as for an AMD value outside the
limits.

These ways back try every step and undo none: if one step fails, the others still run, and the service says
*... did not fully work: ... Nothing is undone (each step that worked moves the card back)* with what the card
reads now. **GreenWithEnvy** or **nvidia-settings** running does not stop *Go back to factory settings* or the
automatic return (an nvidia-settings window that is merely open must not keep the card on tuned values): they go
ahead and say *... was running; ... went ahead anyway (it only moves the card back)*. *Go back to how it was* by
hand, like every other change, is still refused while they run. Switching the PC fully off and on starts the card at
factory settings (as NVIDIA's driver documents it; not checked on a real card).

![Lock the core clock: the warning (made-up card)](images/burner-nvidia-lock.png)

*In detail - how SRS talks to an NVIDIA card.* NVIDIA cards have no tuning files under `/sys`. SRS's GPU service
uses **NVML**, NVIDIA's own management library (`libnvidia-ml.so.1`, part of the NVIDIA driver), and reads the
curve through the driver's **NVAPI** library (`libnvidia-api.so.1`; those calls are undocumented, taken as facts
from Tux Burner). The service loads them only for an NVIDIA card it found itself (vendor 0x10de, the `nvidia`
driver): SRS is not linked to them, does not need them to install or start, and on a PC without an NVIDIA card the
service never loads them at all (on AMD PCs a library of that name can be another program's stand-in - ZLUDA's, for
example - and SRS never touches it). Without NVML the NVIDIA card says so plainly (*SRS's GPU service cannot read
this NVIDIA card: ...*) and nothing else changes. For tuning, SRS's window and command line never load NVIDIA's
libraries: they ask the service. (The Big Top's GPU tabs and `gpu-top` read an NVIDIA card through NVML themselves,
read only, and also only on a PC with a real NVIDIA card: [6.13](#613-the-big-top-live-pc-and-gpu-activity).)

The service uses NVML only when it is the NVIDIA driver's own: the library file it loaded and its folder must
belong to root and only root may change them, and the driver version NVML reports must be the one of the NVIDIA
kernel module that is loaded (`/sys/module/nvidia/version`). Otherwise the service closes it again and the card
says why - for example another program's `libnvidia-ml.so.1` (ZLUDA's, or a CUDA "compat" copy), or a driver that
was updated without a restart of the PC. NVAPI's file is checked the same way. To be plain: these checks run *after*
the library is loaded, so its own start-up code has already run by then. What keeps another program's library out
is that only root controls where the service looks for libraries, and that it loads NVML only for an NVIDIA card it
found itself. When NVML cannot be loaded or started, the service waits 5 seconds before it tries again (not at every
question).

Before every change the service checks, besides everything it checks for AMD (the agreement, the limits, the tuning
session, the quiet wait, another GPU service): that **NVML names the same card** at that PCI address as the kernel
does (its PCI ids), that it is still the same card right before every write (its UUID, which SRS never shows,
logs or saves; SRS never reads a serial number), that **GreenWithEnvy** (`gwe`) or **nvidia-settings** is not
running (two programs must not change one card), and that **no other program shaped the card's curve** (a curve
whose points carry offsets of their own: an offset written now could wipe that shape, so SRS writes no offset then
and says so; the power limit still works). The **LACT gate** is the same as for AMD (LACT can manage NVIDIA cards
too). A change of several steps is one NVML call per step, and **before every step** the service looks again: is
the card awake, did the reset watch see a reset, did gwe, nvidia-settings, Tux Burner's service, CoreCtrl's helper
or LACT start meanwhile, is NVML still talking to the same card; before the power step it reads the factory limit
again and refuses watts that are now above it. (On AMD cards the other tools are looked at again right before the
commit and the power write.) Going back - to factory, the automatic return, or a set-back after a failure - skips
the look at the other tools, because it only moves the card back.

After the writes it reads the offsets and the power limit back. An offset may read back up to 15 MHz from what SRS
wrote, never above SRS's limit - a driver may round to its own step (a guess; not seen on a real card) - and the
answer then says the driver rounded it. *Another program may be changing this card* is said only when the card
reads something other than what was written. A card found asleep during a change is not read again through NVML
(that would wake it). **A clock lock cannot be read back** - NVML has no call for it - so the service keeps its own
record of the lock it set (for this start of the PC) and the page shows that; a lock another program set cannot be
seen. The service writes that record to its state folder *before* it sets the lock: if the record cannot be
written, no lock is set (removing a lock always works). A record that does not fit the card's clocks, or one from
an earlier start of the PC, is not believed and is dropped.

Power on NVIDIA cards is kept in milliwatts. SRS shows whole watts, rounded **down** (the lowest limit is rounded
up), and "never above factory" compares the exact numbers. Numbers that cannot be true (below 1 W, above 99999 W, a
clock of 0 or above 100000 MHz) are not believed and show as *not readable*. When NVML answers that the card was **lost** or needs a
reset, the service writes nothing more to it and waits the quiet wait (the reset watch lists it as *gpu-lost*, once per card in 5 seconds);
SRS does not read NVIDIA's kernel log lines (Xid), so a hang NVML does not report is not seen.

*What set-up adds on a PC with an NVIDIA card.* The service's unit, as installed, lets the service open only a short list of
devices (the harmless ones such as `/dev/null`, the CPU's MSR files and the NVMe drives' controller files), so NVML could not
work in it. On a PC with an NVIDIA card (and only there),
`srs-burnerd --setup` writes a *drop-in*,
`/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf`, in one of two forms:

- **Before the GPU tuning agreement is accepted:** only the NVIDIA device files (`/dev/nvidiactl`, `/dev/nvidia0`
  .. `7`; every other device stays closed to the service, except harmless ones such as `/dev/null`). The service
  can **read** the card through NVML.
- **Once the agreement is accepted** (`--setup --accept-agreement=1`): also a line that names the capability
  `CAP_SYS_ADMIN` (see the [Glossary](GLOSSARY.md)), which the NVIDIA driver asks for before it changes clocks or the
  power limit (as NVIDIA's open kernel module's source reads; not yet checked on a real card). Since 4.2.2 the unit holds
  that capability anyway (see *What this costs*), so the line only restates it.

A set-up that does not keep the agreement writes the first form again. Set-up writes
the file only when it changes, and then runs `systemctl daemon-reload` and `systemctl try-restart
srs-burnerd.service`, so a running service gets it at once. If the file cannot be written or removed, set-up prints
a WARNING and goes on. If `daemon-reload` or the restart fails, set-up prints a WARNING too, and the next set-up runs
them again even though the file is already right - so running the set-up once more repairs it. `--remove` removes it first, `--setup` on a PC without an NVIDIA card removes it, and so does
removing SRS's package. An AMD-only PC never gets it. Everything else in the unit stays as it is.

*What this costs.* In plain words, `CAP_SYS_ADMIN` is the widest of root's split-off powers (it covers many
administration actions). Until 4.2.1 the service held no capability on an AMD-only PC. Since 4.2.2 it always holds this one,
with or without the drop-in, because the Linux kernel allows the NVMe command that reads a drive's current power state
(Get Features) only to a program that has it (the Power Usage page's NVMe rows need that). **With that capability the
kernel checks nothing else for an NVMe command** - opening the drive read-only does not limit it. So if someone broke
into the service, they could send any NVMe drive any administration command (including format, sanitize and a firmware
update), reset a drive, and read or write raw data on a drive with one namespace. What stands in the way: the service's
own code, which sends a drive only the two read commands of its allow-list (Identify and Get Features, feature 2) with
every other part of the command fixed, refuses everything else before it reaches the drive, and has no code that writes
to a drive; the list of users allowed to talk to the service; and the unit's other rules (no network, a read-only disk,
a read-only `/dev` that nothing in it can run from, and a system call filter that blocks the mount calls - including
`open_tree`, which could copy a part of the file tree without its read-only parts -, the key ring calls, loading modules,
new namespaces, and since 4.3 the io_uring, userfaultfd, cross-process memory and file-handle calls: `setns`, `unshare`,
`io_uring_setup`, `io_uring_enter`, `io_uring_register`, `userfaultfd`, `process_vm_readv`, `process_vm_writev` and
`name_to_handle_at`, none of which the service makes; a denied call fails with EPERM). The service is still less tightly
locked in than before:
`systemd-analyze security` gives the unit 1.6, with or without the drop-in. The service never drops the capability by
itself any more, so a drop-in left from a card you took out does no harm and adds nothing.

*Freezing a file system.* `CAP_SYS_ADMIN` would also let a broken-into service **freeze a file system** (FIFREEZE): every
write to it then waits until it is thawed, so programs that write to that disk stop responding. That is a denial of
service only - nothing is read or changed - and it is possible only after someone has already taken over the service. It
is accepted because the NVMe power-state read needs the capability. The sandbox limits what else such an attacker could
do: no mount calls, no new namespaces, read-only system folders, only the device files the service reads, and (since 4.3)
the namespace, io_uring, userfaultfd, cross-process memory and file-handle calls denied. It cannot block the freeze itself,
because that request goes through the same system call (`ioctl`) as the NVMe read; the service's own code never sends it.
A restart of the PC ends a freeze (with the reset button if a normal restart does not go through).

**NVIDIA PCs, plainly:** on a PC where the NVIDIA agreement has **not** been accepted, the service's own agreement check is now
the only barrier to NVIDIA clock and power-limit writes (before 4.2.2 the missing capability blocked them too). The service
makes no NVIDIA change without the accepted agreement and its own limits, but if you want the old double protection you
would need to edit the unit's `CapabilityBoundingSet=` line yourself, and then the NVMe power state is no longer shown. AMD PCs are not affected.
Whether to keep the NVIDIA drop-in is your choice:

- to remove it: `sudo /usr/lib/srs/srs-burnerd --remove`; or delete the file and run
  `sudo systemctl daemon-reload && sudo systemctl try-restart srs-burnerd.service` (NVIDIA tuning then stops
  working; `--setup` writes the file again);
- to keep the NVIDIA card read-only in SRS: do not accept the agreement (the first form).

*What it does not do on NVIDIA cards (in this version):* the searches (*Find for me*) - planned for a later
version; changing the curve; the fan; profiles (and with them the launch options), the start-up profile and *Save
for LACT* (they are for AMD cards in this version; an untested setting is never applied by itself when the PC
starts); a power limit above factory. The window hides the AMD-only line about the exact clock floor / ceiling and
memory fast timings on an NVIDIA card.

*Options (NVIDIA, command line).* `sysreport-search burner apply --sclk-offset MHZ` (the core clock offset),
`--memory-offset MHZ`, `--power-limit W`, `--clock-lock MIN:MAX`, `--clock-unlock`; values and a clock lock are sent
as two requests (the values first): if only the lock is refused, `apply` says *The other values WERE changed and
stay on the card: it reads ... Only the clock lock was not set.* (exit 1); `burner restore start|stock`;
`burner plan` with the same options shows what the service would ask NVIDIA's driver, and changes nothing;
`burner curve` prints the curve ([CLI reference](CLI-REFERENCE.md#burner-curve---an-nvidia-cards-voltage--clock-curve-30)).

![The voltage / clock curve, read only (made-up card)](images/burner-nvidia-curve.png)

*Good to know (NVIDIA).*

- If the card's row says *SRS's GPU service cannot read this NVIDIA card*, the reason follows: no NVIDIA driver
  (NVML) installed, NVML did not start (most often: set-up was run before the NVIDIA card was in the PC - run it
  again), or NVML names another card than the kernel does.
- A card the kernel has powered down is not read (NVML would wake it); start a program on it first, or use
  `sysreport-search burner status --wake`.
- *The voltage / clock curve cannot be shown* also when another NVIDIA card sits on the same PCI bus number in
  another PCI domain (NVAPI tells cards apart by the bus number only, so the curve could be the other card's). An
  offset change still works then; its note says the curve could not be checked.
- The memory clock offset is in NVML's own unit; other tools may show another number for the same setting (a
  data rate; not checked on a real card). SRS shows NVML's number.

**Expert pages (new in 3.0): Power stages (VRM), Exact clock floor / ceiling, Driver power details.**

*In plain words.* Three extra pages for people who want to see more of what the graphics driver and the card's
firmware report. **They only read.** Nothing on them changes anything - there is no button that could. They are
off until you turn them on.

- **Power stages (VRM)** explains the *voltage regulator*: the power stages on the card that feed the GPU, and what
  the kernel shows about them. It sends nothing to them - see the box below.
- **Exact clock floor / ceiling** says whether your kernel has a patch that adds an exact lowest and highest core
  clock. SRS does not ship that patch and does not use it.
- **Driver power details** shows which limit holds the card back right now, its power limits, temperatures and the
  driver's temperature marks, and every value of the firmware's readings.

> **The VRM page shows a large warning every time you open it.** Before the page appears, a big window explains what
> the VRM is, that this page never talks to the VRM controller, and why tools that do are dangerous (they can
> damage the card, its cables and the power supply, and void the warranty). It has one button, **OK**; the page
> appears only after OK. **OK is greyed for the first 2 seconds** (it reads *OK (in 2 s)*, then *OK (in 1 s)*, then
> *OK*), and pressing Enter or Space never presses it - you have to click it (or move to it with Tab). That way a key
> you are still holding, or one pressed by accident, cannot close the warning before you have seen it. It comes back
> on **every** visit - from the tab, the menu, the command line, after another tab or the tray - and there is no
> "don't show again". If you close it any other way (Escape, the close button), the page is not shown and the tab
> goes back to where you were. No other page of SRS shows such a warning, and nothing about it is remembered.

![The warning before the VRM page: one button, OK - greyed for its first 2 seconds (made-up card)](images/burner-expert-vrm-warning.png)

*Step by step.*

1. **Menu -> Options -> Show expert GPU pages in SRS Burner**. SRS shows the GPU tuning agreement again with one
   more paragraph about the expert pages. Tick *I have read this and I accept the risk*, type **I ACCEPT** and press
   **Show the expert pages** (Cancel is the default; Enter in the I ACCEPT field also shows them, but only once the box
   is ticked and the words are right - otherwise it says what is missing). This turns on the expert pages only; it
   does not accept the GPU tuning agreement for the tuning controls. Command line: `sysreport-search burner expert on`.
2. On the **SRS Burner** tab a second row appears: **Expert pages (read only): Power stages (VRM) - Clock floor /
   ceiling - Driver power details**. The menu also gets **Benchmarks & Stress -> SRS Burner: Power stages (VRM),
   expert...**.
3. Pick a page. For **Power stages (VRM)** read the warning and press **OK** once it can be pressed (after 2 seconds).
4. To hide them again, untick the option. (`burner expert off` in a terminal does the same, and a window that is
   already open notices it at once: it watches its settings file.)

![Show expert GPU pages: the agreement again with one more paragraph, Cancel the default](images/burner-expert-enable.png)

*What the VRM page shows.*

![The Power stages (VRM) page after OK (made-up card and board)](images/burner-expert-vrm.png)

| Line | What it means |
|---|---|
| **Card** | The card's name from the PCI ids list, and its ids |
| **Asleep** | The kernel has powered the card down to save energy: only its name and ids are shown, nothing more of it is read (that could wake it) |
| **Firmware block (SMU)** | The version of the card's power-management block, as the driver lists it (`ip_discovery`), for example 14.0.3 on an RX 9070 series card |
| **Running firmware** | The power-management firmware the card runs now (`fw_version/smc_fw_version`), for example 104.80.0 |
| **Firmware file** | The file the driver asks for (`amdgpu/smu_14_0_3.bin`), where SRS found it in the order the kernel looks (a folder set with `firmware_class.path` first, then `/lib/firmware/updates`, then `/lib/firmware`) and that file's date. SRS only looks at the date; it never reads the file. A date no such file can have (before 2025, the clock's zero, a date in the future) is called *no usable date* |
| **Regulator temperatures** | The regulators' temperatures (graphics, SoC, memory), when the firmware reports them (a sleeping card shows only the Card and Asleep lines) |
| **Firmware I2C buses** | The I2C buses the driver made for the firmware ("AMDGPU SMU 0"), by name. SRS never opens them |
| **Regulator controller** | Always *not known to SRS*: finding out would mean asking the chip, which SRS never does |
| **In plain words** | RDNA 4 cards only: what the firmware file's date suggests (below) |
| **What is known** | The public facts, with their sources |
| **Motherboard** | The board's name, and its sensors labelled VRM (for example from the `asus-ec-sensors` driver), read only. A sensor chip **on USB** is **not read** either - reading it would be a request to that device - and is listed under *Not read* as *on USB - not read (detection only)*; for example a power supply's (`corsair-psu` calls its own regulator's temperature "vrm temp": not the board's VRM). A power supply's driver found elsewhere would be shown after the board's sensors under *Not the motherboard's*, marked *another device* |
| **Not read** | Sensor chips that sit on an **I2C bus** (for example a regulator controller such as an MP2975 with its own Linux driver, or memory modules' temperature chips), or on a graphics card. Reading their values would make their driver talk to the chip over that bus, so this page reads **nothing** of them - not even their labels. It only lists them by their driver's name and where they are |

**What is known about RDNA 4 cards.** On these cards the driver passes each I2C message for the regulator chips to
the GPU's firmware, which drives the wires. In November 2025 the firmware file `smu_14_0_3.bin` (RX 9070 series)
was changed so that it no longer passes this traffic on (linux-firmware, in the packages from 20251125 on); it was
reported as a bug (amdgpu bug report 4735), undone, and put back on 1 December 2025 as "intended behavior".
`smu_14_0_2.bin` was updated in the same batch, but that it closes the path too was not separately confirmed. So on
RX 9070 series cards with firmware from those packages on, no program can reach the regulator chips through the card's
driver (as reported). **Your** firmware file's date only *suggests* which firmware your system runs: a file's date is
when it was packaged or copied, and the kernel may have loaded another copy at start-up. SRS says so, and it cannot
confirm it without asking the chip - which it never does. The page names the running firmware's version too, but SRS
knows no checked version number at which the change came, so that number cannot settle it either.

How the page reads the date: **on or after 1 December 2025** (the day the change was put back) = after the change;
**before 19 November 2025** (the day of the change) = before it; **in between** = not known (the file could be the
undone one); a date no such file can have (before 2025, the clock's zero, later than today) = no before or after at
all. A card with the firmware block 14.0.2 gets its own, more careful words. A card that uses the *kicker* firmware file
gets no closed / open verdict (that file did not get the November 2025 change), and nor does any other card.
fpsflow's public notes for RDNA 4 expect MPS MP2868A regulator controllers and say a few board designs use others;
which one **your** card has is not known to SRS.

**What the method is, and why SRS does not offer it.** Tools that change the regulator tell it to report less
current than really flows. The firmware then thinks the card draws less power than it does, so it can draw more
before its power and current limits step in. Thermal protection still works, but the power and current limits no
longer protect the card, its cables and connectors, or the power supply. SRS does not offer this: the risk of
permanent damage is high, and a mistake cannot always be undone (and on RX 9070 series cards firmware from late 2025 on
is reported to have closed the path - the page says so only when such a card is there). **SRS
contains no code that writes to a regulator, and keeps no regulator settings anywhere.**

*The other two pages.*

![Exact clock floor / ceiling: not known without root (made-up card)](images/burner-expert-clock.png)

**Exact clock floor / ceiling.** The stock amdgpu driver lets SRS move the core clock *offset*, but has no exact
lowest and highest core clock in MHz. fpsflow's kernel patch `debugfs.patch` adds two files for it in the kernel's
debug folder (root only): `amdgpu_soft_min_sclk` and `amdgpu_soft_min_max_sclk`. The page says, per AMD card,
**patched kernel** (one or both files are there), **not patched**, or **not known** - the debug folder can be read
only by root, so SRS looks there itself only when it can (it tells the cards apart by the debug folder's own folder
names and opens nothing inside it), and otherwise uses the list **Run as root** made: for this page Run as root only
notes whether these two files are there; it never opens them. A list from before this start of the PC is marked,
because a kernel installed since may differ; a list that is a link to another file is never used. The page never asks
for root itself, and never reads or writes the two files. Good to know: as fpsflow's patch reads,
the same patch also raises the driver's own highest clock level to 160 % of the card's game clock for everything.
SRS ships no kernel patches; writing these files is a decision for a later version.

![Driver power details (made-up card)](images/burner-expert-power.png)

**Driver power details.** For each awake AMD card: **Limited by now** (power, current, temperature, other, or
nothing; with the firmware's own names) and the firmware's limiter bits; the **power limit** with its factory value,
the driver's range and what the card draws now; each **temperature** with the driver's critical and emergency
marks; the **performance level**, the **power profile**, the active **clock levels**; and **every value of the
firmware's readings** (`gpu_metrics`). A card that is asleep is not woken up to be read; NVIDIA and Intel cards are not
shown here in this version.

*Options (the command line).*

| Command | What it does |
|---|---|
| `burner expert` / `burner expert status` | Whether the expert pages are on for you |
| `burner expert on` / `off` | Turn them on (the agreement again, type I ACCEPT; needs a terminal) or off |
| `burner vrm [--json]` | Power stages (VRM). **Prints the large warning first, every time** - also before `--help` or a wrong option is answered - then the page (with `--json`: the warning on standard error first, and as the JSON object's first member). Refused (exit 2), after the warning, while the expert pages are off (with `--json`: a JSON object with `"error": "expert-pages-off"`). Exit 3 when the output cannot be written; then nothing more is shown |
| `burner expert clock-limits [--json]` | Exact clock floor / ceiling |
| `burner expert power-details [--json] [--pci ADDR]` | Driver power details, of every card or one |
| `srs-gui --gui-open=gputune-vrm` | Opens the SRS Burner tab on the VRM page - after the warning. While the expert pages are off it opens the SRS Burner tab on Try a setting (no expert page, no warning) |

*Good to know (expert pages).*

- **What these pages never do:** open any I2C device (`/dev/i2c-*`), send I2C or SMBus traffic, load a kernel module,
  start a program (no `modprobe`, no `srs-root`, no password prompt), write a file, ask SRS's GPU service anything, or
  wake a sleeping card. The tests check this for every page, every command and the whole window by tracing every
  system call, with bait `/dev/i2c` files in made-up system files. (The older, separate option *Read DIMM voltages
  from their PMIC chips* does read the memory modules' power chips over SMBus during Run as root, if you turned it on
  - see [5.4](#54-what-srs-root-reads-since-24-and-the-opt-ins). It has nothing to do with these pages.)
- The VRM page's text is never kept: it is drawn after OK and wiped when you leave the page. It is not part of the
  tab's Report, Copy or Save Report.
- Minimising the window or switching to another desktop is not meant to count as a new visit (not tested under a
  desktop's window manager). Hiding SRS to the tray, another tab or another page always is.
- The sensors the page does read (the board's, through drivers such as `asus-ec-sensors`) are values the board's
  controller chip has already measured; chips on an I2C bus or on USB are left alone (see *Not read* above). That the kernel's
  files for the card's firmware version and IP list do not touch the card when it is awake is an assumption from how
  the driver works; it was not checked in the kernel's source. A card that falls asleep while the page reads is checked
  once more just before its sensor readings.
- Which regulator controller a card or a board has is never guessed: SRS has no list of board or card controllers it
  could check, and finding out from the chip is exactly what it never does.

**Tested on (expert pages).** Made-up system files only: a made-up RX 9070 series card with a real card's
`gpu_metrics` and sensor files, a "kicker" card, a 14.0.2 card, a sleeping RDNA 3 card, a card that falls asleep while
it is read, an NVIDIA card, firmware files dated by hand (new, old, in the undo window, the clock's zero, the future,
2024, an override, another firmware folder, none), a made-up board with VRM sensors, an MP2975 regulator controller and a
chip on the card's own I2C bus (both never read), and the kernel's debug folder open, closed, absent and under several
names; the window under a virtual display (also 1024 x 600). **Not yet checked on a real PC:** what a real driver shows
in `fw_version` and `ip_discovery` on other cards, a real patched kernel's debug files, a list made by a real Run as
root, real VRM sensors of board drivers, RDNA 3 and older cards, other boards and NVIDIA cards. If a page shows
something odd, please open an issue with what it showed and which card and board it was.

**Not in the window:** GPU Burnin's VRAM pattern load is not in the Stress & Burnin window (command line and the VRAM search only). (A fixed fan speed is not offered and
not planned: on RDNA 4 cards, the RX 9000 series, the driver takes no fixed speed, only a curve.)

**Glossary for this page:** *agreement*, *autostart entry*, *badge (modified from stock)*, *bandwidth (video memory)*,
*bandwidth probe*, *CAP_SYS_ADMIN*, *ceiling*, *checked / not checked*, *checked with*, *clock lock*, *closing check*,
*conflicting GPU tuning program*, *CoolerControl*, *curve shaped by another program*, *drop-in*, *EDC*,
*factory power limit*, *fan curve*, *fan rules*, *fan-staged*, *final check*, *Find best VRAM speed*, *floor*,
*full-speed temperature*, *hotspot temperature*, *how it was*, *I ACCEPT*, *kernel-log-gap*, *LACT fingerprint*, *LACT gate*, *launch options*,
*limited by*, *Limits and LACT...*, *limits file*, *live strip*, *load-too-short*, *marker*, *memory clock*, *memory clock offset*, *memory error counters*,
*memory-counters-unclear*, *minimum gain*, *no verdict*, *NVAPI*, *NVML*, *partial suggestion*, *pause at the suggested cap*, *P-state 0*, *probe
copies*, *profile*, *quiet wait*, *rated limit*, *read-back*, *reset watch*, *run record / result record*, *safety
margin*, *sample set*, *Save for LACT*, *search*, *speed drop*, *srs-burnerd*, *staged change*, *start values*,
*start-up profile*, *step*, *step that never finished*, *suggested cap*, *suggested floor*, *Switch them off...*, *Test anyway (LACT)*, *tier*, *tuning session*,
*typed confirmation*, *unclean shutdown*, *untested (NVIDIA)*, *voltage / clock curve*, *VRAM pattern*, *vram-incomplete*, *work per watt*, *write order*, *zero
RPM*; for the expert pages also *debugfs*, *expert GPU pages*, *firmware block (SMU)*, *firmware file date*, *I2C / SMBus*,
*kicker firmware*, *patched kernel*, *power-management firmware (PMFW)*, *regulator controller*, *VRM* - see the
[Glossary](GLOSSARY.md).

**Tested on made-up cards, and on one real card (read, and one manual change).** I built and tested this page and the service with
made-up system files, a made-up amdgpu driver that behaves like the real one and records every write, a test
build of the GPU service, Tux Burner's service as a reference, and a stand-in for odd answers. On my own card
(Radeon RX 9070 XT, with LACT) `gpu-tune status` was read and showed the same settings as LACT, and **one manual
change** with **Try a setting** (LACT running, *Test anyway*) was set correctly - I checked the value in LACT. GPU
Compute ran on that card on all 5 back ends. Apart from that one change, the GPU service has not been used on a
real PC: **the searches, the start-up profile, the fan controls, Apply through LACT and NVIDIA cards were not tried
on a real card**. The tuning session and the automatic return were tested with killed windows
and clients (`kill -9`), made-up kernel reset messages and the real 20 s / 15 s waits - on the made-up card only;
that the kernel's reset messages reach the service on a real PC is still to be checked. **Find a safe undervolt**
was tested the same way: a stand-in for GPU Burnin ended every step in every way listed above (and each search gave
the expected suggestion), one short search ran the real GPU Burnin on lavapipe (a renderer that runs on the CPU),
and the page ran under a virtual display. It has **never searched a real card** yet: the first real search (a short
one, 0 to −60 mV with 30 s steps) is a check I still have to do. **Find a safe overclock and Find best
efficiency** were tested on the made-up card only, with a stand-in for GPU Burnin that reports the speeds and the
power draw the test asks for (a faster clock with a lower speed, the pause and its typed number, Stop, a reset and
a killed search during the pause, a failing row) and both pages under a virtual display. **No real graphics card
was loaded or changed for them, and the real GPU Burnin was not run in these searches at all** - not even on a
software renderer. So these are still to be checked on a real card: that the speed GPU Burnin reports is steady
enough for the 2 % rule (if it is not, the search ends too early - never too late), the power draw the card
reports under load (and whether the 30 % to 110 % plausibility rule fits real cards), and how a real card behaves
at and above +500 MHz. **Find best VRAM speed** was tested on the made-up card only, with a stand-in that reports
made-up bandwidths; GPU Burnin's VRAM pattern load ran only on lavapipe (three 5 s runs, before its latest changes)
and in a test that stands in for the GPU in the PC's memory; neither has touched a real card. **Profiles, Save for LACT, the import from Tux
Burner and the start-up profile** were tested the same way, on the made-up card only: the start-up profile's guards
with the service's test build stopped cleanly, killed, restarted and started in a new made-up boot, with made-up
kernel reset reports and a made-up LACT running or set to start; the Tux Burner import with made-up files in Tux
Burner's shape. A real start-up apply after a real login, a real LACT importing a file SRS wrote, and real Tux
Burner profiles are still to be checked. Also still to be checked on a real PC: that a normal shutdown is seen as
clean (otherwise the start-up profile would be skipped at the start after every shutdown that followed a change), when the
autostart entry really runs on KDE Plasma and GNOME, that the kernel's GPU reset reports reach the service, and what
the driver leaves on the card after a reset. Other AMD generations, NVIDIA, Intel and laptops with two graphics cards
may show something odd or have bugs; if you see it, please open an issue with what the page showed and which
card it was. **NVIDIA cards: tested only against a stand-in library.** No NVIDIA card was ever used. The service,
the command line and the page were tested against a stand-in for NVML and NVAPI that I wrote from NVML's
published interface and from Tux Burner's facts: its ranges and values, refused calls (also *no permission*),
back to factory with one step refused, a card that falls off the bus, a card whose ids do not match, a curve shaped
by another program, every struct's version, a second NVIDIA card (also on the same bus number in another PCI
domain), odd answers (huge numbers, ranges that make no sense, long texts), another program or tool starting in the
middle of a change, a state folder that cannot be written, an NVML of the wrong driver version or in a folder that is not root's, and
the release build's way of finding NVML by name (with a test name of its own, so no real library can be reached).
The unit with the drop-in (its form with the `CAP_SYS_ADMIN` line) was only parsed (`systemd-analyze verify`), never run. Still to be checked by somebody with an NVIDIA card:
that NVML works in the service's unit with the drop-in (device files, `CAP_SYS_ADMIN`, the unit's
`MemoryDenyWriteExecute=` and system call filter), that the offsets, the power limit and the lock read and write as
NVML documents them, whether the driver rounds offsets to a step of its own, the unit of the memory clock offset,
the undocumented curve calls on a real driver, and how a real card behaves at the limits. **If you try it on an NVIDIA card, please report what you see.** **The fan, the live strip, *limited by*, the chart, the CSV and the launch options** were tested on
the made-up card only (a made-up RX 9070 XT whose fan files behave like the real driver's and record every write, a
made-up LACT and CoolerControl, a launch line run by a shell with a stand-in game) and the window under a virtual
display. **No real card's fan was ever changed** - on my own PC LACT and CoolerControl both run, so SRS refuses
every fan change there as it is. Still to be checked on a real card: that the GPU service may write the fan files
under its real system service, how the firmware follows a curve between and beyond its points, the zero-RPM stop
temperature on a real card, *limited by* on a loaded card, RDNA 3 cards' fan files, that a laptop's graphics card
really falls asleep with the live strip on screen, and a real Steam starting a launch line. Also good to know: a
curve LACT set that is outside SRS's fan rules marks the card `fan-staged` at every start of the GPU service, and
while LACT runs (or CoolerControl) neither *Fans back to automatic* nor *Go back to factory settings* clears it: the
first is refused, and the second leaves the fan alone then and is refused on a marked card. Quit that program first,
or reset the fan in it (SRS rather refuses than sends a curve it cannot check).

### 9.24 Core Cycler

**In plain words:** a test for **one CPU core at a time** (new in 3.2). Each core in turn runs a set of loads that
check their own answers, while every other core stays idle; then the next core has its turn. At the end a table says
which cores passed and which failed. Use it after you change AMD's **Curve Optimizer** (CO) for each core in the
BIOS, or any other per-core voltage or clock setting, to find out which core is not stable at its value. The Core
Cycler tests and **reads** each core's CO from the CPU (read only, [below](#the-co-read-from-the-cpu)): **it changes no
CPU setting**. Letting SRS find each core's best CO is the **CO Search** (new in 4.0, [9.25](#925-co-search)). When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so. A green verdict then reads "... with the live CPU settings".

**Why one core at a time.** Curve Optimizer takes voltage away from a core at every clock. Under an all-core load
(Stress & Burnin, a long compile) every core runs at a lower clock, where it usually still has enough voltage. A core
alone boosts to its highest clock, and that is where a CO that is too negative fails - in a game, when a light job
starts, or on an idle desktop. A load on one core at a time puts each core there in turn, so the core that is not
stable shows up by its number. The idea comes from CoreCycler by sp00n and similar tools (see `CREDITS.md`).

Open: **Benchmarks & Stress -> Core Cycler** (the tab right after SRS Burner (GPU Tuning)), or `srs-gui
--gui-open=core-cycler`. **Guide** on the tab (and F1) opens the Core Cycler's entry in the Section Reference
([tools.md](SECTIONS/tools.md#core-cycler)), which links back here. Command line: `sysreport-search cycle`
([below](#on-the-command-line), [CLI reference](CLI-REFERENCE.md)). In the classic view the Core Cycler is only an
item (Menu -> Tools -> Core Cycler [core-cycler]): it shows the last run's report text; to run it, use the main
window or the command line.

**Before the first run SRS asks once** whether you agree to use its stress tests and benchmarks at your own risk
([9.0](#90-use-at-your-own-risk)). Then **Start** asks every time ("Start the Core Cycler?"): how many cores, about
how long, and that a core that is not stable at its setting can freeze or restart the PC - **save your work and close
other programs first.** If the PC does restart, open the Core Cycler again: it says which core it was and can resume.

The controls, top to bottom:

| Control | Meaning | Default |
|---|---|---|
| **CPU line** | The CPU's name with its cores and threads, and the **CO line**: what SRS read from the CPU when the tab opened, for example **CO (read from the CPU): all-core -25**, or why it could not ([below](#the-co-read-from-the-cpu)). Its tooltip has the details. | |
| **Time** | **Quick** (about 2 minutes per core), **Standard** (about 6 minutes per core), **Overnight (until Stop)** (Standard's time per core, then every core again, round after round, until you press Stop) or **Custom** (1 to 120 minutes per core). The time of each core is split evenly over the loads you tick. Quick and Standard show the total for this CPU in brackets. | Quick |
| **Loads** | Which checked loads each core runs (below). AVX2 and AVX-512 are hidden when the CPU does not have them. | every load the CPU can run |
| **Threads** | **One thread** (the first thread of each core; its second thread stays idle - the usual way), **Both threads** (both at once) or **Cycle A -> B -> both** (the first thread, then the second, then both, each a step of its own with the full time per core - three times as long; the core fails if any step fails). A core without a second thread runs one step. | One thread |
| **Estimate line** | For example "About 16 min in all for 8 cores (2 min per core), then up to 5 min waiting for errors the kernel reports late." | |
| **Start / Stop** | Start (asks first) / stop the run; the results so far are kept. | |
| **Skip the wait** | Ends the wait for late error reports at the end of a run ([below](#late-error-reports)). | |
| **Copy report** / **Guide** | Copy the table, the status and the verdict as text / open the user guide at the Core Cycler (its Section Reference entry). | |

**The loads.** Each one is SRS's own code and checks every result; a single wrong answer fails the core.

| Load | What it does | How it is checked |
|---|---|---|
| **Integer** | Whole-number arithmetic over a 64 KB buffer. | Every sweep against an answer known when SRS was built. |
| **Floating point** | Decimal-number (floating-point) arithmetic: a 288 x 288 matrix multiply in double precision (SSE2). | Every element against the exact answer, worked out in whole numbers when the load starts (the inputs are chosen so every result is exact). |
| **AVX2** | The same matrix multiply with 256-bit vector multiply-add (AVX2 and FMA). | The same. |
| **AVX-512** | The same with 512-bit vectors (AVX-512). | The same. |
| **SHA-256** | Hashing a 64 KB block. | Every digest against an answer known when SRS was built. |
| **Idle-to-load steps** | Short bursts of integer work (about a quarter of a second) with idle gaps (half a second) in between: the clock jumps up and down all the time, where some cores fail that pass a steady load. | As Integer. |

No load compares a core only with itself: Integer, SHA-256 and the idle-to-load steps use answers known when SRS
was built, the matrix loads an exact answer worked out in whole numbers. So a core that computes the same wrong
answer every time still fails.

**What fails a core.** A **wrong result**; a load that **stops responding** (no finished pass for 10 seconds); a
**machine-check error** the kernel logs for one of its CPUs ([below](#machine-check-errors)); or a **crash** of the
PC during its turn. A core that fails is marked at once and the run moves on to the next core - one weak core does not
end the run. Overnight tests the cores that passed again in every round; a failed core stays failed, and the run ends
by itself when no core is left to test (every core failed or was skipped).

#### Reading the table

| Column | Meaning |
|---|---|
| **Core** | The core's number: SRS counts the physical cores from 0 in package, die and core order. |
| **CPUs** | The Linux CPU numbers of that core's threads. |
| **CO** | The core's Curve Optimizer value **when the run started**, read from the CPU (for example **-25**), or why it is not there: **needs the ryzen_smu driver**, **needs the SRS GPU service**, **not read on this CPU yet**, **could not be read reliably** ([below](#the-co-read-from-the-cpu)). |
| **Result** | **Pass** (green), **FAIL** (red), **testing...**, **waiting**, **not tested** (the run ended before its turn, or it was being tested when you pressed Stop - in an Overnight round after the first, a core that passed before keeps its Pass), **Skipped** (for example "CPU 5 is not available": that CPU was taken offline), **interrupted** (after a crash or after SRS ended without Stop being pressed, until you resume) or **testing (another SRS window)** (the run is going in another SRS window or in `sysreport-search cycle`). |
| **Failed load / after** | The load, how far into it, and why: for example "AVX-512 / 3 m 12 s - wrong result". While a core is tested: the load and the seconds left. |
| **Errors (MCE)** | Machine-check errors the kernel logged for that core's CPUs during the run; "(late)" when one came after its turn; **not checked** when SRS could not read the kernel log - never a 0 it did not see. |
| **Top clock** / **Max temp** | The highest clock of its loaded CPUs, and the highest CPU temperature (k10temp Tctl / Tccd), during its turns. |

**Why both "Core" and "CPUs".** They are different numbers. Linux usually gives the first thread of every core the
numbers 0 to N-1 and the second threads N and up, so on an 8-core CPU with SMT, **core 3 is CPUs 3 and 11**. The
kernel's error messages and most Linux tools name the CPU; the BIOS's per-core CO list goes by core. The table shows
both, so you can match an error line to the right core and the right BIOS value. On a CPU with two CCDs or with
disabled cores, compare the numbering with your BIOS's list before you change a value (SRS could not check those
layouts).

Under the table: the errors not tied to a core, the errors on cores not in this run (when there are any), and the
**Verdict**, for example "core 2 failed at CO -25 under AVX-512 (wrong result) - raise its CO (less negative), e.g. by
3, and test again." (the CO it had when the run started; without a CO reading the "at CO -25" is left out; several
cores: "cores 2, 5 failed at CO -25", or "cores 2 (at CO -25), 5 (at CO -20) failed") or "every tested core passed at
its present CO.". A pass means that no error was found in this time; a
longer preset finds more. Test a changed core again on its own with the command line's `--cores` (for example
`--cores 2`). A pass is never claimed for a run that is not over: while it goes (here or in another SRS window) the
verdict says "not yet", and for a run a crash or a closed SRS cut short it says what Resume does next - "core 2: the
PC went down during its turn - probably not stable; Resume marks it failed." or "core 2 was not finished; Resume tests
it again.". When every core passed but something makes that less certain, the verdict says so on the same line: the
machine-check errors were not checked, some kernel log lines were lost, machine-check errors came in that could not
be tied to a core (or came from cores not in this run), the wait for late errors was cut short (Skip the wait,
`--skip-late-wait`, or Stop - so an Overnight run, which ends only by Stop, always ends orange), a core was skipped
("1 core was skipped."), or the run went on after Resume from a crash (or an SRS stop) that no core was blamed for (see
*When a run is cut short* below). Such a pass is shown **orange**; green only for a pass with none of these.

**An interrupt note under a core (4.3).** Devices such as an NVMe drive, the network card or the graphics card send the
CPU *interrupts* - short messages that stop whatever a core is doing for a moment. Linux sends each one to a chosen core.
When the core under test also handled most of one device's interrupts during its turn (at least 1,000 a second, and
more than half of that device's), a line under its row in the report (**Copy report**, the saved summary, `sysreport-search
cycle`; in the tab it is the row's tooltip, and it stays with the saved run, so Resume shows it too) says so, for example "Interrupts: core 3 also handled most of the NVMe interrupts during this test (41,000) -
results on this core can be a little lower". When the PC has more than one device of that kind the note names the
device ("most of nvme0's interrupts"; "most of the interrupts of xhci_hcd (IRQ 41)" for two devices with one name). When
the CPU is not the core's own number (a core's second thread), it says
"core 1 (CPU 3) also handled ...". It is not an error and changes nothing: the core still passed or failed on its own.
It means that core was interrupted often, so it spent a little less time under the load (and a disk or network job was
running during the test). What to do: usually nothing. For a strict test, run it again with the PC idle (no copying,
downloads, updates or games). **NVMe drives** have one interrupt queue per core, and the kernel itself fixes which core
each queue uses (irqbalance leaves them alone and they cannot be moved by hand): an NVMe note means disk work was going on
during that core's turn, so the cure is an idle PC. For **other devices** (network card, USB, graphics card, sound), if
the same core is named every time, that device's interrupts are fixed to it: **irqbalance** (a small service many
distributions run) spreads them over the cores; or set the device's allowed cores yourself in
`/proc/irq/N/smp_affinity_list` (as root; see *Where interrupts land* in [7.5](#75-processors) for the device's IRQ
numbers and its current cores). SRS only reads this: it never moves an interrupt or changes irqbalance.

#### The CO read from the CPU

**In plain words:** SRS asks the CPU itself which Curve Optimizer value each core has - usually the value your BIOS
set - so the table and the verdict can say "core 2 failed at CO -25". It only **reads**: nothing about the CPU is
changed. The CO line and column show the value **in effect**, which can differ from the BIOS when a boot-time tool
(ZenSMU, ZenTune, ryzenadj) changes it - so they are also a way to see such a mismatch.

**How.** The CO lives in the CPU's own management chip (the SMU). Linux has no standard way to ask it; SRS uses the
**ryzen_smu** kernel driver (an extra driver, packaged for example as `ryzen_smu-dkms-git`; `/sys/kernel/ryzen_smu_drv`)
and, because the driver's command files need root, **SRS's GPU service** (srs-burnerd, the same service SRS Burner
uses; set up once with **Setup** on the SRS Burner page - no password prompt after that). The service has one CPU
request for the Core Cycler, "read the CO of every core": the window cannot name an SMU command, a core or a value, and
the GPU tuning agreement is not needed for it (it changes nothing). (4.0: the CO Search adds four more requests, one
CPU session that sets one core's CO; they need the separate CPU agreement, [9.25](#925-co-search).) For each core the service sends the one read message of its own
table and reads the answer back. When SRS itself runs as root it reads the same way without the service.

**When.** When the tab is shown (the CO line), at **Start** and at **Resume** (Start waits the moment it takes, at
most about 3 seconds). The tab reads it by itself at most once a minute, never while a Core Cycler run is in progress (here or
in another SRS window: "CO: not read during a Core Cycler run - read at Start"), and **not while another SMU
program runs** - see the next paragraph. The run keeps the CO each core runs at: it is saved in the run record, the
summary file, **Copy report** and `sysreport-search cycle`'s report, and a failed core is named with it ("core 2 failed at
CO -25"). At **Resume** SRS reads again: the cores that had finished (Pass or FAIL - also the core a crash just failed)
keep the CO recorded for them, or none; the cores still to run - also a core tested again after SRS stopped without
Stop - take the CO read now, because that is the value they run at. The report then has two lines: the run's start
("CO (read from the CPU): all-core -25") and "At Resume: CO (read from the CPU): ...", and, when a recorded value
differs now (you changed the BIOS after a crash), "CO changed since the run began: core 2 -25 -> -22.".

**Another SMU program running (ZenTune, ZenSMU, RyzenAdj, ryzen_monitor ...).** The ryzen_smu driver has **one**
command buffer for every program and no lock between them, so two programs talking to the SMU at the same moment can
mix up each other's commands. SRS does not refuse anything because of that - it warns. While such a program runs, the
tab does not read the CO by itself: the line says "CO: not read automatically while ZenTune runs (it shares the SMU
buffer) - read at Start". **Start** and **Resume** still read it; the line, its tooltip and the report then add "- read
while ZenTune runs (it shares the SMU buffer; two passes agreed)". To be safe, stop that program before you start
(for ZenTune's daemon: `sudo systemctl stop zentune.service`).

**To check it by hand.** The tooltip of the CO line ends with the raw answers, one 32-bit word per core
("core 0 0xFFFFFFE7, ..."; the SMU answers the CO as a signed number sign-extended to 32 bits, -25 here); `SRS_DEBUG_CO=1
sysreport-search cycle ...` prints the same line. A word whose upper 16 bits are not the sign extension of its bit 15
(an echoed request, 0x0000FFE7, another program's data) is not believed: it counts like an echo, and the pass is tried
again.

**What the CO line can say:**

| Line | Meaning |
|---|---|
| **CO (read from the CPU): all-core -25** | Every core has the same value. |
| **CO (read from the CPU): per core, -25 to -18** | The lowest and the highest value; the CO column has each core's. |
| ... **- core numbering not verified on this CPU's layout** | Read, but the CPU has two CCDs, disabled cores or a core switched off in Linux: compare the cores with your BIOS's list (SRS was checked on a Ryzen 7 7800X3D: one CCD, every core enabled). Each core is read at its own position in its CCD (its `core_id`), so an offline core does not shift the others. |
| **CO: needs the ryzen_smu driver** | The driver is not loaded. Nothing else changes: the Core Cycler works without it. |
| **CO: needs the SRS GPU service (Setup on the SRS Burner page)** | The service is not set up, not running for you, or older than this SRS (it is replaced at its next start). |
| **CO: not read on this CPU yet** | SRS reads the CO only on **Zen 4 Raphael** (Ryzen 7000 desktop; Dragon Range laptops report as Raphael) - checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD) against two real values: it read -25 while -25 was applied (by a boot-time SMU tool) and -10 after the BIOS was set to -10 (raw words 0xFFFFFFE7 / 0xFFFFFFF6). On Zen 3 Vermeer and Cezanne, Zen 4 Phoenix / Hawk Point and Zen 5 Granite Ridge the message is known from public sources too, but SRS does not send it yet; other CPUs have no known read. |
| **CO: could not be read reliably (another SMU program is busy: ZenTune)** | The ryzen_smu driver has **one** command buffer for every program and no lock between them. Programs such as ZenTune, ZenSMU, ryzen_monitor or RyzenAdj may send their own commands at the same moment and mix up the answer. SRS therefore reads every core twice and only believes two passes that agree, with a good status, no echoed request and a value between -50 and +50 - up to 3 tries. If that fails, it says so and names the program it sees running (when it sees one); it does not refuse anything: the test runs, the CO column says **could not be read reliably**. Close that program and open the tab again to read it. |
| **CO: not read - the SMU did not answer this read message (0xD5)** | Every try was refused by every core: the driver gave each core's request back unchanged (its "OK" for a command the SMU does not take). This is not another program being busy - this CPU or its firmware does not answer the message. |
| **CO: not read - smu_args could not be written: read-only here: the ryzen_smu driver was loaded after SRS's GPU service started - restart it once (sudo systemctl restart srs-burnerd.service)** | The service makes the driver's two command files writable only when the driver is there as it starts; it keeps running after that. After a `modprobe` or a DKMS update of the driver, restart the service once (or the PC). |
| **CO: not read - ...** | Anything else (no answer from the service in time, SRS in a Flatpak / Snap sandbox, ...), with the reason. |

**Sources.** The SMU message that reads one core's CO (RSMU 0xD5 on Zen 4 / Zen 5, 0x7C Zen 3 Vermeer, 0xC3 Cezanne,
0xE1 Phoenix / Hawk Point), its argument (the core's position: `(CCD << 28) | (core << 20)`, or the core's number on an
APU) and its answer (a signed number in the low 16 bits) are public facts from **ZenSMU** (MIT) and **ZenStates-Core**
(GPL-3.0); how the ryzen_smu driver's files are used comes from its own documentation. No code was copied. See
`CREDITS.md`.

#### Machine-check errors

A **machine-check error** (MCE) is the CPU reporting a hardware fault it found itself - most are **corrected**, so
nothing crashes, but on a tuned core they are often the first sign that its voltage is too low. SRS reads them from
the kernel log (`/dev/kmsg`, read only, from the start of the run) and ties each one to the core whose CPU the kernel
names, but only when the error comes from a part of that core (its load-store, instruction-fetch, decode, execution
or floating-point unit or its L2 cache). Errors from parts the cores **share** - the L3 cache, the memory
controller, the data fabric ("Coherent Station") and the rest - are listed separately as **Errors not tied to a
core**: the CPU the kernel names there is only the one that happened to look, so they fail no core. They point at
the memory or fabric settings (EXPO / XMP, FCLK, SoC voltage) rather than at a core's CO. An error the kernel prints
without naming the part (Intel CPUs, or AMD without the kernel's `edac_mce_amd` decoder) is listed there too, as SRS
cannot tell which part it came from. An error for a core that has not had its turn yet fails it too
("machine-check error before its turn").

If the kernel log cannot be read - many systems close it to normal users (`kernel.dmesg_restrict = 1`) - the
Errors column says **not checked**, the line under the table says why, and the verdict adds that a pass is less
certain. SRS does not change that setting. If the kernel writes its log faster than SRS reads it (a flood of other
messages), the oldest lines are lost before SRS sees them: the status line and the report then say "Some kernel log
lines were lost - errors may have been missed", and the verdict adds that a pass is less certain.

#### Late error reports

The kernel looks for corrected errors only every few minutes (its `check_interval`, often 300 seconds), so an
error can be reported **after** the core that caused it has finished its turn. Such an error still names that core's
CPU: the core then turns from Pass to **FAIL** with "error reported after its turn" and "(late)" in the Errors
column. For the same reason SRS **waits at the end** of a run, after the last core: "Every core has had its turn.
Waiting N s more for errors the kernel reports late (Skip ends the wait)." The wait is as long as the kernel's
interval, at most 5 minutes. **Skip the wait** (or `--skip-late-wait`) ends it; the verdict then says the wait was
cut short and a core may still fail later. An Overnight run you end with Stop has no such wait (nor has any stopped run). Without a
readable kernel log there is nothing to wait for.

#### When a run is cut short: Resume

Before every step SRS writes a small **run record** (`~/.local/state/srs/core-cycler-run.json`): which core, which
load, and the results so far. When a run ends without Stop, the next time you open the tab a banner says what
happened, in one of these ways:

- **The PC restarted** (a crash): "The last Core Cycler run ended while core 2 was running AVX-512 - probably a
  crash: that core is not stable at its CO." **Resume** marks that core **FAIL** ("crash") and goes on with the next.
- **SRS ended without Stop being pressed** (closed by force or crashed itself; the PC did not restart): "SRS ended while
  core 2 was running AVX-512, without Stop being pressed (the PC did not restart). If you did not close SRS, that core may be unstable."
  **Resume** tests that core again. If SRS goes down a second time on the same core, that core is marked failed
  ("SRS itself stopped twice while this core was tested") and the run goes on with the next.
- **SRS cannot tell whether the PC restarted** (for example the clock was changed): "... SRS cannot tell whether the
  PC restarted. Resume tests that core again." It is handled like the case above.

**Resume** keeps the results of the cores that finished; it asks first, as Start does (save your work - right after a
crash too). A crash while no core was under test (in the wait for late errors, or before a load began) - or an SRS stop
without Stop whose core then passed its retest - fails no core, but the run remembers it: if every core passes after
Resume, the verdict is orange and says "The PC went down once during this run while no core was under test - a pass is
less certain (an idle crash can also come from a CO that is too low)." (or "The run was cut short once without Stop and
went on after Resume - a pass is less certain."). **Start over** forgets that run and starts a new one with the settings shown (it asks first). **Dismiss** hides the banner until the tab opens again. A run that is still
**going in another SRS window** (or in `sysreport-search cycle`) is recognised too: the banner says so ("Stop it
there first: one Core Cycler run at a time per PC"), without Resume.

On the command line, `sysreport-search cycle --resume` continues the cut-short run. **Plain `sysreport-search cycle`
does not**: it prints one `Note:` line about the cut-short run and then starts a **new** run, which replaces the
record (the crash verdict is lost) and loads the CPU again right away. To only look at the last run, use
`sysreport-search '-save=[core-cycler]'`.

#### One test at a time

- **One Core Cycler run per PC**, held by a lock in the same folder as the run record; a second window or a second
  `sysreport-search cycle` does not start. While a run goes in another SRS window, Start, Resume and Start over are
  greyed and their tooltip says so.
- **Not beside other SRS loads, either way.** The Core Cycler needs the rest of the PC idle. While Stress & Burnin, a
  benchmark, the GPU Compute comparison or an SRS Burner search (in this window, another one or the command line)
  runs, the Core Cycler's Start is greyed and its tooltip names the test. While a Core Cycler run goes, every other
  page's Start / Run is greyed, and SRS Burner's searches (also Quick tune's Test... and Find best...) do not start:
  "the Core Cycler is running; wait for it or press Stop on its tab" - in any SRS window, and on the command line
  `burner search` does not start either (exit 2, "the Core Cycler is running; wait for it or stop it in its window or
  terminal"; `--plan`, which changes nothing, still works). On the command line `cycle` refuses (exit 2) while another
  Core Cycler run or an SRS Burner search is running; when another SRS benchmark runs it asks first, as the other load
  commands do (`--yes` warns and starts).
- **Stop** keeps the results so far; the core being tested then shows "not tested" ("stopped before the end of its
  turn") - in an Overnight round after the first, a core that passed an earlier round keeps its Pass - and the
  record says stopped (no banner next time). Leaving the tab, the page or the window while a run goes asks **Stop
  it** or **Keep running** (and stay), as on Stress & Burnin; closing SRS normally (or the tab) counts as Stop, and so
  do a shutdown, a restart or a logout and Ctrl+C in the terminal SRS was started from (SIGTERM, SIGHUP, SIGINT): SRS
  stops the run first (a few seconds), then ends (a signal SRS was started with ignored, as under `nohup`, stays
  ignored). If SRS is killed or crashes, the next start shows "SRS stopped
  without Stop". If the desktop itself goes away before SRS is told to end, SRS cannot stop the run either: press
  Stop before you log out or shut down. Such a run then reads like one SRS did not stop: on the same boot the next
  start shows "SRS ended without Stop being pressed", and after a restart it reads as a probable crash of the core under test -
  where **Resume** would mark that core failed. If you know the run was cut short by a logout or shutdown, use
  **Dismiss** or **Start over** in that case, not Resume.
- **Copy report** and **Menu -> Copy This Tab** copy the report with private text masked, like every other tab
  (**Options -> Redact**). Every run that ends is also saved to `~/.cache/srs/core-cycler-YYYYMMDD-HHMMSS.txt`, masked
  the same way when Options -> Redact is on (4.3); the status line says where. SRS never deletes these files. 4.3: a
  network device named after its MAC address in a core's interrupt note (`enx…`, `wlx…`, `wwx…`) keeps only the maker's
  half when identifiers are hidden. The tab and the row's tooltip always show the name (a panel is not a report).

#### What it does not do

- It **changes no CPU setting**: not the CO, not a voltage, clock or power limit. It only reads and tests the
  values your BIOS has. Searching for the best value per core is the separate **CO Search** (new in 4.0,
  [9.25](#925-co-search)), which writes the CO through SRS's GPU service.
- It has **no temperature stop**: one loaded core heats the CPU far less than an all-core load, and the CPU's own
  protection stays on. The Max temp column shows what it reached.
- It does not change how often the kernel checks for errors or who may read the kernel log.
- It does not test the memory or the data fabric; their errors are only listed (not tied to a core).
- A pass is not a promise: it means no error was found while each core had its turn. Longer runs (Standard,
  Overnight, Custom) find more.

#### On the command line

```
sysreport-search cycle [--preset quick|standard|overnight] [--minutes N] [--loads int,fp,avx2,avx512,sha,steps]
                       [--threads one|both|cycle] [--cores 0,2,3] [--resume] [--skip-late-wait] [--no-redact] [--yes]
```

4.3: the report it prints and the summary it saves hide identifiers unless you add `--no-redact` (before 4.3 they were
shown unless `--redact` was given). It reads each core's CO first and prints the CO line ("CO (read from the CPU): all-core -25", or why not, as on the
tab; at `--resume` also a CO that changed since the run began), then starts at once (like `burn`), prints a line for every step ("Core 3 (CPUs 3,11)  AVX2  first thread  20 s left"),
then the same table and verdict as the tab, and the file it saved. **Ctrl+C** stops it and keeps the results so far. A
signal `cycle` was started with ignored stays ignored: `nohup sysreport-search cycle --preset overnight &` goes on when
the terminal or SSH session closes (stop it then with `kill -TERM`).
Exit codes: **1** when a core failed (also when the run was then stopped: a failed core is never hidden), else
**130** when it was stopped (Ctrl+C, or the run ended early), **0** when no core failed, **2** when it did not
start or an option was wrong. All options: [CLI reference](CLI-REFERENCE.md#cycle---core-cycler-one-core-at-a-time).

**Tested on made-up cores, and with Quick runs on one real PC.** The Core Cycler was built and tested with made-up CPU
layouts (2 cores x 2 threads), made-up kernel logs with machine-check reports in the kernel's own wording (also errors
from shared parts and reports that arrive late), and 1 second per load in the tests - its loads, the run record, Resume
after a made-up restart or a killed SRS, Stop, the window under a virtual display, and the command line. On real
hardware, Quick runs (one thread per core, all six loads) on a Ryzen 7 7800X3D passed on all 8 cores with 0
machine-check errors, the last one with the CO read live and the full wait for late errors. **No Standard, Overnight
or Custom run on a real PC was made, and a real failing core, a real machine-check error and a real crash with Resume
have not been seen by it yet.** Still to be checked on real PCs: the order of the core numbers against the BIOS's CO list on CPUs
with two CCDs or disabled cores, Intel CPUs (the loads run there, but every Intel machine-check error is listed as not
tied to a core, since the kernel names no part for it), and how the late-error wait fits real kernels. If you see something odd, please open an issue with the report text.

Full details of every column: [tools.md](SECTIONS/tools.md#core-cycler).

### 9.25 CO Search

**In plain words:** a search that finds, **core by core, how far your Curve Optimizer (CO) can go down** and still
pass checked loads (new in 4.0). For each core it lowers the CO step by step, tests every value, goes back a little
when a value fails, and at the end gives you **one value per core to type into your BIOS** ("Core 0: -29, Core 1: -24,
..."). It writes the values through SRS's GPU service (`srs-burnerd`) while it runs and **puts every core back to the
value it had when the search began** when it ends. Nothing stays changed: a full restart of the PC brings back the
BIOS values anyway, and the values you type into the BIOS are yours to choose. The test is the Core Cycler's
(one core at a time, [9.24](#924-core-cycler)); what the Core Cycler leaves out, changing the CO, is what this adds.

**Use at your own risk, and save your work first.** A core with too little voltage can crash or restart the PC while
it is being tested; that is how the search finds the edge. SRS asks you to accept a **CPU agreement** first, writes a
record before every change so a crash can be recognised, and puts the values back by itself when the window dies
(the service does it after 20 seconds without a sign of life). **It has been tried on, at most, one PC with one
kind of processor** (see *What "tested on one PC" means* below).

**Where it works.** SRS writes the CO only on a **Zen 4 desktop Ryzen 7000 (Raphael) with one CCD and all 8 cores**
(for example a Ryzen 7 7800X3D) with the `ryzen_smu` driver loaded. Everywhere else the tab and the command line
say why not and read only: other families, a Raphael with fewer than 8 cores in its CCD (Ryzen 5 7600X / 7600 / 7500F:
which physical slot is which core is not verified), a two-CCD CPU, and laptop (Dragon Range) parts. A positive CO
(above 0) is never written.

Open: **Benchmarks & Stress -> CO Search** (the tab right after the Core Cycler), or `srs-gui
--gui-open=co-search`. **Guide** on the tab (and F1) opens its entry in the Section Reference
([tools.md](SECTIONS/tools.md#co-search)), which links back here. Command line: `sysreport-search co-search`
([below](#co-search-on-the-command-line), [CLI reference](CLI-REFERENCE.md#co-search---find-each-cores-curve-optimizer)).
In the classic view the CO Search is only an item (Menu -> Tools -> CO Search [co-search]): it says where the tab is
and never starts a search.

#### Before the first search

1. **The CPU agreement, twice** (you, then an administrator for the service; version 2 since 4.0, shared with CPU Tuning): see
   [9.27.8](#9278-the-cpu-agreement-and-limits). The tab does the administrator step for you.
2. **SMU programs.** The ryzen_smu driver has **one** command buffer for every program and no lock between them. If
   **ZenTune, ZenSMU, RyzenAdj, ryzen-stabilizator** or a similar program runs, SRS **warns** and lets you choose
   (**Stop it myself first** or **Carry on anyway**; on the command line `--ignore-smu-tool`, or typing `CARRY ON` in a
   terminal). Your choice covers **only the programs the warning named**: one that starts after you answered is asked
   about again, naming it, with nothing written. A search that carried on is **never green**: its result is orange and says so. A program that starts
   during a search stops it with the start values back. Boot-time programs that set the CO are listed too: the "BIOS
   value" SRS reads may then be that program's value.
3. **Nothing else heavy.** One load at a time: Start is greyed (or asks, for another SRS window's benchmark) while
   Stress & Burnin, a benchmark, the GPU Compute comparison, an SRS Burner search, the Core Cycler, Memory Test or a CPU
   check runs, and those refuse to start during a search. The CO Search holds `co-search.lock`.

#### The controls, top to bottom

| Control | Meaning |
|---|---|
| **CPU line, CO line** | The CPU, and the CO SRS read from it when the tab opened ("CO (read from the CPU): all-core -10"), or why it could not. |
| **Lowest CO** and **Change...** | The deepest value a search may use. **-30** by default; the administrator's limit of the service (`srs-burnerd --set-limit cpu-co-floor=N`, -50 to 0). **Change...** asks for the administrator password; moving it below -30 shows a strong warning and asks you to type **I ACCEPT**. |
| **Steps** | "2, then 1 near a failure"; the back-off is "never above the BIOS value". Fixed. |
| **Loads** | Shown as text: the checked loads this CPU can run. Not a choice. |
| **Estimate** | "About ... for 8 cores", with the time of a Quick step, a Standard check and the final run. A rough upper bound: a core that fails early takes less, repeats add. |
| **Start search... / Stop / Skip the wait** | Start asks first (below). Stop puts the values back and keeps the results so far. Skip the wait ends the wait for late errors. |
| **Copy report / Guide** | The table, status and verdict as text (private text masked, like every tab) / this section. |

**Start** asks, in this order: the agreement (first time), the administrator step (first time), then **"Start the CO
search?"**: the loads and thread, the steps, the lowest CO, the time, the SMU programs found, another benchmark
running, and the "tested on one PC" and risk sentences. **Resume** asks the same way.

#### How a search goes

1. **Read.** SRS reads every core's CO (the **start values**) and checks that the service may write on this CPU.
2. **BIOS value first.** Each core in turn is tested at its own present value with the **Standard** set. A core that
   fails there is "unstable at your BIOS value - raise it" and is not searched.
3. **A coarse pass.** The core goes down **2 at a time**, each value tested with the **Quick** set, until it reaches
   the lowest CO or fails. Only the core under test is moved; every other core stays at its own value, and the core
   whose turn just ended is put back before the next is touched.
4. **Refine.** At the first failure SRS tests **1 step above it** (so odd values are found, too).
5. **Back off.** The value that failed is not used: SRS goes **2 counts less negative, never above the core's BIOS
   value**, and tests that with the **Standard** set. If that fails, it backs off 2 more. Reaching the BIOS value ends
   the core there without another test (it already passed Standard in step 2).
6. **The next core.** Steps 2-5 repeat for every core, in order.
7. **Every core together.** All found values are applied at once and each core is tested in turn with the Standard set.
   A core that fails now is raised by 2 (never above its BIOS value) and the round repeats; one that fails at its
   BIOS value with the others lowered is marked so.
8. **The end.** SRS waits for errors the kernel reports late (up to 5 minutes; **Skip the wait** ends it), puts
   **every core back to its start value**, and shows the result: "Core 0: -29, Core 1: -24, ... - type these into the
   BIOS (Curve Optimizer, per core)." Then the table, the verdict and the file `~/.cache/srs/co-search-YYYYMMDD-HHMMSS.txt`.

Special cases: a core whose BIOS value is already at or below your lowest CO is kept there (and tested once); a core
whose **BIOS CO is above 0 is not searched** ("BIOS CO above 0: not searched"); a core that fails at its BIOS value
stays at it and is left out of the final round.

**The loads and the thread are fixed.** Every step runs **every checked load this CPU can run** (Integer, Floating
point, AVX2, AVX-512 when present, SHA-256, Idle-to-load steps; [9.24](#924-core-cycler)) on **one thread of the core,
its sibling idle**, because a core alone at its highest boost clock is where a too-negative CO fails. A **Quick** step
takes about 2 minutes, a **Standard** one about 6; both are the Core Cycler's times, split over the loads. A search
of 8 cores whose BIOS values are -10, down to the default lowest CO of -30, takes about **6 hours 24 minutes** (the
command's own estimate); deeper BIOS values make it shorter (about 4 hours 30 minutes from -25), **a search that finds
early failures is shorter, repeats make it longer**, and the start dialog shows the estimate for your PC and settings.

**The margin.** A value you are given is **2 counts above the first value that failed** (or your lowest CO when none
failed), **never above your BIOS value**, and it passed the Standard set and then the final round with every core at
its new value. It is not a promise: a longer test finds more (see [9.24](#924-core-cycler), and test your BIOS values
with the Core Cycler after you type them in).

#### Reading the table

| Column | Meaning |
|---|---|
| **Core** / **CPUs** | The physical core's number and the Linux CPU numbers of its threads, as in the Core Cycler. |
| **BIOS CO** | The value the CPU had when the search began. |
| **Testing** | The value being tested and its set (Quick or Standard). |
| **Best so far** | The deepest value that passed; the found value when the core is done. |
| **Result** | **Found -29** (green), **unstable at your BIOS value** (red), **not searched**, **at your lowest CO** and so on, with the reason. |
| **Errors** | Machine-check errors the kernel logged for that core's CPUs. An error on the core under test fails its step; one on another searched core sends that core back (its last value + 2, never above its BIOS value); errors from shared parts or from cores not searched make the result less certain. |
| **Top clock** / **Max temp** | The highest seen during its turns. |

The **verdict** is green only when every searched core has a found value and nothing makes it less certain. It is
**orange** when, for example, you carried on with another SMU program, the start values were taken as found (see
*Crash* below), a crash could not be tied to a core, the late-error wait was skipped, errors came from shared parts, or
a core was not searched. It is **red** with the line **"Check the CO values"** when the start values could not be
**confirmed back** (below).

#### When the PC crashes: Resume

The search record `~/.local/state/srs/co-search-run.json` is written before every change and every test. After a
restart the tab shows a banner that says which core and value it was, with **Resume** and **Start over**.

- **The crash is charged to the value being written or tested**, never to a deeper one: if SRS cannot be sure the
  value reached the core, the less negative of the two counts. That value is not tried again; the core is backed off
  2 (never above its BIOS value). A crash while the found values were being applied is not blamed on one core: the
  result is orange ("a crash happened that could not be tied to a core value").
- **A restart brings the BIOS values back**, so Resume reads every core first and tells you when the CO changed
  meanwhile ("CO changed since the search began: core 1 -10 -> -15"). Cores that finished keep their results; the
  rest start from the new value.
- **A kexec or a damaged record** can leave the CPU holding the last test values. SRS then asks (**Continue / Cancel**):
  keep the values it holds as the start values, or cancel. A search begun on "values taken as found" ends orange.
- **SRS itself went down** (the PC did not restart): Resume waits up to 30 seconds for the service to confirm the start
  values are back; if it cannot, it says "restart the PC to get the BIOS values back, then Resume".
- **A second crash with every core at its new value** ends the search "not confirmed" (orange, exit code 1).

**Stop** puts the values back and keeps the results; the core that was in its turn is tested again by **Resume**
(if the PC went down before the values were back, a note says so and nothing is charged). Closing the window or
quitting with a search going asks **Stop it** or **Keep running**; after **Stop it** the window **waits** until the
values are **confirmed back** before it closes (a **Quit SRS** from the tray icon while the values are still being put
back waits the same way: the window is shown, and it stays with the red line when they are not confirmed). SIGTERM, SIGHUP and Ctrl+C in the terminal that started SRS stop the
search the same way.

**If the start values are not confirmed back** (the service could not read them, a write answered nothing, the
service was stopped), the tab shows a **red "Check the CO values" line in every window of the same boot**, never a
result to type in. Look at the CO line, and **restart the PC** to get the BIOS values back for sure. The service keeps
trying for 10 minutes by itself.

#### A safety stop

SRS stops at once, puts the start values back, and **does not offer Resume** (look at the cause, then **Start over**),
when: a core's CO is not what SRS set (another program or a sleep changed it), a CO read fails, the service stops for
safety, or SRS is asked to write something it never should. The banner says which. On the command line it is **exit
code 3**.

#### CO Search on the command line

```
sysreport-search co-search [--cores 0,2,3] [--floor N] [--resume | --start-over] [--skip-late-wait]
                           [--ignore-smu-tool] [--accept-current-co] [--yes]
sysreport-search co-search agree [--show | --withdraw]
sysreport-search co-search status
sysreport-search co-search --check-write CORE
```

`co-search agree` shows the agreement and needs **I ACCEPT** typed in a terminal (`--yes` never accepts it).
`--check-write CORE` is a small first check: it moves one core one step toward 0, reads every core, waits 2 seconds
and puts it back. Starting asks **YES** in a terminal; without one it needs `--yes`. **Ctrl+C**, SIGTERM or SIGHUP
stop the search, wait for the values to go back and report; a signal that was ignored when it started stays ignored
(`nohup sysreport-search co-search --yes &` goes on when the terminal closes; stop it with `kill -TERM`).

**Exit codes:** **0** finished, every searched core found, nothing makes it less certain; **1** finished but a core has
no found value or something makes it less certain (orange); **2** not started or a usage error (also a begin the service gave no readable answer to - a begin writes nothing, so
check the CO values only if it may have begun; the same for `--check-write`); **3** a **safety stop**,
or the start values **not confirmed back** (check every core's CO; restart the PC; this includes a core 0 that started at 0 and was put back to 0); **130** stopped (Ctrl+C or a Stop),
resumable. All options: [CLI reference](CLI-REFERENCE.md#co-search---find-each-cores-curve-optimizer).

#### What "tested on one PC" means

The search was built and tested against a made-up CPU, a made-up `ryzen_smu` driver and a made-up service (core by
core, with crashes, Stop and Resume), and **its CO read was checked on one real PC, a Ryzen 7 7800X3D**
([9.24](#the-co-read-from-the-cpu)). **A first CO write was checked on the same PC: one core moved one step toward 0 and
back, every core was read back, and only that core changed.** A short search on that one core ran there too (from -25 down to the floor it was given, -28,
which passed); a full 8-core search has not yet run on real hardware. Even then it is one machine with one kind of processor. On yours the message might not do
the same, which is why every write is read back on every core and a mismatch ends the search with the values put back.

#### What it does not do

- It never changes the BIOS. It never writes a positive CO or an all-core value, and the CO Search writes no voltage,
  clock or power limit. The CO Search's path through the SMU writes only two messages, to read one core's CO (0xD5)
  and to set it (0x06), both from public sources (`CREDITS.md`).
- It does not test memory or the data fabric. It does not use clock stretch as a failure sign.
- Stress & Burnin, the benchmarks and GPU Compute do not start beside a search, in this or **another SRS window**:
  their Start is greyed (or the command exits 2) with the reason.
- **Do not suspend the PC during a search.** What a sleep does to a search was not tested; the CO read after waking may
  differ from what SRS set, which is a safety stop (below).
- **Other SMU programs can hurt, both ways.** The command buffer is shared, so SRS can overwrite another program's
  command as well as the other way round. A busy SMU mailbox can also hang the `ryzen_smu` driver: its timeout returns
  never run, and a program that drives the mailbox through the `smn` file, such as RyzenAdj, bypasses the driver's lock.
  Then one command is overwritten and the next can wait for billions of polls with every SMU user blocked. **Stop other
  SMU tools before a search**; the warning names the one it found.
- **A core 0 that starts at 0 (the BIOS default) is never confirmed back.** SRS cannot tell a real 0 from an unanswered read
  (it cannot read the SMU's reply register in 4.0), so when a search writes core 0 and puts it back to 0, the search ends
  **red** ("Check the CO values", in every window of the same boot), the command line exits **3**, and the report says:
  "Core 0 started at 0 (the BIOS default) and a read of 0 can't be told apart from no answer, so SRS can't confirm Core 0 is back. Check Core 0 in the BIOS, or reboot: a reboot always puts the BIOS values back." (the author's ruling 2026-12-07; the service's `status` says it too, so `co-search status` and a window with no record are red as well). Searching core 0 on a PC whose core 0 is at 0 can therefore never end green.
- A positive CO has never been seen by SRS on real hardware, and a positive BIOS CO is not searched.

### 9.26 Memory Test

**In plain words:** a test for the **RAM itself** (new in 4.0). SRS fills most of the free memory with test patterns,
reads every value back and counts each one that is wrong. At the same time it watches the kernel for machine-check and
ECC (EDAC) reports. Use it after you change a memory setting in the BIOS (EXPO / XMP, a timing, the memory voltage, the
fabric clock FCLK, the SoC voltage, the reference clock), to find out whether the memory is stable at it. It **changes
no setting**: it only fills memory and reads it back. When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so. A green verdict then reads "... with the live CPU settings".

**What it is and what it is not.** The tests are SRS's own code, written from public descriptions of how memory is
tested (the March tests, moving inversions, random data, refresh holds - see `CREDITS.md`). The idea of a profile-driven
sequence of tests with cycles comes from **TestMem5** by Serj, and SRS can open TestMem5 `.cfg` files, but **SRS's
tests are not TestMem5's tests, and results are not comparable with TestMem5's**. A pass means no error was found in
this time; a longer profile finds more.

Open: **Benchmarks & Stress -> Memory Test** (the tab right after the CO Search), or `srs-gui --gui-open=memory-test`.
**Guide** on the tab (top row, next to **Open TM5 profile...**; also F1) opens the Memory Test's entry in the Section Reference ([tools.md](SECTIONS/tools.md#memory-test)),
which links back here. Command line: `sysreport-search memtest` ([below](#memtest-on-the-command-line), [CLI
reference](CLI-REFERENCE.md#memtest---memory-test)). In the classic view the Memory Test is only an item (Menu -> Tools
-> Memory Test [memory-test]): it shows the last run's report text; to run it, use the main window or the command
line.

**Before the first run SRS asks once** whether you agree to use its stress tests and benchmarks at your own risk
([9.0](#90-use-at-your-own-risk)). Then **Start** asks whenever something needs your OK (a warning, below). **Save
your work and close other programs first:** the test locks most of the free memory, and a memory setting that is not
stable can freeze or restart the PC.

#### The tab

| Control | Meaning | Default |
|---|---|---|
| **Profile** | What to run: SRS's five built-in profiles (Quick, Light, Standard, Heavy, Extreme), **Extreme, until Stop** (Extreme with no cycle limit), your own `.srsmt` files from `~/.config/srs/memtest/` (an until-Stop run, **Extreme, until Stop** or Cycles 0, is orange at best, because it never finishes: use a cycle count for a pass), the TestMem5 files you opened lately (the last 10, newest first), **Open TM5 profile...** and **Open SRS profile...**. Greyed while a test runs. | Standard |
| **(i)** | The profile's steps; for a TestMem5 file, how SRS reads each setting. **Duplicate** copies a built-in profile into `~/.config/srs/memtest/` to edit; **Open folder** shows it. | |
| **Guide** | In the top row, next to **Open TM5 profile...**: opens this guide at this section (also **F1**). | |
| **Start** / **Stop** | Start (asks first when something needs your OK) / stop the run; the results so far are kept. | |
| **Skip the wait** | Ends the wait for late error reports at the end of a run ([below](#the-wait-for-late-errors)). Enabled only during that wait. | |
| **More options** | **Memory** in GB (0 = Auto: the free memory less a margin for the desktop; a figure above that asks for your OK), **Cycles** (instead of the profile's own number; 0 = until Stop, which can only end orange: use a count for a pass), **Stop at first error**, **Leave one thread for the desktop** (one worker fewer). | Auto |
| **Processor** box | The CPU and how many workers (threads) the test uses. | |
| **Memory** box | How much is tested, per worker, and how much is left to the desktop; whether it could be locked. | |
| **Tests** box | One numbered cell per step of the sequence: grey = waiting, blue = running, green = done, red = errors, hatched = skipped. The number under a cell is its errors; its tooltip names the test (and, for a TestMem5 profile, the TestMem5 test it stands for). | |
| **Status** box | Time, cycle, errors, time left; during a refresh hold "Refresh hold: waiting N s". | |
| **Log** | The first 100 error lines in red (then only counts), and what the test notes on the way. | |
| **Details** | The error table (cycle, step, test, worker, CPU, offset, address, value read and expected, the XOR, the flipped bits, read or stored error, "seen before"), errors per test and cycle, the **bit-lane chart** (below), machine-check errors by kind, ECC (EDAC) counts and the notes on how a TestMem5 profile was read. | |
| **Copy report** / **Save report** | Copy the report as text / save it to `~/.cache/srs/memtest-YYYYMMDD-HHMMSS.txt`. Both copies are redacted as **Options -> Redact** says. | |

Under the buttons is the **verdict** in words, in a colour ([below](#the-verdict-green-orange-red)).

#### Profiles

A **profile** says which tests run, in which order, how many cycles, how much time each step gets (Time %), how many
workers, and how the memory is set aside. SRS's five:

| Profile | What it runs | About (test steps, on a Ryzen 7 7800X3D with DDR5-6000) | For |
|---|---|---|---|
| **Quick** | own address, walking ones and zeros, random data, wide move | 1.5 min on 14 GB (about 2 min on 20 GB) | "Did it boot right?" after a change |
| **Light** | own address, random data, block move, wide move, random order, a short refresh hold (2 x 20 s) | 4 min on 16 GB, measured | A screen between tuning steps |
| **Standard** | random data, random and inverse, two block moves, a wide move, a refresh hold (2 x 30 s); 3 cycles | 9 min on 17 GB, measured | The everyday check, the same shape as TestMem5's Default |
| **Heavy** | all 12 tests, chunk sizes from 1 MB to the whole area, refresh hold 2 x 60 s; 3 cycles at 500 % | about 70 min on 20 GB, an estimate (not run yet) | Before you call a setting stable |
| **Extreme** | all 12 tests, cross-checked, wide move at every vector width, refresh hold 2 x 120 s; 6 cycles | about 6.5 h on 20 GB, an estimate (not run yet) | An overnight sign-off |

The times follow memory size and speed: **100 % of a test is a fixed amount of work** (a base round of about 21 s on
20 GB at DDR5-6000 for most tests, about twice that for random order; measured on the first real runs), so every PC covers every byte the
same number of times, and a slower or bigger memory takes longer. A refresh hold is fixed time (twice its wait, per cycle) and does not grow with the
memory; everything else does. Quick, Light and Standard were timed on a real PC (the table); Heavy and Extreme were not run, so their
times are estimates worked out from the measured step costs. The times are for the steps only: after the last step the test waits up to 5 minutes more
for errors the kernel reports late (the window's Time and the report's Time include it). The command line prints an estimate at the
start (from your Cache & Memory result, when there is one; 4.3: the newest Cache & Memory run on the whole CPU where no
other program was busy, read in its own MB or MiB unit).

**The 12 tests**, in SRS's own words: own address (each word holds its own address), walking ones and zeros, fixed
pattern (and its inverse), March (a six-step up-and-down sweep), moving inversions, random data, random and inverse,
block move (copy one half to the other), wide move (the same with the widest vector instructions the CPU has),
random order, row hopping, and **refresh hold** (fill, leave the memory alone for a while, check: finds a refresh that
is too slow). Every wrong word is read twice more: if a re-read is right it is a **read error** (the memory was fine
and the read came back wrong), if not it is a **stored error**. The right value is then written back, so one bad cell
does not spoil the rest of the test. For a small chunk SRS flushes the CPU caches first, so the check reads the RAM
and not the cache.

**Your own profile** is a plain text `.srsmt` file (INI style: `[Profile]`, `[Memory]`, `[Step0]` ...). A bad value is
reported with its key and line, keys SRS does not know are listed (not dropped), and a test this SRS does not know
makes only that step "not available" (skipped and named).

**A TestMem5 profile.** **Open TM5 profile...** (or `--profile FILE.cfg`) reads a TestMem5 `.cfg` file; the file is
**never copied** and no TestMem5 profile comes with SRS. A sheet opens with the title **"SRS's tests, laid out like this
TestMem5 profile - not the same tests as TestMem5"**, and says what each setting becomes:

| TestMem5 setting | In SRS | Shown as |
|---|---|---|
| Config name and author, the test sequence, cycles, the main Time % | The profile's name, the step order (repeats kept), the cycles, the time scale | mapped |
| Cores | 0 = one worker per CPU thread; N = N workers (one per physical core first) | mapped |
| Testing window size | An upper limit per worker; SRS still sizes the memory itself | mapped (limit) |
| Reserved memory for Windows | The margin left to the desktop, if larger than SRS's own | approximated |
| Lock memory granularity | The step the memory is locked in | mapped |
| Each test (SimpleTest, MirrorMove, MirrorMove128, RefreshStable) | The SRS test that fits it (fixed pattern or moving inversions, block move, wide move, refresh hold) with SRS's own reading of its numbers | approximated |
| Channels, interleave type, DIMM width, operation block, debug level, window position ... | Not used (Linux and the memory controller decide) | not used (listed) |
| A test with no SRS version | The step is greyed: "TM5 test 'X' has no SRS version - skipped" | skipped (listed) |

"Approximated" means the file does not say what a number means, so SRS chose its own reading. The sheet also says, in
plain words, when a profile has no random data, repeats near-identical steps, or tests less memory. **Use it** takes it
for the next run; **Save as SRS profile...** keeps it as a `.srsmt` file. The last 10 TestMem5 files are remembered by
path in `SRSDEF.ini` (section `[Memory Test]`).

#### Memory, workers and the safety net

**How much memory.** SRS keeps free the **larger of 2 GB, a tenth of your RAM and the profile's headroom** and splits
the rest evenly over the workers (one per core first, then the second threads; at most 256), each on its own area, pinned
to its CPU. It says in plain words when it tests well under half of your RAM ("Only 9.6 GB of 32 GB ..."), when a size you
asked for leaves little for the desktop, or when fewer workers than asked can run. The memory is **locked** in RAM (in
steps of 16 MB) so Linux cannot move it to swap, and transparent huge pages are asked for. While the area is being set up,
SRS checks the free memory before each 16 MB step, locked or not (also with **Lock** off or `--no-lock`): if less than
**512 MB** is free (or it cannot be read) it **stops taking memory** and the run ends orange, "stopped to protect the
desktop (only N MB left)". It never tests a smaller area than the one it said.

**The safety net.** Every second SRS reads the free memory and the memory pressure. If **free memory drops below 512 MB
or the memory pressure stalls rise above 10 %**, the test **gives back one worker's share a second** (the highest
worker first) until more than 1.5 GB is free again, and the run says so; if that would leave **less than a quarter** of
the starting size, it **stops** instead ("stopped to protect the desktop"). Either way the result is orange: less was
tested. The test process also tells Linux to end it first if memory runs out (`oom_score_adj` 1000), so the desktop
survives; if Linux's out-of-memory killer does end it, the report says so (orange, and not an error in the RAM).

**Warnings, not refusals.** SRS refuses only: a memory test already running, another SRS load that must not run beside
it ([below](#one-memory-test-at-a-time)), bad input (an unreadable profile, no step it can run, memory or cycles out of range),
a CPU that is not x86-64, and a run record it cannot write. Everything else is a yellow line, and **Start** asks once
with the whole list: the area cannot be fully locked, less than half the RAM would be tested, you asked for more than
leaves the desktop room, the PC runs on battery, the DIMMs are already above 70 C, memory-hungry programs run, a step is
not available, the profile has notes. The command line prints them and needs `--yes`.

**The lock limit.** Linux lets a program lock only so much memory (`ulimit -l`). Most distributions allow about 8 MB for
a normal user. When the limit is below what the test needs, SRS warns ("The area can't be fully locked ... the lock limit
is 8 MB and the test needs 17000 MB") and runs with what it could lock; the parts that could not be locked may be
moved to swap and are not tested, so the result is orange at best. To raise it, give your user an unlimited lock limit
with **one line** in a file in `/etc/security/limits.d/` (for example `99-memlock.conf`), then log in again:

```
you  -  memlock  unlimited
```

(Replace `you` with your user name - never use `*`, which would apply to every user; `-` sets the soft and the hard limit. `unlimited` lets all that user's programs lock memory; a number in kB, for example `20000000`, also works.) In a **Snap or a Flatpak** sandbox SRS cannot raise the limit from
inside: the warning shows the limit SRS sees there, and a run that cannot lock the area is orange. Run the Memory Test
from a normal (not sandboxed) install for a fully locked test.

#### During a run

SRS runs the memory test in a **separate process** (the same program file, started as `sysreport-search
--memtest-engine`), so a crash of the test never takes SRS with it, and a package upgrade during a run cannot mix
versions. Locking a large area happens in the background, so the window never freezes. The test process reports a
**heartbeat** at least once a second; if a worker gives no sign of life for **10 seconds** (also during a refresh
hold: the workers send a heartbeat then too), that step fails as "test stopped responding", the test process is ended and a new one
carries on with the rest. Every second SRS also reads swap (the test process's own memory, such as its stacks, may go to
swap; that counts against the area only while Linux does not show all of the area locked), the DIMM temperature (above **85 C** only a warning line is
added, the test does not stop) and the kernel log for machine-check errors and "Memory failure" lines; ECC (EDAC) counts
are compared every 5 seconds and once at the end.

**Errors.** At most **256** full error records per step and **4096** per run are kept (the log shows the first 100 as they
come, and the run record keeps the first 256); after that SRS only counts them, by test, bit and kind. The report says
"The first N errors listed, M in total". Each shows the cycle, step, test, worker and CPU, the offset in the worker's
area and its address in the test process, the value read and the value expected, the **XOR** (which bits differ), each
flipped bit with its direction (0 to 1 or 1 to 0), whether a re-read was right, and "n-th time at this offset". **No
physical address is shown** (it needs root; planned for a later version).

**The bit-lane chart** (Details) draws the 64 bit positions of a word as a row of cells, darker where more errors were
seen. A **bit lane** is one of the 64 data lines of the memory bus as the CPU counts them. Errors piling up on one or a
few lanes point at one signal path rather than at random bad luck. The board routes the wires in its own order
(**swizzle**), so a lane number is not a chip number.

**The refresh hold.** The step that leaves the memory alone does not scale with the main Time %. Its wait is the profile's
`Wait` (default 60 s) times the step's own Time %, at most **600 s** per hold, and it is done twice (the pattern, then its
inverse). Stop ends it within a moment.

**Stop.** Stop (and closing SRS, a logout, a shutdown, or Ctrl+C in the terminal) ends the step the test is in and keeps
the results so far. It says "Stopping..." and **usually takes 1 to 3 seconds, about 6.5 seconds at most**. The record
then says stopped (no banner next time).

#### The wait for late errors

The kernel looks for corrected machine-check errors only every few minutes (`check_interval`), so an error can arrive
after the last step. SRS therefore **waits at the end** of a run, as long as the kernel's interval and **at most 5
minutes** ("Waiting for late errors, up to N s"), and counts what arrives. **Skip the wait** (or `--skip-late-wait`)
ends it at once; the result is then **orange** with the reason "late-error wait skipped (errors the kernel logs later
are not counted)". A run you stop has no such wait. Without a readable kernel log there is nothing to wait for.

#### The verdict: green, orange, red

- **Green - "PASS - 3 cycles, 0 errors":** every step ran in every cycle, no error of any kind, the area was fully
  locked and never swapped, the kernel log was read in full, no ECC count rose, and the wait for late errors was done.
- **Orange - "No errors found, but ...":** no error was found, but something makes the pass less certain. Every reason
  is named (and printed in the report even when the result is red): stopped early, a step or cycle did not run, a step
  skipped as not available, the area not fully locked or pages swapped, the area reduced by the safety net, the
  late-error wait skipped, the kernel log unreadable or overrun, the ECC counts unreadable or only partly watched, a
  worker that could not be pinned, a Resume (below), or the out-of-memory killer. The command line exits 3.
- **Red - "FAIL - ...":** any compare error, a machine-check error of any kind (memory controller, fabric or cache, one
  CPU core, or not tied to anything), an ECC count that rose, a "Memory failure" line (the kernel retired a page) or a
  page the kernel took away, a hang or crash of the test process, or a PC restart during a step. A machine check from
  one CPU core gets its own sentence: "the error came from CPU core 2, not the memory - test that core with Core Cycler".
  A failed step is never less than red, and **red stays red after a stop**.

After a red result SRS adds plain hints that fit what it saw: random single bits in bandwidth-heavy steps usually mean a
timing or voltage a little too tight (loosen the last change and test again); errors only in the refresh hold mean the
refresh (tREFI too long or tRFC too short, or hot DIMMs); read errors only mean the read path or signal timing; the same
bit or address again and again points at one place (one chip, contact or signal line); and, on a btrfs PC, a reminder
that files written while the memory was unstable may be damaged (`sudo btrfs scrub start -B /`; SRS does not run it).

**What SRS cannot say** (the report states it): **which DIMM** is at fault (without ECC the address-to-DIMM mapping
depends on the memory controller's hashing, which SRS does not decode - only on a PC with ECC reporting does SRS name a
DIMM, by its EDAC label); **which chip** a bit belongs to (the swizzle above); and which errors DDR5 fixes for itself
(its **on-die ECC** corrects single-bit cell errors inside the chip without telling anyone, so what SRS sees got past
it). To tell DIMMs apart, test with one DIMM at a time.

#### When a Memory Test is cut short: Resume

Before every step SRS writes a small **run record** (`~/.local/state/srs/memtest-run.json`): the profile as it was run,
how much memory was tested, the timings read at the start, the machine-check and ECC counts, the first 256 errors, and
the results so far. The next time you open the tab, or run `sysreport-search memtest`, it tells these **kinds of record**
apart:

- **Cut short, the PC restarted** (a crash): "The last memory test ended while step 3 (Wide move, cycle 1) was running
  - probably a crash." **Resume** marks that step **red for good** ("PC restarted during this test", in every cycle and
  every later Resume) and carries on with the **next** step.
- **Cut short, SRS ended without Stop being pressed** (the PC did not restart): **Resume** runs that step again, as a whole. If SRS
  stops a second time during it, the step fails ("SRS itself stopped twice during this test").
- **Cut short, SRS cannot tell** whether the PC restarted: handled like the case above, and the result says so.
- **Finished or stopped:** nothing to resume; the report is the last result.
- **LIVE:** "A memory test is running in another SRS window." Nothing to resume or remove.
- **DAMAGED:** a record that is cut off or does not match the profile saved with it. It is **never shown as a result,
  never resumed**, and the plain reason is shown; **Discard** (or `--discard-record`) removes it.
- **FOREIGN:** a record written by **another PC or user** (a shared or synced state folder, a file left by `sudo`).
  It is never shown as this PC's result, never resumed, never run over and **never touched by SRS**: the tab shows
  the reason and no button, and the command line names the file so you can remove it yourself.

**When Resume refuses.** Resume **refuses**, with the reason, when the **installed memory**, the **number of DIMMs**, the
**CPU**, the **profile saved with the run** (it no longer matches its checksum, or the record's rows do not match
it) or **SRS itself** (an update since the run began) are not what the run began with, when a Memory Test is already running or the load gate blocks the start, or when the position saved in the record is out of range ("Start the test again"): a Resume across such a change
would read cleaner than the run was. It also refuses when there is no interrupted run. At Resume the memory is sized
again ("continued with 14.0 GB (the run started with 17.6 GB)"), the timings are read again ("timings changed since the
run began: tRFC 500 -> 560"), and a changed or missing profile file is replaced by the copy saved with the run, with a
note.

**The orange reasons a run can get from a Resume** (a pass is never green after one):

- "machine checks not watched across the restart": after a Resume on the **same** boot SRS reads the kernel log back to
  the time it was down; when the log no longer reaches back, or after a PC restart, the errors of that time are not
  known;
- "EDAC not watched across the restart": after a PC restart the ECC counts of the time before are gone;
- "the installed memory or CPU could not be compared at Resume": **MemTotal** or the CPU name could not be read (now
  or when the run began), so that check was skipped and said so; a changed DIMM count still stops the Resume;
- "step N ran again after SRS ended during it", "the PC went down outside a test step", "SRS ended outside a test step without Stop being pressed" and "the run was cut short".

The **largest-cache size** (used to decide when to flush the cache) is shown as **information only** when SRS could not
read it and used a fallback of 1 GB: it is not a reason a pass is less certain.

**Resume** asks first, and the question lists the same warnings a Start would give (the record's own profile and sizes, this
PC as it is now, the free memory now: "this leaves only N MB for the desktop - it may freeze", battery, hot DIMMs, other
memory-heavy programs ...). **Start over** forgets that run and starts a new one with the profile shown (it asks first, with
the same warnings in the question, and the old record stays until the new run is accepted). **Dismiss** hides the banner until the tab opens again. Save your work
before you Resume: right after a crash the memory setting may still be unstable.

#### One Memory Test at a time

- **One Memory Test per PC**, held by a lock (`memtest.lock`) in the same folder as the run record.
- **Not beside other SRS loads - the load gate.** A Memory Test needs the PC otherwise idle. **While a Memory Test runs**
  (in this window, another one, or the command line), **Stress & Burnin, the GPU tests (GPU Benchmark, GPU Burnin, GPU
  Compute) and every benchmark** (CPU Benchmarks, IPI Delay, Memory Latency, SRS Pi, Crypto, Prime Sieve, Cache &
  Memory, Storage, OS Latency, CPU Compute, Everyday Work, Network) **do not start** and say so. In the window their
  **Start / Run buttons are greyed**, with the reason as the tooltip ("Memory Test is running"), and so is the Start of
  every other page of the same window; on the command line they exit 2 with "not started - a Memory Test run is in progress
  in this or another SRS window; wait for it or press Stop on its page". Only a command that is just asking a question
  still works: `gpu --list`, `gpu-burn --list`, and `<command> --help` when `--help` is the **only** argument.
- **The other way round**, the Memory Test does not start while another SRS load that must not run beside it is going: Stress & Burnin and the GPU tests, and also a Core Cycler run, a CO search, a CPU check or an SRS Burner search (the reason names it and where
  to stop it). When another SRS **benchmark** holds its lock (`bench.lock`), it is a **question** instead: the window asks once
  ("Start anyway?"), and the command line asks (without a terminal it refuses; `--yes` warns and starts). A live CPU
  settings session does not stop a Memory Test from starting; its note is added to the report instead.
- **Outside programs** (a game, a virtual machine, another memory tester) only get a warning.

#### Saving the report

**Copy report** and **Save report** (and `sysreport-search memtest`'s saved file) hold the profile, memory, lock, CPU,
DIMMs, timings, kernel and SRS version, the four boxes as text, a table per step, the errors listed (the first records, up to the limits above), the summaries (per
test, cycle and worker, read against stored errors, distinct addresses, time to first error, the bit lanes), the
machine-check and ECC lines, everything that makes a pass less certain (always printed, also under red), what SRS cannot
say, the verdict and the hints. **Saved reports are redacted by default** (host name, serials, MAC and IP addresses, your
user name removed), like `-save`; on the command line `--no-redact` keeps them; in the window **Options -> Redact**
decides, and a report that cannot be masked is **not saved**. SRS never deletes the saved files.

#### Memtest on the command line

```
sysreport-search memtest [--profile quick|light|standard|heavy|extreme|FILE.srsmt|FILE.cfg] [--cycles N] [--time-pct P]
                         [--workers N] [--memory-gb G | --per-worker-mb MB] [--headroom-mb MB] [--stop-on-error]
                         [--no-lock] [--resume] [--skip-late-wait] [--no-redact] [--yes]
sysreport-search memtest --list-profiles | --import FILE.cfg --print | --discard-record [--yes]
```

It prints the four boxes as text, a line each time a step begins, the controller's log lines as they come (the first 100
error lines, then counts), then the report, and saves it. Unlike `cycle`, plain `memtest` **never starts a new run over a
cut-short record**: it prints the hint `sysreport-search memtest --resume` and exits 2 (`--discard-record --yes` forgets
the record first). **Ctrl+C** stops it (also SIGTERM and SIGHUP; a signal the
command was started with ignored, as under `nohup`, stays ignored). `--import FILE.cfg --print` shows how a TestMem5 file
reads and runs nothing. `--discard-record` removes a **damaged**, **finished** or **cut-short** record; a cut-short one
(the evidence that a test was cut short) needs `--yes`; a **live** run and a **foreign** record are never touched.

**Exit codes:** **0** green; **1** red (errors found - **also when the run was then stopped**: a failure is never hidden by a
stop); **130** stopped by a signal and not red; **3** orange, or no verdict at all (no error found, but less certain); **2**
not started (a refusal, no OK, no terminal) or a usage error. All options: [CLI
reference](CLI-REFERENCE.md#memtest---memory-test).

#### What the Memory Test does not do

- It **changes no setting** and writes nothing but its own records and reports.
- It does not name a **DIMM** or a **chip**, and shows no **physical address** ([above](#the-verdict-green-orange-red)).
- Its results are **not comparable with TestMem5's**, even for an opened TestMem5 profile; and the base amount of work of
  each test was calibrated on **one PC** (a Ryzen 7 7800X3D with DDR5-6000), so times on yours differ.
- It does not run **row hammer** or anything that needs root or a reboot.
- A pass is not a promise: it means no error was found in this much testing. Longer profiles find more.

**Tested on made-up memory, and on three real runs.** The Memory Test was built and tested with small made-up areas (16
to 256 MB), made-up kernel logs and a **fault layer that works only in SRS's own test mode** (stuck bits, bits that cannot
rise, a write that flips a neighbour, two addresses sharing one page, a bit that fades during a hold, a wrong read of
right memory, bursts of flipped bits): each test must find exactly the errors it should, and the same tests built with the
checks switched off must all fail. **First real runs (2026-12-07, Ryzen 7 7800X3D, DDR5-6000, two DIMMs, 31 GB, kernel 7.4.0-rc5, 16 workers,
each right after a fresh boot with a quiet PC):** Quick in the window (13.5 GB locked in full, 1 cycle), Light on the command line (15.8 GB, 1 cycle, steps 3 min 56 s)
and Standard on the command line (17.0 GB, 3 cycles, steps 8 min 50 s) all ended **PASS** with 0 errors and 0 machine-check
errors, the whole area locked, the hottest DIMM at 42 to 49 C. Two starts were rightly refused first (exit 2, nothing started): one by the "programs that load memory or the CPU" warning
(without `--yes`; it named an idle 13 MB service, which the list no longer includes) and one by a virtual machine that held 10.3 GB. The two report slips found by the
very first (informal) run, a wrong lock figure after the area was reduced and a false swap warning, were fixed and confirmed on the real
PC. **Still not seen on real hardware:** a real memory error, a real ECC (EDAC) report, a real crash followed by Resume, a TestMem5
profile, the Heavy and Extreme profiles, and a second PC.

Full details of every setting and what it does: [tools.md](SECTIONS/tools.md#memory-test).

### 9.27 CPU Tuning

**In plain words:** one window (new in 4.0) that shows what the CPU is doing right now and what is holding it back: its
power, current and temperature limits, the voltage and clock of every core, and whether the CPU has reported any machine-check
errors. The **Limits** tab can also change the CPU's PBO limits, boost, the energy preference and the highest clock **live**, the
**Curve Optimizer** tab each core's CO, and the **Profiles** tab applies a saved set of them: until you press **Back to BIOS values**,
close the window or quit SRS, and never past a restart (see 9.27.4 to 9.27.6; the agreement, the bounds and what SRS never does are in 9.27.8). Nothing is applied at start-up.

Open: the **Tools** page -> **CPU Tuning...**, also the **CPU Tuning...** button at the top right of the **Processor** page (4.0),
or `srs-gui --gui-open=cputune`. Opening it changes nothing. One window at a time: opening it again brings it to the front. The tabs are Monitor, Per core, Checks, Limits, Curve Optimizer and Profiles. **Guide** at the bottom opens
this section; **Copy report** copies the CPU monitor and the machine-check report as text, masked by **Options > Redact** like every other copy.
The window reads once a second while it is shown, and nothing while it is hidden or closed.

**AMD's overclocking interface (4.3).** Under the tabs, one plain grey line when the board has AMD's overclocking
interface (AOD, a WMI device of the BIOS): "AMD's overclocking interface is present on this board; Linux has no driver
for it yet (one was proposed upstream in October 2026). When it arrives, SRS can show settings that apply at the next
start-up." Once a driver exists it reads "AMD's overclocking interface: driver <name> loaded: N settings readable"
("1 setting readable" for one, "32 or more settings readable" beyond 32; the WMI bus's own files are not counted). On
a board without the interface nothing is shown. It is read once when the window opens, in the background; SRS only
looks (the settings are listed by name, never opened) and changes nothing.

**How far this has been checked (4.0).** The reads were checked on one real PC (reads only): MSRs on all 16 threads, the memory
controller's timings and clocks, the voltages, FCLK / UCLK / MCLK, and the read-only EC reader (loaded, read and unloaded again).
On 2026-12-07 the author's BIOS answers (PBO set to "Motherboard", temperature limit 89 C, base clock 102 MHz) and a Boost by
core count run on the same Ryzen 7 7800X3D confirmed the power (PPT), current (TDC, EDC) and temperature (THM) limits and the
values, the "THM / Tctl" reading (named "THM (the SMU's own reading)" since 4.0.1) and the clock basis, so they now show numbers and "Held back by" works. The SoC VDDP voltage
is not confirmed (the BIOS says Auto) and keeps "(not checked on a real CPU yet)". All four checks have run on the same Ryzen 7
7800X3D (2026-12-07); the Curve Optimizer values read from the CPU matched the BIOS settings.

**The live changes (4.0) on a real CPU.** On the same Ryzen 7 7800X3D these live changes ran and were read back,
and the start values came back when the session ended: a core's CO one step toward 0 and back and several cores' CO set by hand, the four PBO limits (each one step lower), boost,
one core's highest clock, a profile from the command line and "Check this CO". The energy preference (EPP), raising a limit, the
Profiles tab's buttons and **Back to BIOS values**, and the automatic returns (a hung window, a stopped or removed service, a crash, a
kexec) have run on made-up hardware only (a made-up SMU, PM table and kernel power files). SRS's CPU writes are new in 4.0 and were
checked on one PC: check your values in the window before you rely on them, and treat every change as a first try on your PC. The
details are in [9.27.8](#9278-the-cpu-agreement-and-limits).

#### 9.27.1 Monitor

- **The limits.** Package power (PPT), current (TDC, peak EDC) and temperature (k10temp's Tctl against the THM limit), each as
  "55.5 W of 140 W (40 %)": what the CPU uses now, its limit and how much of the limit that is. On a Ryzen 7000 desktop
  (PM table 0x540104) these were confirmed against a real Ryzen 7 7800X3D; on a table SRS has not compared with a real CPU, a
  limit reads **not read (waits for a check on a real CPU)** rather than a number that might be wrong. The temperature tile is
  named "Temperature (k10temp Tctl, THM limit)": its Tctl comes from the kernel's k10temp driver. **Copy report** also lists
  the PM table's own reading as "THM (the SMU's own reading)": the SMU's figure, read at a different moment (and about 1.5 °C
  lower even at the same moment), so the two can differ by a few degrees (4.0.1: both were called "Tctl" before).
- **Held back by.** The limit that is at 95 % or more of its value, in orange. "Not held back" in green appears only when
  all four limits were read and checked; if some were not, the line says how many were read and is never green.
- **Voltage, clocks.** VCORE, the SoC voltage, FCLK / UCLK / MCLK and the base clock (eCLK). A number SRS has not yet
  compared with a real CPU is grey and carries "(not checked on a real CPU yet)".
- **The chart.** The last 600 readings (10 minutes): the package power (left axis, watts) and the average effective clock
  of the cores that were not resting (right axis, MHz). The SMU's clock has no checked basis yet, so no percentage of clock
  is drawn from it. With no SMU table the cpufreq clock is drawn instead, and the chart says which.
- **Machine checks.** "Machine checks since boot: 0 corrected, 0 uncorrected or deferred." Green only when the whole
  kernel log was read and holds none. Any corrected error turns it orange, any uncorrected, deferred or undecoded one red;
  click the line to list the events, newest first. A kernel log this user cannot read says **not checked**. On some PCs the
  kernel's log is small and wraps minutes after boot; then SRS reads the older lines of this boot from the systemd journal
  (read only, as you, in the background: the other numbers do not wait, and until it is in the line says "since the oldest
  kept line, for now (reading the journal...)") and the line says "Machine checks since boot (kernel log and journal): ..." (4.0.1). When the journal
  cannot fill the gap (for example you are not in the systemd-journal or wheel group) it says "since the oldest kept line",
  and the list says why. Lost lines are said, and none of these is ever shown as clean.
- **Pause.** **Pause** stops all reading and keeps what is on screen; the status line says "Paused at hh:mm:ss", the numbers and
  the machine-check strip turn grey and the strip says "not watching". If the readings stop for 3 seconds or more, the
  page says "No new reading for N s" and greys the numbers the same way. Grey never means "all clear".
- **Copy report** is masked by **Options -> Redact** like every other copy, and "Held back by" is green only when all four
  limits were read and checked.
- **When a reading is not there** the page says why and what to do (for example: install and load the ryzen_smu driver),
  and shows "not read", never 0.

#### 9.27.2 Per core

One row per core, sortable by clicking a heading: **Effective clock**, **Requested clock**, **Voltage**, **Temperature**,
**Power**, **C0 %**, **CO** (the Curve Optimizer value read from the CPU, read in the background at most once a minute and
never while another SMU program such as ZenTune runs; **Refresh CO** reads it again), the **CPPC rank** (the preferred core,
the one the scheduler tries first, has a star) and the **Threads** of the core. **Requested clock**, **Power** and **C0 %** are
shown only when at least one core has a value for them (4.0.1): per-core power and C0 have no checked place in any PM table SRS
knows yet, so they are left out, and the requested clock is left out when no core has one (for example when the PM table was not
read). The line under the table says which were left out and why. The requested clock is the table's busy clock (checked on a
Ryzen 7 7800X3D); a "-" in it means that core's value was not read in this reading. A grey cell has not been checked on a real CPU yet.

#### 9.27.3 Checks

Four timed CPU checks, one at a time. Pick one (each says what it does and how long it takes), press **Start**, and read the result.
The result comes first in plain words: one headline ("No clock stretching on any core.", "Core 7: possible stretching (5.5 % under,
timed chain only).", "The clock falls from 5,150 MHz with 1 busy core to 4,850 MHz with 8.") and one line per core or step with its
numbers. A wrong result or machine-check errors are the headline instead, before anything else ("FAILED: core 5 logged 2 machine-check
errors.", "FAILED: core 3 gave a wrong result."); a run where no core finished its step says "No result: no core finished its step."; when another program kept the CPU busy it adds "Another program used 35 % of the CPU during this check, so these numbers are
lower than they should be. Run it again when the PC is idle." The last line sums up the run's machine checks (4.0.1): "Machine
checks: none during the run." when every reading was watched and none was logged, or "Machine checks: not watched for all of the
run, so SRS cannot say there were none."; when some were logged the headline says so. The table below holds every number (its rows grow with the window; a
long Details cell ends with "..." and shows in full as a tooltip), and **Copy result** / **Save result** give the whole report.
SRS asks first: "This runs a CPU load for about N minutes. Save your work first." Closing the CPU Tuning window, or closing, hiding to the tray or quitting SRS's main window, during a check asks **Stop it** or
**Keep running**, and SIGTERM, SIGHUP or SIGINT stop it as Stop does (the record says "stopped"). When live CPU settings are in effect (a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks), this report ends with a line saying so.

- **Boost by core count**: 1, 2, 3 ... all cores loaded one after another (best core first), 15 s each; a row per step (average and lowest clock, VCORE, PPT, Tctl, what held it back, machine checks) and a plot of the clock against the busy cores.
- **Clock stretch & frequency**: one core at a time, best-ranked core first (the CPPC order, so the table and the result list the cores in that order, for example 1, 5, 3, 4, 0, 2, 7, 6), 10 s each; a verdict per core. Each core's requested clock (read from the PM table, confirmed on a Ryzen 7 7800X3D) is compared with two measures of the clock it delivered: the *timed chain* (the work the core actually did) and the PM table's *effective clock*. Both can read low for other reasons: the effective clock also counts the time the core slept, and the chain the time another program took the core. So the **smaller** of the two gaps decides, and a core is called stretching only when both measures show it. A gap under 1.5 % is "no stretching seen", 1.5 % is "possible stretching" (orange), 3 % or more is "stretching" (red, often a Curve Optimizer value too far negative; nothing is changed). With the effective clock alone (no chain result) the most it says is "possible stretching". The requested clock is worked out at a 100 MHz base clock and multiplied by the measured eCLK; the effective clock is measured and already real MHz (4.0 release fix: it was multiplied too, read about 2 % high at eCLK 102 and hid real stretching). An effective clock more than 1 % **above** the requested clock cannot be right (the two are on different bases): it is then not used, the row says so, and the timed chain alone says at most "possible stretching". The **Gap** column shows the deciding gap. Where a PM table has no confirmed requested clock the verdict is "not measured" (orange), never "no stretching seen". (Before the author's check C-2 the larger gap decided; on a 7800X3D at CO -25 that called seven of eight cores "possible stretching" although the chain was within 1.1 % of the request on every core.)
- **V/F picture**: each core under light and heavy loads, 8 s a step; a row and a plot of the voltage the CPU used at each clock it reached. It is what the PM table reported, not the SMU's own curve, and says so while the clock's basis is unconfirmed. The **slope** (mV per 100 MHz) is fitted only on the readings where the core was awake the whole time (its effective clock at least 95 % of its own requested clock; a reading where the core also slept, such as an Idle-to-load burst, sits far left at the same voltage and would flatten the line). It is shown only when at least 5 such readings span at least 300 MHz (10th to 90th percentile); otherwise the row says "no slope: not enough spread in clock to fit a slope (the core sat at its boost ceiling ...)" or "too few readings with the core awake". On a desktop CPU whose loaded cores all run at their boost ceiling this is the usual answer: the check shows the highest clock and its voltage, not a curve.
- **Efficiency**: one fixed workload on every core for 60 s: passes per joule, from the package power. Runs are kept; **Compare with** shows the change as a percentage against an earlier run. Efficiency needs the package-power (PPT) row. It was refused while that row was provisional; PPT was confirmed on a Ryzen 7 7800X3D on 2026-12-07, so Efficiency runs now (on a table whose PPT is not confirmed it still says so instead of starting).

**Start** is greyed, with the reason, while another SRS load (for example a Core Cycler run) is going. If another program's benchmark
is running, SRS asks "... Start the check anyway?" and starts on Yes; it never just refuses that. While a check runs, another
program that keeps the CPU busy is a warning, never a stop: "another program is using N % CPU: results will be lower". N is the
share of all CPUs busy outside the check, without SRS's own helpers (the tray, the power recorder, a CPU monitor window or
`sysreport-search cpu monitor`, SRS's GPU service), and the warning comes only when the median of the last 5 one-second readings
is 10 % or more, so a moment's desktop work (a window opening, a page loading) does not raise it but a build or a game does.
When the programs together stay under 10 % but one program keeps half a core or more busy for the whole check (a game, an
emulator, a build using one thread), the warning names it instead (4.3), in the same words as a benchmark: "another
program was busy during this run: amiberry used 58 % of one core (4 % of the whole CPU): results will be lower" - the same
rule as the benchmarks ([9.10.2](#9102-another-program-was-busy-43)). It is measured from the check's start to the end of
its last load, so it comes when the check ends; the result in plain words then says "amiberry kept one core 58 % busy
during this check, so these numbers are lower than they should be. Run it again when the PC is idle." (a program whose
threads together used more than one core reads "kept 1.8 cores busy"). SRS's own programs
and the kernel's own threads never count. Several warnings together are joined with "; ", each kept whole. **Save result** writes
`~/.cache/srs/cpu-check-*.txt`; **Copy result** copies the table (masked by Options > Redact).

Clock stretch & frequency and the V/F picture's one-core steps also look at the core's interrupts (4.3): when the loaded
core handled most of one device's interrupts during its step (at least 1,000 a second and more than half of them), the
report shows "Interrupts: core 3 also handled most of the NVMe interrupts during this test (41,000) - results on this core
can be a little lower" under that core, and the Checks tab adds it at the end of the core's **Details**. Its clock and
verdict may then read a little low: run the check again with the PC idle (for an NVMe drive that is the only cure: the
kernel fixes its queues to the cores), or, for other devices, spread their interrupts over the cores (irqbalance, or
`/proc/irq/N/smp_affinity_list` as root - see the Core Cycler's interrupt note in [9.24](#924-core-cycler)). It never
changes the result, its colour or the exit status. Boost by core count and Efficiency load several cores at once and get
no note. **Efficiency** shows **vs last** and **vs best** on its **Work per joule** row
([9.10.1](#9101-compared-with-your-last-and-best-run-43)); the old line "Compared with the run before" is gone (the
window's own **Compare with** stays).

Nothing is green unless the result is measured, complete and clean with machine checks watched (only a "no stretching seen" row can
be). A wrong result or a machine-check error is red; a stopped run, a step that did not run, a missing reading or machine checks that
were not watched are orange, with the reason.

#### 9.27.4 Limits

**In plain words:** this tab shows the CPU's limits and lets you change some of them for a while. Every change is live: SRS's
GPU service makes it, and the old value comes back when you press **Back to BIOS values**, close the window, quit SRS, or the PC
restarts. Nothing is saved in the BIOS. "Your BIOS keeps the permanent values."

**The session bar** (at the top of Limits, Curve Optimizer and Profiles) says what SRS has changed now:

- "Live changes: none (BIOS values in use)": nothing is changed.
- "Live changes since 10:02: PPT 120 W, boost off" and **Back to BIOS values**: SRS's changes. The button is never greyed while
  this window holds the changes. It puts every changed value back to its start value. With a limit changed this can take up to a
  minute and a half: SRS reads each limit back from the CPU, and the CPU's table is read at most once a second, so each limit
  takes about 2 seconds.
- "Changed since SRS set it: ..." (yellow): another program, or a sleep, changed a value SRS had set. SRS only shows it.
- "Live changes: held by another SRS window or command": another SRS window or `sysreport-search cpu-tune` holds them. End them there.
- After a crash or a power cut while SRS had changed something, a red banner says what: "The PC went down while SRS had set: core 3
  CO -28, PPT 120 W, boost off. After a restart the BIOS values are back." **Dismiss** hides it. SRS's service writes the same sentence
  to the system log, so **Problems and errors** shows it too.

**PBO limits (live; gone after a restart).** One row each for **Package power (PPT)**, **Current, sustained (TDC)**, **Current, peak
(EDC)** and **Temperature limit (Tctl)** (the Monitor's "THM"). The columns are **Start (BIOS)** (the value before SRS changed anything),
**Now** (read from the PM table) and **Set to** (the number you want). After each row is its range, for example "(40 .. 1000)". The range
comes from SRS's service, never from the window. Tctl can only go lower than its start value: SRS reads no fused maximum on this CPU.
Press **Apply limits**. SRS reads all four limits back after each one it sets. A difference in any of them, also one the firmware
made (it clamped a value), is a safety stop: every start value goes back at once.

**Raising a limit above its start value.** Lowering a limit never asks. Setting PPT, TDC or EDC **above** its start value (the value
the CPU had when the session began, normally the BIOS value) is allowed, but SRS asks first: "Raise a limit above its start value?"
names each one, for example "This sets PPT from 88 W (its start value) to 120 W". **Raise it** sends it; **Do not raise** sends
nothing. A profile that raises limits asks once, before its first step. On the command line the same warning is shown; type CARRY ON
in a terminal, or pass `--allow-raise` in a script.

**If a limit still holds the last session's value.** After a restart that does not reset the CPU (kexec, or a warm reboot where the
limits stayed as SRS set them) the CPU may still hold SRS's test values. SRS then asks first: the limits are not changed until you
restart the PC, or answer **keep the values the CPU has now as the start values**. That answer is the limits' own: the answers to the
CO and boost questions never accept the limits. Curve Optimizer and boost stay usable meanwhile.

**Boost & power plan.** **Boost** on or off, the **EPP** (energy preference) and the **Highest clock** of all cores (in the kernel's MHz,
with the real MHz at your base clock next to it), or of one core with **Edit...**. Press **Apply**. With the `performance` governor the
EPP list is greyed: that governor holds EPP at "performance".

**Shown only (SRS does not change these).** Boost override (Fmax) and the PBO scalar. This CPU's PM table has no field SRS reads for them,
so both say "not read". AMD is expected to lock the boost clock on X3D CPUs; SRS never raises it.

**The first Apply.** SRS asks before anything changes:

1. The CPU agreement, once (tick the box and type I ACCEPT). Then the administrator step, once for this PC: the system asks for the
   administrator password and runs `srs-burnerd --setup --accept-cpu-agreement=2`. It switches nothing off.
2. A warning for each program that could clash: another SMU program (such as ZenTune), a program that changes the kernel's power
   settings (such as power-profiles-daemon), and CoolerControl when you raise a limit. Each offers **Stop it myself first** (nothing
   changes) or **Carry on anyway** (your choice is shown in the bar and said when the changes end). Beside another SMU program a
   limit change can restart the PC at once, so SRS asks again before every limit change.
3. If another program's benchmark is running, SRS asks "... is running. Change CPU settings anyway?".
4. After a machine-check error SRS waits 15 seconds: Apply is greyed with "A machine-check error was seen at 10:42:07: waiting 15 s".
   This also counts an error from just before you opened the window. The wait needs a kernel log SRS can read. When it cannot be read
   (for example `kernel.dmesg_restrict=1`), SRS says "unknown" and you decide; it never counts that as quiet. The wait runs in the
   window (or the command), not in the service.

**When Apply is greyed** a line under it says why: SRS's GPU service is not running or is an older one, this CPU is read-only for SRS,
the administrator's acceptance is missing and pkexec is not installed, another SRS load is running ("Change CPU settings between tests"),
or another SRS window or command holds live changes. Back to BIOS values is never greyed for your own changes.

**A request that stopped halfway.** When SRS applied part of a request (for example PPT, then the service refused TDC), it says what
was applied and "Nothing more was sent". What was applied goes back with everything else.

**If SRS stops answering.** The window tells SRS's service every 5 seconds that it is still there. If the window hangs or is killed, the
service puts the start values back by itself within about 20 seconds. SIGTERM, SIGHUP and SIGINT end the changes first.

**If SRS's service is stopped.** A plain stop of the service (`systemctl stop srs-burnerd.service`) writes nothing to the CPU: the
session's record stays. The next start of the service in the same boot (the socket starts it again at SRS's next request) picks the
session up and, as nobody answers for it any more, puts the start values back within about 20 seconds. If the service is stopped and
never started again before the PC restarts, the values stay as SRS set them until that restart. Removing SRS, or
`pkexec /usr/lib/srs/srs-burnerd --remove`, is different: it puts an open session's start values back first (no new try after 30 s; one under way finishes, so it can take about a minute)
and only warns "restart the PC" if that does not succeed.

**Quitting while values are being put back.** When SRS quits, or the window closes, while changes are in place, the start values go back first. After a PBO limit change this can take a few minutes, because each limit is checked after it is written. If it takes longer than a moment, a small window "Putting the start values back..." shows how long SRS has been waiting, and SRS closes by itself when the service has confirmed the values. Wait for it. If SRS is closed by force instead, the service still puts the values back on its own, within about 20 seconds.

#### 9.27.5 Curve Optimizer

**In plain words:** this tab shows each core's Curve Optimizer (CO) value and lets you change it for a while, the same live way as the
Limits tab (9.27.4): the start values come back with **Back to BIOS values**, when the window closes, when SRS quits, or after a restart.
**Check this CO** then tests the values in use with two CPU loads. It changes nothing.

**What it shows.** At the top, the CO of every core as read from the CPU by SRS's GPU service (the same read as the Per core tab and the
Core Cycler, [9.24](#924-core-cycler)), in a background thread when the window opens and at most once a minute after that; the window
never waits for it ("CO: reading..." until it answers). A CO that cannot be read says why ("CO: needs the ryzen_smu driver", another SMU
program running) and shows no number. **Open CO Search** appears only when this SRS has the CO search; it takes you to its tab on
Benchmarks & Stress. The search has no second copy here.

**Set the CO by hand (live; gone after a restart).** One row per core:

- **Start (BIOS)**: the value before SRS changed anything.
- **Now**: the value in use (what SRS set, or the start value).
- **Set to**: the value you want. It runs from the session floor to 0. The floor is the lowest the administrator allows (-30 unless
  `/etc/srs-burner/cpu.conf` says otherwise); SRS's service says it. Below it the cell says "lowest -30 (the administrator's limit)".
- A value above 0 is refused in the cell: "SRS never sets a CO above 0". The one exception is the core's own start value, which the
  cell always takes (even below the floor): that is the core's way back. A core that starts above 0 is never written at all.
- **Check**: the cores Check this CO tests. At first these are the cores SRS changed.

Before a session the values come from the same CO read. While another SMU program (such as ZenTune) runs, SRS does not read the CO on its
own, as on the Per core tab: the table then stays empty (or keeps the last values) and the line under it says so.

Press **Apply**. Only the cores whose value changes are sent, and those moving toward 0 go first. A refused cell sends nothing and the
line under the table says which core and why. The first Apply asks the same questions as on the Limits tab (the CPU agreement, the
administrator step, another SMU program, another program's benchmark, the machine-check wait). The session bar then says, for example,
"Live changes since 10:02: core 3 CO -12".

**When the table is greyed** the line under it says why, in the same words as the Limits tab: SRS's GPU service is missing or older,
this CPU is read-only for SRS, another SRS load runs (for example "Change CPU settings between tests: a CO search is running ..."), or
another window or command holds live changes. Back to BIOS values is never greyed for your own changes.

**Check this CO.** It runs, on the ticked cores and the values in use now:

1. the **Clock stretch** check of the Checks tab (9.27.3), 10 s a core;
2. then the **Core Cycler's Standard** set (9.24), about 6 minutes a core.

SRS asks first and says how long it takes. SRS starts the two checks itself, from this page (4.0), not through the Start buttons of the Checks tab or the Core Cycler tab. So
the results are kept on this page, not on those tabs. Quitting SRS from its main window during the run does not
ask: the run is stopped and its record says "stopped". Like every stress test, it needs the load test terms agreed (Options > Load test terms...);
without them it shows the terms and starts nothing. It writes no CPU setting, and a live session stays open the whole time (its "still
here" message keeps going). The Core Cycler part starts the moment the clock stretch part ends, so another load cannot slip in between.
If the clock stretch part finds a wrong result or a machine-check error, the run ends there: this CO is not stable, and the Core Cycler
part does not start. While it runs:

- **Apply** is greyed on every tab that changes CPU settings (Limits and Curve Optimizer), and during the first part the Checks tab shows
  its check running;
- other SRS loads see it and wait (for example, Stress & Burnin's Start is greyed and names it);
- another program's benchmark is a question ("... Start the check anyway?"), never a refusal;
- **Stop check** ends it;
- closing the window during the Core Cycler part asks **Stop it** or **Keep running** (the Checks tab asks during its own part);
- closing the window, quitting SRS, SIGTERM, SIGHUP and SIGINT stop it, and its record says "stopped". Then the start values come back.
- **Back to BIOS values** stops it too: the values it was testing are going.

SRS holds the benchmark lock for the whole run, so no other SRS load can start in between.

**The result** is on the page, verdict first, one line per core, and under it what each test found:

```
Core 7: PASSED - no errors on this core in either test.
 - Clock stretch check (10 s): the core ran at full speed (5149 MHz asked, 5107 MHz worked); no machine checks.
 - Core Cycler, Standard set (6 min): no errors, no machine checks, highest 65 °C.
 This check did not change your CO values.
```

- **PASSED**: neither test found an error. "PASSED, with a note" adds that the clock stretch check saw the core run below the clock it
  asked for (clock stretching), a sign its CO may be a little too low. A **Note:** line under a pass says what makes it less certain:
  clock stretching could not be measured on this CPU, machine-check errors could not be checked or could not be tied to a core, or the
  wait for errors the kernel reports late was cut short.
- **FAILED**: which test found what, and after how long, for example "the Core Cycler reported: wrong result in its AVX2 load after 42 s". Cores that share a verdict are on one line ("Cores 1-7: NOT FINISHED - ...").
  What to do: raise this core's CO by 1 or 2 steps toward 0 and check again.
- **STOPPED**: the run was stopped (Stop check, Back to BIOS values, the window closed, SRS quit) before the core had its result.
- **NOT FINISHED**: the clock stretch check found no error, but the Core Cycler part was not run (the reason is given, for example
  another load you chose not to run it beside).

If your CPU values changed while the check ran (a change, Back to BIOS values, or the session ended), a note under the result says so:
the result may not be for the values you set. Check this CO is greyed, with the reason, while another load that a CPU check cannot run beside is going (a CO
search, Memory Test, the Core Cycler ...). It does not start beside a benchmark that runs in this SRS window.

#### 9.27.6 Profiles

**In plain words:** a profile is a named set of CPU values kept in a file: the Curve Optimizer per core, the four limits, boost, the
energy preference (EPP) and the highest clocks. Saving one changes nothing on the CPU. **Profiles are applied only when you press
Apply. Nothing is applied at start-up; to have these values at every start, type them into the BIOS.** An applied profile is live, like every other
change on these tabs: it goes when you press **Back to BIOS values**, close the window, quit SRS or restart the PC.

**Values in effect now** (at the top) is read when the window opens and kept current: the Curve Optimizer per core, the four limits,
boost and the EPP. Below it is the list of saved profiles. Each line says "fits this CPU" or "NOT for this CPU: ..." and when it was
saved. The files are in `~/.config/srs/cpu-profiles/`, the same ones `sysreport-search cpu-tune profile` uses.

| Button | What it does |
|---|---|
| **Save current...** | Saves the values in effect now (with this window's live changes) under a new name. Only a file is written. |
| **Save BIOS values...** | Saves the start values: those of the live session, or, with no live change, the values now. A CO above 0 is saved as "not set", with a note in the file and on the page: SRS never sets a CO above 0. Greyed while another SRS window or command holds live changes, and after the PC went down while SRS had values set (the values now may still be test values). Both Save buttons are greyed while a change is being applied. |
| **Show / compare** | Shows the profile against the BIOS values and the values now (Setting, Profile, BIOS, Now: the same table as `cpu-tune profile compare`), then the steps Apply would run, in order. Nothing is sent. |
| **Apply** | Shows the comparison and the steps first. Then it asks the same questions as a manual Apply (9.27.4) and sends one step at a time. A profile that raises a limit above its start value asks once, before the first step. Each step is read back. CoolerControl is asked about once per Apply; another SMU program is asked about before every limit change. If the steps are no longer the ones you confirmed (a value changed in between), nothing is sent and the page says "The plan changed since you confirmed it - check it again". |
| **Rename...**, **Delete...** | Change the file only. |
| **Load into the tables** | Puts the profile's values into the **Set to** cells of the Limits and Curve Optimizer tabs. Nothing is sent: check them there and press that tab's Apply. A value that does not fit a cell is named. |

**The order of the steps.** Apply runs the safe steps first:

1. CO values that move toward 0;
2. limits that go down;
3. CO values that move away from 0;
4. limits that go up;
5. boost, then the EPP, then the highest clocks.

A value that is already set gives no step. Back to BIOS values has its own order (9.27.4).

**When a step is refused**, Apply stops there. The note names the step, for example "Profile "fast", step 4 of 4 (EPP power) was
refused: ...". The steps before it stay live and the session stays open; the note says which were applied and "Nothing more was
sent". Back to BIOS values puts everything back. A safety stop of SRS's service puts the start values back by itself.

**When Apply is greyed** a line says why:

- the profile was made on another CPU ("made on another CPU (AMD Ryzen 9 7950X ..., 16 cores)");
- a value is outside the range SRS's service allows. Tctl can only go lower than its start value;
- the limits cannot be read or changed now;
- one of the reasons of 9.27.4 (another SRS load, another window's live changes, the machine-check wait ...).

Show / compare and Load into the tables still work then. When the EPP cannot be changed now (for example under the `performance`
governor), Apply is not greyed, but the page says that Apply will stop at that step.

#### 9.27.7 Expert report items

**In plain words.** Five report items hold the detail behind the window. They are ordinary items (find them with the search box,
or on their page); the window has no item of its own. All of them only read. Their full text is in the Section Reference
([processors.md](SECTIONS/processors.md), [machine.md](SECTIONS/machine.md)).

| Item | What it shows | Where it reads from |
|---|---|---|
| **CPU Monitor** (`cpu-monitor`) | What holds the CPU back, the base clock, each core's clock, voltage, temperature and rank | The SMU's PM table (as you; through SRS's GPU service when your user cannot read it), cpufreq, k10temp |
| **Machine Checks** (`machine-checks`) | Machine-check reports since boot, per core, bank and kind | The kernel log, as you (when it has wrapped, also the systemd journal's copy, 4.0.1) |
| **MSR Viewer** (`msr-view`) | The CPU's named model-specific registers (MSRs), on every CPU, decoded | SRS's GPU service, on request only |
| **UMC Registers** (`umc-regs`) | Every named memory-controller (UMC) register of each memory channel, raw, with its field names | SRS's GPU service |
| **EC Registers (live)** (`ec-live`) | The embedded controller's 256 registers as a 16 x 16 grid, with the ones that changed since the last Refresh marked | SRS's GPU service, through the kernel's `ec_sys` module |

- **UMC Registers.** Only registers with a public name are read (57 on Ryzen 7000 / 9000 desktop), at most once a second per
  channel for the whole PC, each twice; a value that changes while it is read is marked, never shown as a number. SRS names a
  channel, never an address. It shares the memory controller's door with `srs-root`: if `srs-root` is reading, the page says
  "srs-root is reading the memory controller; try again in a few seconds".
- **MSR Viewer.** SRS's own list of 35 named registers, never a register that holds a kernel or a physical address. Each MSR
  is read at most once a second per user. It needs the `msr` driver and systemd 253 or newer (systemd opens each CPU's MSR file
  read-only and hands it to the service, so the service never holds the power to write one); where that is not possible the page says why
  and shows the list from the last **Run as root**.
- **EC Registers (live).** The EC is read through the kernel's `ec_sys` module. SRS loads it only when you ask (the page names the
  command, `pkexec srs-root --ec-sys load`), always read only (`write_support=0`), and when SRS quits and its own marker says it
  loaded the module, it asks "Unload the EC reader (ec_sys) that SRS loaded?" Yes runs `pkexec srs-root --ec-sys unload`
  (SRS waits at most 120 seconds for the password, then stops that one process and quits); No leaves it loaded. A module you
  loaded yourself is never offered for unloading, and a module loaded again by another program since is left alone. If `ec_sys`
  was loaded with writing allowed by someone else, the page warns and still only reads.

**What SRS never does here.**
- It writes no CPU, memory-controller or EC setting. The only thing it writes to the driver is the 4-byte "select" that says which
  register to read; an 8-byte write (a real write) has no code path.
- It never switches the EC's register bank (register 0xFF is shown as "bank register: SRS only reads it").
- It never reads the RAPL energy registers (0xC0010299 - 0xC001029B). A 2020 attack called PLATYPUS read energy counters
  quickly enough to learn secrets, so SRS offers none of them and reads the PM table at most once a second per user. That is across all of SRS's programs: the CPU
  Tuning window, `cpu monitor`, the reports and the CPU checks of one user share one real read a second through a small private
  file in `$XDG_RUNTIME_DIR/srs` (a second program within the second gets the first one's copy, with its age). If that folder cannot
  be used, each program keeps the rule alone and never reads faster; `SRS_DEBUG_PM=1` says so. SRS cannot stop another program that
  reads the world-readable `pm_table` itself.
- It never shows a reading it did not make as 0 or as clean: "not read" and "not checked" say why and how to fix it.
- Nothing is sent anywhere.

*For developers.* Other SRS pages join the CPU Tuning window through the `ctw_install_pages` build hook (the window calls it once
per window build, after the six tabs exist; `ctw_tab_box` gives a page its tab, and `ctw_ro_hide` hides the read-only rows a page
replaces).

#### 9.27.8 The CPU agreement and limits

**In plain words.** The Limits, Curve Optimizer and Profiles tabs, the command `sysreport-search cpu-tune` and the CO Search
([9.25](#925-co-search)) change the CPU through one door: SRS's GPU service, `srs-burnerd`. This section says in one place what you agree
to, which bounds apply, what SRS watches and what it never does. (4.0)

**The parts, one line each.**

- **Limits** ([9.27.4](#9274-limits)): PPT, TDC, EDC and Tctl, live, each one read back.
- **Boost & power plan** (9.27.4): boost on or off, the energy preference (EPP) and the highest clock, live.
- **Curve Optimizer by hand** ([9.27.5](#9275-curve-optimizer)): a core's CO, live, never above 0.
- **Check this CO** (9.27.5): a clock-stretch check, then the Core Cycler's Standard set, on the values in use. It writes nothing.
- **Profiles** ([9.27.6](#9276-profiles)): a saved set of all of these, applied only when you press Apply.

**What is live and what is never kept.** Every change is live and belongs to one session. The start values come back when you press
**Back to BIOS values**, close the window, quit SRS, the command ends (Ctrl+C or `--for`), SIGTERM, SIGHUP or SIGINT arrives, SRS stops
answering for about 20 seconds, the service makes a safety stop, or the PC restarts. There is no "keep" choice anywhere. Nothing is applied
at start-up: SRS installs no boot unit, timer or autostart for it. For values every start, type them into the BIOS. The values come back in
this order: the Curve Optimizer first, then the limits, then the clocks (highest clock, EPP, boost), so the undervolt is undone while the
CPU is still held back. A restart that does not reset the CPU (kexec, a warm reboot) can leave SRS's limits or CO in place; SRS then asks
before the next session, once for each of the CO, the boost settings and the limits, and each answer covers only its own part.

**The CPU agreement, version 2.** Before the first change SRS shows the agreement (tick the box and type **I ACCEPT**), and an administrator
accepts it once for the service: `pkexec /usr/lib/srs/srs-burnerd --setup --accept-cpu-agreement=2` (the window does it for you after an **Administrator
step** dialog; `srs-burnerd --cpu-agreement-version` prints the number). Accepting switches nothing off. Version 2 widens the text of version 1
(the CO Search) to manual CO values, the four limits, boost, EPP, the highest clock and profiles. It says that lower limits slow the CPU, that
higher ones make more heat, that SRS never raises a voltage, a boost clock or the scalar, that everything is back after a restart, that a
profile is applied only when you press Apply, and what was tested: on one PC (a Ryzen 7 7800X3D) the Curve Optimizer, lowering the
limits, boost and the highest clock, and applying a profile from the command line; the energy preference, raising a limit and the
window's Profiles tab only on made-up hardware (the details are under **Tested on one PC** below). **An acceptance of version 1 unlocks no change at all**, the
CO Search included: you and the administrator accept the new text once. The administrator's acceptance lives in
`/etc/srs-burner/cpu.conf`, a file of its own, so SRS 3.2.0 keeps trusting its older files. The command line shows and accepts it with
`sysreport-search cpu-tune agree` (the same agreement as `co-search agree`). The agreement's text is long: on a screen too low for all
of it (often a 1080-pixel one, depending on the font) the text scrolls, with a scroll bar, the mouse wheel or Page Up / Page Down, and the
tick box, the I ACCEPT field and the buttons stay below it, always in view (4.0.1; in 4.0.0 the window could be taller than the screen).

**The bounds.** Every value is checked by the service, never only by the window.

- The service's maximums are in `cpu.conf`: PPT 1000 W, TDC 500 A, EDC 500 A by default (`srs-burnerd --set-limit cpu-ppt-max=W`, `cpu-tdc-max=A`,
  `cpu-edc-max=A`); a lower maximum needs nothing, a higher one (only TDC and EDC can go there) needs `--i-accept-the-risk`.
  `srs-burnerd --limits` lists them. The lowest values are fixed in the program: 40 W, 30 A, 40 A, 60 C.
- **Lowering from the start value is always allowed.** PPT, TDC and EDC may go up to the maximum or up to their start value, whichever is
  higher. So with the BIOS limits set to "Motherboard" (1000 W, 1000 A, 1000 A) you can still lower TDC to 700 A although the maximum is 500 A.
- **Tctl only goes lower than its start value** (the CPU's temperature limit at the start of the session), never above it. SRS reads no fused
  maximum (Tjmax) on this CPU, so it has nothing higher to trust. A limit's own start value is always allowed: that is its way back.
- The CO runs from the session floor (-30 unless the administrator sets another, `--set-limit cpu-co-floor=N`, -50 to 0) up to 0. **A
  positive CO is never sent.** A core whose own start value is positive just keeps it: it is not written at all.
- A highest clock stays between the core's lowest clock and the top in effect; only its start value may be set outside them.
- Only the CPU the CO Search also writes gets any change: Zen 4 desktop Ryzen 7000 (Raphael) with one CCD and all 8 cores. Everything else
  shows the reason and stays read only.

**The warnings and choices.** SRS warns and lets you decide. What it refuses: a CPU that is not the tested one, a missing agreement, a value outside the bounds below, a change while another SRS load runs (greyed in the window, with the reason; asked when another process holds the benchmark lock, where Yes goes on and No changes nothing; refused on the command line, or asked at a terminal), and anything that could not be put back. Another program that sends SMU
commands (ZenTune, ZenSMU, RyzenAdj): for a limit change the warning says "a limit change while it runs can restart the PC at once", and
it is asked again before every limit change. A program that changes the kernel's power settings (power-profiles-daemon, tuned, TLP, archmode's background loops `scaling`, `automode` and `charger` (4.3); `archmode status` run by hand is not named).
CoolerControl, when you raise a limit. Another program's benchmark. A machine-check error just before (the 15-second wait). Each
choice is shown in the session bar and written in the report. **Stop it myself first** changes nothing; **Carry on anyway** carries on for
the programs the warning named only.

**Drift.** When another program or a sleep changes a value SRS set, the session bar turns yellow ("Changed since SRS set it: ...") and the
command names it. SRS only shows it: it never writes the value back during the session. Ending the session still puts the start values back.

**The crash banner.** If the PC went down while SRS had changed something, a red banner says what, and the BIOS values are back. The service
writes the same sentence to the system log, so Problems and errors shows it.

**"Shown only" and why.** The boost override (Fmax) and the PBO scalar are listed so you can see them, and they say "not read". This CPU's
PM table has no field SRS reads for them, and SRS has no message that sets them and never sends one. AMD is expected to lock the boost clock on
X3D CPUs.

**What SRS never does here (the NEVER list).** No all-core CO. No scalar, boost-override, overclock-mode, frequency or voltage message.
No SMU "get" message: the limits are read from the PM table. Nothing on the MP1 or HSMP mailboxes. No positive CO. No Tctl above its start
value. No write to a CPU register (MSR). No fan write. No boot-time apply. The tests check these on made-up hardware and in the source.

**Tested on one PC.** SRS's CPU writes were built and tested on made-up hardware, then checked on one real PC (a Ryzen 7 7800X3D, BIOS
limits at "Motherboard"), each step read back and every start value back at the end of its session:

- **Curve Optimizer by hand:** `cpu-tune check-write co 7` moved core 7 from -25 to -24 and back, only core 7 moved, no machine-check
  error; several cores set at once on the Curve Optimizer tab were held by the session and put back at its end.
- **Limits:** `cpu-tune check-write limits` lowered PPT from 1000 to 990 W, TDC and EDC from 1000 to 995 A and Tctl from 89 to 88 C, one
  at a time, read back on all four each time, then all back to the BIOS values; no machine-check error. Reading the limits from the PM
  table was checked too.
- **Boost and the highest clock:** boost off and on again; core 7's highest clock from 5053 to 4953 MHz and back.
- **Profiles:** `cpu-tune profile save`, `compare` and `apply --for 1` with a one-step plan (PPT 990 W).
- **Check this CO:** core 7 in the window passed; the same two checks from the command line on cores 1, 4 and 5 passed.
- **The CO Search:** its first CO write step (one core, one step toward 0 and back) and searches started and ended; a full search of all
  cores to a result has not run there.

**Not checked on a real CPU** (made-up hardware only): the energy preference (EPP; the `performance` governor locks it on that PC),
raising a limit, the Profiles tab's buttons and **Back to BIOS values** in the window, and the returns that run without a normal end -
after a hung window (no heartbeat for 20 s), after the service is stopped, at `srs-burnerd --remove`, after a crash or restart in the
middle of a session, and after a kexec. Another CPU, a board or a firmware may behave differently, which is why every write is read back
and a difference puts the start values back.

**Words.** PPT, TDC, EDC, Tctl, Tjmax, EPP, boost, highest clock, start values, drift and CPU profile are in the [glossary](GLOSSARY.md).

## 10. Options

**Menu -> Options** (in the main window's menu, the classic Menu and the tray's SRS Menu). All are
saved in `~/.config/srs/SRSDEF.ini` and apply at once to every open window.

| Option | What it does | Default |
|---|---|---|
| **Theme -> Light (SIV classic)** | SIV's light look and colours. | classic view |
| **Theme -> Dark** | Dark panels, SIV's colours brightened so they stay readable, dark graphs. | |
| **Theme -> Follow desktop** | Uses your desktop's light/dark setting (via xdg-desktop-portal, set by KDE Plasma and GNOME) and switches live when you change it. Without a portal, it reads `GTK_THEME` or `~/.config/gtk-3.0/settings.ini`. | main window |
| **Text size** (2.7) | Makes all of SRS's text larger or smaller - the reports, buttons, menus and headings, in the main window, the classic view and the tool windows - from 50 % to 300 %. The columns of the reports grow with the text, so tables stay lined up. Only SRS changes; the desktop and other programs keep their size. Keys: **Ctrl + Plus** (or Ctrl + =, or + on the number pad) larger, **Ctrl + Minus** smaller, **Ctrl + 0** back to 100 %. Mouse: hold **Ctrl** (either one) and turn the **wheel forward** (away from you) for larger, **back** for smaller - one notch, one step; the page under the mouse does not scroll meanwhile. A question box that is open at the time (for example Start now?) does not take these keys; close it first. Icons keep their size, and a window does not grow by itself: make it bigger, or scroll, when the text no longer fits. | 100 % |
| **Update interval** | How often live panels refresh: **Default** (each panel's own rate; the classic main window every 2 s; the Overview checks and the key-fact tiles always every 3 s), 0.5, 1, 2, 3, 5 or 10 seconds, or **Paused** (press F5 to refresh by hand). Stress & Burnin always updates every second. | Default |
| **System tray icon** | Show the tray icon. | on |
| **Close button hides to tray** | Closing the main window hides it instead of exiting. The first time, a notice says SRS is still running in the tray and how to quit (right-click the tray icon > Quit SRS, or Menu > Quit / Ctrl+Q), with **Don't show this again**. | off |
| **Minimize hides to tray (X11 / XWayland)** | Minimising hides it to the tray. Native Wayland apps are not told when they are minimised, so this works only on X11 / XWayland. | on |
| **Start hidden in tray** | Start with no window, just the tray icon. | off |
| **Start with the desktop (autostart)** | Writes `~/.config/autostart/srs-gui.desktop`, which runs `srs-gui --gui-tray` at login. Untick to remove it. 4.3: SRS says so when the entry cannot be written or removed (the tick goes back and a box says why); after an update while SRS runs, the entry is written for the new program file at the same path. | off |
| **Refresh root data at boot** | See [5.3](#53-refresh-root-data-at-boot). | off |
| **Check each boot and tell me what changed** (4.3) | Boot Check's login check: writes `~/.config/autostart/srs-boot-check.desktop`, which runs `sysreport-search boot-check --notify` (the sysreport-search of the same install, by its full path) at login and shows at most one notification when something changed since your good settings or the last start-up did not end normally. Untick to remove it. Greyed out inside a Flatpak or Snap sandbox ("needs a session with root data"). Where the boot-time service is not installed (the AppImage), its tooltip says that the BIOS and memory rows are then read only when you use Run as root, once after each start-up. Stored as `Boot Check At Login`. See [6.19](#619-boot-check-what-changed-since-my-good-settings-43). | a new install: on once **Refresh root data at boot** is on (until you set it yourself); after an update from an older SRS: off (the Boot Check page offers **Turn it on** once); otherwise off |
| **Redact identifiers in saved reports and copied text** | Save Report / Save All Items, the **Copy** button and right-click **Copy** / Ctrl+C mask serial numbers, UUIDs, MAC addresses (vendor half kept), boot / machine IDs and the host name - see [17](#17-privacy-before-you-share-a-report). The panels still show everything. On by default since 3.0 (also when an older SRS saved your settings with it off); untick it to save or copy everything. | on |
| **Start in classic view** | Start SRS in the SIV-style main window instead of the window with the sidebar ([6.6](#66-classic-view-the-siv-style-windows)). | off |
| **Sortable tables in the main window** | Click a column heading to sort a table ([6.8](#68-sortable-tables)). Off: tables are plain text as in 2.0. | on |
| **Tab bar** | **One row that scrolls**, **Wrapped rows** or **Side list** ([6.7](#67-arranging-the-tabs-and-lineups)). Main window only, like the next five. | One row |
| **Lineup** | Basic, Enthusiast, Expert or your own; save, export, import ([6.7](#67-arranging-the-tabs-and-lineups)). | Expert |
| **Tabs on each page...** | Per page: the standard tabs, the ticked ones, or every item. | standard |
| **Show every item as a tab (all pages)** | Every item that can show something here gets a tab on its page. | off |
| **Show hidden items** | List the items that cannot show anything on this PC (Windows-only, not present, empty), greyed, in All N items, and do not hide their tabs. | off |
| **Check daily which items have nothing to show** | On: once a day, in the background, SRS reads every item to find the ones with nothing to show on this PC and hides them. Off: only when you choose **Check now**. Windows-only items and hardware that is not present are hidden either way. The network items and Ping are never part of the check. | off |
| **Check now which items have nothing to show** | Does that check once, now, in the background. | |
| **NVIDIA CUDA toolkit for GPU tests...** | What the optional NVIDIA CUDA toolkit is for, whether it (its runtime compiler, NVRTC) is installed, the install command for your Linux, **Install...** and **Ask me again** - see [9.20](#920-the-nvidia-cuda-toolkit-optional). | |
| **Read DIMM voltages from their PMIC chips (SMBus; from the next Run as root)** | Run as root also reads the set voltages of each DDR5 module's power chip for Memory Timings. Asks first; see [5.4](#54-what-srs-root-reads-since-24-and-the-opt-ins) (2.4). | off |
| **Read the embedded controller (expert, read-only; from the next Run as root)** | Run as root also copies the embedded controller's 256 registers (ACPI Embedded Controller item). Asks first; see [5.4](#54-what-srs-root-reads-since-24-and-the-opt-ins) (2.4). | off |
| **Show expert GPU pages in SRS Burner (read only: they just look; asks first)** (3.0) | Adds the second row **Expert pages** to the SRS Burner tab: Power stages (VRM, detection only, with a large warning every time it is opened), Exact clock floor / ceiling and Driver power details, and the menu entry *SRS Burner: Power stages (VRM), expert...*. They only read. Asks first: the GPU tuning agreement again with one more paragraph, and I ACCEPT typed - see [9.23](#923-srs-burner-gpu-tuning), *Expert pages*. Stored as `Expert GPU Pages` | off |
| **Customize Task Manager (Performance tab, tray meters)...** | The **Task Manager Settings**: update speeds of the Performance tab, the tray meters and The Big Top, the first page, CPU units, the live tray meters (off by default), keep running in the tray, start at login and the summon shortcut - see [11.1](#111-live-tray-meters-and-the-task-manager-settings) (2.5). | |
| **Load test terms (warranty)...** | The "use at your own risk" terms of the stress tests and benchmarks: read them again, agree, or withdraw your agreement - see [9.0](#90-use-at-your-own-risk). | |
| **Hide to Tray** | Hide all SRS windows now. | |

Until you pick a Theme, the main window follows the desktop and the classic view starts light.

The tray options are greyed out if the tray library is not installed (the menu then says
"(tray needs libayatana-appindicator)").

## 11. System tray

Like SIV's Icon Tray, SRS can live in the system tray (needs `libayatana-appindicator`; works on
KDE Plasma, XFCE, and GNOME with the AppIndicator extension).

- **Tooltip:** CPU temperature and load, GPU temperature and load, updated every 2 seconds.
- **Middle-click:** show / hide SRS.
- **Tray menu:** Show SRS / Hide to Tray, The Big Top (Task Manager), Sensors, Processors, Stress & Burnin (CPU / GPU)...,
  Benchmark..., Find..., Explain an Error... (3.1, [6.17](#617-problems-and-errors-31)), **SRS Menu** (the full menu), **Quit SRS** (called Exit before 2.5).
  Quit SRS really ends SRS (it asks first while a stress test or benchmark runs). Sensors and
  Processors open their page in the main window (or their panel in the classic view).
- `srs-gui --gui-tray` (or, since 2.5, `srs-gui --tray`) starts hidden in the tray.
- Hide to Tray also hides The Big Top ([6.13](#613-the-big-top-live-pc-and-gpu-activity)); Show
  brings it back.
- Safety: SRS only hides its windows if a way back really exists - its tray icon, or one of the tray
  meters below - so it cannot get lost.

<a id="tray-meters"></a>
### 11.1 Live tray meters and the Task Manager settings

**In plain words:** since 2.5 SRS can put small live meters in the notification area (system tray):
one icon per meter, for example the CPU load, the memory in use or the graphics card's load, redrawn
every second and kept updating while every SRS window is hidden. **They are off by default:**
nothing new appears in your tray until you turn them on.

**Turn them on:**

1. Open the Task Manager settings: **Menu -> Options -> Customize Task Manager (Performance tab, tray
   meters)...**, or **Settings...** on the Big Top's Summary page or in its top row.
2. Under **Notification Area**, tick **Live Telemetry Icons**.
3. Tick the meters you want (at first: **CPU Meter**, **Memory Used** and the first card's GPU
   **Meter**). Each one appears at once; unticking one removes its icon at once.

The settings dialog is called **Task Manager Settings**; its **Guide** button (F1) opens this section.

**The meters:**

| Meter | Shows |
|---|---|
| **CPU Meter** | Total CPU load %. |
| **CPU Cores** | A tiny bar per logical CPU (neighbours are averaged when there are more CPUs than pixels). |
| **CPU History** | The CPU load over the last minute. |
| **CPU Temp** | The CPU temperature. |
| **Memory Used** | Memory in use %. |
| **Meter**, **History**, **Temp**, **VRAM Used** (per graphics card) | The card's busy %, its last minute, its temperature (edge, else junction; the last value is kept for a few samples while the card dozes) and its video memory in use. With two or more cards they read "GPU 1 Meter", "GPU 2 Temp" and so on. Never read from the GRBM counters. |
| **Disk Activity** | The busiest disk's active time %. |
| **Disk Space** | How full the fullest local file system of 2 GiB or more is (not removable media, not read-only mounts), or the mount you pick in **Disk Space Mount** (**The Fullest File System** at first). |
| **Network** | Receive (filled) and send (line) over the last minute. |

**They stay together, in order.** The SRS icons sit side by side in the order of the meter boxes in the
settings (their titles read "SRS 01 CPU Meter", "SRS 02 CPU Cores" ...), and ticking or unticking one
keeps the rest in order. A tray may still put them under its arrow at first: on **Plasma, right-click
the tray arrow > Configure System Tray > Entries** and set the SRS meters to **Always shown** (the
choice sticks, because each meter keeps the same id).

**How they look:** a dark rounded plate with a light rim, so they read on light and dark panels.
Level meters fill from the bottom with the number on top; temperatures are green under 60 °C,
yellow under 80 °C, red above. Colours: CPU blue, memory purple, GPU green, VRAM teal, disk amber,
disk space grey-blue, network blue (receive) and orange (send). Hover over an icon for the exact
values (for example the CPU's user and kernel share, the number of CPUs, the average clock and the
model; a card's busy %, memory, temperatures, power and clocks; each disk; each network adapter).

**Clicking them:**

- **Left click** (or middle click): opens The Big Top on its Performance tab.
- **Right click**: **Open SRS** (the main window), **Settings...**, the list **Notification Area
  Items** (tick = icon shown; unticking the last one while SRS is hidden shows SRS again so it never
  gets lost) and **Quit SRS**.

**The Task Manager Settings dialog:**

| Setting | What it does | Default |
|---|---|---|
| **Performance Update Speed** | How often the Performance tab reads the PC: Every 0.25 s, Every 0.5 s, Every 1 s (Normal), Every 2 s, Every 5 s. Before 2.6.0 the tray meters used it too. | Every 1 s |
| **Big Top Update Speed** | How often The Big Top reads the graphics cards for its GPU and SMI tabs (the same as its **Update:** list). | Every 1 s |
| **Default Start Page** | The page the Performance tab opens on: Summary, Performance, Processes, Startup Apps, Users or Services. | Summary |
| **Per-Core CPU Units (100 % = One Logical CPU)** | On: one fully busy logical CPU is 100 %, so all of them together reach the number of CPUs x 100 %. Off: the whole CPU is 100 %. | off |
| **Live Telemetry Icons** | The meters in the tray (the boxes below it are greyed while it is off). | **off** |
| **Tray Meter Speed** (2.6.0) | How often the tray meters update their icons and tooltips, apart from the Performance tab: the same choices. Slower is lighter on the desktop's tray, most of all with many meters (each one sends a new icon and tooltip every time). While the Performance tab is open SRS reads the PC at the faster of the two speeds; the meters still change only at theirs. The meters also take turns (one after another across the interval), an icon is sent only when its picture changes, and a tooltip change is announced at most every 3 s (or the Tray Meter Speed, if slower); hovering always shows the latest text. | the Performance Update Speed until it is set |
| The meter boxes, **Disk Space Mount** | Which meters, and which file system Disk Space shows. | CPU Meter, Memory Used, GPU Meter |
| **Tray Position** | Where the SRS icons go in the tray: **Normal (With the Hardware Icons)** keeps them with the volume, network and battery icons; **First** puts them in the group the tray sorts first (on Plasma only Notifications stays ahead). The desktop decides the final order: another app in the same group can still sort next to or before SRS. | Normal |
| **Keep Running in the Tray When the Window Is Closed** | The same as Options -> Close button hides to tray. Off: closing the window quits SRS. On: closing hides it; the tray icon's menu has Quit SRS. | off |
| **Start Minimised to the Tray at Login** | The same as Options -> Start with the desktop: `~/.config/autostart/srs-gui.desktop` runs `srs-gui --gui-tray` at login (no second autostart file). | off |
| **Summon Shortcut** | **Bind Global Shortcut...** asks your desktop (through the desktop portal's global shortcuts) to bind a key combination that opens The Big Top's Performance tab; Ctrl+Shift+Esc is suggested. The desktop shows its own dialog, keeps the binding and never takes keys it already uses. **Stop Using the Shortcut** (Alt+H) undoes it. | not bound |

Settings are saved in `~/.config/srs/SRSDEF.ini`, group `[Task Manager]` ([14](#14-settings-and-files)).

**Start with only the tray:** `srs-gui --tray` (the same as `--gui-tray`) starts with no window, just
the tray icons - SRS's own icon and / or the meters.

**What they need and cost.** The meters talk to the tray directly over D-Bus (the StatusNotifierItem
standard), so they need **no** `libayatana-appindicator` (SRS's own tray icon still does). They work
on KDE Plasma; on GNOME with the AppIndicator extension, XFCE, waybar and other trays they should
work but were not tried. One shared reader feeds the Performance tab and the meters, so the PC is
read once per tick, not once per view; the list of processes is only read while the Performance tab
needs it, and the per-process graphics scan is skipped for the meters. Cost on the author's PC: about
1 % of one CPU with eleven meters, measured before that scan was skipped (lower now; not measured
again).

## 12. Keyboard shortcuts

In the main window:

| Keys | Action |
|---|---|
| **Alt+1** ... **Alt+9**, **Alt+0**, **Alt+-**, **Alt+=**, **Alt+Backspace** | Go to page 1 to 13, in sidebar order: Overview (Alt+1) ... Sensors (Alt+8), Power & Cost (Alt+9), USB & PCI devices (Alt+0), Operating system (Alt+-), Benchmarks & Stress (Alt+=), Tools (Alt+Backspace) |
| **Ctrl+F** | Search box ([6.4](#64-search)) |
| **Enter** in the search box | Find the text on the current tab |
| **F3 / Shift+F3** | Next / previous match on the tab |
| **Esc** in the search box | Clear it and the highlights |
| **Ctrl+Shift+F** | Find in System Report |
| **Ctrl+H** | Highlight matches on / off (Find) |
| **Ctrl+L** | Device ID Lookup |
| **Ctrl+D** | ALL Devices tab |
| **Ctrl+S** | Save Report |
| **Ctrl+M** | Open the menu |
| **Ctrl+G** | The Big Top ([6.13](#613-the-big-top-live-pc-and-gpu-activity)) (2.5) |
| **Ctrl+T** | Add a tab to this page (the **+** button) |
| **Ctrl+W** | Close the tab in view (also a middle-click on a tab) |
| **Ctrl+PageUp / Ctrl+PageDown** | Previous / next tab, in every tab-bar layout |
| **Mouse wheel over a side tab list** | Tabs in a side list (Layout: side): the tab above / below, one notch per tab, stopping at the first and last tab (no wrap-around). Over the page itself the wheel scrolls the page; with tabs on top it does not change tabs. It never starts or stops a test: leaving a running tool's tab still asks first (2.3.1) |
| **Up / Down, Home / End** in a tab list or list | GTK's own keys, unchanged: step through the list, first / last. Inside a tool's controls (a spin button, a list box) the arrows change that control, not the tab |
| **Page Up / Page Down** in a tab list | 10 tabs back / on, stopping at the first / last tab (in a list: a page up / down) |
| **Right-click a tab** | Keep, Replace with..., Move, Close, Tabs on this page, Lineup |
| **Click a table heading** | Sort by that column (again: the other way) |
| **F5** | Read the page again |
| **F1** | User guide at the current tab's item (the Overview opens the start) |
| **Shift+F1** | Help item |
| **Ctrl+Q** | Quit (Menu > Quit). It really ends SRS, also with Close to tray on; a stress test or benchmark still running asks first |
| **Ctrl + Plus / Ctrl + Minus / Ctrl + 0** | Larger / smaller text / back to 100 % ([Options -> Text size](#10-options), 2.7). Ctrl + = and the number pad's + / - / 0 work too |
| **Ctrl + mouse wheel** | Wheel forward: larger text, back: smaller (2.7) |
| **Alt + underlined letter** | Press that button |
| **Double-click a PCI or USB ID** | Look it up |

In The Big Top: **Esc** / **Ctrl+W** close, **F1** guide, **Ctrl+P** Pause, **Ctrl+I** side panel,
**Ctrl+1** ... **Ctrl+9** pick a card, **Alt+P / G / S / R / W / N** the tabs; on the Processes page
**Delete** = End Task, **Shift+Delete** = Force Kill, **Shift+F10** or the Menu key = the process
menu ([6.13](#613-the-big-top-live-pc-and-gpu-activity), [6.14.3](#6143-processes)). On the benchmark
pages and Stress & Burnin, **Alt+X** = All Cores (Max) ([9.0](#90-use-at-your-own-risk)).

In the classic view:

| Keys | Action |
|---|---|
| **Ctrl+M** | Open the Menu |
| **Ctrl+F** | Find |
| **Ctrl+L** | Device ID Lookup |
| **Ctrl+D** | ALL Dev (every device) |
| **Ctrl+S** | Save Report |
| **Ctrl+H** | Highlight matches on / off (Find) |
| **F3 / Shift+F3** | Next / previous Find match |
| **F5** | Refresh this panel now |
| **Ctrl + Plus / Ctrl + Minus / Ctrl + 0** | Larger / smaller text / back to 100 % (Options -> Text size, 2.7) |
| **Ctrl + mouse wheel** | Wheel forward: larger text, back: smaller (2.7) |
| **F1** | Open the user guide at this panel's section |
| **Shift+F1** | Help panel |
| **Esc** | Close this panel (not the main window) |
| **Alt + underlined letter** | Press that button |
| **Double-click a PCI or USB ID** | Look it up (USB IDs from USB items, `VID_xxxx PID_xxxx` and HID names such as `0003:046D:C52B.0001` open a USB lookup) |
| **Right-click panel text** | Copy / Select All, plus the SRS Menu |

## 13. Reports and exports

### 13.1 Save Report and Save All Items (SIV-format text)

- **Menu -> Save Report...** (or **Ctrl+S**) saves SIV's default set of items as text.
  Default file name: `srs-report.txt` while **Options -> Redact identifiers in saved reports** is on
  (the default since 3.0), `srs-<hostname>.txt` when you untick it.
- **Menu -> Save All Items...** saves every one of the 573 items. Default name: `srs-report-all.txt`
  (`srs-<hostname>-all.txt` with Redact off). Since 3.1 every item includes **Problems and errors** (`[problems]`): this start-up's warnings and errors from the kernel log and the journal, with their explanations. Redacted like the rest (the default), and in this item also IP addresses and your user name.
  On the author's PC this is about 52,000 lines and takes about 12 seconds.

The same from the command line ([CLI-REFERENCE.md](CLI-REFERENCE.md)):

```
sysreport-search -save                         # default items to the screen
sysreport-search -save=report.txt              # ... to a file
sysreport-search '-save=[cpuid][sensors]'      # chosen items
sysreport-search '-save=[all]=everything.txt'  # every item to a file
sysreport-search '-save=[all]=mine.txt' --no-redact   # every item, identifiers kept
```

Saved reports are redacted by default (3.0): identifiers are masked as in
[17](#17-privacy-before-you-share-a-report). `--no-redact` (or unticking **Options -> Redact**) keeps them.

File layout: a header line with program, version, host, date and the item list (a redacted report has
a second line that says what was removed and how to keep it), then each item starting with a line
`[id]  [category]`. An example, saved by an older version (SRS 2.6.0, before reports were redacted by default):

```
srs-gui - System Report Search V2.6.0 MYPC 2026-10-26 08:18:54  [[cache][sensors]]

[cache]  [hardware]

srs-gui - Cache Levels of CPU-0 on \\MYPC - CachyOS 7.3.0-273-tkg-bore-llvm

Cache                 Size      Ways      Line        Sets       Shared by      CPUs
L1 Data Cache         32K       8         64          64         2              0,8
...
```

Saving a report **never** starts the burner or a benchmark; benchmark items show their last stored
result.

**NVMe power state in the report (4.2.2).** The NVMe items (`[stornvme]` and the Samsung-only `[secnvme]`, Storage) have
a **Power state** row per drive with the same text as the Power Usage page ([6.14.2](#6142-performance)): for example
`Power state  PS3, up to 0.05 W`, `PS4, up to 0.0050 W (sleeping)`, or `n/a (not live (resetting))` for a drive SRS's
GPU service could not read; a note under the list says the watts are the drive's rating, not a measurement. SRS asks the
service once for the whole report (every drive and both items share one answer for 5 seconds) and waits at most 1
second. A drive slower than that shows `n/a (still waiting for the drive's answer)` in that report, and the other
drives keep their rows (the service answers within 0.7 seconds whatever one drive does); the next report shows the slow
drive's late answer once, and after that `n/a (skipped for 10 minutes after a slow answer)`. Without any answer from the
service - none installed, one older than 4.2.2, you are not on its list of users, it is busy, or it does not answer
within 1 second - the rows are left out, as before 4.2.2; no error is shown. The window and `sysreport-search -save` work the same way.

### 13.2 Copy

**Copy** on any window puts its whole text on the clipboard, ready to paste into a forum post or chat.
With **Redact identifiers** on ([17](#17-privacy-before-you-share-a-report)), hexdump lines such as the
System CMOS contents are masked too (2.4).

### 13.3 Full System Report (srs-sysreport)

**In plain words:** one click writes a folder with the output of many standard Linux tools, plus an
`index.html` page that links them, and opens it in your browser. Good for sending to someone who
helps you, and it is what **Find** searches.

Run: the menu entry **SRS Full System Report**, or `srs-sysreport` in a terminal.

- Output folder: `~/sysreports/sysreport-YYYYMMDD-HHMMSS/`.
- Without root: `inxi`, `lscpu`, `cpuid`, `sensors`, `lspci -vvnn`, `lsusb -tv`, GPU (DRM) info,
  `/proc/meminfo`, `lsblk -O`, mounts, kernel and command line, and SRS's own `devices.txt`
  (every PCI/USB device resolved to a name).
- With **one** `pkexec` password prompt: `dmidecode`, `decode-dimms`, `hwinfo --all`, `lshw -html`
  and `smartctl -x` for each NVMe and SATA disk. If you cancel the prompt, or that part does not
  finish, `root-sections-skipped.txt` says that those are skipped or incomplete.
  4.3.3: the part that runs as root collects in a folder of its own and your account unpacks the
  files, so root never writes into your folder.
- Missing tools just leave a short error in that section's file.

### 13.4 Device list

`sysreport-search devices` prints every PCI and USB device in the PC with its ID and resolved name.
See [CLI-REFERENCE.md](CLI-REFERENCE.md).

## 14. Settings and files

| Path | What |
|---|---|
| `~/.config/srs/SRSDEF.ini` | Settings (SRS's version of SIV's SIVDEF file). See below. |
| `~/.config/autostart/srs-gui.desktop` | Only if "Start with the desktop" is on. |
| `~/.config/autostart/srs-boot-check.desktop` | Only if "Check each boot and tell me what changed" is on (4.3): runs Boot Check's login check ([6.19](#619-boot-check-what-changed-since-my-good-settings-43)). |
| `~/.cache/srs/boot-check/`, `~/.local/share/srs/boot-check/`, `~/.config/srs/boot-check.conf` | (4.3) Boot Check: the stored start-ups (the last 30), your good settings, and the page's two notification options ([6.19](#619-boot-check-what-changed-since-my-good-settings-43)). |
| `~/.config/autostart/*.desktop` with `X-SRS-Added` / `X-SRS-Override` | Startup entries you added in Startup Apps (or with the old Startup manager), and your per-user copies that turn a system entry off (same name as the system file) ([6.14.4](#6144-startup-apps)). |
| `~/.config/srs/startup-backup/` | Only if you used SRS 2.2-2.4: what the old Startup manager moved out of the way or changed (`NAME.desktop.YYYYMMDD-HHMMSS`, `NAME.desktop.orig`). Startup Apps' **Restore Removed...** lists these and brings them back as copies; nothing there is deleted. |
| `~/.local/share/srs/autostart-removed/` | Entries removed in **Startup Apps** ([6.14.4](#6144-startup-apps)); **Restore Removed...** brings them back. Up to 2.7 they were in `~/.config/autostart/.srs-trash/`; SRS 3.0 moves them here the first time Startup Apps lists or changes them, and removes the old folder when it is empty. |
| `~/.local/share/srs/autostart-originals/<name>.desktop.srs-bak` | The original of an autostart file of yours, kept once the first time Startup Apps changed it; **Restore Default** puts it back ([6.14.4](#6144-startup-apps)). Up to 2.7 it was `~/.config/autostart/<name>.desktop.srs-bak`; SRS 3.0 moves it here the first time Startup Apps lists or changes the entries (a copy that cannot be moved - its name is already taken here, or the autostart folder is a symbolic link - stays there and is still used). |
| `~/.config/irremote/remotes.json`, `remotes.json.before-srs` | IR Blaster's codes, shared with the IR Remote app, and the one-time copy of that file from before SRS first changed it ([6.15](#615-ir-blaster)) (2.5). |
| `~/.local/state/srs/autostart-undo.log` | Startup Apps' Undo history (the last 50 changes; it survives a restart). |
| `~/.local/state/srs/burner-runs/` | **Find a safe undervolt**, **Find a safe overclock**, **Find best efficiency**, **Find best VRAM speed** (3.0, [9.23](#923-srs-burner-gpu-tuning)): each search's run record (`RUN.json`, every step), its event log (`RUN.jsonl`) and GPU Burnin's messages (`RUN.log`); while an overclock search waits at the suggested cap, `RUN.pause`, and the answer `RUN.answer` (a confirmation) or `RUN.decline` (a decline). Leftover pause and answer files are removed at the next search's start. `burner history` lists them. |
| `~/.local/state/srs/burner-step-*.json`, `burner-crash-undervolt-*.json`, `burner-crash-overclock-*.json`, `burner-crash-efficiency-*.json`, `burner-crash-vram-*.json` | The marker written before every step, and each search's own note of a step that never finished (one per card and search). **Forget this step...** / `burner search forget-crash` removes the note. |
| `~/.local/state/srs/burner-search.lock` | The lock that lets only one search run at a time. |
| `~/.local/share/srs/burner-results/` | The result records of searches that found a suggestion (the card, the value, whether and how it was checked); **Import a search result...** makes a profile of one. |
| `~/.config/srs/gpu-profiles/` | SRS Burner's **profiles** (3.0, [9.23](#923-srs-burner-gpu-tuning)): one `NAME.json` each (0600, folder 0700). |
| `~/.local/share/srs/lact-export/` | Files written by **Save for LACT...**: a LACT profile each, for you to add to LACT yourself. LACT's own file is never written. |
| `~/.local/share/srs/burner-samples/` | The sample sets kept with **Keep these samples as...** in the SRS Burner tab's chart (3.0): one `NAME.csv` each, new files only. A CSV made with **Export CSV...** goes where you choose. |
| `~/.config/autostart/srs-burner-startup.desktop` | Only while a **start-up profile** is chosen: asks SRS's GPU service after login to apply it (once per boot). Removed by Stop using at start-up. |
| `/var/lib/srs-burnerd/boot-profile`, `/var/lib/srs-burnerd/tuned`, `/var/lib/srs-burnerd/applied-card`, `/var/lib/srs-burnerd/fan-staged`, `/var/lib/srs-burnerd/fan-own` | Kept by SRS's GPU service (root's only): the start-up profile, the note that SRS changed a card in this boot (with the clean stop at shutdown) for its unclean-shutdown guard, the card a start-up apply wrote to in this start of the PC (dropped at the next start), the cards marked `fan-staged` in this boot, and each card's own fan curve as it showed right after *Fans back to automatic*. `srs-burnerd --remove` (also run when the package is removed) deletes the start-up profile, the note `tuned` and an open tuning session's record `session`; the two fan records stay (they only make SRS more careful) until the folder is deleted ([19](#19-uninstall)). |
| `/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf` | Only on a PC with an NVIDIA card (3.0, untested on real cards): the GPU service unit's NVIDIA *drop-in*. It gives the service the NVIDIA device files, and a `CAP_SYS_ADMIN` line only once the GPU tuning agreement is accepted (the unit holds that capability anyway since 4.2.2) ([9.23](#923-srs-burner-gpu-tuning), *NVIDIA cards*). Written by `srs-burnerd --setup`; removed by `srs-burnerd --remove` and by removing the package. |
| `/var/lib/srs-burnerd/nv-lock-PCI` | Kept by SRS's GPU service (root's only): the core clock lock it set on an NVIDIA card in this start of the PC (NVML cannot read a lock back). Written before the lock is set; dropped when the lock is removed and at the next start of the PC. |
| `~/.config/plasma-workspace/env/disabled/`, `~/.config/autostart-scripts/disabled/` | Plasma login scripts and autostart scripts turned off in Startup Apps (moved, never deleted). |
| `~/.config/srs/lineups/*.srslineup` | Your own tab lineups ([6.7](#67-arranging-the-tabs-and-lineups)), the same format as Export lineup. |
| `~/.cache/srs/empty-items.txt` | The items that had nothing to show on this PC at the last check (hidden from the tabs and lists). Made only by Options -> **Check now** or **Check daily** ([10](#10-options)); delete it to show those items again. |
| `~/.cache/srs/root/` | Root-only data from `srs-root` (`dmidecode.txt`, `spd.txt`, `smart-*.txt`, `nvme-*.txt` (4.2: `nvme-idctrl-<dev>.txt`), `acpi-tables/`, `pci-all.txt`, `ioports.txt`, `iomem.txt`, `dmesg.txt`, `dmesg-raw.txt` (3.1, with levels), `msrs.txt`, `collected.txt`; since 2.4 `umc.txt`, `intel-imc.txt`, `aod.bin` / `aod.txt`, `ebda.txt` / `ebda.bin`, `vbios-<pci>.bin`, `gpio.txt`, `efi-systab.txt`, `esrt.txt`, and since 3.0 `dri-debugfs.txt`, with the opt-ins `pmic-*.txt` and `ec.bin`, and the ACPI evaluation log `acpi-calls.txt`; see [5.4](#54-what-srs-root-reads-since-24-and-the-opt-ins)). |
| `~/.local/share/srs/lists/` | `pci.ids`, `usb.ids`, `pnp.ids` downloaded by Update hardware lists, and the previous copies as `.old` ([9.21](#921-update-hardware-lists)). SRS uses each only while it is newer than the system's. |
| `~/.cache/srs/gpu-load.log` | Output of the last GPU Load command (Burnin / Stress). |
| `~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt` | The summary of each finished Burnin / Stress run (one file per run). |
| `~/.cache/srs/core-cycler-YYYYMMDD-HHMMSS.txt` | The summary of each Core Cycler run that ended (3.2, [9.24](#924-core-cycler)): the same text as **Copy report**, masked the same way when Options -> Redact is on (4.3; from `sysreport-search cycle`: unless `--no-redact`). |
| `~/.local/state/srs/core-cycler-run.json`, `core-cycler.lock` | The Core Cycler's run record, written before every step, which tells a crash from a finished or stopped run and lets **Resume** go on; and the lock that allows one run per PC (3.2, [9.24](#924-core-cycler)). |
| `~/.cache/srs/co-search-YYYYMMDD-HHMMSS.txt` | The summary of each CO Search that ended (4.0, [9.25](#925-co-search)): the same text as **Copy report**. |
| `~/.local/state/srs/co-search-run.json`, `co-search-run.cleared.json` (an earlier one is kept as `co-search-run.cleared-DATE-TIME.json`), `co-search.lock` | The CO Search's record (mode 0600), written before every change and test, which tells a crash from a finished or stopped search and lets **Resume** go on; the copy **Start over** keeps aside; and the lock that allows one search per PC (4.0). |
| `/etc/srs-burner/cpu.conf` | The service's side of the CPU: the administrator's CPU agreement (`cpu_agreement = V`; V is 2 since 4.0), the lowest CO the service writes (`cpu_co_floor`, -30 by default) and the highest PBO limits it sets (`cpu_ppt_max`, `cpu_tdc_max`, `cpu_edc_max`, `cpu_tctl_max`; 1000 W, 500 A, 500 A by default; Tctl has no default line, it is the CPU's own value when a session begins). Written by `srs-burnerd --setup --accept-cpu-agreement=V` and `--set-limit cpu-co-floor=N` / `cpu-ppt-max=W` / `cpu-tdc-max=A` / `cpu-edc-max=A` / `cpu-tctl-max=C`; a file of its own, so a 3.2 service keeps trusting its older files (4.0, [9.27.8](#9278-the-cpu-agreement-and-limits)). |
| `~/.config/srs/cpu-profiles/NAME.srscpu` | Your saved CPU profiles (4.0, [9.27.6](#9276-profiles)): plain text, one file each. Saving only writes the file; a profile is applied only when you press Apply or run `sysreport-search cpu-tune profile apply`. |
| `~/.local/state/srs/cpu-write.lock` | The lock that lets only one window or command hold live CPU settings (4.0, [9.27.4](#9274-limits)): a second one says "held by another SRS window or command". It is taken before a session begins and released after it ends. |
| `/var/lib/srs-burnerd/cpu-co-session`, `cpu-co-prev`, `cpu-co-bad`, `cpu-boost-prev`, `cpu-limits-prev` | Kept by SRS's GPU service (root's only): the open CPU session with its start values and what SRS set (CO, boost, limits), written before every change, and the evidence of an earlier boot's session that the next session checks (4.0). Never delete them to "fix" a question; restart the PC instead. |
| `~/.cache/srs/memtest-YYYYMMDD-HHMMSS.txt` | The report of each Memory Test run that ended (4.0, [9.26](#926-memory-test)): the same text as **Copy report**, with identifiers removed unless `--no-redact`. |
| `~/.cache/srs/memtest-engine.log` | The Memory Test's engine log (what the test process did, kept across runs and cut at 1 MiB; written without following a link). |
| `~/.local/state/srs/memtest-run.json`, `memtest.lock` | The Memory Test's run record, written before every step, which tells a crash from a finished or stopped run and lets **Resume** go on; and the lock that allows one run per PC (`$XDG_STATE_HOME/srs` when that is set). |
| `~/.config/srs/memtest/*.srsmt` | Your own Memory Test profiles (4.0): plain text, INI style. **Duplicate** in the profile's (i) sheet puts a copy of a built-in one here; `sysreport-search memtest --list-profiles` lists them. SRS's own five profiles are inside the program and never written here. |
| `~/.cache/srs/cpu-check-YYYYMMDD-HHMMSS.txt` | The table of each CPU check you saved or that ended (4.0, [9.27.3](#9273-checks)): the same text as **Save result**. |
| `~/.local/state/srs/cpu-check-run.json`, `cpu-check.lock` | The CPU check's run record, written before every step (it tells a stopped or cut-short check from a finished one; Efficiency's history is kept in it), and the lock that allows one CPU check at a time. |
| `/run/srs-smn.lock` | (4.0) The lock `srs-root` and SRS's GPU service take, one at a time, before they read the memory controller; made at boot by the `srs-smn.conf` entry. Empty. |
| `/run/srs-ec-sys.loaded` | (4.0) Written by `srs-root --ec-sys load`: which `ec_sys` module SRS loaded, so that only that one is ever offered for unloading. Removed by `--ec-sys unload`. |
| `~/.cache/srs/bench-<mode>.txt` | The last result of each benchmark mode, IPI Delay and Latency. |
| `~/.cache/srs/bench-pi.txt`, `bench-crypto.txt`, `bench-prime.txt`, `bench-cachemem.txt`, `bench-storage.txt`, (4.2) `bench-storage-slc.txt`, `bench-os-latency.txt`, `bench-compute.txt`, `bench-work.txt`, `bench-net.txt`, `bench-gpu.txt`, `bench-gpuburn.txt`, `bench-gpucompare.txt` | The last result of SRS Pi, Crypto, Prime Sieve, Cache & Memory, Storage (speed, and the SLC cache size), OS Latency, CPU Compute, Everyday Work, Network, GPU Benchmark, GPU Burnin and GPU Compute comparison. |
| `~/.cache/srs/bench-history.tsv` | One line per run of CPU Benchmark (4.2.2), CPU IPI Delay (4.2.2), SRS Pi, Crypto, Prime Sieve, Cache & Memory, Storage (test `storage`; the SLC cache size test is `storage-slc`), OS Latency, CPU Compute, Network, GPU Benchmark, GPU Burnin and GPU Compute comparison, and one per test group of Everyday Work (time, test, settings, result, build; 4.3 adds other_cpu_pct, busiest, busiest_core_pct, mem_mts, mb_bytes and conditions - [9.10](#910-benchmark-history)). |
| `~/.cache/srs/bench-rows.tsv` | (4.3) One line per measured row of each benchmark run (time, test, options, build flavour, boot ID, busy, row, value, direction, run conditions), read by vs last / vs best ([9.10.1](#9101-compared-with-your-last-and-best-run-43)). Only ever added to. |
| `~/sysreports/sysreport-*/` | Full system reports. |
| `/usr/share/hwdata/pci.ids`, `usb.ids`, `pnp.ids` | Device name lists (from the hwdata package, not part of SRS). |
| `/usr/lib/systemd/system/srs-root@.service` | The boot-time collector unit. |
| `/usr/share/doc/srs-sysinfo/` | README, CHANGELOG, EVIDENCE, CHECKLIST.tsv (the full item list), this guide as `SRS-User-Guide.pdf`, `html/SRS-User-Guide.html` and the Markdown sources (`USER-GUIDE.md`, `CLI-REFERENCE.md`, `GLOSSARY.md`, `SECTIONS/`, `images/`). |
| `/usr/share/applications/srs-gui.desktop`, `srs-benchmark.desktop`, `srs-burnin.desktop`, `srs-sysreport.desktop` | The menu entries **SRS System Information**, **SRS Benchmark**, **SRS Stress & Burnin** and **SRS Full System Report**. Their icons are named `srs`, `srs-benchmark`, `srs-burnin` and `srs-sysreport` (4.2), so an icon theme can draw each one differently. |
| `/usr/share/applications/srs-user-guide.desktop` | The **SRS User Guide (PDF)** menu entry. |
| `/usr/share/icons/hicolor/256x256/apps/srs.png` | SRS's icon. `srs-benchmark.png`, `srs-burnin.png` and `srs-sysreport.png` next to it are links to it (4.2): the same picture, unless your icon theme has its own. |
| `~/.local/share/srs/power.db`, `~/.config/srs/power.ini` | **Power & Cost** history and settings ([6.11](#611-power--cost)). |

`SRSDEF.ini` keys (section `[SRSDEF]`). You normally change these through the menus; editing by
hand is fine while SRS is closed.

| Key | Values | Meaning |
|---|---|---|
| `Theme` | `Light`, `Dark`, `System` | Options -> Theme (`System` = Follow desktop). Not set: the main window follows the desktop, the classic view is light. |
| `Update Interval` | milliseconds; `0` = default, `-1` = paused | Options -> Update interval |
| `Text Size` | percent, `50` to `300` | Options -> Text size (2.7); anything else is read as `100` |
| `Tray Icon` | `1` / `0` | Options -> System tray icon |
| `Close To Tray` | `1` / `0` | Options -> Close button hides to tray |
| `Minimize To Tray` | `1` / `0` | Options -> Minimize hides to tray |
| `Start In Tray` | `1` / `0` | Options -> Start hidden in tray |
| `GPU Load Command` | text | Stress & Burnin: Custom GPU command |
| `Stress GPU Burnin`, `Stress GPU Minutes`, `Stress GPU Sync`, `Stress GPU Backend`, `Stress GPU Precision`, `Stress GPU Limit`, `Stress Until Stop`, `Stress GPU Options Open` | numbers | Stress & Burnin: GPU Burnin on, its minutes, Sync, back end (0 Auto, 1 Vulkan, 2 ROCm / HIP, 3 CUDA, 4 OpenCL), FP64, GPU limit C, Until Stop, GPU options open (2.3.1) |
| `GPU Compare Large Matrices` | 0 to 3 | GPU Compute's **Large matrices**: 0 Off, 1 4096, 2 8192, 3 Auto (by video memory); another value reads as Off (4.1) |
| `Stress CPU Load`, `Stress Memory Workers`, `Stress Memory MB`, `Stress Sync Workers`, `Stress Disk Workers`, `Stress Disk MB`, `Stress Disk Folder`, `Stress Side Loads Open` | numbers (the folder: text) | Stress & Burnin (2.7): the CPU load (0 Whetstone, 1 Matrix multiply, 2 SHA-256, 3 Square root), the memory, sync and disk loads, their folder (empty = `~/.cache/srs`), and whether their line is open |
| `Boot Check At Login` | `1` / `0` / `-1` | Options -> Check each boot and tell me what changed (4.3). On a new install it comes on by itself where Refresh root data at boot is on; `-1` = a new install that has not decided yet (the boot unit is still off). An SRSDEF.ini from before 4.3 gets `0` ([6.19](#619-boot-check-what-changed-since-my-good-settings-43)) |
| `Boot Check Login Hint` | `1` / `0` | (4.3) `1` = show the one-time line "Check at login is off." with **Turn it on** on the Boot Check page (written at the first start after an update from an older SRS); `0` = answered; not set = never shown |
| `Benchmark Run On`, `Cache Memory Run On` | `all`, `ccd0`, `ccd1` | **Run on** of the CPU Benchmark and Cache & Memory pages (4.3; written only once chosen; ignored where the choice is hidden) |
| `Stress CPU Limit` | 50-110 | Stress & Burnin: the CPU temperature limit C, remembered (2.4) |
| `Accepted High Temperature Limits` | `1` / `0` | Stop limits over 100 C accepted once ([9.1](#stop-limits-over-100-c)); without it a limit over 100 is read as 100 (2.4) |
| `Read DIMM PMIC` | `1` / `0` | Options -> Read DIMM voltages from their PMIC chips (2.4) |
| `Read EC` | `1` / `0` | Options -> Read the embedded controller (2.4) |
| `Accepted ACPI Evaluation` | `1` / `0` | The ACPI method evaluation warning accepted ([9.22](#922-acpi-method-evaluation-experts)) (2.4) |
| `Expert GPU Pages` | `1, <date>` | Options -> Show expert GPU pages in SRS Burner: on, with the version of its paragraph and the day it was accepted; no key = off (3.0) |
| `Accepted Load Test Terms` | `1` / `0` | The load test terms agreed (the terms' version), `0` = not yet or withdrawn ([9.0](#90-use-at-your-own-risk)) |
| `Tray Close Notice Off` | `1` / `0` | The one-time "still running in the tray" notice was seen |
| `Colour Find Text` | 6 hex digits, e.g. `FFFF00` | Find highlight colour |
| `Highlight Matches` | `1` / `0` | Find highlighting |
| `Font Name` | text | Kept for SIV compatibility; not used for drawing |
| `Redact Reports` | `1` / `0` | Options -> Redact identifiers in saved reports and copied text (3.0: on by default) |
| `Redact Reports Default` | `3` | Written by 3.0 and later: `Redact Reports` is your own choice. Without it (a file from an earlier SRS), Redact is switched on once |
| `Classic View` | `1` / `0` | Options -> Start in classic view |
| `Sortable Tables` | `1` / `0` | Options -> Sortable tables in the main window |
| `All Items As Tabs` | `true` / `false` | Options -> Show every item as a tab |
| `Show Hidden Items` | `true` / `false` | Options -> Show hidden items |
| `Check Empty Items` | `true` / `false` | Options -> Check daily which items have nothing to show (default `false`) |
| `Ask CUDA Toolkit` | `1` / `0` | `0` = "Don't ask again" in the NVIDIA CUDA toolkit question; Options -> NVIDIA CUDA toolkit -> **Ask me again** or `sysreport-search cuda-toolkit --ask-again` sets `1` (default `1`) |
| `CPU Tuning Agreement` | the accepted version | (4.0) the CPU agreement you accepted in the CO Search tab, at the first Apply in CPU Tuning, or with `sysreport-search co-search agree` / `cpu-tune agree` ([9.25](#925-co-search), [9.27.8](#9278-the-cpu-agreement-and-limits)); version 2 since 4.0, and an older acceptance unlocks nothing; `agree --withdraw` removes it |
| `GPU Tuning Agreement` | `1, <date>` | (3.0) the GPU tuning agreement you accepted with **Unlock GPU tuning...** or `sysreport-search burner agree`: its version and the day; no key = not accepted ([9.23](#923-srs-burner-gpu-tuning)) |
| `SIO Sensors` | e.g. `nct6799:AUXTIN1` | Super-I/O inputs the burner should treat as connected |

Section `[Memory Test]` (4.0) holds the Memory Test tab's choices: `Profile` (the profile last picked) and `Recent TM5 1` to
`Recent TM5 10` (the paths of the last TestMem5 files opened, newest first; the files themselves are never copied).

Section `[Task Manager]` (2.5) holds the Task Manager settings ([11.1](#111-live-tray-meters-and-the-task-manager-settings)):

| Key | Values | Meaning |
|---|---|---|
| `Update Speed` | `0` every 2 s, `1` every 1 s (default), `2` every 0.5 s, `3` every 0.25 s, `4` every 5 s | Performance Update Speed |
| `Tray Meter ms` (2.6.0) | `250`, `500`, `1000`, `2000` or `5000`; missing = the Update Speed | Tray Meter Speed |
| `Start Page` | `0` Summary (default), `1` Performance, `2` Processes, `3` Startup Apps, `4` Users, `5` Services | Default Start Page |
| `Per Core Units` | `0` / `1` | Per-Core CPU Units (default `0`: the whole CPU is 100 %) |
| `Telemetry Icons` | `0` / `1` | Live Telemetry Icons (default `0` = off) |
| `Telemetry Meters` | comma list, e.g. `cpu,mem,gpu0` (the default) | Which meters: `cpu`, `cores`, `cpuhist`, `cputemp`, `mem`, `disk`, `space`, `net`, and per card `gpuN`, `gpuhistN`, `gputempN`, `vramN` |
| `Disk Space Mount` | empty = the fullest file system, else a mount point | Disk Space Mount |
| `Summon Shortcut` | `0` / `1` | Whether the summon shortcut was bound through the desktop |
| `Tray Position` | `0` Normal (default), `1` First | Tray Position |

Section `[GPU Top]` key `Update ms` (250, 500, 1000, 2000 or 5000; default 1000) is The Big Top's
**Update:** (Big Top Update Speed).

Section `[Tabs]` holds the main window's tabs as they are now: `Lineup` (the lineup they came
from), `Layout` (`row`, `wrap` or `side`), and per page `<page>=id;id;...` and `<page> Every=true`
when the page shows every item. Page names: `processor`, `memory`, `board`, `graphics`, `storage`,
`network`, `sensors`, `devices`, `os`, `bench`, `tools`.

Environment variables:

| Variable | Effect |
|---|---|
| `SRS_SMART_USB=1` | `srs-root` also reads SMART from USB-attached disks. |
| `SRS_KWH_COST`, `SRS_CURRENCY` | Electricity price and currency symbol for the kWh Cost item (default `$0.15` per kWh). Example: `SRS_KWH_COST=0.30 SRS_CURRENCY=EUR srs-gui`. |
| `SRS_OPEN=item,item` | Same as `--gui-open=` (open panels or tools at start). |
| `SRS_DOC_DIR=folder` | Where the Guide button, F1 and `guide` look for `SRS-User-Guide.pdf` and `html/` (default `/usr/share/doc/srs-sysinfo`, then beside the program). |
| `GTK_THEME` | Remembered for "Follow desktop"; the Theme option drives SRS's own look. |
| `SRS_GPUBURN_SIMPLE=1` | GPU Burnin uses the older, simpler matrix multiply instead of the 2.4 one (for comparing) ([9.18](#918-gpu-burnin)). |
| `SRS_BURNERD_SOCKET=path` | With `SRS_TESTING=1` only: SRS Burner (GPU Tuning) asks SRS's GPU service at this socket instead of `/run/srs-burnerd.sock` (tests) ([9.23](#923-srs-burner-gpu-tuning)). (3.0: replaces `SRS_TUX_BURNER_SOCKET`.) |
| `SRS_GPU_WAVE=32` | GPU Compute comparison: ROCm / HIP and OpenCL (ROCm) build SRS's FP32 kernels for 32 threads per wave (AMD's default) instead of 64 (for comparing with older versions). |
| `SRS_CL_XFER=plain` | GPU Compute comparison: OpenCL (Rusticl) uploads and downloads with the plain read / write calls, as before 2.6 (for comparing). |
| `SRS_CL_TIMING=events` | GPU Compute comparison: OpenCL (Rusticl) is timed by the driver's event times, as before 2.6 (for comparing); `host` times any OpenCL driver on the host. |
| `SRS_RSMU_DIR=folder` | Read the ryzen_smu files (`pm_table`, `codename`, `pm_table_version`) from this folder instead of `/sys/kernel/ryzen_smu_drv` (tests). |

## 15. Reading results and comparing runs

- **Learn what normal looks like on your PC.** Open the **Sensors** page at idle and note the
  temperatures, fan speeds and voltages. Then you can spot a change later. The Overview's
  **Is my PC OK?** gives a quick verdict; the Sensors page has the numbers.
- **Minimum / Maximum** columns on the **Sensor status** tab (the Sensors panel in the classic
  view) record the extremes since SRS started (or since you pressed **Zero**). Press Zero, play a
  game or run a burn-in, then look at Maximum.
- **Compare two reports:** save `-save=[all]` before and after a change and compare them with any
  diff tool, for example `diff -u before.txt after.txt | less` or `meld before.txt after.txt`.
  Expect live values (clocks, temperatures, up-time, counters) to differ every time; look for
  changes in settings, versions, link speeds, memory speed.
- **Burn-in and benchmarks:** run them on an idle PC, the same way each time, and repeat 2-3 times.
  A difference smaller than the run-to-run spread is noise. Each burn-in is kept in
  `~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt`, so you can put two runs side by side
  (`meld old.txt new.txt`). Benchmarks keep only the last run of each mode
  (`~/.cache/srs/bench-<mode>.txt`): copy that file somewhere before you run the mode again if you
  want to keep it. Since 4.3 every benchmark result also compares itself with your last and best run of the same
  test and options (**vs last** / **vs best**, with a grey `~` for a change inside the row's normal spread), says when
  another program was busy, and names the run conditions it ran under
  ([9.10.1](#9101-compared-with-your-last-and-best-run-43) to [9.10.3](#9103-run-conditions-43)).
- **Watch the PCIe link** (the **PCI bus** tab of **USB & PCI devices**, or the classic PCI Bus
  panel): a graphics card should normally show its full width
  (x16) and speed under load; x4 or x8 can mean the wrong slot or a slot that shares lanes.
- **Watch memory speed** (the **Memory** page's DIMMs tab, or Machine in the classic view): if it shows 4800 MT/s for a 6000 MT/s kit, the
  XMP / EXPO profile is not enabled in the BIOS.

The Section Reference has "Healthy / typical values" and "Unusual values" for every item:
[SECTIONS/README.md](SECTIONS/README.md).

## 16. Known limits and differences from SIV

- **Two views, same data.** The main window and the classic view show the same 573 items with the
  same text. The classic panels' extra buttons (for example Features, ARP, PnP Dev) are items in
  their own right: in the main window find them under **All N items** on the page, or with the
  search box. **Open in window** shows any tab as the classic panel with its button row.
- **"Is my PC OK?" limits.** SRS knows the maximum temperature of Intel CPUs (they report it) and
  of AMD desktop Ryzen 5000, 7000 and 9000 models (from AMD's specifications). Other AMD CPUs
  (laptops, Threadripper, older models) and graphics cards that publish no limit are judged
  against a general limit; the tooltip says which. The checks are a quick guide, not a diagnosis.
- **Virtual machines and sandboxes.** In a virtual machine many readings are the virtual hardware
  or missing; in the Flatpak or the snap parts of the PC are hidden and Run as root is not
  possible. SRS says so on the Overview and lists it under Processor -> Hypervisor
  ([6.16](#616-in-a-virtual-machine-or-a-sandbox)). Containers are not detected. The notice has
  been checked on made-up machines and in a real Flatpak, not yet in a real virtual machine or snap.
- **Linux sources, not Windows ones.** Values come from the Linux kernel and standard tools, so
  wording and some figures differ from SIV on Windows for the same PC.
- **Root data is a snapshot.** Panels that use `~/.cache/srs/root` show what was true when
  `srs-root` last ran.
- **No direct hardware access by default.** SRS never touches monitor DDC or raw HID, its pages send no SMU commands to
  the CPU's management firmware (the exceptions, the Core Cycler's CO read and the CO Search's CO write, are below), and by default no SMBus / I2C. Some SIV readings that need that
  are not available. Since 2.4 the exceptions are your choice: the PMIC opt-in reads the memory
  modules' power chips over SMBus, the embedded controller opt-in loads `ec_sys` read-only
  ([5.4](#54-what-srs-root-reads-since-24-and-the-opt-ins)), and ACPI method evaluation runs BIOS code
  you type ([9.22](#922-acpi-method-evaluation-experts)). Memory Timings reads the AMD memory controller
  through the `ryzen_smu` driver (an address written to its `smn` file only selects what is read). Since 3.2 the
  Core Cycler reads each core's Curve Optimizer value through SRS's GPU service, which sends the SMU one **read**
  message per core through the same driver (Zen 4 Raphael only; [9.24](#the-co-read-from-the-cpu)). Since 4.0 the
  **CO Search** also sets one core's CO at a time the same way, through a separate CPU session, only after the CPU
  agreement ([9.25](#925-co-search)): the only SMU messages SRS's CO path writes are 0xD5 (read) and 0x06 (set one core). Also since 4.0,
  **CPU Tuning**'s live limits send four more SMU messages through the same service (one each for PPT, TDC, EDC and Tctl), and its boost, EPP and
  highest-clock changes write the kernel's own power files; both only after the version 2 agreement ([9.27.8](#9278-the-cpu-agreement-and-limits)).
- **CO Search (4.0) limits.** It writes the Curve Optimizer only on a Zen 4 desktop Ryzen 7000 (Raphael) with one CCD
  and all 8 cores, with the `ryzen_smu` driver; a Raphael with fewer than 8 cores in its CCD (Ryzen 5 7600X / 7600 /
  7500F: which physical slot is which core is not verified), a two-CCD CPU and Dragon Range laptops are read only.
  It was tried on one PC (the CO read and a first one-core CO write checked; [9.25](#925-co-search)). A positive
  BIOS CO is not searched and a positive CO has never been seen. On core 0 a start value of 0 is never confirmed back: red, exit 3 (SRS
  cannot read the SMU's reply register). An 8-core search from BIOS values of -10 to the default lowest CO takes about 6 hours 24 minutes (the start dialog shows the
  estimate for your PC). Do not suspend the PC
  during a search. Stop other SMU tools first: a busy SMU mailbox can hang the driver, and RyzenAdj-style programs
  bypass its lock.
- **CPU Tuning live changes (4.0) limits.** Limits, boost, EPP, the highest clock, manual CO, Check this CO and profiles work only on the
  same Zen 4 desktop Ryzen 7000 (Raphael, one CCD, all 8 cores) as the CO Search, with the `ryzen_smu` driver; the kernel's power files
  too (only the tested family). **Tested on one PC:** the manual CO, the limits (one step lower), boost, the highest clock, a profile from the command
  line and Check this CO ran on a Ryzen 7 7800X3D; the EPP, raising a
  limit, the Profiles tab and Back to BIOS values in the window, and the returns after a hung window, a stopped or removed service, a
  crash or a kexec ran on made-up hardware only ([9.27.8](#9278-the-cpu-agreement-and-limits)). Tctl can only be lowered from its start value, and Fmax and the PBO scalar read "not
  read": this CPU's PM table has no field SRS reads for them, so SRS has no fused maximum (Tjmax) either. The EPP cannot be changed under the
  `performance` governor, and on a PC whose start EPP SRS cannot write back. A limit that the firmware clamps counts as a mismatch: the
  start values go back. The machine-check quiet wait (15 s) needs a kernel log SRS can read; it runs in SRS's window or command, not in the
  service. Boost and the highest clock are refused in the kernel's "passive" mode, and the highest clock on a core whose boost was off when
  the session began (its start value cannot be put back exactly). A limit takes about 2 seconds to read back. Another program's
  changes (ZenTune, RyzenAdj, power-profiles-daemon, CoolerControl) are warned about, not blocked; SRS does not fight them.
- **Memory Test limits (4.0, [9.26](#926-memory-test)).** It shows **no physical address** (that would need root) and
  **cannot name a DIMM or a chip** without ECC (EDAC) reporting: only a PC whose memory reports through EDAC gets a DIMM
  label. Its results are **not comparable with TestMem5's**, even for an opened TestMem5 profile: SRS's tests are its
  own. The base amount of work of each test (100 %) was calibrated on **one PC** (a Ryzen 7 7800X3D with DDR5-6000), so times differ on yours. The memory is
  locked in RAM so it can really be tested; a low **lock limit** (most distributions allow 8 MB; in a **Snap or Flatpak**
  sandbox SRS cannot raise it from inside) means part of the area is not locked or tested, and the result is orange. It runs only
  on **x86-64** CPUs. DDR5's on-die ECC hides errors the chip corrects by itself.
- **136 "not present" items** are for hardware most PCs do not have. **38 Windows-only items**
  show a Linux equivalent or explain why there is none.
- **Benchmarks** are SRS's own implementations of Dhrystone 2.1 and Whetstone. Scores are for
  comparing runs on the same PC, not for comparing with SIV's own numbers.
- **Minimize to tray** works on X11 / XWayland only.
- **Hybrid (P-core / E-core) CPUs:** E-cores are found from `/sys/devices/cpu_atom/cpus`, which
  Linux provides for Intel hybrid CPUs. AMD CPUs with mixed core types (Zen 5 / Zen 5c) are not
  told apart yet, so `ec` / `ep` report "No efficiency cores detected" there.
- **Latency tool level labels** (L1 / L2 / L3 / DRAM) use your CPU's cache sizes from
  `/sys/devices/system/cpu/cpu0/cache`: a block is labelled with the smallest cache it fits in.
  Labels are indicative; the steps in the curve are the real boundaries.
- **Notes about fan control, RGB and Thunderbolt** describe what SRS finds on your PC: which
  fan-control program is running (LACT, CoolerControl, CoreCtrl, fancontrol), whether the kernel
  exposes LED devices for the GPU, and which Thunderbolt / USB4 controllers and routers exist.
- **Super-I/O "not connected" inputs:** an `AUXTIN` temperature far above the board's own `SYSTIN` /
  `CPUTIN` readings (more than 25 degrees C) is shown greyed as "probably not connected (floating
  high)". If you have a probe on that header, give the input a label in `/etc/sensors.d/` and SRS
  treats it as connected.
- **DDR5 SPD:** `decode-dimms` cannot read DDR5 SPD hubs; the SPD item then shows the SMBIOS
  memory-device summary instead. Since 2.4 the **Memory Timings** tab reads the DDR5 SPD itself (through
  the kernel's `spd5118` driver) and shows each module's JEDEC / EXPO / XMP profiles there
  ([6.12](#612-memory-timings)).
- **Memory Timings:** live timings on AMD Ryzen 7000 / 9000 desktop only (Intel experimental); the BIOS
  settings from the AOD table need `iomem=relaxed` on most kernels, which SRS never asks you to set, or
  QTuxTimings' `aod_voltages` module, loaded by you (SRS never loads it).
- **CPU Tuning (4.0):** tested on one PC. A field that has not been compared with a real CPU carries "(not checked on a
  real CPU yet)" (the SoC VDDP voltage does: the BIOS says Auto) or, where a PM table is not confirmed, reads "not read (waits for a check on a real CPU)". The PPT, TDC, EDC and THM limits and the clocks were confirmed on a Ryzen 7 7800X3D (2026-12-07). All four checks have run on that CPU (2026-12-07; Efficiency since PPT was confirmed). Per-core power and C0 have no
  checked place in the PM table, so the Per core table leaves them out (4.0.1; they read "not mapped" before). A deferred machine-check error is counted with the uncorrected ones. Reading MSRs needs systemd 253 or newer and the
  `msr` driver; the live EC needs the `ec_sys` module (loaded read only on request, and SRS offers to unload it when it quits).
  A driver loaded after SRS's GPU service started is seen only after `sudo systemctl restart srs-burnerd.service`. The RAPL energy
  registers are not offered (PLATYPUS) and the PM table is read at most once a second per user (across SRS's programs). Nothing in this chapter writes a
  CPU setting.
- The optional **Windows images** (`SRS64X.exe`, `SRS32X.exe`, source build only) have only the
  ID lookup and report search features.
- **The Big Top and amdgpu_top** (2.5): the GPU view follows amdgpu_top 0.11.5's data and rules, with
  these differences: the window shows temperatures in °C (the command line keeps amdgpu_top's text);
  `gpu-top --smi` prints one sample (use `--tui` for a live view); `--process` lists VRAM and GTT
  only (no "Requested / Evicted / DRM Total" lines yet); `--drm-info` has no planes; `--xdna` shows
  the kernel's files only; the text view is a plain redraw, one view for all cards.
- **GPU Compute and card resets in GPU runs (4.1), seen on the test PC** (a Radeon RX 9070 XT with the tester's everyday GPU tuning):
  - On **OpenCL (Rusticl)** the row "FP32 matrix multiply, own kernel" showed **WRONG RESULT** once: in 1 of the 3 runs with
    the 4.1 test build in which the Rusticl column finished (2026-12-12). In the 9 runs since 2026-12-01 with earlier builds
    in which the Rusticl column finished, that row was always right, and every other back end runs the same kernel and was
    always right. The cause is not known: no change in 4.1 that would explain it was found, but one wrong result cannot tell
    a change in 4.1 from a driver fault (a suspect: Mesa's Rusticl driver and the order between the multiply and SRS's check
    of its result). SRS shows it as an error, as it should.
  - With **60 s per test**, five runs since 2026-12-02 hung the graphics card (the driver reset it; the screen goes black for
    a moment): three [GPU Benchmark](#917-gpu-benchmark) runs, in its memory tests (copy, read, download), and two [GPU
    Compute](#919-gpu-compute-vulkan-vs-hip-vs-cuda-vs-opencl) runs, in a ROCm column. One more reset (2026-12-11, after an
    earlier reset that day) came a minute and a half into a GPU Compute run with ROCm allowed, whose time per test was not
    recorded (the two runs just before it used 30 s). Four of these six came with builds from before 4.1, so the hangs did
    not start with 4.1. The card was overclocked and undervolted; the three GPU Compute runs with 20 s per test that ran to
    the end on 2026-12-12 did not hang. If a run hangs your card, go back to the card's stock settings first; a shorter time
    per test hung less often here, but it did not rule a hang out. After the card has been reset once, restart the PC before
    running more GPU tests; until then it hangs more easily.
- **SRS Burner's fan changes on kernels before 7.3.9 (4.2.1).** A fan curve, zero RPM or *Fans back to automatic*
  commits without staging the card's other values again, so on Linux before 7.3.9 it can put the undervolt, core
  clock offset and memory clock back to factory while the driver's file (and SRS) still show them. After such a
  change, apply your undervolt, clock offset and memory clock again (*Try a setting* or your profile). *Go back to
  factory settings* while LACT or CoolerControl controls the card's fan is done line by line and can likewise put
  the memory clock back to factory although the file still shows the old value. The answers say so. On Linux 7.3.9 and newer this does not happen.

## 17. Privacy: before you share a report

A full report describes your PC in detail. Some items include identifiers you may not want to post
publicly:

- Board and system **serial numbers** and the system **UUID** (the Motherboard & BIOS page: Machine
  and the SMBIOS items).
- **Disk serial numbers**, volume serials and partition IDs (the Storage page).
- **MAC addresses**, IP addresses, Wi-Fi network names (the Network page).
- **Monitor serial numbers** and the GPU unique ID (the Graphics & Audio page).
- USB device serial numbers (Properties, on the USB & PCI devices page).
- The **kernel command line**, which contains your root file system's UUID (General Info and
  Speculation Control; the classic Linux panel).
- The **boot ID**, machine ID and your PC's host name.
- **Log lines** (3.1, the item Problems and errors, also in `-save=[all]`): host names, serials, MAC and IP addresses
  and your user name in the kernel's and services' messages.

**Redacted by default (3.0).** A saved report masks these identifiers unless you ask otherwise:

```
sysreport-search '-save=[all]=for-forum.txt'                 # identifiers masked (the default)
sysreport-search '-save=[all]=my-own-copy.txt' --no-redact   # everything kept, for yourself
```

In the window, **Menu -> Options -> Redact identifiers in saved reports and copied text** is on by
default (also when an earlier SRS saved your settings with it off); untick it to save everything with
**Save Report** / **Save All Items**. With the option on, the **Copy** button and right-click **Copy** (or
Ctrl+C on a selection) mask the same things, so text you paste into a forum post is safe too. Serial numbers, UUIDs, WWNs, the GPU / Thunderbolt unique IDs, the boot and machine IDs and
the host name become `XXXX` (same length, so columns stay aligned); MAC addresses keep their
vendor half (`04:7c:16:XX:XX:XX`), which is useful for telling network chips apart; 4.3: so does a network device
named after its MAC address (`enx…`, `wlx…`, `wwx…`), and a UUID or MAC address inside an escaped systemd unit name
(`\x2d` for `-`) is masked like the plain form. 4.3.2: the same values are also masked in the other forms programs
print them in: the PC's name in capitals (its NetBIOS name) and without its domain, the short serial of an NTFS volume,
a drive's WWN or EUI-64 as `smartctl` groups it, the ID in a LUKS or LVM device name, the serial at the end of an NVMe
subsystem name, a Bluetooth address written with `_`, and the MAC address inside a PCIe Device Serial Number or a
firewall log line. The list of identifiers is read again for every save and copy, so a drive plugged in later, or
serials that came with **Run as root**, are masked too. The **DNS Names** page hides your full name and the PC's
descriptive name and location. The report's
first line ends with `(identifiers redacted)`, and its second line says what was removed and how to keep
it (`--no-redact`, or untick the option). Published constants such as GPT partition-type GUIDs
are not masked, and neither are placeholder serial numbers that identify nothing: "Default string",
"To be filled by O.E.M." and the like, and small zero-padded numbers such as `0000000000000001` that some
USB chips report (all digits, at least 12 of them, at least half leading zeros, at most 4 digits after them).
A monitor's numeric serial is not masked when it is a filler that many monitors carry instead of a real one:
`0x00000001`, or the same byte four times such as `0x01010101` (4.2.1). Any other numeric serial is masked, small
ones such as `0x00001234` too.

The **System CMOS** item (2.4) shows the CMOS RAM, which can hold the BIOS password check value: with
Redact on (the default), its bytes (and every hexdump line in copied text) become `XX`. The ACPI evaluation log
(`~/.cache/srs/root/acpi-calls.txt`) is not part of any report.

The **Power & Cost** history (`~/.local/share/srs/power.db`) is not part of any report; it says when
the PC was in use, so think before sharing an export of it. Nothing on that page goes online.

Passwords in **Environment** and **Proxy** values are masked whether Redact is on or not: the whole value when the
variable's name says so (TOKEN, KEY, SECRET, PASS and others, and 4.3.2: names ending in PWD such as `MYSQL_PWD`) or
when it holds `password=` or `pwd=`, and `user:password` in front of an address's `@` (4.3.2). SRS cannot recognise a
password in any other form, so look through these values before you post.

If a report cannot be written (no permission, a full disk, a stick pulled out), the window says so and names the file
(4.3.2); a file that is there then is not complete.

Not masked: **IP addresses**, **Wi-Fi network names**, your **login name** and **folder paths**, which can hold your login
name (for example in environment values and the Folder line of the Storage results). Look for them (or
use Find) before you post. Or save only the items you need: `sysreport-search '-save=[processors][sensors]=for-forum.txt'`.

## 18. Troubleshooting

| Problem | What to do |
|---|---|
| The Overview says "Not checked yet" for drive health, or a tab shows **Needs root data...** | Run **Menu -> Run as root (srs-root)...** once (or press **Needs root data...**). The drive health line turns green or red after that. |
| The Overview says "Running in a virtual machine" or "Running inside a ... sandbox" | That is information, not an error: press **What is limited** ([6.16](#616-in-a-virtual-machine-or-a-sandbox)). In a sandbox, use the package for your distribution to see everything (the AppImage shows everything too, but GPU tuning in SRS Burner needs the package's GPU service). |
| Flatpak or snap: pages are empty, Run as root is missing | The sandbox hides them ([3.7](#37-any-distribution---flatpak), [3.8](#38-ubuntu-and-others---snap)). Snap: run the four `snap connect` lines first. |
| A line on the Overview is grey ("Unknown") | SRS found nothing to check, for example no CPU or GPU temperature sensor. Look at the Sensors page; see "Sensors page is nearly empty" below. |
| DIMM lines, serials, SMART or SPD tabs are empty or say to run srs-root | Run **Menu -> Run as root** once (needs `polkit` for the password prompt), or `sudo srs-root`. Install `dmidecode`, `smartmontools`, `nvme-cli`, `i2c-tools` for full data. |
| Run as root does nothing / "did not complete" | You cancelled the password prompt, or no polkit agent is running (some minimal window managers). Use `sudo srs-root` in a terminal instead. |
| No tray icon | Install `libayatana-appindicator`. On GNOME, install and enable the AppIndicator extension. |
| No tray meters | They are off by default: **Options -> Customize Task Manager (Performance tab, tray meters)... -> Live Telemetry Icons** ([11.1](#111-live-tray-meters-and-the-task-manager-settings)). They need a tray that speaks StatusNotifierItem (KDE Plasma; GNOME with the AppIndicator extension). |
| The Big Top's GPU Metrics panel says "Not read while the card is idle" | Normal for a card that can sleep (no monitor on it, runtime power management on): SRS leaves it asleep. Start something on the card and the values come back ([6.13](#613-the-big-top-live-pc-and-gpu-activity)). |
| IR Blaster says "Found, but no permission to use it" | If no rule was found: press **Copy Install Command**, run it in a terminal (or install `elksmart-comm-git` or IR Remote), then unplug and replug the dongle. If SRS says the rule is installed, just unplug and replug the dongle. If it says the device file is missing, replug the dongle and check that `/dev/bus/usb` exists ([6.15](#615-ir-blaster)). |
| IR Blaster: Send works but the device does not react | Point the dongle straight at the device, closer; learn the code again holding the remote within 1 cm of the dongle. |
| A process action says it needs a password | The process belongs to another user or root: polkit asks for the administrator password. Cancel it to leave the process alone. |
| Closing the window does not exit SRS | "Close button hides to tray" is on. Use **Menu -> Quit** (Ctrl+Q; **Exit** in the classic Menu) or the tray's **Quit SRS**, or untick the option. |
| SRS opens the old SIV-style window | **Options -> Start in classic view** is on. Untick it, or use **Menu -> Open the new main window** in the classic Menu, or start `srs-gui --gui-new`. |
| I want the old SIV-style window back | **Menu -> Classic View**, the **Classic view** button under the sidebar, or `srs-gui --gui-classic`. Tick **Options -> Start in classic view** to always start there. |
| SRS starts hidden | "Start hidden in tray" or "Start with the desktop" is on; click the tray icon. |
| Minimize to tray does nothing | You are on native Wayland. The option works only on X11 / XWayland. |
| Colours look wrong or half-dark | Pick **Options -> Theme** explicitly (Light or Dark). |
| Temperatures of 70-90 C or 0 C on some motherboard inputs | Those inputs are not connected to a sensor. SRS greys them out ("not connected"). Ignore them. See [sensors.md](SECTIONS/sensors.md). |
| Sensors page (or panel) is nearly empty | The kernel has no driver for your board's monitoring chip. Run `sudo sensors-detect` (from `lm_sensors`) and load the module it suggests. |
| CO Search: Start is greyed | The reason is under the buttons: no `ryzen_smu` driver, the GPU service is not set up or is older than this SRS, this CPU is not one SRS writes (read only), another SRS load or search is running, or SRS could not ask for the administrator's acceptance. ([9.25](#925-co-search)) |
| CO Search says "Check the CO values" in red | SRS could not confirm that the start values are back. Look at the CO line, and **restart the PC**: that brings back the BIOS values. The service keeps trying for 10 minutes by itself. Never type in a result from such a search. |
| CO Search stopped for safety and offers no Resume | A core's CO was not what SRS set, a read failed, or the service stopped. Look at the cause in the banner (another SMU program such as ZenTune or RyzenAdj is the usual one), then **Start over**. Command line: exit code 3. |
| CPU Tuning: Apply is greyed | The line under it says why: SRS's GPU service is not running or is older than this SRS, this CPU is read only for SRS, another SRS load runs ("Change CPU settings between tests"), another window or command holds live changes (`cpu-write.lock`), or the administrator's acceptance is missing. ([9.27.4](#9274-limits)) |
| CPU Tuning: Apply waits "15 s" after a machine-check error | Normal: SRS waits 15 seconds after a machine-check error, also one from just before the window opened. If it says the kernel log cannot be read ("unknown"), you decide; SRS never counts that as quiet. Fix the cause (for example `kernel.dmesg_restrict=1`) to get the wait back. |
| CPU Tuning: the EPP list is greyed | The `performance` governor holds the EPP at "performance", or this PC's EPP cannot be put back exactly. Choose another governor (for example `powersave`) first. Boost and the highest clock still work. |
| CPU Tuning says "update SRS and restart its GPU service (srs-burnerd)" or "limits are not available" | The running service is older than this SRS (it lacks the limits or boost ability), cannot read the PM table, or the limits of this CPU are read only. Restart the service (`sudo systemctl restart srs-burnerd.service`); the reason is in the line. Curve Optimizer and boost work meanwhile when the service has them. |
| CPU Tuning asks "keep the values the CPU has now?" for the limits, boost or CO | After a restart that did not reset the CPU (kexec, warm reboot), a value still reads the last session's test value. Restart the PC to get the BIOS values, or answer: the answer covers only that part. |
| CPU Tuning says a limit or a value is "not confirmed" or "differs" | SRS read the value back and it was not what it set (the firmware clamped it, or another program changed it). SRS then puts every start value back at once. If it also says "restart the PC to get the BIOS values back", do that. |
| A limit change seems slow | Each limit is read back from the CPU, which is read at most once a second: about 2 seconds a limit, 10 seconds or more for all four. Wait; closing the window is safe (the start values come back). |
| Profile Apply says "The plan changed since you confirmed it - check it again" | A value changed between your confirmation and the first step (for example another program). Nothing was sent. Press Show / compare, then Apply again. |
| CPU Burnin stops quickly with Fail | The temperature limit was reached. Check cooling. Raise the limit only if you know your CPU's safe maximum. |
| "GPU load command not found" | The program in GPU Load command is misspelled or not installed. Fix it, or untick GPU Load command. Its output is in `~/.cache/srs/gpu-load.log`. |
| Find says there is no report | Run **SRS Full System Report** first. |
| Device names show "Unknown Device" | Your `hwdata` package is old. Update it (new hardware is added to `pci.ids` / `usb.ids` regularly). |
| Panels update too often / use CPU | **Options -> Update interval** -> 2 or 5 seconds, or Paused. In the main window you can also turn off the **Live** switch of one tab. |
| CPU Tuning says "not read", or a CPU item says to restart SRS's GPU service | The ryzen_smu or `msr` driver was loaded after SRS's GPU service started, so the service did not get its files. Run `sudo systemctl restart srs-burnerd.service` (or restart the PC), then refresh. |
| The MSR Viewer says "MSR reads are not set up in SRS's GPU service (it needs systemd 253 or newer)" | The service gets each CPU's MSR file from systemd (`OpenFile=`), which needs systemd 253 or newer. Check `systemctl --version`. On an older systemd the page shows the list from the last **Run as root** instead. |
| EC Registers (live) says "the EC reader (ec_sys) is not loaded" | Run `pkexec srs-root --ec-sys load` (read only), then Refresh. SRS offers to unload it when you quit. If the kernel has no `ec_sys` module the page says so and shows the copy from the last Run as root, labelled not live. |
| "srs-root is reading the memory controller; try again in a few seconds" | `srs-root` and SRS's GPU service take turns reading the memory controller. Wait a moment and press Refresh. |
| A CPU check will not start | Another SRS load (a Core Cycler run, Stress & Burnin, a GPU test, a Burner search, a memory test or another CPU check) is running: Start says which. Another program's benchmark is only a question ("Start the check anyway?"). |
| I cannot find an item | Type part of its name or its id into the search box (**Ctrl+F**), or look under **All N items** on the page. |
| Memory Test warns "The area can't be fully locked" | Linux lets your user lock only a small amount of memory (`ulimit -l`, often 8 MB), so part of the test area could be moved to swap and is not tested; the result is orange. Raise the limit with one line in `/etc/security/limits.d/` (`you  -  memlock  unlimited`: replace `you` with your user name, never use `*`; `unlimited` lets all that user's programs lock memory), log in again and run it again ([9.26](#926-memory-test)). In a Snap or Flatpak SRS cannot raise the limit from inside: run SRS from a normal install for a fully locked test. |
| Memory Test says "Linux's out-of-memory killer ended the test", or "stopped to protect the desktop" | The PC ran short of memory while the test held most of it. Close programs (the warning at Start lists the memory-hungry ones), test less (**More options -> Memory**, or `--memory-gb`) or leave a bigger margin (`--headroom-mb`). The result is orange: less was tested, and it is not an error in the RAM. |
| Memory Test: the safety net gave memory back ("the area was reduced") | Free memory fell below 512 MB or the memory pressure rose above 10 %: the test returned one worker's share a second to the desktop until more than 1.5 GB was free. Close programs and run again for a full test ([9.26](#926-memory-test)). |
| `-save=[...]` gives "no matches found" in zsh | Quote it: `sysreport-search '-save=[cpuid]'` (the brackets are a pattern in zsh). |
| Ping item hangs a moment | It waits for your router to answer. Normal. |
| The CUDA rows say "the CUDA driver refused the built-in kernels ..." | Your graphics driver (or ZLUDA version) does not take SRS's pre-built CUDA tests. With an NVIDIA graphics card: install the runtime compiler from **Options -> NVIDIA CUDA toolkit for GPU tests...**, see [9.20](#920-the-nvidia-cuda-toolkit-optional). Without one (ZLUDA): the toolkit is not offered and would not be used - update ZLUDA, and please report its version. |
| SRS asks about the NVIDIA CUDA toolkit | Only once, before the first CUDA run, when it is not installed, and only on a PC with an NVIDIA graphics card. **Not now** or **Don't ask again** is fine for most people; the CUDA tests are built in. |
| The CUDA toolkit install says the package database is locked | Another install or update is running. Let it finish, then use **Install...** again. |
| OpenCL FP64 rows say "this OpenCL driver has no FP64" | That driver (often Mesa's Rusticl) has no double precision. Normal; another OpenCL driver (for example ROCm's) may have it. |
| Something here did not help | Please report it: [18.1](#181-reporting-a-problem-42). |

### 18.1 Reporting a problem (4.2)

**In plain words:** if SRS crashes, does something the guide does not describe, or shows a wrong value for your
hardware, please tell the author on GitHub. SRS shows you the way; it never sends anything by itself.

**How:** **Menu -> Report a Problem...** (between User Guide and About SRS), or the **Report a Problem...** button on
the About tab (Tools page) or on the classic About panel. A short window comes first:

- It says what opens: the page on GitHub where you choose a form - **Bug report**, **My hardware shows something
  wrong**, or **Suggest an explanation** (for a line on Problems and errors). Sending a form needs a free GitHub account.
- It says what the form asks for: your **SRS version**, and if you can, a **saved report**: **Menu -> Save Report**
  with **Options -> Redact** on (the default) hides serial numbers, MAC addresses and your PC's name. IP addresses,
  Wi-Fi names and folder paths (which can hold your user name) are not hidden, so check the file before you post it
  ([17](#17-privacy-before-you-share-a-report)).
- It shows your version line (`sysreport-search 4.3.3 (...)`, the first line of `sysreport-search --version`).
  **Copy version** puts it on the clipboard (the window stays open), ready for the form's "SRS version" box.
- **Open the report form** opens <https://github.com/eugenesflanagin-spec/srs-sysinfo/issues/new/choose> in your web
  browser. **Cancel** opens nothing.

**Which report to add:**

| Form | Report | How |
|---|---|---|
| Bug report | Optional, the default items | **Menu -> Save Report...** (Ctrl+S), or `sysreport-search -save=srs-report.txt`. Paste it into "Saved SRS report (redacted)"; if it is too long for that box, drag the file into "What happened?". |
| My hardware shows something wrong | Required, every item | **Menu -> Save All Items...**, or `sysreport-search '-save=[all]' --redact > srs-report.txt` (the quotes matter in zsh and fish). Drag the file into "Saved SRS report (redacted)". Use **Menu -> Run as root (srs-root)...** first for the values that need root. |
| Suggest an explanation | Not needed | On Problems and errors, **Copy for a bug report** copies the line with identifiers removed ([6.17](#617-problems-and-errors-31)). |

**From the command line:** `sysreport-search --report-issue` prints the same: the address, your version line and the
command that saves a redacted report. It only prints; it opens and sends nothing.

**What SRS never does:** it sends no report, adds nothing about your PC to the address, and has no telemetry. Only
what you type or paste into the form leaves your PC, when you press the form's own Submit button.

**Options:** none. If the browser does not open (no `xdg-open` on the PC), SRS says so and shows the address to copy.

**Words used:** *issue* - GitHub's name for a report; *redact* - hide identifiers by replacing them with `XXXX`.

## 19. Uninstall

- **Arch:** `sudo pacman -R srs-sysinfo`
- **AppImage:** delete the `.AppImage` file.
- **Flatpak:** `flatpak uninstall --delete-data io.github.eugenesflanagin_spec.srs_sysinfo`
  (`--delete-data` also removes its settings in `~/.var/app/`).
- **Snap:** `sudo snap remove srs-sysinfo`
- **Generic tarball:** remove the files you copied (the tarball's file list), for example from
  `/usr/local/bin` and `/usr/local/share`, and any unit you placed in `/etc/systemd/system`.
- **Before uninstalling**, if you enabled "Refresh root data at boot":
  `sudo systemctl disable srs-root@$USER.service`
- **Before uninstalling**, if Boot Check's login check is on (4.3): untick Options -> **Check each boot and tell me what
  changed** (or delete `~/.config/autostart/srs-boot-check.desktop`).
- **Before uninstalling**, if you chose a start-up profile: `sysreport-search burner startup off` (or Stop using at
  start-up on the Profiles page); `sudo /usr/lib/srs/srs-burnerd --remove` also deletes what the GPU service kept.
- **The GPU service**, if you set it up: removing the package (Arch, Debian / Ubuntu, Fedora / openSUSE; not an
  update) runs `srs-burnerd --remove` for you. That switches the service off and deletes its list of allowed users
  with the accepted agreement, the start-up profile and, on a PC with an NVIDIA card, the unit's NVIDIA drop-in
  (`/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf`). If you install SRS again, you set the service up
  and accept the agreement again. Two things stay, and the removal says so: the limits files in `/etc/srs-burner` (`limits.conf`
  from `--set-limit`, and `cpu.conf` with the CPU's lowest CO and other CPU limits) and the service's notes in
  `/var/lib/srs-burnerd` (how each card was before SRS's first change, fan notes). The administrator's acceptance of the
  CPU agreement goes out of `cpu.conf` with the rest. If a CPU session (CPU Tuning, `cpu-tune` or the CO Search) was
  still open, the removal first puts its start values back (CO, limits, boost, highest clocks; each read back; tried again;
  no new try after 30 s; one under way finishes, so it can take about a minute) and says so; only if that does not succeed does it warn: restart the PC to be sure the BIOS values
  are back. Delete them if you like: `sudo rm -r /etc/srs-burner /var/lib/srs-burnerd` (on Debian / Ubuntu
  `sudo apt purge srs-sysinfo` does it).
- **The graphics card keeps SRS's values until the PC restarts.** If SRS changed the card since the PC was started (a
  kept trial, a start-up profile), removing SRS does not put the card back - the removal says so. Restart the PC to get
  the card's factory settings (or LACT's) back.
- **Generic tarball:** it has no removal step of its own. Run `sudo /usr/local/lib/srs/srs-burnerd --remove` (or the
  path you installed it to) before you delete the files, or delete `/etc/srs-burner`, `/var/lib/srs-burnerd` and the
  drop-in by hand, then run `sudo systemctl daemon-reload`.
- **Your data** (optional). Look before you delete: `~/.local/share/srs/lact-backups/` holds the
  copies of LACT's settings file that SRS kept before its changes, `~/.local/share/srs/power.db` is
  the Power & Cost history, `~/.local/state/srs` holds the searches' records, `~/.config/srs/gpu-profiles`
  your SRS Burner profiles, `~/.local/share/srs/lact-export` the files Save for LACT wrote and
  `~/.local/share/srs/burner-samples` the sample sets you kept for the chart. Copy anything you
  want to keep, then:
  `rm -r ~/.config/srs ~/.cache/srs ~/.local/state/srs ~/.local/share/srs ~/sysreports` and
  `rm -f ~/.config/autostart/srs-gui.desktop ~/.config/autostart/srs-burner-startup.desktop ~/.config/autostart/srs-boot-check.desktop`

## 20. FAQ

**Is this SIV?**
No. It is an independent Linux program modelled on SIV's layout and items. It contains nothing from
SIV and is not connected with RH Software.

**Does it need root?**
No. It always runs as your user. Root is used only by the optional `srs-root` helper, once, to save
root-only data for you.

**Can it harm my PC?**
The viewer is read-only. The burn-in and benchmarks load the CPU like any stress tool; they ask first,
stop at a temperature limit (default 90 C) and stop when you close the window. The task manager
pages of The Big Top (2.5) can end or pause programs, stop services and turn startup items off, but
only when you click, and they ask first; they never touch PID 1 or kernel threads, never suspend SRS
itself, and Startup Apps never writes outside your home folder, keeps removed entries in a trash and
has Undo and Restore Default ([6.14](#614-the-performance-tab-a-task-manager)).

**Why don't I see the tray meters?**
They are off by default. Turn them on in **Menu -> Options -> Customize Task Manager (Performance tab,
tray meters)... -> Live Telemetry Icons** ([11.1](#111-live-tray-meters-and-the-task-manager-settings)).
If they are on but not visible, they may be under the tray's arrow: on Plasma, right-click the arrow >
**Configure System Tray > Entries** and set the SRS meters to **Always shown**. On GNOME the
AppIndicator extension must be on.

**What is The Big Top?**
A live window for the whole PC and each graphics card (Ctrl+G, or the button next to the search box).
Its GPU tabs are a C reimplementation of amdgpu_top; see [6.13](#613-the-big-top-live-pc-and-gpu-activity).

**Why are there items that say "not present"?**
They are SIV items for hardware most PCs do not have (Itanium, IPMI, RAID cards...). SRS keeps them
so the item list matches SIV's.

**Why "Linux" where SIV says "Windows"?**
SIV's "Windows" button opens its operating-system panel. On Linux that is Linux, so the classic view's
button says **Linux**. The item itself is called **General Info** (id `windows`, as in SIV); in the
main window it is the first tab of the **Operating system** page.

**Where is the window from SRS 1.1?**
It is the **classic view**: **Menu -> Classic View**, the **Classic view** button under the sidebar,
or `srs-gui --gui-classic`. Tick **Options -> Start in classic view** to make it the default.
Nothing was removed: both views show the same items.

**Can I use it over SSH or in a script?**
Yes. `sysreport-search` needs no desktop. See [CLI-REFERENCE.md](CLI-REFERENCE.md).

**Do I need the NVIDIA CUDA toolkit?**
Almost certainly not. Since 2.3 SRS's CUDA tests are built in. The toolkit (its runtime compiler,
NVRTC) is only a fallback when the graphics driver refuses them. If SRS asked and you said **Not
now** or **Don't ask again**, you can install it later from **Options -> NVIDIA CUDA toolkit for
GPU tests...**. With ZLUDA, do not install it - see [9.20](#920-the-nvidia-cuda-toolkit-optional).

**Where do device names come from?**
From the hwdata project's `pci.ids`, `usb.ids` and `pnp.ids` lists on your system, and the systemd
hardware database. They are not part of SRS.

**Does it run on ARM?**
The command line builds for aarch64 (`make all`), and the viewer is plain C. The release packages are
x86-64.

## 21. Glossary

The full A-Z glossary is in [GLOSSARY.md](GLOSSARY.md). The Section Reference explains each term the
first time it uses it.
