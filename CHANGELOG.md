# Changelog

SRS is a Linux system information viewer inspired by SIV64X (System Information Viewer), built to improve on it
and shared freely with the Linux and open-source community.
SIV is by Ray Hinchliffe, RH Software (https://rh-software.com); SRS is not affiliated with RH Software.

## 4.3.3 - 2026-12-28

A speed update to SRS 4.3.2, with one security fix in `srs-sysreport`.

### Improved

- **SRS starts a little sooner and does less in the background.** The window appears about 0.15 seconds earlier: the
  Storage Benchmark's folder button, which lists every drive, is made when that page is first opened. Pages that are not
  on screen and run nothing are no longer redrawn every second; they are brought up to date when you open them. The
  readings, the charts' history, running tests and the temperature stop go on as before.
- **Memory of closed tabs is given back** to the system a few seconds later, never while a test runs.
- **Reports are written faster**: the default report in about 1.4 instead of 1.8 seconds on the author's PC, the
  **Font families** page about four times as fast. SRS asks other programs fewer times for the same answer.
- **Run as root reads the memory controller's settings in about half the time** (measured on a stand-in).

Benchmarks and their scores are unchanged, so earlier results stay comparable.

### Fixed

- **`srs-sysreport`: the part that runs as root no longer writes into your report folder.** Another program running under
  your own account could have placed a link there before you typed the password, and the root part would have overwritten
  the file it pointed to. It now collects in a folder of its own and your account unpacks the files. If you do not use
  `srs-sysreport` (the menu entry **SRS Full System Report**), you were not affected.
- **An identifier on a very long line of a file or a program's output is masked before the line is cut**, so its first
  part can no longer stay readable.
- **The tray menu says Hide to Tray as soon as a page chosen there has brought SRS up**; it still said Show SRS, and hiding
  took two clicks.
- **About 140 messages, tooltips and help texts are in plainer English**, most of them in Memory Test, Core Cycler, CO Search
  and SRS Burner. For example, the Memory Test's line about swap says at once whether the result is affected.
- **The guide and the command-line reference match the program again** in about twenty places: the lists of tabs and menu
  entries, the default of **Minimize hides to tray** (it is on), and the `burn` options in the manual page.

## 4.3.2 - 2026-12-26

A privacy update to SRS 4.3.1: please update before you share a report.

### Fixed

- **Redacted reports hide identifiers in the other forms found in a review of the program.** With **Redact identifiers** on (the default),
  some values were still readable because a program prints them in another form than the one SRS looked for. Now masked
  too: the PC's name in capitals (its NetBIOS name on **DNS Names**) and without its domain, the PC's descriptive name
  and location and your full name on that page, the short serial of an NTFS volume, a drive's WWN or EUI-64 as
  `smartctl` groups it, the ID in LUKS and LVM device names, the serial at the end of an NVMe subsystem name, Bluetooth
  addresses in sound device names, and the network address inside a PCIe Device Serial Number or a firewall log line.
- **Passwords in environment and proxy values are hidden.** `user:password` in front of an address's `@` (also without
  `http://`, and with an `@` in the password), values that hold `password=` or `pwd=`, and variables whose name ends in
  PWD (`MYSQL_PWD`) were shown on the **Environment** and **Proxy** pages and in saved reports, redacted or not.
- **The window looks for identifiers again at every save and copy.** It read them once, so the serial number of a drive
  plugged in later, or one that came with **Run as root**, was not masked until SRS was started again.
- **Explain an Error and Boot Check hide your login name under `sudo`, `pkexec` and `doas`** (`sysreport-search explain`,
  `boot-check`): they looked for root's name instead.
- **A report that could not be written is no longer passed off as saved.** Save Report now shows an error that names the
  file and the reason, and `-save` ends with exit code 2, also when the disk fills up while the report is written.

**Reports saved with an earlier version can hold these values.** If you posted one in public, look through it, and
change a password that was in it.

## 4.3.1 - 2026-12-23

A small update to SRS 4.3.0: one fix and one row that is now read.

### Fixed

- **Redaction keeps SRS's own names readable.** With **Redact identifiers** on, every identifier of the PC (its name,
  serial numbers, asset tags) is masked wherever it stands as a whole word. When such a value was also an ordinary word
  of one of SRS's own names (a page, a tab, a feature), that word was masked inside SRS's labels too, and the label
  could not be read. A list of SRS's own names (among them Boot Check, Core Cycler, Curve Optimizer, Cache & Memory and
  the X3D V-Cache names) now stays as it is; other labels are masked as before. The value is still masked everywhere
  else (the host name rows, `\\NAME` in titles, journal lines), and a value that is a whole name by itself is always
  masked. The CPUID page's brand-string pieces are covered too.

### Changed

- **Boot Check reads the Mesa version.** The **Mesa** row said "not readable here" on every PC. It now shows the version
  of the installed Mesa driver library and, for a build from git, its commit, for example `27.0.0-devel (git-0123abcd45)`.
  Nothing is run and no GPU is touched: the library's file name is read and its text is searched. It stays "not readable
  here" with Mesa older than 24.2, with no Mesa, with two different versions installed side by side, and inside a Flatpak
  or snap, whose own Mesa lies elsewhere; it says "not readable here (the Mesa library could not be read)" when the
  library is a symbolic link, empty or cannot be read. The row is read once per start-up, at the first login, so it appears from the first
  start-up after this update. Good settings marked with 4.3.0 hold no Mesa version: mark them again to have a Mesa
  change compared with them. Against the previous start-up it is compared from the second start-up after the update.

### Known limits

- Tested with automated tests on made-up data and on one PC (Arch-based, Mesa built from git). Other distributions' library
  folders are listed in the code but were not tried on a real PC. Untested hardware and systems may have bugs - please
  report them on GitHub (issues), with a saved (redacted) report.

## 4.3.0 - 2026-12-22

An update to SRS 4.2.2 with two themes. **Boot Check** tells you, after each start-up, which settings are not what they
were (after a BIOS update, a CMOS reset or a restart you did not expect: memory speed, timings, FCLK, EXPO, Curve
Optimizer, PBO limits, the GPU's offsets and power limit, the BIOS itself) and how the last start-up ended. **Benchmarks
that explain their numbers:** every result is compared with your last and your best run (**vs last** / **vs best**, with
a band for normal run-to-run variation), says when another program was busy during the run, names the software settings
it ran under (the **run conditions**) and warns when one of them lowers results, and Cache & Memory says when RAM speed
is much lower than your usual. Smaller parts: the **X3D V-Cache** panel and **Where Interrupts Land** (two new tabs of the
Processor page), **Run on** one CCD for the CPU Benchmark and Cache & Memory on two-CCD AMD chips, a note under a core in
the Core Cycler and the CPU checks when that core also handled most of one device's interrupts, the AMD overclocking
interface (AOD) line, amd-pstate's newer settings, a PCIe power-saving summary, a laptop's battery charge limits, and a
tighter system call filter for SRS's GPU service. Everything new only reads: SRS 4.3 adds no write to any hardware,
firmware or system setting.

What was tested, and where. Everything was checked with SRS's automated tests on made-up hardware, with the real graphics
card hidden from them: made-up `/sys` and `/proc` trees (one- and two-CCD Ryzen chips, Intel and Arm CPUs, laptops with a
battery, PCI devices with and without ASPM files), made-up journals and start-ups for Boot Check, a stand-in notification
service and stand-in programs (`systemctl`, `srs-gui`). The benchmark tests run a real load: a tenth of a second to a few
seconds on the real CPU, at the lowest priority, with made-up CPU layouts and settings (Cache & Memory sizes its blocks
from the real caches). The author's PC is a desktop with a one-CCD Ryzen 7 7800X3D, a Radeon RX 9070 XT and KDE Plasma.

**Untested hardware may have bugs.** These were never tried on the real thing, so some lines may read wrong there:

- **Two-CCD X3D chips:** the X3D panel, the interrupt note and Run on were tested on made-up two-CCD trees only. A
  two-CCD chip with one CCD taken offline is described as a one-CCD chip.
- **Laptops:** the battery charge limits were tested on a made-up laptop only.
- **Kernels with amd-pstate's dynamic EPP or floor frequency, and boards with an AMD overclocking interface driver:**
  made-up `/sys` only.
- **Intel CPUs:** the run conditions and the Turbo sentence were tested on made-up trees only. amd-pstate passive mode:
  made-up trees only; guided mode: not tested.
- **Boot Check's login notification** was tested with a stand-in notification service only: a real login on KDE Plasma,
  GNOME or any other desktop is untested, and so is the hand-over inside a real AppImage (stand-in files only).
- **How the last start-up ended:** the graphics-card reset is recognised for AMD cards (the amdgpu driver's lines) only;
  the kernel-error, hardware-error and watchdog endings and the rule for rasdaemon's records were tested on made-up
  journals only. The chipset's reset-reason fault bits are trusted as the kernel prints them: kernel 7.4 clears them
  after reading, but an older kernel that printed them without clearing could repeat an old fault after a later crash.
- **Radeon RX 7000 (RDNA 3) cards** set a top GPU clock, not a clock offset: Boot Check records the offset only, so a
  change of the top clock is not noticed (the row says "not on this card").
- **Hyper-V and Xen guests:** their lines in Where Interrupts Land were written from the kernel's source and tested on
  made-up lines only.
- **SRS's GPU service with its new deny line** was checked with its test build and with `systemd-analyze` only; the
  installed service has not yet been run with it, on the author's PC either.
- **systemd 255 (for example Ubuntu 24.04):** the new deny line was checked against a stand-in for systemd 255, not a
  real one. If `systemctl status srs-burnerd` shows a warning about SystemCallFilter, please report it.
- **NVIDIA PCs:** the nine newly denied system calls were not checked against NVIDIA's NVML library. If it needs one of
  them, GPU tuning requests fail with an error that names EPERM; please report it.
- **A kernel built without `CONFIG_PROC_CHILDREN`** (rare): a still-running child program of a benchmark is counted as
  another program that was busy.

Memory interleaving, the Mesa version and the boost clock limit (Fmax) read "not readable here" on every PC (see Known
limits). If you see something wrong, please report it on GitHub (issues), with a saved (redacted) report.

### Added

- **New: Boot Check - what changed since your good settings.** After a BIOS update, a CMOS reset or a restart you did
  not expect, SRS tells you which settings are not what they were: memory speed, timings, FCLK, EXPO, Curve Optimizer,
  PBO limits, boost, energy preference, the GPU's offsets and power limit, and the BIOS, board, AGESA, CPU, memory
  modules and VBIOS themselves. Mark your settings as good once (**Mark as my good settings?** on the page, or
  `sysreport-search boot-check --accept`), and from then on every start-up is compared with them and with the start-up
  before. It also says how the last start-up ended. It only reads: no setting is ever changed. The BIOS, memory and
  ending rows need srs-root's data from this start-up (Options > **Refresh root data at boot**, or Menu > Run as root);
  the Curve Optimizer row needs SRS's GPU service.
- **The Boot Check page in srs-gui** (Operating system > All N items > Boot Check; the notification's **Open Boot
  Check** opens it, as does `srs-gui --gui-open=bootcheck`): how the last start-up ended (its last warnings fold out),
  what changed since your good settings as a table (Setting, Good settings, This start-up, **Keep**), what changed since
  the previous start-up, and everything this start-up has. **These are my good settings** (**Mark as my good settings?**
  while there are none) and **Keep** store this start-up and mark it, with the same sentences as `--accept` / `--keep`;
  marking is refused while only the ending is known, and srs-root's data that arrives after the page was read is picked
  up when you press them. **Show older boots...** compares any stored start-up with the one before it. Two options:
  **Also tell me after a normal shutdown** and **Also tell me about kernel and boot-option changes**. When **Refresh
  root data at boot** is off, the page says what that leaves out. Opening the page stores nothing, makes no folder and
  never counts as being told; its reading runs in the background (up to a minute when the system journal has to be
  read).
- **`sysreport-search boot-check`** prints the page (`--json` as one JSON object), `--accept` marks this start-up's
  settings as good, `--keep KEY,...` keeps just some changes (such as a new BIOS), and `--notify` is the login check.
  Exit status 0 nothing to report, 1 something changed or the last start-up did not end normally, 2 an error, 3 the
  notification could not be shown. The report item `[bootcheck]` (Operating system page) is the same page as text; it
  stores nothing and sends nothing.
- **One notification per login, each change told once.** "Changed since your good settings: memory speed 4800 MT/s (was
  6000 MT/s), Curve Optimizer core 3 +5 (was -15). BIOS 1817 re-flashed (same version, new date)." Settings first, then
  the BIOS and other identity changes, at most six, then "and N more". After a start-up that did not end normally the
  title is "The last start-up did not end normally" and the text starts with how it ended. Kernel, command line,
  microcode, scheduler and firmware changes are shown on the page, and normal shutdowns too, but they are told only when
  you tick **Also tell me about kernel and boot-option changes** / **Also tell me after a normal shutdown** on the Boot
  Check page (both off). srs-gui shows the notification (`srs-gui --boot-check-notify FILE`, no window) with the buttons
  **Open Boot Check** and **Keep this change**. When it cannot be shown, the text is printed and the next login tries
  again. The login check waits until the desktop has settled (at most 2 minutes): until LACT and SRS's own start-up GPU
  profile have been applied, and while SRS's GPU service is still starting, so the stored values are the ones you run
  with. The base clock is measured, so it reads "about 104 MHz". When srs-root's data comes late (the boot unit still
  running at login), a small helper waits for it at idle priority, checks every 30 seconds for up to 15 minutes, and
  then tells only what it adds: so a second notification can follow in the same login. If SRS had to read the ending as
  you because srs-root's data was not there yet, srs-root's answer replaces it when it arrives, and you are told again
  only if it is a different kind of ending.
- **New option: Options > Check each boot and tell me what changed.** Ticked, SRS writes
  `~/.config/autostart/srs-boot-check.desktop`, which runs the login check (`sysreport-search boot-check --notify`, the
  sysreport-search of the same SRS install by its full path, so it also works when SRS is installed outside your PATH)
  at login (GNOME waits about 20 seconds first); the entry is hidden from the application menus, and unticking removes
  it. The choice is saved as `Boot Check At Login` in `~/.config/srs/SRSDEF.ini`. **On a new install it comes on by
  itself** the first time srs-gui starts with **Refresh root data at boot** on, or when that option is turned on.
  **After an update from an older SRS it stays off** and nothing is added to your autostart folder: the Boot Check page
  shows "Check at login is off." once, with a **Turn it on** button (and a small close button to leave it off; the new
  key `Boot Check Login Hint` in SRSDEF.ini remembers that the line was answered). Once it is on or off SRS keeps your
  choice and never writes the entry back by itself, also when you delete the file by hand. Without the boot unit it
  stays off until you tick it. Inside a Flatpak or Snap sandbox it is greyed out ("needs a session with root data") and
  nothing is written. In the AppImage the entry starts the AppImage file, and the login check hands its notification to
  the AppImage's own srs-gui (or to the AppImage file itself), so it needs no srs-gui on PATH; after you update or
  rename the AppImage, start SRS once and the entry follows the new file. Where the boot-time service is not installed
  (the AppImage), the option's tooltip says that the BIOS and memory rows are then read only when you use Run as root,
  once after each start-up.
- **How the last start-up ended, in one plain sentence** (on the Boot Check page and in the notification). For example:
  "The last start-up ended normally: Plasma's Shut Down at 08:37.", "The last shutdown started at 08:37 but did not
  finish: the last thing it was waiting for was X.service (last entry 08:39:02).", or "The PC lost power or froze: no
  shutdown was recorded (last entry 14:49:08). A power cut, a tripped breaker, a freeze or a hard reset look the same from
  here." Also a kernel error ("The last start-up ended after a kernel error (panic, Oops or BUG) at 08:37."), a
  hardware error, a graphics card reset and a watchdog that fired; when no shutdown followed one of these, the sentence
  adds "No shutdown was recorded after it (last entry 08:37:58)." A crash record in pstore counts only when it was
  written at the end of that start-up (or saved by systemd-pstore in the first minutes of the next one); SRS lists both
  `/sys/fs/pstore` and `/var/lib/systemd/pstore`, names, sizes and dates only. "Did not finish" is said only on a PC
  whose earlier shutdowns logged a line that proves a good shutdown is recorded there (a successful unmount, a "Reached
  target" line or the journal's own last line); a "Failed unmounting" line is not such proof. Without it the sentence
  reads "The last start-up ended normally at 08:37 (no 'finished' line was logged)." On a PC whose journal records no
  shutdown at all (none in the last three or more start-ups), the "lost power or froze" sentence says so ("This PC's
  journal recorded no shutdown for the last 5 start-ups either, so it may not record them at all.") and no notification
  is sent for it. SRS reads srs-root's boot data when it belongs to this start-up; without it, or when srs-root could
  not read the journal in time, SRS reads the journal as you, which needs an account that may read the system journal
  (the systemd-journal, adm or wheel group). If yours may not, the sentence says so and no notification is sent. Times
  are local: "08:37" for today, "Sat 08:37" for another day.
- **The Overview's "Is my PC OK?" list has a Boot Check line** once this start-up is stored and good settings are
  marked: "No changes" or "N settings changed since your good settings", and whether the last start-up ended normally
  (without good settings, only when it did not). It uses only what is stored.
- **Memory interleaving is shown as "not readable here".** On AMD Ryzen CPUs it can only be read by writing to the chip,
  and SRS never does that, so it is not among the compared settings. If it is off, the Cache & Memory result's "much
  lower than your usual" line (below) is the sign to check.
- **Boot Check records the X3D cache preference switch** (`os.x3d_mode`, label "X3D cache preference switch") as a
  software setting on PCs whose kernel has it; other PCs have no such item.
- Boot Check's identifiers (such as the disk UUID in the kernel command line) are masked like a saved report unless
  `--no-redact` is given. The lines it quotes from the last start-up's journal (the ending's sentence, the last
  warnings) also hide IP addresses and your user name; UUIDs and MAC addresses are also recognised inside escaped unit
  names (`\x2d` for `-`). A value too long to store is cut at a space, never in the middle of an option. Boot IDs are
  never shown. Everything stays in `~/.cache/srs/boot-check` (the last 30
  start-ups) and `~/.local/share/srs/boot-check` (your good settings).
- **vs last and vs best on every benchmark result.** Every benchmark result now ends with a **Compared with earlier runs**
  table: each measured row in the result's own words (for example "Memory read", "Page fault, 4 KiB page"), this run's
  value, **vs last** and **vs best** (for example `+4.7 %`, `-2.1 %`, `-` when there is nothing to compare with yet).
  It compares with the last and the best earlier run of the same test, with the same options and the same build flavour
  (such as `x86-64-v4`). Green is better and red is worse (for times and latencies lower is better); a change within the
  row's normal run-to-run spread is grey and marked `~` (+/- 3 % until a row has 5 earlier runs; after that the band is
  three times the row's usual run-to-run spread over its last 20 runs - about how far a typical run lands from your
  middle result - and never under 1 %). A run where another program was busy is never the best, and is marked `(busy)`
  when it is the last. Under the table the result says when it compared with an **older run** (a Benchmark History line
  from before 4.3: matched on the test, the row, the settings and the build where the line has them; for Cache & Memory
  only the four latency rows, see Known limits), which BIOS settings changed since that run
  (`settings changed since that run: FCLK, CO - see Boot Check`, when Boot Check has a snapshot of both start-ups), and
  when that run had other run conditions (`conditions differed: tuned profile powersave → throughput-performance`). The
  same table is in the window, on the command line and in the saved result (`~/.cache/srs/bench-<name>.txt`). The rows
  are kept in a new file, `~/.cache/srs/bench-rows.tsv`, only ever added to. **CPU Checks > Efficiency** shows the same
  two columns on its **Work per joule** row.
- **Every benchmark result says when another program was busy during the run**: for example "Warning: another program
  was busy during this run: amiberry used 58 % of one core (4 % of the whole CPU): results will be lower", in orange right
  under the result's title, in the window, on the command line and in the saved result. The rule: other programs
  together used 10 % or more of the whole CPU, or one program used 50 % or more of one core (the same rule and the same
  measuring as the CPU checks). SRS's own programs and the kernel's own threads never count. Every benchmark does this:
  CPU Benchmark (every mode), CPU IPI Delay, Memory Latency, Cache & Memory, CPU Compute, Crypto, Prime Sieve, SRS Pi,
  OS Latency, Everyday Work, Storage, Storage SLC cache, Network, GPU Benchmark, GPU Burnin and GPU Compute comparison.
- **Run conditions on every benchmark result.** A line under the title names the software settings the run used, read
  when it starts: `Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range
  426-5053 MHz, tuned cachyos-gaming, scheduler scx_lavd, THP always` (a storage run adds the drive's I/O scheduler; what
  this PC does not have is left out). When one of them lowers results, an orange warning follows: boost off, the
  governor powersave where no EPP is in use, or the highest CPU clock capped below the CPU's top (a clock pinned at full
  speed is not a warning). On Intel the first one reads "Turbo was off during this run (switched off, or this CPU has
  none) - results may be lower than with turbo.", because Linux shows a CPU without turbo and a CPU with turbo switched
  off the same way. The command line also prints the warning on standard error as the run starts. When they
  changed while the run was going, a line `Run conditions changed during the run: ...` says what changed (then → now).
  The run always goes ahead. (Idea from archmode.)
- **Cache & Memory says when RAM speed is much lower than your usual**: "RAM copy speed is much lower than your usual
  82 GB/s - check memory interleaving and channels in the BIOS" (an orange Check line; one for write, one for copy, or
  both), when RAM write or copy speed is more than 30 % below the median of your last 5 good runs measured alike (the
  same memory speed, MB unit, threads, vector code, RAM write method, RAM block size and CCD). A good run: no other
  program busy, not stopped, every test run, no "not valid" RAM result. It needs at least 3 good earlier runs and the
  memory speed from the root data; it is never in the Boot Check notification.
- **Benchmark History keeps more.** `~/.cache/srs/bench-history.tsv` has six more columns after `build`:
  `other_cpu_pct`, `busiest` and `busiest_core_pct` (how busy other programs were and the busiest one), `mem_mts` and
  `mb_bytes` (Cache & Memory's memory speed and MB unit) and `conditions` (the run conditions as one token, such as
  `gov=performance;epp=performance;boost=1;...`). No field is ever empty (`-`). The history view has an **Other
  programs** column (**BUSY:** in orange when another program was busy), shows the run conditions where they change and
  the warning under a run that one lowered, and ends with **Newest run of each test, compared with earlier runs**;
  `sysreport-search '-save=[bench-history:json]'` gives that part as JSON (`vs_last_pct`, `vs_best_pct`, `settings_note`,
  `cond_note` per row, `conditions` per run). Cache & Memory's settings text names `mw=stream` and `mem=<N>MiB` only when
  they are not the default, and a result with a RAM value that is not valid ends with `RAM-NOT-VALID`. The settings of
  Storage Benchmark and the SLC cache test carry the kernel's name for the drive next to its model
  (`drive=<model> dev=nvme1n1 fs=...`), so two drives of the same model are never compared with each other.
- **Run on one CCD** for the CPU Benchmark and Cache & Memory on AMD CPUs with two CCDs, from the Ryzen 5000 series on:
  a **Run on** drop-down on both pages (**whole CPU**, the default; **CCD 0 (V-Cache)**; **CCD 1**) and `--run-on
  all|ccd0|ccd1` on `bench` and `cachemem`. On one CCD only the benchmark's own threads are kept on that CCD's CPU
  threads while it runs; nothing on the system changes. The result says "Ran on: CCD 0 (V-Cache)", Benchmark History
  records `ccd=0`, a CCD run is compared (vs last, vs best, "your usual") only with runs on the same CCD, and Cache &
  Memory sizes its cache tests by that CCD's own caches. A CCD the CPU does not have (settings from another PC, any CCD
  on a one-CCD chip) or one SRS may not use (`taskset`, a cgroup) is refused before the run starts. Not shown on CPUs
  with one CCD, on Ryzen 1000 to 3000 (there SRS cannot tell the CCDs apart: one CCD can hold two L3 caches; `--run-on`
  says "needs a Ryzen 5000 or newer AMD CPU with two CCDs"), on Threadripper / EPYC, or on Intel and Arm (but see Known
  limits for one laptop chip). The choice is kept per page (`Benchmark Run On`, `Cache Memory Run On` in SRSDEF.ini).
  (Idea from x3d-toggle.)
- **The CPU checks also warn when one other program kept a core busy** (Boost by core count, Clock stretch & frequency,
  V/F picture, Efficiency): when other programs together stayed under 10 % of the CPU but one kept 50 % or more of one
  core busy over the whole check, the warning names it in the same words as a benchmark, and the result in plain words
  says "amiberry kept one core 58 % busy during this check, so these numbers are lower than they should be. Run it again
  when the PC is idle." A program whose threads together used more than one core reads "amiberry kept 1.8 cores busy
  during this check". It never stops a check.
- **A note under a core when it also handled most of one device's interrupts** (Core Cycler; the CPU checks' Clock
  stretch & frequency and V/F picture's one-core steps): "Interrupts: core 3 also handled most of the NVMe interrupts
  during this test (41,000) - results on this core can be a little lower", when the core under test handled at least
  1,000 of one device's interrupts a second and more than half of that device's during its turn. When the PC has more
  than one device of that kind, the note names the device ("most of nvme0's interrupts"). Information only: it
  never changes a pass or fail, a verdict or a colour. It is in the report (`sysreport-search cycle`,
  **Copy report**, the saved summary; `sysreport-search cpu checks`, **Copy result**, **Save result**) and at the end of
  the core's **Details** in the Checks tab. In the Core Cycler it stays with its core in the saved run, so Resume,
  another SRS window and the Core Cycler report item show it too, and in the tab it is the row's tooltip. When
  identifiers are hidden, a network device named after its MAC address (`enx...`, `wlx...`, `wwx...`) keeps only the
  maker's half: in a saved report, in every Copy (the Core Cycler's **Copy report**, Where Interrupts Land) and in the
  Core Cycler's saved summary, which all follow Options > Redact; the CPU checks' printed, copied and saved result
  always masks it.
- **X3D V-Cache** (item `[x3d]`, a new tab of the Processor page after Processors): how many CCDs the CPU has, the cores
  and the L3 of each, which CCD has the stacked 3D V-Cache, and the kernel's cache preference switch (`amd_x3d_mode`)
  with what it means - including that it has no effect on a one-CCD chip, and the BIOS hint ("set CPPC Dynamic Preferred
  Cores to Driver") when preferred cores are off on a two-CCD chip. On a CPU without 3D V-Cache (also one with no L3
  cache at all) the tab is not shown; the item `[x3d]` still answers "This CPU has no 3D V-Cache." on the command line
  and in a report, and **Tabs...** lists it greyed with that reason. Up to 64 CCDs are listed ("64 or more" beyond
  that). Read only. (Facts and patterns from x3d-toggle.)
- **Where Interrupts Land** (item `[irqmap]`, the next tab, with a **Show all** check box; `[irqmap:all]` on the command
  line): for every device interrupt, the cores it may run on, the cores it is sent to now, its count and the core that
  handled most of it, with NVMe and network queues folded into one row per device (the 10 busiest by default); and
  whether irqbalance runs. The Type column (GPU, NVMe, USB, network, audio, other) knows the common network names
  (`eno`, `ens`, `enx`, `wlo`, `wlan`, `wlx`; the e1000, igb, ath and rtw drivers) and Intel graphics (`i915`, `xe`). In
  Hyper-V and Xen guests the Device column shows the device, not part of the interrupt chip's name. Read only: SRS never
  moves an interrupt or changes irqbalance. (Per-device grouping from x3d-toggle.)
- **amd-pstate extras in the CPU section** (`[cpu]`, under CPU Table): whether dynamic EPP is on, and each core's floor
  frequency - shown only when the kernel offers them (public patch series, not yet in a released kernel). Read only.
- **AMD's overclocking interface (AOD)**: one grey line on the CPU Tuning window says whether the board has AMD's WMI
  overclocking interface and whether Linux has a driver for it (none yet). Read only: the settings a future driver shows
  are counted by name and never opened (the WMI bus's own files are not counted).
- **A PCIe power-saving line** on the Power Usage page (under its notes) and in the "Power policy" report item (after the
  `PCIe ASPM policy` row): "PCIe devices allowed to power down when idle: 29 of 56 (runtime power management); kernel
  ASPM policy: default. The links show no ASPM files, which usually means the BIOS kept ASPM control." Where the kernel
  shows each link's ASPM state, it counts the links using L1. Read when the page opens and at most once a minute after
  that. Read only. (Idea from archmode.)
- **CPU Tuning's warning about other power programs also names archmode** while one of its background loops
  (`scaling`, `automode`, `charger`) runs. Running `archmode status` by hand, or its one-off service at start-up, is not
  a conflict and is not named.
- **Battery charge limits** in the battery list (`[battery]`, and the power-supply list of `[power]` and
  `[ups-export]`): "Charging starts below", "Charging stops at" (in %) and "Charging behaviour", from the kernel's
  standard files, when the laptop's driver provides them.
- Glossary entries for Boot Check, good settings, run conditions, tuned profile, vs last / vs best, normal variation,
  the busy warning, CCD and Run on, V-Cache, AOD, ASPM and runtime power management.

### Changed

- **SRS's GPU service denies more system calls.** Its unit (`srs-burnerd.service`) now also denies `setns`, `unshare`,
  the three `io_uring` calls, `userfaultfd`, `process_vm_readv`, `process_vm_writev` and `name_to_handle_at` - calls the
  service never makes (checked in its source code, in its builds and by tracing its test build) but that a broken-into
  service holding `CAP_SYS_ADMIN` could misuse (`man 8 srs-burnerd` has the full list and why two more calls are left
  out). `systemd-analyze security` still
  gives the unit 1.6. `tests/burnerd-unit-test.sh` checks the new line and that every call the unit names is known to the
  systemd it runs with. `man 8 srs-burnerd` and the User Guide now say plainly that `CAP_SYS_ADMIN` could let a
  broken-into service freeze a file system (FIFREEZE), why that is accepted and how the sandbox limits it.
- **Reset history tells a shutdown that finished from one that hung.** After a shutdown line, SRS looks for a line that
  says the shutdown finished (a disk unmounted or swap turned off, a final shutdown target reached, or the journal
  stopped). On a PC where one of the five start-ups before logged a line that proves a good shutdown is recorded there
  (a successful unmount or swapoff, a "Reached target" shutdown line, or the journal's own last line), a shutdown
  without one reads "Shutdown started but did not finish", with "(waiting for <unit>)" when a system service's stop
  timed out. A "Failed unmounting" line is not such proof: PCs that log little store those and nothing else. On a PC
  without that proof (systemd at notice level), the row stays clean and reads "<kind> (no 'finished' line logged)",
  naming a stop job that timed out. A slow shutdown that did finish (more than 5 minutes, then a finishing line) is a
  clean one. A user session's own timeouts never count. The summary counts "N where a shutdown did not finish".
- **Benchmark results keep their colours in the window**: the grey "within normal variation", the green and red vs last
  / vs best cells, the teal "Compared with earlier runs" title and the orange busy, settings, run-conditions and "much
  lower than your usual" lines. A page opened later, a result from a command-line run, and the GPU Compute comparison and
  GPU Burnin results (they run in their own process) show the saved file in black, as before.
- **CPU Checks > Efficiency**: the line "Compared with the run before" is replaced by the vs last / vs best cells (the
  window's own run-by-run comparison stays).
- **The CPU checks' warning line is no longer cut short** when several warnings come together (for example machine
  checks not watched and another program busy): every part is kept whole, joined with "; ".
- A history file written before 4.3 keeps working: SRS goes on adding lines to it as it is (its first line is not
  rewritten), and the view shows `-` for the new columns of the old lines. A tab or line break inside a field is written
  as `?`, so the columns never shift.
- **`sysreport-search cycle` hides identifiers by default** in the report it prints and in the summary it saves, like
  `memtest` and `boot-check`; `--no-redact` keeps them. (Before, they were shown unless `--redact` was given.) In the
  window, the Core Cycler's **Copy report**, **Menu > Copy This Tab** and its saved summary follow Options > Redact.
- **The Memory Test's reference speed** (the copy speed of your last Cache & Memory run, used for its "slower than
  expected" check and its time estimate) is now taken from the newest Cache & Memory run on the whole CPU where no other
  program was busy.

### Fixed

- **`sysreport-search cpu checks` no longer prints a long warning again and again.** A joined warning of 200 characters
  or more was printed anew every 100 ms; the whole warning is now kept for the comparison.
- **Start with the desktop works for unusual AppImage paths.** The tray's autostart entry (`srs-gui.desktop`) is now
  written with the desktop-entry quoting the Boot Check entry uses, so an AppImage path with `$`, `"`, a backquote, `\`
  or `%` in it, or a program path with a space, starts as it should.
- **Compared with earlier runs:** a Cache & Memory result marked `RAM-NOT-VALID` in an older history is never used as a
  past result, long GPU Compute option lists are no longer cut short when runs are matched, and a run that was not
  saved is still compared with an equal last run.
- **Start with the desktop after an update while SRS runs:** the entry is written for the new program file at the same
  path (it could carry the word "(deleted)" and then start nothing), and when no entry can be written or removed the
  tick goes back and a box says why.
- **Reset history on a PC with a very large kernel log:** when this start-up's kernel lines pass the size or time limit
  of SRS's journal query, the oldest lines (where the reset reason is) are kept, so the reset reason is still found.
- **The Memory Test read a Cache & Memory result made with `--mib` about 4.6 % low** as its reference speed; it now
  reads the unit.
- **Two SRS benchmarks finishing at the same moment** (two windows, or the window and a terminal) no longer damage each
  other's saved lines in Benchmark History.
- **Problems and errors:** a UUID or a MAC address inside an escaped systemd unit name (`\x2d` for `-`) is masked like
  the plain form.
- **The 4.2.2 notes are corrected:** they said the NVMe power-state read had not run on a real drive; it has, on four
  NVMe drives on the author's PC.
- **Reset history** (`sysreport-search resets`) and Boot Check keep the newest crash records when the pstore folders
  hold more than they list (32); the first ones met were kept before, so a new crash's record could be left out.

### Known limits

- **Copy on the Problems and errors tab** (Operating system) hides serials, MAC addresses, UUIDs and the host name,
  but not IP addresses or your user name in the log lines it quotes; a saved report hides them. Copy on the Boot Check
  tab (Operating system > All N items) does hide them in the journal lines it quotes while Options > Redact is on, as a
  saved report, the Boot Check page, `sysreport-search boot-check` and the notification do.
- **How a start-up ended is read from the journal's shutdown lines, which any account on the PC can write.** Another
  account that logs such lines on purpose can make a crash read as a normal restart in Boot Check and Reset history.
  Kernel lines and crash records cannot be written that way.
- **Memory interleaving, the Mesa version and the boost clock limit (Fmax) are not read in 4.3.** Their rows in Boot
  Check say "not readable here" on every PC, and a change in them is never reported. (Memory interleaving cannot be read
  on AMD Ryzen without writing to the chip; Cache & Memory's "much lower than your usual" line is the sign instead.)
- **Run on tells CCDs apart by the CPU's L3 caches**, which is right from the Ryzen 5000 series on. One kind of chip is
  still mislabelled: Strix Point laptop chips (Ryzen AI 300: one CCD whose 4 + 8 cores have two separate L3 caches) are
  offered "CCD 0 / CCD 1" too. The benchmark is then kept on the cores of one L3 cache, which works, but the labels say
  CCD. The CPU Benchmark's question counts the threads of one CCD on the assumption that both CCDs have the same number
  of CPUs (true of every two-CCD Ryzen).
- **Comparisons start fresh for most tests:** only the CPU Benchmark totals, Crypto, CPU Compute, Cache & Memory, SRS Pi
  and OS Latency can use Benchmark History lines from before 4.3 ("older run"); every other test is first compared at
  its second 4.3 run, and a CCD run at its second run on that CCD. For Cache & Memory only the four latency rows (L1,
  L2, L3 and Memory latency) use older lines: a line from before 4.3 does not record whether its speeds were in MB/s or
  MiB/s, so the read / write / copy rows are first compared at the second 4.3 run.
- **Storage comparisons follow the kernel's name for the drive** (nvme0n1, sda). If the kernel gives a drive another
  name after a restart (it can, when drives are added or removed), that drive's comparison starts fresh.
- **"Much lower than your usual" catches a sudden drop, not a lasting one:** after about three low runs in a row, the
  low speed is your usual.
- **Where Interrupts Land on very large servers:** with more than 1,024 device interrupts SRS lists the first 1,024 by
  number and says so ("This PC has more device interrupts than SRS lists (the first 1024 by number); the busiest may not
  be shown."). Server network drivers (mlx5, i40e, ice) are still type "other" and are not folded per device.
- **A journal that records no shutdowns:** when none of the last three or more start-ups has a shutdown line, SRS says
  so and does not notify; a PC that really lost power three or more times in a row gets the same sentence and no
  notification.
- **Copy** on a benchmark page just shown in colour copies the window's text (cells separated by tabs); a page opened
  later still copies the file's space-aligned text.
- **AMD's overclocking interface** has no Linux driver yet, so the AOD line can only say the board has it; the driver
  line was tested on made-up `/sys` only.
- **amd-pstate's dynamic EPP and floor frequency** follow public kernel patch series that are not merged; the author's
  7.4-rc7 kernel has neither, so those lines are tested on made-up `/sys` only.

## 4.2.2 - 2026-12-18

A small update to SRS 4.2.1. The Big Top's **Power Usage** page now shows each NVMe drive's current power state and the
most power the drive says that state may use, for example `PS0, up to 8.0 W` (the system report's NVMe drive list shows the
same), and **Benchmark History** now also records
the CPU Benchmark and the CPU IPI Delay. Two sentences that told you too little or were cut off are fixed. To read a drive's
power state, SRS's GPU service (`srs-burnerd`) now holds one capability, `CAP_SYS_ADMIN`, which is a change to how that
service is locked in (see Changed, and **read the note for NVIDIA PCs**). SRS still never writes to a drive and never
reads the RAPL energy registers.

What was tested, and where. Everything was checked with SRS's automated tests on made-up hardware, with the real graphics
card hidden from them: the service's NVMe request on made-up drives (a fake `/dev` and a fake drive that answers from a
file), the Power Usage text on made-up answers, the History lines on made-up runs, and the rewritten unit file with
`systemd-analyze` (exposure 1.6). **The NVMe power-state read was checked on four real
NVMe drives on the author's PC after the release (2026-12-19); drives of other makes are untested.** **Untested hardware
may have bugs:** some drives may answer differently from the NVMe specification. If you see a wrong power state, a wrong wattage or any
trouble after SRS asks a drive, please report it on GitHub (issues), with the drive's model.

### Added

- **NVMe power state on the Power Usage page.** Each NVMe drive's **Power State** row now reads `PS0, up to 8.0 W`
  (PS0 is full speed; the higher numbers use less power), and a deep, non-operational state adds ` (sleeping)`:
  `PS4, up to 0.0050 W (sleeping)`. **The watts are the drive's rated maximum for that state, from the drive's own
  table, not a measurement.** They are never added to the measured total and never drawn in the graph. The figure has as
  many decimals as the drive states (one, two or four); a drive that states no figure, or a state beyond its table, shows
  just `PS3`. SRS asks only while the Power Usage page is open, at most every 5 seconds (after a failed ask, such as a
  service that does not answer, it waits 30 seconds before asking again). Without the service or with an older service
  (before 4.2.2) the row says what it said before ("n/a (needs root)" and the PCI and APST parts); no error is shown. When
  the service says you are not on its list of allowed users, or it is not set up, SRS stops asking until you open the page
  again. A drive the service could not read says why, shortly: for example `n/a (not live (resetting))` or
  `n/a (skipped for 10 minutes after a slow answer)`; the other drives keep their power state. When the service is busy
  reading the drives for another program, the rows keep what they showed and SRS asks again 5 seconds later. The service
  sends a drive only the NVMe commands Identify Controller and Get Features (feature 0x02, the power state) and refuses
  every other command, and every unexpected field, before it reaches the drive.
- **NVMe power state in the system report.** The report's NVMe drive list (Storage, items `[stornvme]` and `[secnvme]`,
  in the window and with `sysreport-search`) has a **Power state** row per drive with the same text, and a note under the
  list says the watts are a rating, not a measurement. SRS asks the GPU service once for the whole report (every drive and
  both items share one answer for 5 seconds) and waits at most 1 second for it, as the EC item does. A drive slower than
  that gets `n/a (still waiting for the drive's answer)` in that report and the other drives keep their rows (the service
  answers within 0.7 seconds whatever one drive does); a later report gives the slow drive's late answer once, then
  `n/a (skipped for 10 minutes after a slow answer)`. Without an answer from the service at all (no service, an older
  one, not allowed, busy, or a service that does not answer within 1 second) the rows are left out, as in 4.2.1; no
  error is shown.
  The report has no JSON output, so there are no JSON fields for it.
- **Safe with a slow or unhealthy drive.** The service asks only a drive whose controller is working normally (`live`) and
  connected over PCIe; others say why (`not live (resetting)`, `not a PCIe drive (tcp)`). It sets no time limit of its
  own: the kernel's own limit for admin commands applies (60 seconds by default), so SRS's question never makes the kernel
  reset a drive that is only slow. A drive that took more than 1 second, or failed a command, is left alone for 10 minutes
  (until a different drive appears under that name). The service waits at most 0.7 seconds for the drives, then answers
  with what it has (a drive still being read says `still waiting for the drive's answer`); a later ask does not wait for
  that drive again, and gets its late answer once it has come. While a read is still running, a second ask, from any
  user, gets the last answer (with its age) or `busy` at once. Nothing waits on a drive: the service's watchdog and its
  own stuck check are never held up by one. While a drive hangs, stopping or restarting the service can take up to the
  kernel's limit (60 seconds by default), because the drive's command cannot be interrupted; systemd allows 90 seconds.
- **A new request in the GPU service**, `nvme_ps_read` (protocol 1.10, ability `nvme-ps-read-v1`; no fields). The service
  keeps each drive's power-state table for as long as it runs and reads the current state on each fresh ask. A drive it
  could not read has `"ok":false` and a short `why`; the answer lists at most 32 drives, the lowest numbers first. See the
  `srs-burnerd` man page and the CLI reference.
- **Benchmark History for the CPU Benchmark and the CPU IPI Delay.** Both used to leave nothing in the history. A CPU
  Benchmark run now adds a line with the DMIPS and MWIPS totals and the lowest and highest CPU (a kind the run did not
  measure is left out, never shown as 0; a run you Stop is marked `(partial)`), and an IPI Delay run adds the smallest,
  average and largest delay for sibling threads and for different cores (`sibling n/a` on a PC without SMT). A run stopped
  before it measured anything, and an IPI Delay on a single CPU, add no line.
- Glossary entries for the NVMe power state, PSD and NPSS, the non-operational state, and "rated maximum vs measured".

### Changed

- **The GPU service holds `CAP_SYS_ADMIN` (the author's decision).** The Linux kernel allows the NVMe command that reads a drive's
  current power state (Get Features) only to a program with that capability, so the unit's `CapabilityBoundingSet=` is now
  `CAP_SYS_ADMIN` (it was empty) and the service no longer drops it at its start (that drop could not work anyway: it needs
  the `capset` system call, which the unit's filter blocks). **What that capability costs:** with `CAP_SYS_ADMIN` the
  kernel checks nothing else for an NVMe command. Opening the drive read-only, or `DeviceAllow=char-nvme r`, does not limit
  it. So if someone broke into the service, they could send any admin command to every NVMe drive (format, sanitize, a
  firmware update), reset a drive, and read or write raw data on a drive with one namespace. What stands in the way: the
  service's own allow-list of the two read commands with every other field fixed, checked before any ioctl, and no code
  that writes to a drive; the list of users allowed to talk to the service; and the rest of the lock: the unit's system
  call filter, which blocks the mount calls, `open_tree` (which could copy a part of the file tree without its read-only
  parts), the key ring calls, loading modules and new namespaces; no network; a read-only disk. The `@mount` tripwire
  (never add `@mount` to the unit's filter) now holds always, not only with the NVIDIA drop-in. NVIDIA drop-in form 2 no
  longer lists `capset`.
- **The unit's system call filter also blocks `open_tree` and the key ring calls** (`add_key`, `keyctl`,
  `request_key`; the new line is `SystemCallFilter=~@keyring open_tree`). `open_tree_attr` is blocked as well, because the
  allowed group does not contain it; it is not named, so systemd does not warn on systems whose libseccomp is older than
  2.6. The service uses none of them. A test now expands the whole filter with systemd's own lists
  and checks that none of 33 dangerous calls (mount, key ring, module, kexec, reboot, BPF, `ptrace` and others) is
  allowed.
- **The GPU service's `/dev` is read-only.** The unit now says `ReadOnlyPaths=/dev` and `NoExecPaths=/dev`, and uses
  `DevicePolicy=closed` with `DeviceAllow=` for the CPU's MSR files and the NVMe controllers (`char-nvme`) in place of
  `PrivateDevices=yes`, so the NVMe controller files are visible but nothing in `/dev` can be written or run.
  `systemd-analyze security` gives the unit 1.6, with or without the NVIDIA drop-in (1.1 before).
- **NVIDIA PCs, plainly.** On a PC where the GPU tuning agreement for NVIDIA has **not** been accepted, the service's own
  agreement check is now the only barrier to NVIDIA clock and power-limit writes: before 4.2.2 the missing capability
  blocked them too. The service still makes no NVIDIA change without the accepted agreement and its own limits. PCs with
  AMD cards only are not affected. (NVIDIA support is still untested on real cards.)
- The Power Usage page's NVMe description and the guide, the man pages (`srs-burnerd.8`, `srs-gui.1`,
  `sysreport-search.1`), the CLI reference, the section reference, the README and the glossary say all of this.

### Fixed

- **SRS Burner's fan answer: a put-back that failed.** When SRS's attempt to put the card's values back was the only thing
  that failed, the answer did not say that the values may have reached the card. It now says so, with the same words as
  for a commit that failed.
- **Long fan answers are no longer cut.** The service's longest fan answer (2400 characters, a triple fault) was cut by
  SRS's smaller copies of it; every copy now holds it whole.
- **The GPU Tuning test** expects the pulsed-load button of Find a safe undervolt (added in 4.2.1) in its button list, and
  a build check ties the service's answer buffer to the size SRS holds.

### Known limits

- The NVMe power-state read was checked on four real NVMe drives on the author's PC after the release (see the note
  above); drives of other makes are untested.
- Linux has no live NVMe watts: the figure is the drive's rated maximum for its current state, not what it uses now.
- A drive that does not answer at all for the kernel's whole limit (60 seconds by default) is reset by the kernel, as it
  would be for any program's command; SRS then leaves it alone for 10 minutes.

## 4.2.1 - 2026-12-18

An update to SRS 4.2 with fixes and a few new tools. SRS Burner now writes the graphics card's power limit before the
OverDrive commit, so an undervolt is no longer lost without notice on Linux before 7.3.9, and **Find a safe undervolt**
gains a pulsed load and a check of whether the undervolt took effect. New: a **sensor log** that writes every sensor to a
CSV file, a **Reset history** that lists the last start-ups and how each one ended, and Power & Cost uses the graphics
card's own energy counter where its firmware reports it. The Big Top's "CPU Power" page becomes **Power Usage**, the
measured total of the CPU and the graphics cards. MSR Setup shows the CPU's power again, now from the `zenergy` driver, and
SRS reads energy counters that keep their value for a second or two without ever showing 0 W for them. Every push to
GitHub is now built and tested, and the Fedora Copr packaging is prepared (not enabled yet). The rest are the small
findings the 4.0 and 4.1 release checks left for later, plainer wording, and a clearer note on how GPU Compute times its
upload and download rows. SRS still never reads the RAPL energy MSRs. The one change to what SRS writes is the order of
SRS Burner's writes to the graphics card (and one more commit when only the power limit changes); the values it writes
are the same.

What was tested, and where. Everything was checked with SRS's automated tests on made-up hardware, with the real graphics
card hidden from them; SRS Burner's new write order also on a made-up amdgpu that copies the old kernels' behaviour. The
`zenergy` watts were also read on one PC, the author's (a Ryzen 7 7800X3D), with the driver as packaged and with a copy
patched to keep each value 1 - 2 seconds as its code means to; on that PC the sensor log also ran for real, and Reset
history read its own journal. No GPU load, GPU benchmark, SRS Burner search or CPU change was run for this version: the
pulsed load and the undervolt check have not yet been used on a real card. The graphics card's energy counter was only
read at idle on the author's RX 9070 XT, where it did not match the card's reported power (see Known limits).

### Added

- **Sensor log: the sensors to a CSV file over time.** **Log to file...** on the Sensors page's Sensor status tab, or
  `sysreport-search sensors --log FILE`, writes what the sensors say to a CSV file (a table a spreadsheet opens) every
  0.5 to 60 seconds (1 s by default), until you press **Stop logging** / Ctrl+C or for a set time (`--duration 10m`).
  The columns are the time (ISO-8601 with milliseconds and the UTC offset), the seconds since the start, `run`, then
  one per sensor with its unit (`k10temp Tctl [C]`, `nct6799 fan2 [RPM]`, `amdgpu PPT [W]`): every hwmon chip, the
  zenergy CPU watts (by the 4.2.1 rule for counters that hold their value), each AMD card's busy %, memory busy % and
  VRAM used, and, when the firmware reports it and while it agrees by Power & Cost's check, the card's energy-counter
  watts (otherwise its cells are empty and the summary says why). The `run` column names the SRS test
  running at that row (a benchmark, Stress & Burnin, a GPU test, Memory Test, Core Cycler, CO Search), so a log lines up
  with a run. Each row is saved to the disk as soon as it is read, so a log cut short by a crash or a hard reset keeps
  every row up to that moment. A missing reading is an empty cell, never 0; numbers always use a dot. When it ends,
  `FILE.summary.txt` beside it has the minimum, average and maximum of every column, for the whole log and for each
  test run. `--sensors 'k10temp*,*fan*'` keeps only some columns, `--columns` lists them, `--pm-table` adds the CPU's
  PM table values (off by default). The window shows how it is going ("Logging 23 sensors every 1 s to ..., 4:12 so
  far") and ends the log with its summary when SRS closes. The summary also says when the file could not be forced to
  the disk (a hard reset could then lose the last rows) and when sensors, readings or test runs did not fit SRS's lists
  (512 columns, 1024 readings, 32 runs); its numbers use a dot in every language. Only reads; the files have no host
  name, user name, serial number or folder path in them.
- **Reset history - why did my PC restart?** A new Operating system item (`resets`, 570 items in all) and the command
  `sysreport-search resets [--boots N]`. For each of the last 20 start-ups (1 to 100 with `--boots`), newest first, it
  shows:
  - when the start-up began and when its log ends;
  - how it ended: a clean restart, power off, halt or shutdown that the system logged (systemd-logind's "System is
    rebooting." / "System is powering down.", systemd's shutdown targets, or the journal's own last "Journal stopped"),
    **Ended abruptly** when nothing logged a shutdown (a crash, a reset or a power loss), **Shutdown began, log ran on**
    when the log went on for more than 5 minutes after a shutdown line, or **Not known**;
  - on AMD Ryzen PCs with Linux 6.16 or newer, the chipset's **reset reason** that the next start-up's kernel logged
    ("x86/amd: Previous system reset reason [0x...]"), in the kernel's own words. A thermal trip, a CPU shutdown event,
    the hardware watchdog, a sync flood or a parity error is shown in red;
  - machine-check reports per start-up;
  - pstore crash records in `/sys/fs/pstore` and `/var/lib/systemd/pstore` (listed with their date and size only; "needs
    root" where only root may list them).

  A plain-words block explains how to read it: "Ended abruptly" with no reset reason, or one that names no fault, usually
  means the power was cut (a tripped breaker, a power supply problem) or a hard hang ended by the reset button or a
  watchdog. SRS cannot tell these apart and does not claim more than the logs show. Read only: `journalctl` runs as the
  user with a fixed argument list, about 0.3 s for 20 start-ups. In the window the journal is read in the background.
  The kernel lines are read newest start-up first, so when the journal is slow (30 s in all) the oldest are left out and
  a note names them; a `journalctl` that ends with an error or is stopped after some lines gives a note that the list may
  be incomplete; a soft reboot ("System userspace is rebooting.") is not an end; a journal with more than 4096
  start-ups keeps the newest.
  Boot IDs are never shown. User Guide 6.18.
- **Power & Cost: the graphics card's energy counter.** An AMD card keeps a running total of the energy it has used
  (`energy_accumulator` in the driver's `gpu_metrics` file). When the card's firmware reports it, Power & Cost now
  works out the card's watts from that total, so short bursts between two readings are counted, instead of sampling
  `power1_average` once per reading. SRS uses it only while it is moving and agrees with the sampled power (within half
  and double) over the last 20 s in which the card drew 5 W or more; the check runs all the time, so a counter that
  stops agreeing is dropped until a later 20 s agree again (time under 5 W does not count). An interval in which a
  32-bit counter seems to have wrapped is used only when its watts agree with the sampled power (a counter that
  restarted just below the wrap looks the same) and is never part of the check. Otherwise, and while it is not
  reported, waiting or not moving, the sampled power is used as before. Sources and the line under the big number say which is in use ("GPU energy counter
  (amdgpu)" or "sampled power, amdgpu PPT (energy counter: not reported by the card's firmware (all ones))"). On RDNA4
  (Radeon RX 9000) Linux fills the counter on SMU 14.0.3 cards with power firmware 104.80 or newer. SRS reads it in
  units of 2^-16 J (15.259 microjoules), the unit AMD documents for its data-centre cards; for consumer Radeon cards
  the unit is not documented, which is why the check comes first. The sensor log uses the same check (one function,
  `ge_check_add`), and a check that does not agree gives its ratio to 3 significant digits ("it read 0.00105 times
  ...").
- **Find a safe undervolt: Pulsed load.** A new option on the SRS Burner tab's *Find a safe undervolt* page, and
  `sysreport-search burner search undervolt --pulse ON:OFF` (the window's tick is `--pulse 2:2`). Some cards do not fail
  under a long steady load but on a sudden change from idle to full load (amdgpu issue 6122). With Pulsed load every load
  of the search - each step and each load of the final check - is GPU Burnin's own load switched on and off: 2 s of full
  load, then 2 s idle, again and again (about 15 such changes in a 60 s step). Each step still lasts its seconds, idle
  parts included; every watch goes on during the idle parts (the kernel log, the GPU service's reset watch, the card's
  presence, the temperature limit), and a GPU reset during an idle part fails that step. The plan (`--plan`), the run
  record (`load`, `pulse_on_s`, `pulse_off_s`), the result and `burner history` say so. `gpu-burn --pulse ON:OFF` runs
  the pulsed load alone (1 to 30 s each; not with `--load vram`); its report has a *Pulsed load* line and each
  `--json-live` sample says `"pulse":"load"` or `"idle"`.
- **Find a safe undervolt: did the undervolt take effect?** The driver's file shows the voltage offset SRS wrote whether
  or not the card really runs it. When the search begins at 0 mV, SRS now compares the card's measured core voltage
  (vddgfx) at every later step that passed with that first step, under the same load at the same core clock, and says in
  one line whether the undervolt took effect, may NOT be active, is unclear, or why it cannot tell (no 0 mV step, no
  voltage sensor, too few readings at the same clock, an offset under 20 mV). It never fails a step and adds no load. The
  run record keeps it (`undervolt_check`). GPU Burnin's `--json-live` samples carry the core voltage (`vddgfx_mv`).
- **The Big Top > Performance > Power Usage: each NVMe drive's power state, as text.** One row per NVMe drive. Linux
  has no live NVMe watts, so drives are never in the total or the graph. The drive's own power state (PS0, PS3 ...)
  can only be asked by root, so SRS says "n/a (needs root)" (as root: "not read (SRS never sends the drive a command)")
  and shows what a normal user can read: the PCI power state
  (D0 on, D3hot asleep) and APST, the drive's own idle power saving ("APST allowed (wake-up up to 100000 µs)", "APST
  off", "no APST"). Read from `/sys/class/nvme`; no command is sent to the drive, so it is never woken.
- **MSR Setup shows the CPU's power again, from the zenergy driver.** SRS 2.4 to 3.2 showed package and per-core watts on
  MSR Setup from the RAPL energy MSRs, which SRS stopped reading in 4.0 (the PLATYPUS attack). The watts are back, without
  any new access: they come from the `zenergy` driver's energy counters in `/sys/class/hwmon`, which any user may read, the
  same counters Sensors > Power status shows. The page shows **Package power** (one line per socket on a PC with more than
  one CPU), **All cores**, each **Core N**, and how long the two readings were apart ("Averaged over 0.20 s"); in the GUI it
  refreshes itself every 2 seconds. The power part shows with or without the MSR cache of Run as root. SRS still never reads
  the RAPL MSRs, and this page never falls back to them or to the powercap RAPL files: without `zenergy` it shows one line,
  "CPU power - not shown here: the zenergy driver is not loaded", and points to Sensors > Power status.
- **Checks on every push and pull request (GitHub Actions).** `.github/workflows/ci.yml` builds SRS with
  `-O2 -Werror` (no compiler warning allowed), then runs the headless tests on a GitHub runner with no graphics card
  (lavapipe as the Vulkan driver), plus the AddressSanitizer + UBSan build and its tests. Actions are pinned by commit,
  the workflow only reads the repository and uses no secrets. The same steps run on your own PC with `packaging/ci.sh`.
- **Fedora Copr, prepared.** `.copr/Makefile` (Copr's make_srpm method) builds the source package from the git tree.
  The release tag builds `VER-1`; other commits build a snapshot below it. The Copr repository itself is **not enabled
  yet**: packaging/README.md lists the author's one-time steps (chroots Fedora rawhide, 44, 43 and 42). User Guide 3.9
  says "coming".

### Changed

- **SRS's GPU service writes the power limit before the OverDrive commit, not after it.** On Linux before 7.3.9 (and
  before 7.4-rc1) writing the power limit after an undervolt was committed could make the card's firmware silently drop
  the undervolt while the driver's file still showed it (amdgpu issue 5935). The order is now: the OverDrive values
  (with the card's other values staged again, as they are), then the power limit, then the commit. On those kernels
  every upload, a commit as well as a power-limit write, puts back to factory each feature not staged since the last
  one, so every voltage, clock, memory clock or power-limit change stages the card's other lines again at the values
  they show: a clock change alone
  is now "s 200", "vo -50", "m 1 1375", "c" (it was "s 200", "c"). When only the power limit changes on a card with a
  voltage or clock offset or a memory clock line, the service stages the card's values again and commits after the
  power limit (a *re-commit*), and says so; a card with none of those still gets the power limit alone. Such a commit
  sends what the driver's table shows, so it also commits values another program staged on the card but did not commit
  (they are among the writes the answer lists). If another
  program changes one of those lines while SRS writes, SRS stops before the commit and says so (a session's automatic
  return stages its start values over it, as before). This holds for every voltage, clock, memory clock and power-limit
  change through the service, also each step
  of the searches: Find a safe overclock and Find best VRAM speed stage the card's voltage offset and other clock again
  at their values, and each step of Find best efficiency is a re-commit; what each search changes is as before. This covers Try
  a setting, profiles, every search step, the tuning session's return and "how it was". If a commit puts a raised power
  limit back to factory, the service puts it back the same way; only if that does not hold does it write the limit
  alone, and the answer warns that this can drop the undervolt on an older kernel. On a newer kernel either order is
  fine; the new one costs one extra commit at most. Going back to factory settings is unchanged. Not covered yet: the
  fan changes (a fan curve, zero RPM, fans back to automatic) and the line-by-line factory reset used while LACT or
  CoolerControl controls the card's fan commit without staging the other lines again (see Known limits); their answers
  now say so.
- After a change that leaves an undervolt, Try a setting and `burner apply` say that the driver's file cannot prove the
  card runs it, and point to *Find a safe undervolt*'s check.
- **The Big Top > Performance: "CPU Power" is now "Power Usage", the measured total.** The page and its tile (still
  directly above Thermals) show the CPU package plus every graphics card SRS could read, added up: the tile and the
  big meter bar show that total in watts now, scaled as the CPU bar was (against the highest total of the last 60
  samples, at least 50 W), never as a % of a power limit. The tile's second line says what is in it ("CPU + 1 GPU")
  and what is missing when a part cannot be read ("CPU only (1 GPU not read)", "1 GPU only (CPU n/a)"); with nothing
  measured it says n/a, never 0 W, and until the CPU's first reading "Waiting for the CPU reading" (for 10 samples at
  most; then the cards alone, and which source gave no reading). An integrated GPU (APU) is not added on top of the CPU
  package, which already holds its power: its row says "inside the CPU package, not added to the total". A card whose
  read fails once keeps its last watts for that sample, in its row and in the total alike; after a second failed read
  it is out of both and its row says so. A card whose very first read fails has nothing to keep: it is out of the total
  and its row says "not read (this read failed)", never "0.0 W". A CPU counter that stopped moving (0 W) is named so in the Included row. The graph gains a
  **Total (measured)** line beside the CPU package and each card, and the page an **Included** row. The note now
  reads: the rest of the PC (board, drives, RAM, fans, PSU losses) is not measured.
- **The Big Top's GPU Metrics panel and `gpu-top --gpu-metrics`** say "not reported" for an energy counter
  (`energy_accumulator`) the card's firmware leaves all ones, as Power & Cost does; before, the row was silently left
  out.
- The item count is 570 (was 569): the new Reset history item.
- **Energy counters that keep their value for 1 - 2 seconds.** The `zenergy` driver is meant to make a new value only every
  1 - 2 seconds, as the kernel's old `amd_energy` driver did; its current code does not, but a patched or future one will.
  With such a counter SRS showed 0 W in some readings and about twice the real power in the next. SRS now tells the two kinds
  of counter apart and, for one that keeps its value, works the watts out between two of its values at least 1.5 s apart.
  While no new value has come it shows "waiting for the next reading" (or the last watts on a page that refreshes), never
  0 W; only a counter that stays the same for 2.5 s or more is 0 W. This covers Sensors > Power status, MSR Setup, AMD
  Telemetry, and Power & Cost (its recorder and the performance view keep the last reading, marked as estimated, and drop no
  energy). The GUI still never waits longer than 200 ms for a reading; a saved report or the command line waits up to 6 s
  for two new values. Counters that give a new value at every read (most of them, and `zenergy` today) work as before.
- **AMD Telemetry** reads through the same code as Sensors > Power status and refreshes itself every 2 seconds. The socket row
  comes first, then the cores in number order.
- **MSR Setup and the MSRs item say in plain words why RAPL is not read:** the row now reads "RAPL energy counters: not read
  (SRS never reads RAPL)", and the MSRs note "SRS never reads them (the PLATYPUS attack)". Both said "owner rule" before.
- **No version tags in the program's own text.** 4.1 took "(4.0)" out of check and tool names; the last tags go now:
  `--help` ("(4.1)" at `--matrix-large`, "Problems and errors (3.1)", "(4.0;" at the ROCm flags), the `gpu-compare`
  help ("(4.2)", "(4.1)"), `gpu-burn --mem-limit` ("(3.1;"), the GPU search help ("3.1.0:", "(3.1.0)", and "3.1:" at
  `--limit`, now "Above 100:") and Find best efficiency's start warning ("(3.1.0)"). The CLI reference's copy of `--help`
  matches. The documents keep their own "(X.Y)" marks, which say in which version a feature came.
- **"the author", not "the owner".** Where the changelog (every version), the change notes, the User Guide, the
  Processors section, the CLI reference, the `sysreport-search` man page and `cpu monitor` help, the README files, the
  Flatpak notes, EVIDENCE.md and the 4.2.0 release notes said "the owner" for the person who makes and tests SRS ("the
  owner's PC", "the owner's request", "the owner's OK"), they now say "the author". The owner of a file, a run record, a
  socket or a device is still called its owner.
- **The GPU Compute section of the guide says how each column times Upload and Download.** Vulkan copies from a buffer the
  driver keeps locked in memory and times the copies with the GPU's own clock; HIP, CUDA and ROCm's OpenCL copy from
  ordinary memory and are timed on the host. So those columns usually show a little less than Vulkan and vary more from
  run to run. Nothing changes in how SRS measures.
- The 4.1.0 entry of the AppStream metainfo: its long "Fixed:" sentence is wrapped and split in two.

### Fixed

- **An undervolt could be lost without notice when the power limit changed (Linux before 7.3.9).** Raising the power
  limit with SRS Burner after an undervolt, or a search step that changed both, could leave the card at full voltage
  while SRS (and the driver's file) showed the offset. Fixed by the new write order above.
- **A start-up profile turned off by a GPU reset said only "write-failed".** When the kernel reported a reset of the card
  while SRS's GPU service applied the start-up profile, and that reset stopped the service's own write, the profile was
  turned off (right) but its reason read "the start-up apply failed (write-failed)". The reason now names the reset
  first; the GPU service also asks its reset watch, so a reset it heard of a moment before the apply's end counts too.
- **Memory page (Ryzen 7000): VDD MISC showed a voltage that follows the core.** The row read index 46 of the CPU's PM
  table, which moves with the core voltage (1.07 to 1.12 V on the author's PC while the real MISC rail stayed at
  1.10 V). It now reads index 57, the VDD_MISC rail the CPU pages already use.
- **A build with GCC 13 (Ubuntu 24.04) and `-Werror` stopped** on a "may be used uninitialized" warning in the MSR decimal
  table (`sec_cpu.c`). The column widths now start at 0. No visible change.
- **Negative or lost power readings after an energy counter wrapped.** When an energy counter went down between two readings
  (it wrapped, or its driver was reloaded), AMD Telemetry could show negative watts and Sensors > Power status showed `-`.
  SRS now reads that counter once more over a fresh interval; a counter that still gives no usable reading, or more than
  1000 W, says "n/a" instead of a wrong number.
- **"Rate-limited" was not true of zenergy today.** The Power & Cost source list said the `zenergy` driver limits how often
  its counter updates. Its current code does not (the delay it is meant to have never takes effect); the text now says so.
- **Saved reports no longer blank a lone `00000001` or `01010101` because of a monitor's filler serial.** Many monitors
  carry a filler numeric serial instead of a real one, such as `0x00000001` or `0x01010101`. SRS treated it as an
  identifier, so every `00000001` / `01010101` that stood alone anywhere in a redacted report became `XXXXXXXX`. Such
  fillers (1, or the same byte four times) are no longer masked. Any other numeric serial still is, small ones such as
  `0x00001234` too.

### Tests

- `tests/msr-setup-power-test.sh` (new, also in the ASan / UBSan run): MSR Setup's power part on made-up `zenergy` trees -
  no `zenergy`, one and two sockets, counters rising at a known rate, a counter that goes down or is far too high, a driver
  that keeps its value (command line and the GUI's rule), Sensors > Power status and AMD Telemetry.
  `tests/psrc_held_unit.c` (new, in `make test-power`): Power & Cost's reader with a counter that keeps its value.
  `tests/root-pages-test.sh` checks MSR Setup on a made-up hwmon tree, so its result no longer depends on the PC's drivers.
- The redaction tests now hold the placeholder rule's 12-digit floor (an 8-digit zero-padded number such as `00001234`
  is masked) and the filler rule for monitor serials, on made-up EDID files (`tests/msr-decimal-test.sh`). They run on a
  made-up PC (`SRS_TEST_REDACT_ROOT`, with `SRS_TESTING=1`): nothing of the PC the tests run on is read, so a real serial
  there cannot change the result.
- `tests/cpu-cli-test.sh`: when a CPU check is refused because the Core Cycler runs, no output line may name the check,
  no table is saved and the run record is unchanged.
- SRS Burner's write order: `tests/fake_sysfs.c` has a new fault, `old-od-mask`, that copies what Linux before 7.3.9
  does with a power write after the commit. `tests/burnerd-write-test.sh` ("drm/amd 5935"): the old order loses the
  undervolt there (the check that the test can see it), the new order keeps it, and every SRS path (a voltage change on a
  card above factory, the power limit alone, a voltage change with 330 W, a clock change) writes in the new order. The
  release review's case ("Fable finding 1"): at the factory power limit (304 W) a clock-only, voltage-only, memory-only
  and power-only change on the old-kernel model now keeps every other value on the card (the unfixed build lost them),
  the same requests on the 7.4 model, a put-back after a failed commit, and another program staging a restaged line
  mid-change (refused before the commit). `tests/burnerd_unit.c`, the conformance check against Tux Burner (declared
  differences: the re-commit, the repair and the lines staged again), the session and profile tests follow the new
  order.
- Pulsed load and the undervolt check: `tests/burner_search_unit.c` (the pulse schedule, `--pulse` parsing and limits,
  the plan text, the run record, the voltage judge) and `tests/burner-search-gui-test.sh` ("4.2.1: Pulsed load").
- `make test-sensor-log`: `tests/sensor_log_unit.c` (56 checks: header, CSV quoting, de_DE locale, ISO-8601 times, empty
  cells, run segments, summary, durations, patterns), `tests/sensor-log-test.sh` (the command on a made-up hwmon / drm
  tree: rows, an absent sensor, a zenergy counter that drops, one that holds its value 1.5 s, a gpu_metrics energy
  counter that agrees with the card's reported power (empty cells during the 20 s check, then about 100 W across its
  32-bit wrap, "checked" in the summary), one 1000 times too low (every cell empty, "unverified" in the summary), one
  that agrees and then reads 0.1 times a 1000 W card (the cells go empty, the summary says it agreed at first), and one
  that restarts just below the 32-bit wrap (no phantom watts), the run column, Ctrl+C, refusals (also `--duration
  1e999`); `tests/sensor_log_unit.c` also covers a header that cannot be written (`/dev/full`), a file that cannot be
  synced (`/dev/null`), more than 512 columns and 32 runs, and the summary's decimal point under de_DE; also in
  `make test-reports` and
  `make test-asan`), `tests/sensor-log-gui-test.sh` (the Sensors tab under Xvfb: a timed log, and SIGTERM while logging
  still writes the summary).
- `make test-power`: `tests/gpu_energy_unit.c` (94 checks: the shared plausibility check alone (a counter 1000 times
  low fails after 20 s, one that agrees passes, intervals without both readings and time under 5 W do not count; the
  release review's cases: 1 h at 4.9 W then a counter at 30 W for a 300 W card fails, a pass is not kept when the
  counter leaves the band, a counter rejected at idle passes once 20 s of load agree, very short and very long
  intervals), the wrap check (a restart just below 2^32 is not a phantom 203 W and never in the check; a true wrap that
  agrees is used but not checked), gpu_metrics v1.0 / v1.3 valid and all ones, APU layout,
  unknown and cut-short files, GPU Top's RX 9070 XT fixture; Power & Cost's use of the counter: the 20 s check, 32-bit
  wrap, held values, not moving, a counter 10 times too high refused, a true 64-bit counter, a 70 s gap not read from the
  counter).
- `tests/reset_hist_unit.c` (53 checks; ASan + UBSan, in `make test-reports`): made-up journal text. It checks the boot
  list (JSON, the plain table, and the older em-dash form), the shutdown lines, the initrd's "Journal stopped" that is
  followed by a start (not an end), clean, abrupt, began / ran-on and running start-ups, the reset reason put on the row
  of the start-up before the one that logged it, fault bits, machine-check counts, pstore records per start-up, and the
  page; and the release review's cases: a 20,000-character machine-check line, "System userspace is rebooting.", 5000
  start-ups (the newest kept), and absurd times (1e300, a 30-digit time, a pstore time past 9999).
- `tests/reset-history-test.sh` (50 checks with the window, in `make test-reports`; the command-line part also in
  `make test-asan`): `sysreport-search resets` against a stand-in `journalctl` and made-up pstore folders. It checks the
  rows and words, the exact `journalctl` arguments (no pattern search), the plain-table fallback for older systemd (and a
  journalctl that ignores `-o json`), `--boots`, usage errors, no `journalctl`, test mode, a pstore folder only root may
  list, `-save=[resets]`, a slow journal (the newest start-ups read first, the skipped oldest named), a `journalctl` that
  ends with status 1 after the list, and the window's item in both views under Xvfb. The real journal is never read.
- `tests/perf-view-test.sh`: Power Usage's measured total on hand-made readings (CPU + 1 or 2 cards, a card asleep, one
  card of two, CPU root-only or not measured, nothing measured, the CPU's first reading not in yet; an integrated GPU
  beside a discrete card, alone, and without a CPU reading; a card's read failing once and twice; a CPU counter at 0 W;
  10 samples without a CPU reading; the NVMe text as root; the integrated-GPU mark read from the card itself on the
  made-up five-card PC), the NVMe rows on new
  fixtures (`sys/class/nvme`: APST allowed / off / none, D0 / D3hot, a controller resetting; re-read every sample; no
  watts), and the window on Power Usage under xvfb: the name on the tile and the title, no "CPU Power" left, the list
  order Memory > Power Usage > Thermals, the Included, NVMe and Note rows.
- `tests/burner-profile-test.sh`: a GPU reset that stops the start-up apply's write (a 5 s quiet wait, so the commit
  after the reset is refused): the apply fails, the profile is turned off and its reason is the reset. The symbolic link,
  FIFO and misnamed copy in the profile folder are now listed on their own, before the 203 extra profiles: which 200
  files are read depends on the folder's order, and in a fresh Ubuntu container they came last, so the check failed.
- `tests/gpu-top-test.sh`: `--gpu-metrics` with a filled energy counter (its value) and with one left all ones ("not
  reported", never a number). `tests/mem-timings-test.sh` puts a different value at the old VDD MISC index, so reading
  it fails the test.
- `packaging/ci.sh`: the CI steps (`deps`, `build`, `gates`, `asan`). They were run in a fresh `ubuntu:24.04` container
  as a normal user, like a GitHub runner.

### Known limits

- The pulsed load and the undervolt check have run only on made-up cards (SRS's GPU service's test build and a fake
  amdgpu); SRS Burner's new write order only on a fake amdgpu that copies the old kernels' behaviour.
- The graphics card's energy counter: AMD documents its unit, 2^-16 J (15.259 microjoules), only for its data-centre
  cards. On consumer Radeon cards (such as the RX 9000 series) the unit is not documented, and read at idle on the
  author's RX 9070 XT the counter did not match the board power (at 2^-16 J it read some 600 to 1000 times too low, and the
  ratio was not the same from one reading to the next). So SRS uses the counter only while its plausibility check agrees
  (the last 20 s at 5 W or more, within half and double of the reported power): Power & Cost keeps the sampled power and
  the sensor log leaves the cells empty (said in the summary) while it does not. On that card it is expected
  not to pass; it has not been run under GPU load yet.
- Reset history's reset reason needs a kernel that logs it (Linux 6.16 or newer on AMD Ryzen). On older kernels, Intel
  PCs and virtual machines it says "none logged". Tried on the author's PC and on made-up journal text, not on other
  distributions' systemd versions.
- The Fedora Copr repository is not enabled yet, and the new GitHub workflow's first real run is its first true test.
- On Linux before 7.3.9 a fan change through SRS (a fan curve, zero RPM, fans back to automatic) commits without
  staging the card's voltage offset, core clock offset and memory clock again, so it can put them back to factory while
  the driver's file (and SRS) still show them: set them again after such a change. The factory reset done line by line
  while LACT or CoolerControl controls the card's fan can likewise put the memory clock back to factory although the
  file still shows the old value. Staging them again before a fan commit is planned for SRS's fan release.

The detailed notes of part B are in `changes/4.2.1/B-cleanup.md`.

## 4.2.0 - 2026-12-15

SRS 4.2 adds three tests that explain a number instead of only measuring it - how big the drive's fast SLC write cache is
today, why the 2 MiB huge-page row in OS Latency was slow or fast, and whether a block in Memory Latency is slow because of
the memory or because of small pages - and a second matrix-unit row in GPU Compute, **"FP16 matrix multiply, own kernel,
matrix units"**, with which the Vulkan column reaches the card's matrix units: Vulkan has no vendor library, so this row is
SRS's own FP16 kernel through the driver's cooperative matrices (`VK_KHR_cooperative_matrix`, Vulkan's standard way to the
matrix units), and 4.1's limit "Vulkan has no matrix-unit row yet" is lifted. A new **Report a Problem...** entry shows how
to send a useful bug report, and the companion menu entries get icon names of their own. SRS only reads settings for these
tests: nothing here changes a service, an agreement or a setting of the card, the CPU or the drive. The SLC test is the one
real write load: it asks first.

What was tested, and where. Everything below was built and tested with SRS's automated tests, with the real graphics card
hidden from the tests. The SLC cache size test was run on made-up speed traces that write nothing, and with one real write
of at most 64 MB (only when a test hook asks for it: direct I/O and NOCOW worked on btrfs and no file was left). The
huge-page and TLB rows were run on tiny runs and on made-up huge-page files. The new GPU Compute row ran on Mesa's software
Vulkan driver (lavapipe) and on a fake GPU runtime. Lavapipe offers tiles of 8 x 8 x 8 with subgroups of 8: there the new
row runs and passes its checks, also under the Khronos validation layer. The 16 x 16 x 16 path that a Radeon uses was
first checked offline: Mesa's Radeon Vulkan driver (RADV) built the kernel for a Radeon RX 9070 XT (gfx1201) under Mesa's
drm-shim, which stands in for the card, with no card used. RADV offers 16 x 16 x 16 FP16 -> FP32 among its 20 shapes; SRS
pinned the subgroup size to 32 and RADV built the kernel at 32; its final machine code has eight `v_wmma_f32_16x16x16_f16`
(matrix-unit) instructions, 120 vector registers, no spills and 14,336 bytes of shared memory. SRS's own device checks (the
code that decides whether the row runs) also ran against RADV under the drm-shim: cooperative matrices on, 16 x 16 x 16,
subgroups of 32, 128 threads per workgroup. The block layout and the check positions of that path are covered by a unit
test. Then, on the author's PC (Ryzen 7 7800X3D, ASUS X870, Radeon RX 9070 XT with RADV, the card at its default
settings except a raised power limit of 374 W, so not stock numbers), a 4.2 test build ran GPU Compute twice with all five
back ends (ROCm allowed), 20 s per test, once with Large matrices on Auto (8192) and once with 4096. The how-it-ran line
read as planned, "FP16 matrix units: SRS's own kernel through VK_KHR_cooperative_matrix, tiles of 16 x 16 x 16 (FP16 in,
FP32 sums), 128 threads per workgroup in subgroups of 32"; there was no WRONG RESULT, no hang and no GPU reset, and the
Vulkan rows from 4.1 gave their usual figures in the first run. The new row gave about 60.5 TFLOPS at 1024 x 1024 in both runs, the fastest
of all back ends there (hipBLASLt 51.7 / 50.7, cuBLASLt through ZLUDA 60.0 / 59.0), 78.8 at 4096 (hipBLASLt 137.8, so
about 57 %) and 61.7 at 8192 (hipBLASLt 99.1, about 62 %); that is 8.7x, 11.4x and 12.2x SRS's own FP16 kernel on the
vector units at the same sizes. Report a Problem ran under Xvfb with the web address written to a file instead of opened,
and the menu icons in an install into a test folder. The SLC test ran on three real NVMe drives (btrfs, 80 to 86 % full):
on a 2 TB drive with its own DRAM it found today's cache (about 15.8 GB, then about 635 MB/s; about 27.8 GB in a run two
minutes later, while the drive was still emptying its cache), a 500 GB drive was shown as DRAM-less (40 MiB of the PC's
RAM borrowed), and two drives showed no drop within the write limit. **Not checked on real hardware:** the SLC test's
drop seen only at the end of a run and its "Speed at the end" line (made-up traces only), a btrfs on two devices, a
PC with transparent huge pages set to `always`, the TLB label on a non-AMD CPU and on a real block between the L2 and L3
sizes, and the new GPU Compute row on any card other than that RX 9070 XT.

### Added

- **SLC cache size test** (`sysreport-search storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]`; in
  the window: Storage Benchmark, **Test** = **SLC cache size (one long write)**): one long new file written until the
  speed stays below 60 % of the cache speed for 15 s (when the run ends first after 5 s or more below that line, the
  drop is still reported, marked **Less certain**). The report shows **Today's cache size** (or "no drop found in N GB
  written", then the best 5-second speed and the **Speed at the end**), the speed in the cache and after it, how full
  the file system was, why it stopped and a speed table. It keeps 5 % of the file system free (at least 20 GB, at most
  50 GB), writes at most 512 GB (less than 4 GB to write: not started), uses direct I/O (and NOCOW on btrfs, or it
  does not start), leaves no file behind (the file has no name while it runs), always asks first, and refuses RAM,
  network, FUSE and read-only folders (USB only when allowed). **Stop** works in the window; the command line prints a
  progress line to stderr about every 10 s.
  Result file `bench-storage-slc.txt`, history test `storage-slc`.
- **Drive memory (DRAM)** line in the SLC report and question: "doesn't use system memory as a cache (HMB); likely has its
  own DRAM (HMPRE = 0)" or "DRAM-less: borrows N MiB of the PC's RAM", from the read-only `nvme id-ctrl` that srs-root
  now saves next to `nvme smart-log` (`nvme-idctrl-<disk>.txt`; SRS reads only the `hmpre` line and never shows the file). "unknown (needs root ...)" with an
  older cache, "not checked" for a drive that is not NVMe.
- **OS Latency, 2 MiB huge-page row:** four context lines (**Huge pages (2 MiB row)**, **Free memory at the row's start**,
  **Free 2 MiB blocks then**, **Huge-page faults in the row**), one plain sentence when fewer than a quarter of the pages
  were huge (a low count is never called a fault), a **Hint** when the worst time is 2 ms or more and `defrag` makes programs
  wait, and `2M fault <median> (<got>/<tried> huge)` in the Benchmark History line.
- **Memory Latency:** a **2 MiB pages** column next to the 4 KiB one (the same walk on huge pages, one buffer at a time),
  the **TLB-bound (page walks)** label in the Level column (larger than the L2 cache but fits a cache, at least 1.3 times and
  1 ns slower on 4 KiB pages, and at least 90 % of the 2 MiB pass really on huge pages; a block that fits in L2 just shows
  both columns, and a block in RAM is never labelled), a note under the table, and an orange 2 MiB line in the graph.
- Glossary: SLC cache, NOCOW, Write amplification / SSD wear, DRAM-less SSD / HMB / HMPRE, Buddy allocator / buddyinfo,
  Compaction, MemAvailable vs MemFree, THP defrag, TLB, Page walk, TLB-bound (page walks).
- Tests: `tests/thp-info-test.sh`, `tests/slc-test.sh`, `tests/latency-pages-test.sh`, `tests/slc-gui-test.sh`
  (`make test-slc-gui`); none of them writes to a drive unless `SRS_TEST_STORAGE_DIR` is set (then 64 MB, deleted again).
- **GPU Compute: "FP16 matrix multiply, own kernel, matrix units"**, right after the vendor-library matrix-unit row. On
  Vulkan it is SRS's own FP16 matrix multiply on the card's matrix units: FP16 numbers in and out, adding up in FP32, in
  tiles of the shape the driver offers (FP16 inputs, FP32 sums, 8 or 16 wide). The **how it ran** line under the Vulkan
  column names the shape, for example "FP16 matrix units: SRS's own kernel through VK_KHR_cooperative_matrix, tiles of 8 x
  8 x 8 (FP16 in, FP32 sums), 32 threads per workgroup in subgroups of 8 (a software renderer: the matrix units are
  emulated on the CPU)" (lavapipe). On a graphics card the part in brackets says instead that the Vulkan driver decides
  how it runs them, that SRS checked RADV's machine code for a Radeon RX 9070 XT (gfx1201) only, and that on other
  drivers and cards SRS cannot tell whether the driver uses the matrix units or ordinary vector instructions. The checks
  are exact: the first result against SRS's own sums (entries spread over the matrix, two whole rows and every position
  of one tile block), then every value of each timed result against that first one. A wrong one is WRONG RESULT, never a
  speed.
- **When the Vulkan driver cannot run it,** the cell says "not available" and the line under the column says why: "this
  Vulkan driver has no VK_KHR_cooperative_matrix, Vulkan's way to the matrix units", "... lists VK_KHR_cooperative_matrix
  but does not offer it for compute shaders", "... lacks 16-bit storage, which SRS's matrix-unit kernel needs" (or the
  Vulkan memory model, full subgroups (subgroup size control), FP16 shader arithmetic in its place), "the driver offers
  no FP16 matrix-unit shape (FP16 inputs, FP32 sums, 8 or 16 wide)", "the driver's subgroup sizes do not fit SRS's
  matrix-unit kernel" or "the Vulkan driver refused to switch on its cooperative matrices (creating the device with them
  failed)". Then nothing runs in that cell: no plain vector-unit kernel is ever shown under the matrix-unit name.
- **The other back ends say why they have no such row,** before they start, build or load anything for it: ROCm / HIP
  "SRS's own matrix-unit kernel is for Vulkan; this back end reaches the matrix units through hipBLASLt (the
  vendor-library matrix-unit row)", CUDA the same with cuBLASLt, OpenCL "OpenCL has no access to the matrix units" (shown
  once for both matrix-unit rows).
- **The same row with large matrices:** "FP16 matrix multiply, own kernel, matrix units, 4096 x 4096" (or 8192), after
  the vendor-library matrix-unit large row. With a large size six rows now run instead of five, with the same time and
  memory checks as the others. A size that is not a multiple of 64 is rounded down, and the size that ran is reported.
- **History:** the comparison's line in `bench-history.tsv` records `gemm16ownmx` per column, right after `gemm16mx`, and
  at the end of each column's `large N:` part; 0 where the row is not available.
- For developers: `tests/coopmat-probe-test.sh` (the cooperative-matrix toolchain gate on lavapipe, also under the
  Khronos validation layer when it is installed; in `make test-bench`); `gpu_coopmat.h` (shape choice, block layout,
  check positions, FP16 to double) and its unit test `tests/gpu_coopmat_unit.c` (62 checks, the only automated cover of
  the 16 x 16 x 16 path, also in `make test-rocm`); the shader `shaders/gpu/gemm16mx.comp`; `tools/vk-isa-dump` gains
  `--coopmat` (creates the device with cooperative matrices, lists the driver's shapes, pins the subgroup size like SRS,
  counts the `v_wmma_*` instructions), `--spv FILE NAME`, `--spec M,N,K,L` and `--srs-gate` (opens the device the way
  GPU Compute does, with SRS's own checks from `gpu_vk.c`, prints the outcome and closes it); test switches
  `SRS_TEST_VK_COOPMAT` and `SRS_TEST_VK_MX_WRONG` (only with `SRS_TESTING=1` on a software renderer).
- **Report a Problem...** in the main window's Menu (between User Guide and About SRS), with a button on the
  About tab and on the classic About panel. A short window comes first: it says that GitHub's report-form page opens (a
  free GitHub account is needed to send a form) and that SRS sends nothing itself, and what the form asks for - the SRS
  version and, if you can, a saved report (Menu -> Save Report..., with Menu -> Options -> Redact on, hides serial numbers, MAC addresses
  and your PC's name; IP addresses, Wi-Fi names and folder paths, which can hold your user name, are not hidden). It shows the version line, with **Copy version** (the
  window stays open), **Cancel** and **Open the report form**, which opens
  `https://github.com/eugenesflanagin-spec/srs-sysinfo/issues/new/choose` in the web browser the way the guide is opened
  (`xdg-open` with the desktop's own environment, also from the AppImage). Nothing about the PC is ever added to the address.
  The About tab's button has no Alt+letter (every letter of it is taken on the tab bar); the classic Menu has no free letter,
  so the entry is not there (the classic About panel has the button).
- **`sysreport-search --report-issue`** (also `srs-gui --report-issue`): prints the same address, the version line and the
  command that saves a redacted report. It only prints; it opens and sends nothing.
- **GitHub issue forms:** "Bug report" gets an optional **Saved SRS report (redacted)** box (shown as plain text; a report
  too long for it goes into "What happened?" as a file), with how to make one in the window and on the command line. "My
  hardware shows something wrong" keeps its one required report box under that name and now also says how in the window
  (Menu -> Save All Items with Options -> Redact). A `config.yml` keeps blank issues for anything else.
- `--version` and the new line share one helper (`srs_version_line`), so the version line Copy version gives is always
  `--version`'s first line. Tests: `make test-report-problem` (`tests/report-issue-test.sh`: the command line and the issue
  forms - valid YAML, the report box, version placeholders that follow `srs.h`; `tests/report-problem-gui-test.sh`: the
  Menu entry, both buttons and the dialog under Xvfb on a private bus, the address written to a file with `SRS_TESTING=1`,
  never opened - with `SRS_TESTING=1` and no such file SRS opens nothing at all).

### Changed

- **The Memory Latency 4 KiB column is now always on 4 KiB pages** (SRS asks Linux not to use huge pages for it). On a PC with
  transparent huge pages set to `always`, larger blocks can read higher in this column than in 4.1 and earlier; the old figures
  compare best with the new 2 MiB column. The column header "Latency" is now "4 KiB pages"; the question before the run says
  the walk runs twice (about twice the time, about 6 seconds at the default 256 MB).
- `srs-root` runs one more read-only command, `nvme id-ctrl /dev/<disk>`; a check keeps it to `nvme id-ctrl` and
  `nvme smart-log`.
- **The Vulkan cell of "FP16 matrix multiply, vendor library, matrix units"** now says "not available: Vulkan has no
  vendor library; its matrix-unit row is SRS's own kernel ("FP16 matrix multiply, own kernel, matrix units")" instead of
  "SRS has no matrix-unit kernel for Vulkan yet".
- **The note under the table** now ends its matrix-units part with "and on Vulkan SRS's own kernel through the driver's
  cooperative matrices (VK_KHR_cooperative_matrix)".
- **The FP16 notes and the help texts** speak of the matrix-unit rows (plural) and name the Vulkan one: GPU Compute's
  note, the GPU Benchmark's note ("GPU Compute's matrix-unit rows"), `gpu-compare --help` and the question before a run
  ("FP16 on the matrix units (vendor library; on Vulkan SRS's own kernel)").
- **The time in the question before a run** counts the new row: about 26 seconds per back end at the defaults (was about
  25), more with large matrices.
- **The "FP16 library" line** under a ROCm / HIP or CUDA (ZLUDA) column now ends "hipBLASLt has them (see the
  vendor-library matrix-unit row)" (was "(see the matrix-unit row)"), since there are two matrix-unit rows now.
- **Only GPU Compute switches Vulkan's cooperative matrices on.** GPU Benchmark and GPU Burnin create their Vulkan device
  as before, without them. For GPU Compute SRS asks the driver for them only when every check passes, otherwise the
  device opens exactly as in 4.1 and only the new cell says why. Because SRS's Vulkan instance is version 1.1, the
  extensions `VK_KHR_vulkan_memory_model` and `VK_EXT_subgroup_size_control` must be listed by the device; the memory
  model's device scope is needed and switched on (the result check's atomics use it); subgroup-size control is switched
  on when SRS pins the subgroup size, and then the device must allow at least 4 subgroups in a workgroup. If the driver
  refuses to create the device with cooperative matrices, SRS creates it once more without them.
- **The menu entries SRS Benchmark, SRS Stress & Burnin and SRS Full System Report have icon names of their own:**
  `Icon=srs-benchmark`, `Icon=srs-burnin` and `Icon=srs-sysreport` (all three said `Icon=srs`), so an icon theme can draw
  each one differently. SRS System Information keeps `Icon=srs`, SRS User Guide (PDF) `application-pdf`.
  Without such a theme nothing looks different: the packages and `make install-system` / `make install` put
  `srs-benchmark.png`, `srs-burnin.png` and `srs-sysreport.png` next to `srs.png` in `share/icons/hicolor/256x256/apps/`,
  as links to `srs.png`. The Flatpak, snap and AppImage have only the main entry and stay as they were. New test
  `tests/menu-icons-test.sh` (`make test-menu-icons`): every installed entry's icon is installed or theme-standard, and
  `desktop-file-validate` passes. Details: `changes/4.2/D-1-icon-names.md`.
- Docs: User Guide (the Storage Benchmark's SLC test, OS Latency, Memory Latency, 9.17 and 9.19, Report a Problem, the
  menu-entry table), the CLI reference, the `sysreport-search` man page, the glossary (SLC cache, HMPRE, TLB, cooperative
  matrix, matrix units and more), the section reference, README, INSTALL.txt and CREDITS.

### Known limits

- **The 16 x 16 x 16 path ran on one card only** (the author's Radeon RX 9070 XT with RADV, two runs): the fastest at
  1024 x 1024 there, but at 4096 and 8192 the vendor libraries were well ahead (hipBLASLt 137.8 and 99.1 TFLOPS against
  78.8 and 61.7). That it uses the matrix units (WMMA) was read in RADV's machine code, built offline under the drm-shim;
  the run on the card shows the speed and that every result was right. Lavapipe can run only 8 x 8 x 8.
- **Other drivers** (NVIDIA, Intel ANV) and their shapes are not tested, and on them SRS cannot tell whether the driver
  really uses the matrix units or ordinary vector instructions for this kernel: the matrix-unit (WMMA) instructions were
  confirmed in RADV's machine code for gfx1201 only.
- **On lavapipe** (Mesa's Vulkan driver that runs on the CPU) the "matrix units" are emulated on the CPU, so that number
  says nothing about a graphics card; the how-it-ran line says so.
- **BF16 and FP8 are not measured;** the matrix-unit rows are FP16 only.

### Credits

- Facts only, no code copied: the NVM Express Base Specification (the HMPRE field of Identify Controller), nvme-cli
  (`nvme id-ctrl`, run read only by `srs-root`), the btrfs documentation (NOCOW), the kernel documentation on transparent
  huge pages and `proc(5)` (`/proc/buddyinfo`, `/proc/meminfo`, `/proc/vmstat`, `/proc/self/smaps`).
- Facts only, no code copied: the Khronos `VK_KHR_cooperative_matrix`, `SPV_KHR_cooperative_matrix` and
  `GL_KHR_cooperative_matrix` specifications (the new `vki_` types and the shader's use of cooperative matrices); the
  Khronos validation layer and Mesa's drm-shim for testing only. Full list: CREDITS.md.

The detailed notes are in `changes/4.2/` (A-1 to A-3: the three tests, B-1 and B-2: the GPU Compute row, C-1: Report
a Problem, D-1: the menu icons).

## 4.1.0 - 2026-12-13

SRS 4.1 is about the GPU compute tests and one question: **why is FP16 not faster than FP32 on my Radeon?** SRS's FP16
multiply-add test has always worked on **pairs** of FP16 numbers ("packed"); the GPU Benchmark now says so and adds the same
test one value at a time. On Radeon RX 7000 and 9000 cards packed FP16 at about the FP32 speed is expected, not a fault (on
the author's Radeon RX 9070 XT the GPU Benchmark measured about 1.04x in five runs); on these cards FP16 is faster mainly through
the card's **matrix units**, which GPU Compute now reaches through hipBLASLt / cuBLASLt. GPU Compute also says when the FP16
vendor library has no matrix-unit kernels for the card (from the library's own files), and can run its matrix rows at 4096 or
8192 (off by default). Nothing here changes a service, an agreement or a setting of the card or the CPU.

What was tested, and where. Everything below was built and tested with SRS's automated tests on a fake GPU runtime and on
Mesa's software Vulkan driver (lavapipe), with the real graphics card hidden from the tests: the new rows on every back end,
the large-matrix rows with their time and memory checks, the library-file scan on made-up library folders, the FP16 bound of
the test pattern up to 8192, and the window handing the Large matrices choice to its test process. The packed and one-value
shaders were checked in the driver's machine code with a stand-in for the card. On the author's PC (Ryzen 7 7800X3D, ASUS X870,
Radeon RX 9070 XT with the author's everyday overclock and undervolt, so not stock numbers) a 4.1 test build ran the GPU
Benchmark and GPU Compute with all five back ends (Vulkan, ROCm / HIP, CUDA through ZLUDA 7-preview.23, OpenCL on ROCm and on
Rusticl): every new row ran without a crash, the matrix units gave about 148 TFLOPS at 4096 x 4096, and 8192 x 8192 ran with the
half-second check leaving out the cells that would have taken too long. **Not checked on real hardware:** a GPU Compute run
with Large = Auto to its end, the last text fixes (the OpenCL software line without the stray space, the text of a large cell
left out for time, GPU Compute's own FP16 note, the FP16 library line's new ending, the GPU Benchmark's start question with
11 tests and about 18 s), any other graphics card (and any NVIDIA or Intel card), other ROCm, CUDA, ZLUDA and OpenCL
versions.

### Added

- **GPU Benchmark: "FP16 multiply-add (one value at a time)"** (test word `fp16s`, shown right after the packed row): the same
  FP16 work without pairs, one FP16 value per instruction, so you can see what pairs gain on your card. Checked beforehand in
  the machine code that the Radeon Vulkan driver (RADV, Mesa 27.0-devel) makes for an RX 9070 XT (gfx1201), without the card:
  the packed test uses the packed instruction (`v_pk_fma_f16`) and the new one really stays one value at a time
  (`v_fma_f16`). A note under the result says what the row is. `--only fp16s` runs it alone; the old test words keep their
  meaning. On the RX 9070 XT it measured 0.95x the packed row: on that card the pairs gain little.
- **GPU Compute: "FP16 matrix multiply, vendor library, matrix units"**: the FP16 multiply through the library made for the
  card's matrix units - hipBLASLt on ROCm / HIP, cuBLASLt on CUDA (ZLUDA's cuBLASLt runs on hipBLASLt). FP16 in and out,
  adding up in FP32, every result checked. The library is loaded only when this row runs - after the ROCm-on-RDNA4 question on
  such a PC, never before it, never for the device list. Without the library: "not available: hipBLASLt is not installed" (or
  cuBLASLt); when it offers nothing for the card: "not available: hipBLASLt has no algorithm for this FP16 matrix multiply on
  this card". Vulkan says "not available: SRS has no matrix-unit kernel for Vulkan yet", OpenCL "not available: OpenCL has no
  access to the matrix units".
- **GPU Compute: "FP16 multiply-add chain, packed pairs (peak)"** on every back end, between the FP32 and FP64 chains (Vulkan
  had the shader already). A small program of its own, so a driver or compiler without FP16 costs only this cell, which says
  why ("this OpenCL driver has no FP16 (cl_khr_fp16)", "hipRTC refused the FP16 kernel (...)", "FP16 arithmetic needs compute
  capability 5.3 or newer (this one: 5.0)"). On CUDA SRS's own FP16 code is built in (sm_53; NVIDIA's runtime compiler is never
  used for it). A note under the table, its own and not the GPU Benchmark's, says that on Radeon RX 7000 / 9000 packed FP16 is
  not expected to be twice FP32, and that how the FP16 chain compares with a column's own FP32 chain depends on the back end
  and its compiler: a column whose FP32 chain is slower than Vulkan's can show its FP16 chain well above it, and that is no
  fault (on the RX 9070 XT: 1.06x on Vulkan, 0.9x to 2.8x on the other back ends). Checked without a GPU: the HIP and OpenCL
  code uses the packed instruction on gfx1201 and gfx1100, the built-in CUDA code the packed `fma.rn.f16x2`.
- **An "FP16 library" line under a ROCm / HIP or CUDA (ZLUDA) column** when the FP16 vendor library has no matrix-unit kernels
  for the card, for example "rocBLAS has no matrix-unit kernels for gfx1201 (only generic fallback kernels), so the FP16
  vendor-library row runs on the vector units only, far below what matrix units can do; hipBLASLt has them (see the
  matrix-unit row)". SRS reads only the names of rocBLAS's kernel files and the kernel names listed in them - no GPU, no GPU
  library loaded for it; the card's id is the one ROCm itself uses, from the kernel's KFD topology in /sys - and writes the line
  only when every FP16 file for the card is one of rocBLAS's generic "fallback" files and none of their kernels uses the matrix
  units; otherwise nothing is said. On the author's PC (rocBLAS 10.2 and hipBLASLt 10.2 as Arch packages them): 91 FP16 kernels
  for gfx1201, none with matrix units; hipBLASLt has 4,363 matrix-unit FP16 kernels for gfx1201. The line claims no fixed
  FP16 / FP32 ratio: on the RX 9070 XT that row measured 0.8x the FP32 library row at 1024 and 8192 and 1.6x at 4096.
- **Large matrices in GPU Compute (optional; off by default, so results stay comparable).** Window: a **Large matrices**
  drop-down next to Seconds per test (Off, 4096, 8192, Auto (by video memory); remembered as `GPU Compare Large Matrices` in
  SRSDEF.ini). Command line: `gpu-compare --matrix-large off|4096|8192|auto`. Five rows run after the 1024 rows in each column -
  FP32 own kernel, FP32 vendor library, FP16 own kernel, FP16 vendor library, FP16 matrix units - titled with the size that ran;
  FP64 stays at 1024. Auto: 8192 on a graphics card of its own with 8 GB or more, 4096 with 3 GB or more, else none (the Sizes
  line says what it chose and why). The size climbs one doubling at a time, and the next size is tried only when 8 x the time
  of one multiply at the size before x 1.5 stays under half a second - so no piece of GPU work gets near the 5-second "GPU
  hung" watchdog, which is not changed - and only when about 6 matrices + 256 MiB fit in half the video memory and twice the
  system memory needed is free (8192 is not tried when the video memory is not known). The Vulkan column checks the free video
  memory and times its first multiply at the size once more itself. A cell left out says "not available: not run at ..." with
  the reason. A back end that rounded or capped the size says so in a "size" line. The question before the run counts the
  large rows in its time. On the RX 9070 XT the FP16 vendor-library and
  matrix-unit rows were faster at 4096 than at 8192 (matrix units about 148 against 103 TFLOPS), which Auto picks on that card,
  so the note there says the libraries "can" come closer to the card's rated peak at the large size.
- **History.** The comparison's line in `bench-history.tsv` also records `fma16`, `gemm16lib` and `gemm16mx` per column, and
  with large matrices `large=N` (`large=auto:N`) in the settings and `large N: gemm32 ..., gemm32lib ..., gemm16 ...,
  gemm16lib ..., gemm16mx ...` per column; the GPU Benchmark's line gains `fp16s`. Older lines have none of these keys.
- For developers: `tools/gpu-isa-check.sh [gfx1201]` compiles SRS's own HIP and OpenCL kernel text offline with ROCm's clang
  (no GPU, no runtime) and checks that the FP16 chain is packed; `make cuda-ptx` also writes the FP16 module (sm_53) and
  refuses one that is not packed; `tools/vk-isa-dump.c` shows the Vulkan driver's machine code of SRS's shaders without
  running them (it refuses to start unless Mesa's drm-shim stands in for the card, or `--real-device` is given; not built by
  default).

### Changed

- **The GPU Benchmark's FP16 row is now called "FP16 multiply-add (packed pairs)"**: the same test as before (the shader, the
  test word `fp16` and the history id are unchanged, so older results still compare). On a Radeon RX 7000 or 9000 card (and
  Radeon graphics with the same graphics core built into a processor) a note under the result says that packed FP16 at about
  the FP32 speed is expected, not a fault (measured on a Radeon RX 9070 XT: about 1.04x), and that FP16 is faster mainly
  through the matrix units; on other cards only that the test works on packed pairs. SRS tells the card family from its
  graphics-core version in /sys (read only), or from its name.
- **FP16 matrices are no longer capped at 2048 x 2048** (Vulkan and the vendor libraries on ROCm / HIP, CUDA and OpenCL): up
  to 8192 for the large rows. Every back end builds its test matrices from one shared pattern (the old one up to 4096, so a
  1024 result is the same work as before; a sparser one above) that keeps every FP16 result exact. GPU Burnin (FP32 and FP64
  only) runs the same work as before.
- **The note on the 1024 x 1024 size no longer says "That is the small size, not a fault".** It now says that the size is too
  small to keep a big card busy, so the vendor library rows can stay below the card's rated peak, and points at the large rows;
  it is left out when a column has the "FP16 library" line (then the library, not the size, keeps the FP16 vendor-library row
  far below the matrix units).
- GPU Compute's report: the first column is as wide as the longest row title shown; a large cell's percentage of Vulkan is shown
  only when both ran at the same size. The time in the question before a run counts the two new rows (about 25 s per back end
  at the defaults, was 20).
- The GPU Benchmark's time is given as about 18 s at the defaults (11 tests x 1 s x 1.5 + 2 s) in the help, the window and the
  docs (was about 15 s); the window's start question counts all 11 tests (it said 10).
- Upload and download on ROCm OpenCL stay plain read / write: on a quiet PC they measured 98-99 % of Vulkan (2026-12-11), so
  the GPU-copy method Rusticl uses was not switched on for ROCm.
- Check and tool names no longer carry a "(4.0)" version tag: the CPU Tuning window's title and its Tools-page button, the
  CO Search and Memory Test reports, the CO Search question, the CPU checks' titles and status lines, the notes on the MSR, UMC and EC
  pages, the help of `co-search`, `memtest`, `cpu` and `--allow-rocm-rdna4`, and SRS's GPU service's status line.
- `gpu --only` and its help name the new test word `fp16s`. Docs: User Guide 9.17 and 9.19, the CLI reference, the
  `sysreport-search` man page, the glossary (packed maths, matrix units, fallback kernels, hipBLASLt / cuBLASLt) and the
  section reference.

### Fixed

- **The OpenCL software line no longer shows a stray space.** Mesa's Rusticl gives its platform version with a space at the
  end, so GPU Compute's report read "OpenCL 3.1 ; driver ...". SRS now cuts spaces from both ends of every OpenCL platform
  and device name and version it reads (also in `gpu-burn --list`).
- **Saved reports no longer blank out small zero-padded numbers.** Some USB chips report a placeholder "serial number" such
  as `0000000000000001` or `000000001537`. A saved report hides every serial number wherever it appears, so such a value
  turned the same digits into `XXXX…` in unrelated places, for example a register value in the MSR table. Serial numbers
  that are all digits, at least 12 long, at least half leading zeros, with at most 4 digits after them, now count as
  placeholders and are left alone, like "Default string" already was. Real serial numbers are still hidden.
- **A monitor's numeric serial number is now hidden in saved reports too.** The Monitors item shows each monitor's EDID
  serial twice, as text and as a number (`(numeric 0x1A2B3C4D)`). The number was left in clear because the `0x` in front
  of it made it look like part of a longer word; a `0x` prefix now counts as a boundary. This was so in earlier versions
  too.

### Known limits

- **One card.** Everything on real hardware ran on one Radeon RX 9070 XT with the author's everyday overclock and undervolt.
  The FP16 notes rest on that card; other Radeon RX 7000 / 9000 cards and Radeon graphics built into processors with the same
  graphics core were not measured.
- **hipBLASLt on an RDNA4 card is new ROCm work.** ROCm compute has hung the RX 9070 XT before; the matrix-unit row runs only
  after **Carry on anyway** at the ROCm-on-RDNA4 question, like every other ROCm row.
- **Vulkan has no matrix-unit row yet**, and OpenCL has no way to the matrix units.
- **ZLUDA's support of cuBLASLt and of FP16 maths** is not known for every ZLUDA build. A missing library or function, or one
  that says "not supported", makes that cell "not available". A crash inside ZLUDA in one of these rows ends the comparison
  (ZLUDA 7-preview.23 did not crash); the window names the step, and only a crash while a back end starts is retried, in the
  window, without that back end.
- **OpenCL (Rusticl): "FP32 matrix multiply, own kernel" showed WRONG RESULT once**, in 1 of the 3 GPU Compute runs with the
  4.1 test build in which the Rusticl column finished (2026-12-12); in the 9 runs since 2026-12-01 with earlier builds in
  which the Rusticl column finished, that row was always right, and every other back end runs the same kernel and was always
  right. The cause is not known: no change in 4.1 that would explain it was found, but one wrong result cannot tell a change
  in 4.1 from a driver fault (a suspect: Mesa's Rusticl driver and the order between the multiply and SRS's check of its
  result). SRS shows it as an error, as it should.
- **GPU runs hung the graphics card on the test PC.** With 60 s per test, five runs since 2026-12-02 ended with the graphics
  driver resetting the card (the screen goes black for a moment and what is in video memory is lost): three GPU Benchmark
  runs, in its memory tests (copy, read, download), and two GPU Compute runs, in a ROCm column. One more reset (2026-12-11,
  after an earlier reset that day) came a minute and a half into a GPU Compute run with ROCm allowed, whose time per test was
  not recorded (the two runs just before it used 30 s). Four of these six came with builds from before 4.1, so the hangs did
  not start with 4.1. The card was overclocked and undervolted at the time; the three GPU Compute runs with 20 s per test
  that ran to the end on 2026-12-12 did not hang. If a run hangs your card, go back to the card's stock settings first; a
  shorter time per test hung less often here, but it did not rule a hang out. After the card has been reset once, restart the
  PC before running more GPU tests; until then it hangs more easily.

### Credits

- Facts only, no code copied: the hipBLASLt / cuBLASLt public APIs (the installed headers); rocBLAS's and hipBLASLt's kernel
  file names as installed (read, not copied); ZLUDA's public source (v7-preview.23: the cuBLASLt type values and the compute
  capability 8.5 it reports by default). Full list: CREDITS.md.

The detailed notes of each part are in `changes/4.1/`.

## 4.0.1 - 2026-12-12

Fixes the CPU agreement window, which was too tall for a 1080-pixel screen (the known limit of 4.0.0), and makes six screens
in the CPU views say plainly what they show. The display notes come from testing 4.0.0 on a Ryzen 7 7800X3D. Nothing here
changes what SRS reads or writes on the CPU. Checked with SRS's automated tests on made-up hardware; the agreement window
was also checked on a virtual screen at 768, 1080 and 1440 pixels tall, and on a real 1080-pixel desktop, where its text
scrolls and its buttons stay on the screen. The display fixes were checked on the real 7800X3D, and one GPU Compute
comparison ran on the real RX 9070 XT without errors; no GPU load, Burner search or CPU write was run for this version.

### Fixed

- **The agreement window fits the screen.** The CPU agreement (the first Apply in CPU Tuning, and the CO Search tab) was
  about 1,090 pixels tall and did not scroll, so on a 1080-pixel screen its **Cancel** and **Unlock CPU changes** buttons sat
  below the bottom edge, and on a 768- or 900-pixel screen the tick box and the `I ACCEPT` field too. That was the known limit
  of 4.0.0, and it is gone. The agreement's text now scrolls (up and down only) and the window is never taller than the
  screen the SRS window is on allows; the tick box, the field and the buttons stay below the text, always in view. A scroll
  bar shows when the text does not fit, and Page Up / Page Down scroll it from anywhere in the window. On a screen tall
  enough for all of it the window looks as before, with no scroll bar. The GPU tuning agreement (**Unlock GPU tuning...**)
  uses the same window and is fixed too. Nothing else changes: **Cancel** is still the default, Escape still cancels, and
  Enter in the field still goes ahead only when the box is ticked and `I ACCEPT` is typed.
- **Two different temperatures were both called "Tctl".** The CPU Monitor page and the CPU Tuning window's report showed
  "Temperature (THM, Tctl) 55.0 of 89 °C" at the top and "THM / Tctl 47.8°C" in the PM table part. They are two readings
  from two sources, taken at different moments: the top line is the kernel's k10temp driver's Tctl against the THM limit,
  the lower one is the SMU's own figure (about 1.5 °C lower even at the same moment). They are now named so: "Temperature
  (k10temp Tctl, THM limit)" and "THM (the SMU's own reading)", and the note under the page says why the two can differ.
  `sysreport-search cpu status` and `cpu monitor --json` use the new name of that row too.
- **Per core columns that only said "not mapped".** The Power, C0 and Requested columns read "not mapped" for every core on
  the 7800X3D. A column is now shown only when at least one core has a value for it, in the CPU Monitor page (and
  `sysreport-search cpu monitor`) and in the CPU Tuning window's Per core tab alike; a line under the table says which were
  left out and why. The text page now also reads the requested clock from the PM table, as the window always did, so on a
  Ryzen 7000 desktop the Requested column is back with numbers; per-core power and C0 stay out until a PM table has a
  checked place for them.
- **The note under the CPU Monitor page explained a column that was not there.** It explained the SMU's requested clock
  even when that column said "not mapped". It now explains only the clocks that are shown: the requested clock only while
  its column is there, the SMU's effective clock only when the PM table was read.
- **Machine checks "since the oldest kernel line still kept" a quarter of an hour after boot.** On some PCs the kernel keeps
  only a small log, and it had already wrapped 15 minutes after boot on the author's PC, so the machine-check counts could
  not cover the whole boot. When the kernel log has wrapped, SRS now also reads this boot's kernel lines from the systemd
  journal (`journalctl -k -b 0`, as you, read only, at most 10 seconds) and counts the journal's lines that are older than
  the kernel log's oldest line, so nothing is counted twice, and it says which source it used. Only when the journal
  reaches back to the first line of the boot is that "since boot"; when it cannot fill the gap (for example you are not in
  the systemd-journal or wheel group, or there is no journalctl) it stays "since the oldest kernel line still kept" and
  says why. This covers the Machine Checks item, the CPU Tuning window's machine-check line and Copy report,
  `sysreport-search cpu mce` (exit 0 now when the journal filled the gap and holds none) and `cpu status` (its JSON has a
  new `journal` field). In the window the journal is read in the background: the kernel log's counts show first, with
  "for now (reading the journal...)", and update when the journal's part is in. The CPU checks are unchanged: they count
  only what is logged during a run.
- A clean build again with `-O3 -march=znver4`, LTO and `_FORTIFY_SOURCE=3` (the author's PC's packaging flags): the one
  "may be used uninitialized" warning (the Curve Optimizer page of CPU Tuning, a false alarm) is gone. Nothing changes in
  what SRS does.

### Changed

- **"Machine checks: none during the run."** The results of the four CPU checks (Boost by core count, Clock stretch &
  frequency, V/F picture, Efficiency) explained how machine checks are placed in a step but never said there were none.
  Each result now ends with one line: "Machine checks: none during the run." when every reading was watched and none was
  logged, or "Machine checks: not watched for all of the run, so SRS cannot say there were none." when part of the run was
  not watched. When some were logged the headline and the rows say so, as before. The same line is in the window, Copy
  result, Save result and `sysreport-search cpu checks`.
- **Clock stretch says its order.** Clock stretch & frequency runs and lists the cores best-ranked core first (the CPPC
  order, for example 1, 5, 3, 4, 0, 2, 7, 6), and now says so: in its line in the Checks tab and at the top of its result.
- Device name lists: hwdata v0.414 is still the newest release (checked on 2026-12-11), so the AppImage's pinned copies are
  unchanged.

The detailed notes of each part are in `changes/4.0.1/`.

## 4.0.0 - 2026-12-11

SRS 4.0 can **change the CPU** for the first time, live and always undone: a per-core **CO Search** that finds how far
each core's Curve Optimizer (CO) can go down, and a **CPU Tuning** window (and `sysreport-search cpu-tune`) that sets the
PBO limits, boost, a core's highest clock and each core's CO by hand. It also adds a **Memory Test**, five new read-only
CPU and board items, and a warning before ROCm runs on an RDNA4 graphics card. Every CPU change goes through SRS's service
(`srs-burnerd`), is read back, and the start values come back when the session ends; nothing is applied at start-up. CPU
changes are written only on a Zen 4 desktop Ryzen 7000 (Raphael) with one CCD and all 8 cores; every other CPU is read only.

What was tested, and where. Everything below was built and tested with SRS's automated tests on made-up hardware (a
made-up SMU, PM table, ryzen_smu driver, cpufreq tree, MSRs, EC, kernel logs and memory areas, and the service's test
build). On the author's PC (Ryzen 7 7800X3D, ASUS X870 board, RX 9070 XT) these were also checked for real: the CPU
readings (MSRs, the memory controller's timings, voltages, clocks, the EC reader, the PBO limits and the clock basis) and
all four CPU checks; the CO read; a first CO write (one core one step toward 0 and back) and a short CO Search on one core;
the CPU Tuning changes, read back - a core's CO one step toward 0 and back, several cores' CO set by hand, PPT, TDC, EDC and
Tctl each one step lower, boost off and on, one core's highest clock 100 MHz lower, a one-step profile from the command
line, and Check this CO - each with the start values back when the session ended; the CPU agreement version 2 accepted;
Memory Test Quick, Light and Standard (PASS, 0 errors); and the RDNA4 ROCm warning in the window. **Not checked on real
hardware:** the energy preference (EPP; the `performance` governor locked it on that PC), raising a limit, the Profiles tab's
buttons and Back to BIOS values in the window, a full 8-core CO Search, the automatic returns after a hung window, a stopped
or removed service, a crash or restart in the middle of a session and a kexec; a real memory error, ECC report or crash
with Resume, the Heavy and Extreme memory profiles, a TestMem5 profile; the RDNA4 ROCm question in a terminal; any other CPU,
board or graphics card.

### Added

- **CO Search** (Benchmarks & Stress, the tab after the Core Cycler; item `co-search`; `sysreport-search co-search`). It
  finds, core by core, how far each core's CO can go down and still pass the Core Cycler's checked loads (one thread of the
  core, its sibling idle), and gives one value per core to type into the BIOS. Each core's BIOS value is tested first
  (Standard set), then the core goes down 2 at a time (Quick), the first failure is refined with a step of 1, a back-off of
  2 counts that never goes above the core's BIOS value is tested (Standard), and at the end all found values are tested
  together, followed by a wait for late machine-check errors. About 6 h 24 min for 8 cores from BIOS values of -10 to the
  default lowest CO of -30 (the start dialog shows the estimate for your PC). Options: `agree`, `status`,
  `--check-write CORE` (one step toward 0 and back), `--cores`, `--floor`, `--resume`, `--start-over`, `--skip-late-wait`,
  `--ignore-smu-tool`, `--accept-current-co`, `--yes`.
  - **One write, through the service.** SRS sets one core's CO at a time with RSMU 0x06 and reads every core back after
    every set; the window and the command line never write the SMU themselves. The CO path sends only 0xD5 (read) and 0x06
    (set one core) and never the all-core message (0x07), anything on MP1 or HSMP, or a positive CO; a shared never-list
    is checked first on every send. `srs-burnerd --set-limit cpu-co-floor=N` sets the lowest CO the service writes
    (default -30; below -30 needs `--i-accept-the-risk`).
  - **Crash, Stop and Resume.** A record is written before every change, so a crash is charged to the value being
    written or tested and **Resume** goes on; a **safety stop** (exit code 3) is not resumed. When the window dies the
    service puts the start values back by itself (no heartbeat for 20 s); a return that failed is tried again every 30 s
    for 10 minutes. A red "Check the CO values" shows in every SRS window of the same boot when the start values could
    not be confirmed back. Core 0 moved and put back to 0 cannot be confirmed (an unanswered read also gives 0), so such a
    search ends red.
  - **Warn, don't refuse:** another SMU program (ZenTune, ZenSMU, RyzenAdj, ...; named by the service itself), a CPU that
    still holds the last session's test values after a kexec, and another benchmark each come back as a question; a
    search that carried on past one is never green.
- **CPU Tuning window** (Tools page > **CPU Tuning...**, the same button on the Processor page, or
  `srs-gui --gui-open=cputune`). Tabs: **Monitor** (the power, current and temperature limits and their use, "Held back
  by", voltages, FCLK / UCLK / MCLK, the base clock, a chart of the last 600 readings and a machine-check strip), **Per
  core** (clocks, voltage, temperature, power, C0, CO, CPPC rank), **Checks** (four timed CPU checks: Boost by core
  count, Clock stretch & frequency, V/F picture, Efficiency; each asks first and says its result first, in plain words),
  **Limits**, **Curve Optimizer** and **Profiles**. Opening the window changes nothing; a reading that was not made
  says why and is never shown as 0 or as clean.
- **Live CPU settings** (the Limits, Curve Optimizer and Profiles tabs, and `sysreport-search cpu-tune status | agree |
  set-co | set-limits | set-boost | profile | check-write`):
  - **Limits:** PPT, TDC, EDC and Tctl (Tctl only lower than its start value), each read back from the PM table; a
    difference, a firmware clamp too, is a safety stop that puts every start value back. Lowering from the start value is
    always allowed; going above it asks first ("Raise a limit above its start value?", or `--allow-raise` / a typed
    CARRY ON on the command line). Fmax, the PBO scalar and a fused Tjmax are shown as "not read" and are never set.
  - **Boost & power plan:** boost on or off, the energy preference (EPP) and the highest clock of all cores or one core,
    through the kernel's own cpufreq files (the service's unit lists them in `ReadWritePaths=`; still no capability).
  - **Curve Optimizer by hand:** each core's CO, never above 0, the cores moving toward 0 first; **Check this CO** runs the
    clock-stretch check and then the Core Cycler's Standard set on the values in use and says the result per core in plain
    words ("Core 7: PASSED - ...").
  - **Profiles** in `~/.config/srs/cpu-profiles/NAME.srscpu`: save, compare, apply (only when you press Apply, never at
    start-up, never on another CPU; the safe steps first, the plan you confirmed is the plan that runs), rename, delete,
    load into the tables.
  - Everything is **live**: the start values come back on Back to BIOS values, closing the window, quitting SRS, the end of
    the command, a hung window after about 20 s, a safety stop, a restart of the PC (the BIOS values), and `srs-burnerd --remove`
    (also run by the package removal); nothing is kept. A session bar shows what is set, drift in yellow, and after a crash a
    red banner. The command line holds the values in the foreground until Ctrl+C or `--for`; exit code 3 means a safety stop
    or start values not confirmed back.
  - Warnings, never refusals: another SMU program, a kernel-power program (power-profiles-daemon, tuned, TLP ...),
    CoolerControl when a limit is raised, another program's benchmark; after a machine-check error Apply waits 15 s. After a
    restart that did not reset the CPU (kexec, a warm reboot) the next session asks once each for the CO, the boost settings
    and the limits (`--accept-current-co`, `--accept-current-boost`, `--accept-current-limits`).
  - **Bounds** in `/etc/srs-burner/cpu.conf`: `cpu_ppt_max`, `cpu_tdc_max`, `cpu_edc_max`, `cpu_tctl_max`
    (`srs-burnerd --set-limit cpu-ppt-max=W` and the others; defaults 1000 W, 500 A, 500 A; a higher maximum needs
    `--i-accept-the-risk`), fixed floors (40 W, 30 A, 40 A, 60 C).
  - A **live-settings note** ("live CPU settings in effect: core 3 CO -28, PPT 120 W") ends the reports of the Core Cycler,
    Memory Test, CPU checks, Stress & Burnin, the GPU tests, the benchmarks and an SRS Burner search; a green verdict says
    "with the live CPU settings" only when such settings were in effect.
- **The CPU agreement** ("Changing the CPU's settings is at your own risk", version 2), accepted twice: by you (type
  I ACCEPT; `sysreport-search cpu-tune agree`, `co-search agree` or the window) and by an administrator for the service
  (`pkexec /usr/lib/srs/srs-burnerd --setup --accept-cpu-agreement=2`), kept in `/etc/srs-burner/cpu.conf`, a file of its
  own. It covers the CO Search, the manual CO, the limits, boost, EPP, the highest clock and profiles. Accepting it switches
  nothing off.
- **Memory Test** (Benchmarks & Stress after the CO Search; item `memory-test`; `sysreport-search memtest`). SRS's own 12
  memory tests (own address, walking ones and zeros, fixed pattern, March, moving inversions, random data, random and
  inverse, block move, wide move, random order, row hopping, refresh hold) in a separate process on pinned worker threads,
  each on its own locked area; every wrong word is read again to tell a read error from a stored one. Five built-in
  profiles (Quick about 1.5 min on 14 GB, Light about 4 min on 16 GB, Standard about 9 min on 17 GB, measured on a Ryzen 7
  7800X3D with DDR5-6000; Heavy about 70 min and Extreme about 6.5 h on 20 GB are estimates), your own `.srsmt` files, and
  a TestMem5 `.cfg` file opened as a layout for SRS's own tests (not comparable with TestMem5's results; no TestMem5 file is
  shipped). The kernel is watched for machine-check, "Memory failure" and ECC (EDAC) reports; a safety net gives memory
  back to the desktop when it runs short. Green only when nothing less certain happened, orange with every reason named, red
  for any error; exit codes 0 / 1 / 3 / 130 / 2. A run record lets **Resume** go on after a crash. The report is saved,
  redacted by default, to `~/.cache/srs/`. While a Memory Test runs, the other heavy SRS loads do not start.
- **Five read-only items:** **CPU Monitor** (`cpu-monitor`: what holds the CPU back, from the SMU's PM table), **Machine
  Checks** (`machine-checks`: the kernel's machine-check reports per core, bank and kind), **MSR Viewer** (`msr-view`: 35
  named MSRs on every CPU, read by the service through descriptors systemd opens read-only), **UMC Registers**
  (`umc-regs`: the memory controller's named registers per channel) and **EC Registers (live)** (`ec-live`: the embedded
  controller's 256 registers through `ec_sys`, loaded read only on request with `pkexec srs-root --ec-sys load` and offered
  for unloading when SRS quits). Command line: `sysreport-search cpu status | monitor | checks | mce`. The service gains
  four read requests (`cpu_pm_read`, `umc_read`, `msr_read`, `ec_read`); the PM table is read at most once a second per
  user, and the RAPL energy counters are never read (PLATYPUS). SRS now has 569 report items.
- **A warning before ROCm runs on an RDNA4 card** (GPU Compute, GPU Burnin, `gpu-compare`, `gpu-burn`, the SRS Burner step
  tests). On an RX 9070 XT, ROCm compute (HIP and ROCm's OpenCL) has hung the GPU and caused a full GPU reset. When any AMD
  card in the PC is RDNA4 - whichever card is tested - SRS asks before HIP, ZLUDA or a ROCm OpenCL context is started and
  names that card (ROCm's OpenCL platform names are still listed before the question): **Skip ROCm on this card** /
  **Carry on anyway** in the window; on the command line `--skip-rocm-rdna4` or `--allow-rocm-rdna4` (the earlier
  `-opencl-` names still work), a typed answer on a terminal, and a refusal (exit 2) in a script; `--yes` does not answer
  it. Skipping runs that card on Vulkan and other OpenCL platforms; CUDA through ZLUDA is decided the same way, before
  ZLUDA starts. The card is told by its graphics generation in `/sys`, so asking or skipping never starts HIP or ZLUDA.
  Older AMD cards are not asked unless an RDNA4 card is also in the PC. The report's "ROCm on RDNA4" line says what you chose
  and names the card; `gpu-burn --list` marks the devices it covers ("asked before use", or your choice).
- **The report's OpenCL page on a PC with an RDNA4 card runs only `clinfo -l`** (platform and device names), because a full
  `clinfo` creates OpenCL contexts on every platform, ROCm's too; the page says so in one line, and the DirectX page leaves
  its OpenCL version out there. Without the cross-vendor `/usr/bin/clinfo` (ROCm's own clinfo has no `-l`) clinfo is not run
  at all. With no RDNA4 card (and a readable PCI list) nothing changes.
- The generic tarball's INSTALL.txt sets up `srs-smn.conf` (the memory-controller read lock) and names the CPU agreement
  step.

### Changed

- **Removing SRS puts an open CPU session back first:** `srs-burnerd --remove` (and so the Arch, Debian and RPM package
  removal) runs the session's return (CO, then the limits, then boost, EPP and the highest clocks, each read back) before it
  removes the service, and warns "restart the PC" only when that fails. A plain stop of the service writes nothing; its
  next start in the same boot puts the values back within 20 s.
- The service's protocol is 1.9 (new: the CPU CO session, the CPU readings, `cpu_boost_set`, `cpu_limits_set`); its units
  are described as "SRS service for GPU and CPU tuning". The memory controller's `smn` file is writable for the 4-byte
  register select only (a lock file `/run/srs-smn.lock`, shared with srs-root).
- Run as root no longer reads the RAPL energy MSRs; MSR Setup shows no RAPL watts any more (live power: Power & Cost,
  Sensors > Power status).
- The Fake PM tables, Memory Timings and Cache & Memory benchmark pages read the ryzen_smu driver through the same reader
  as the other CPU pages.
- One load gate for all SRS loads: the CO Search, the Core Cycler, the Memory Test, the CPU checks, Stress & Burnin, the
  benchmarks and the GPU tests know about each other, also across SRS windows and the command line. CPU changes wait
  between tests ("Change CPU settings between tests"); End, Back to BIOS values and every return are never refused.
- `burn --help` ends with "For a thorough memory check use Memory Test."
- Device name lists: hwdata v0.414 is still the newest release (checked on 2026-12-11), so the AppImage's pinned
  copies are unchanged.

### Fixed

Found while 4.0 was built, reviewed and tried on the author's PC; every one is in a feature new in 4.0, so none
was ever in a released version.

- **PPT, TDC and EDC under the BIOS "Motherboard" setting** (found on the author's PC): the SMU stores those 1000 W / 1000 A
  limits as 1000.00006, which SRS took as out of range ("PPT not read", no limits part in a CPU session). A limit now
  accepts up to 0.01 above its top.
- **The SMU's effective clock read about 2 % high at a base clock of 102 MHz** (4 % at 104): only the requested clock needs
  the base-clock factor, and SRS applied it to both. The clock stretch check, Boost, V/F, Efficiency, the monitor and
  `cpu monitor` were overstated; fixed, with a backstop when the effective clock reads above the requested one.
- **A lowering of TDC or EDC from a "Motherboard" 1000 A was refused** above the default maximum of 500 A; a value up to
  the session's start value is now always allowed.
- **ROCm's HIP on an RDNA4 card was not covered** by the first version of the ROCm warning (skipping ROCm's OpenCL still
  ran the HIP column, which hung the GPU on the author's PC); the choice now covers every ROCm path on the card.
- The CPU checks, from the author's real runs: the clock stretch verdict takes the smaller of its two measures (seven of
  eight healthy cores were called "possible stretching"), the V/F slope is fitted only on readings with the core awake,
  and SRS's own processes and short spikes no longer raise the "another program is using the CPU" warning.
- The Memory Test, from the author's first real runs: the lock figures after the area was reduced, a false swap warning,
  time estimates (worked out per kind of test, cycles no longer counted twice), and programs listed only by name while
  they use under 100 MB.
- Smaller fixes from the release checks: the Tools page's CPU Tuning launcher no longer says "Only reads"; the CPU
  agreement's title names the CPU's settings, not only the Curve Optimizer, and its "What was tested." part says which
  controls ran on the real PC and which only on made-up hardware (still version 2, no new acceptance); quitting
  SRS while start values are being put back shows a small "Putting the start values back..." window instead of freezing; a
  running CPU check now holds the benchmark lock; hiding identifiers that runs out of memory fails closed everywhere; a
  cached `msrs.txt` without a final newline no longer overruns a buffer.

### Known limits

- **One PC.** Everything on real hardware ran on one Ryzen 7 7800X3D with one RX 9070 XT. Another CPU, board, firmware or
  graphics card may behave differently; that is why every CPU write is read back and a difference puts the start values
  back.
- CPU writes only on a one-CCD desktop Zen 4 Raphael with all 8 cores; Dragon Range laptops, Raphael with fewer than 8
  cores, two-CCD CPUs and other families are read only, with the reason shown. A positive CO has never been seen on real
  hardware and is never searched or written.
- The four limit messages (RSMU 0x56 to 0x59) come from one lineage of public sources, with no second independent source;
  that is why each one is read back. A limit takes about 2 s to read back, a four-limit change 10 s or more.
- The ryzen_smu driver has one command buffer for every program, and a busy SMU mailbox can hang it: stop other SMU tools
  (ZenTune, ZenSMU, RyzenAdj) before a CO Search or a CPU change. Do not suspend the PC during a search.
- The EPP is locked under the `performance` governor. Tctl can only be lowered. Fmax, the PBO scalar and Tjmax are not read.
- Reading MSRs needs systemd 253 or newer and the `msr` driver; a driver loaded after the service started is seen only
  after `sudo systemctl restart srs-burnerd.service`. Per-core power and C0 are "not mapped"; some PM table fields carry
  "(not checked on a real CPU yet)"; a deferred machine-check error is counted with the uncorrected ones.
- The Memory Test shows no physical address and cannot name a DIMM without ECC; times were calibrated on one PC; in a Snap
  or Flatpak, or with a low `ulimit -l`, the area may not be fully locked (orange at best). x86-64 only.
- The CPU agreement window is taller than a 1080-pixel screen and does not scroll, so its buttons can sit below the
  bottom edge (on a 768- or 900-pixel screen the tick box and field too): tick the box, type `I ACCEPT` and press
  Enter (Escape cancels), move the window with Meta + drag, or use `sysreport-search cpu-tune agree`. A scrolling
  window comes in 4.0.1.

### Credits

- Facts only, no code copied: ZenStates-Core (Ivan Rusanov), ZenSMU (Braulio Oliveira, MIT; its notice is in CREDITS.md),
  RyzenAdj, the Universal x86 Tuning Utility, zenthusiast, ryzen_smu (leogx9r and amkillam), the Linux kernel's cpufreq,
  amd-pstate, `msr`, `ec_sys`, EDAC and `mce_amd` sources and documentation, systemd's documentation and AMD's public PPR.
  Ideas only: CoreCycler by sp00n (one core at a time), ZenTune (the tabbed layout), OCTool (the idea list), TestMem5 by
  Serj (a profile-driven sequence and its `.cfg` layout), memtest86 / memtest86+ and stressapptest. MurmurHash3's `fmix64`
  by Austin Appleby (public domain). Full list: CREDITS.md.

The detailed notes of each part are in `changes/4.0/`.

## 3.2.0 - 2026-12-05

The Core Cycler: a test for one CPU core at a time, to find the core that is not stable at its Curve Optimizer (CO)
setting. It tests and reads each core's CO (read only); it changes no CPU setting (letting SRS find each core's best
CO is planned for 3.3). Everything below was tested on made-up CPU layouts (2 cores x 2 threads) and made-up kernel
logs with 1 second per load. On real hardware (the author's hands-on test, Ryzen 7 7800X3D): three Quick runs (one thread
per core, all six loads), all 8 cores passed with 0 machine-check errors, the last one with the CO read live (-10)
and the full wait for late errors. No Standard, Overnight or Custom run on a real PC, and no real failing core,
machine-check error or crash with Resume, was part of the tests.

- **New: Core Cycler** (Benchmarks & Stress, the tab after SRS Burner; report item `[core-cycler]`, the 562nd item).
  Each physical core in turn runs checked single-thread loads while the rest of the CPU idles; a wrong result, a load
  that stops responding (no finished pass for 10 s), a machine-check error the kernel logs for one of its CPUs, or a
  crash of the PC fails that core, and the run goes on with the next core. Why one core at a time: a core whose CO is
  too negative usually fails when it boosts alone, at its highest clock, which an all-core load never reaches.
  Test: tests/cycler_unit.c (make test-cycler).
  - Time: Quick (about 2 minutes per core), Standard (about 6), Overnight (Standard's time round after round until
    Stop; a failed core is not tested again, and the run ends by itself when every core failed or was skipped) or Custom (1 to 120 minutes per core), always split evenly over the
    loads chosen; the tab shows the total for the CPU. Threads: one thread (its sibling idle; the default), both
    threads, or Cycle A -> B -> both (each a step of its own; the core fails if any step fails).
  - Loads, SRS's own code, each checking every result: Integer, Floating point, AVX2, AVX-512 (both hidden when the
    CPU lacks them), SHA-256 and Idle-to-load steps (bursts of a quarter second with half-second idle gaps, so the
    clock jumps up and down). Integer, SHA-256 and the steps compare against answers known when SRS is built; Floating
    point, AVX2 and AVX-512 are a double-precision matrix multiply checked element by element against an exact answer
    worked out in whole numbers. So a core that is wrong the same way every time still fails.
  - The table: Core (the physical cores counted in package, die and core order), CPUs (the Linux CPU numbers of
    its threads - on an 8-core CPU with SMT core 3 is usually CPUs 3 and 11; both are shown because the kernel's
    errors name CPUs and the BIOS's CO list names cores; on CPUs with two CCDs or disabled cores the BIOS may number
    them differently - not checked, made-up cores only), CO (the core's CO when the run started, read from the
    CPU - below), Result, Failed load / after, Errors (MCE), Top clock, Max temp; then the verdict ("core 2 failed at
    CO -25 under AVX-512 (wrong result) - raise its CO (less negative), e.g. by 3, and test again."). The verdict never says "passed" for a run that is not over:
    "not yet" while it goes (here or in another SRS window), and for a run a crash or a closed SRS cut short what
    Resume does next ("core 2: the PC went down during its turn - probably not stable; Resume marks it failed.");
    a pass adds "less certain" when the errors were not checked, kernel log lines were lost, or machine-check errors
    could not be tied to a core. Test: tests/cycler_unit.c, tests/core-cycler-gui-test.sh.
  - Machine-check errors from the kernel log (`/dev/kmsg`, read only), tied to the core whose CPU the kernel names,
    and only for a unit of that core; errors from parts the cores share (L3 cache, memory controller, data fabric,
    or no part named) are listed apart as "not tied to a core" and fail no core. When the log cannot be read the
    column says "not checked" with the reason, never 0; when the log overran (lines lost before SRS read them) the
    status and the report say so. Test: tests/cycler_unit.c (fixtures
    tests/fixtures/mce-amd-zen4-decode.txt, tests/fixtures/mce-amd-shared.txt).
  - Late errors: the kernel looks for corrected errors only every few minutes, so an error reported after a core's
    turn turns that core to FAIL ("error reported after its turn"), and after the last core the run waits up to 5
    minutes (the kernel's check_interval) for such reports - **Skip the wait** ends it, and the verdict then says so.
  - A run record (`~/.local/state/srs/core-cycler-run.json`) is written before every step. At the next start a
    banner says whether the PC restarted during the run ("probably a crash: that core is not stable at its CO"), SRS
    stopped without Stop, or SRS cannot tell, with **Resume** (a crashed core is marked FAIL "crash" and the run goes
    on; after SRS stopped without Stop the core is tested again, and a second time on the same core fails it),
    **Start over** and **Dismiss** (Resume asks first, as Start does). A run going in another SRS window is recognised too; one run per PC. Every run
    that ends is saved to `~/.cache/srs/core-cycler-YYYYMMDD-HHMMSS.txt`. Test: tests/core-cycler-gui-test.sh
    (make test-cycler-gui).
  - One load at a time, both ways: the Core Cycler does not start while Stress & Burnin, a benchmark, the GPU
    Compute comparison or an SRS Burner search runs, and while it runs the other pages' Start / Run and SRS Burner's
    searches (also Quick tune's Test... and Find best...) wait. SRS Burner's searches also wait for a run in another SRS
    window or on the command line (`burner search` exits 2 while a run goes; `--plan` still works); the other pages'
    Start / Run wait for a run in their own window only (across windows, `bench.lock` asks as before). The Core
    Cycler's Start is greyed with the reason as its tooltip. Stop
    keeps the results so far; leaving the tab or closing the window asks first (Stop it / Keep running), as on Stress &
    Burnin; closing SRS normally (or the tab) counts as Stop, and so do SIGTERM, SIGHUP and SIGINT (a shutdown, a
    restart, a logout, Ctrl+C) when SRS gets them, so such a shutdown is not read as a crash of the core under test (a
    desktop that goes away before SRS is told to end cannot be caught: press Stop first); if SRS is killed or crashes,
    the next start shows "SRS stopped without Stop". Copy report and Menu > Copy This
    Tab mask private text like the other tabs. In the classic view it is the report item only. Test:
    tests/core-cycler-gui-test.sh.
- **New: `sysreport-search cycle`** - the Core Cycler on the command line: `--preset quick|standard|overnight`,
  `--minutes N`, `--loads int,fp,avx2,avx512,sha,steps`, `--threads one|both|cycle`, `--cores 0,2,3`, `--resume`,
  `--skip-late-wait`, `--yes`. It starts at once (like `burn`), prints one line per step, then the same table and
  verdict as the tab, and saves the summary. Ctrl+C (SIGTERM, SIGHUP) stops it. Exit codes: 1 a core failed (also
  after a stop), else 130 stopped or ended early, 0 no core failed, 2 not started or a usage error. Test:
  tests/core-cycler-cli-test.sh.
- **New: the Core Cycler reads each core's Curve Optimizer value from the CPU** (the author's hands-on test of 3.1.99: "the
  core cycler section isnt reading the CO"; design section 13). Read only: there is no CO write anywhere in SRS 3.2.
  - Through the **ryzen_smu** driver and SRS's GPU service: srs-burnerd has one new read request, `cpu_co_read`
    (protocol 1.6, ability `cpu-co-read-v1`; no fields - the client cannot name an SMU message, a core or a value; no
    GPU tuning agreement needed). The service picks the message from its own per-family table and, for every core,
    writes the core's mask to `smu_args` and the message to `rsmu_cmd`, then reads the status and the answer back
    (new file `cpu_smu.c`). Its systemd unit makes those two driver files writable (nothing else of the driver). When
    SRS runs as root it reads directly. Test: tests/cpu_smu_unit.c, tests/burnerd-co-test.sh, tests/burnerd_unit.c.
  - **Only Zen 4 Raphael** (Ryzen 7000 desktop; Dragon Range reports as Raphael) is read: RSMU 0xD5, argument
    `(CCD << 28) | (core << 20)` with the core's position from its `core_id % 8` (an offline core does not shift the
    others), the answer a signed 16-bit number that the SMU sign-extends to 32 bits - checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD) on 2026-12-05
    against two real values: all 8 cores read -25 while -25 was applied (by a boot-time SMU tool, ZenSMU; answer words
    0xFFFFFFE7) and -10 after the BIOS was set to all-core -10 (0xFFFFFFF6). The read shows the CO in effect, which
    can differ from the BIOS when a boot-time tool (ZenSMU, ZenTune, ryzenadj) changes it. Both values were all-core,
    so a per-core setting was not tried on real hardware. A word whose upper 16 bits are not the
    sign extension of bit 15 (an echoed mask, 0x0000FFE7, another program's data) is not believed (like an echo). Zen 3 Vermeer (0x7C) and Cezanne (0xC3), Zen 4 Phoenix / Hawk Point (0xE1) and Zen 5 Granite
    Ridge (0xD5) are in the table from public sources too, but send nothing and show "CO: not read on this CPU yet" (as
    do CPUs with no known read). When every try is refused with an echo by every core, the line says "CO: not read -
    the SMU did not answer this read message (0xD5)" (not "another program is busy"). Each core's raw 32-bit answer
    word is shown in the CO line's tooltip and with `SRS_DEBUG_CO=1` on the command line.
    Sources: ZenSMU (MIT) and ZenStates-Core (GPL-3.0); facts only, no code (CREDITS.md).
  - **The driver has one argument buffer for every program and no lock** (ZenTune's daemon, ZenSMU, ryzen_monitor ...
    can send commands at the same moment), and it answers "OK" for a command the SMU refused at once, with the request
    left in the buffer. So every core is read twice and only two passes that agree are believed, each with status OK,
    no echoed request and a value from -50 to 50, up to 3 tries; else "CO: could not be read reliably (another SMU
    program is busy: ZenTune)" (named when SRS sees one running). Warn, don't refuse: the test runs either way.
  - Read when the tab is shown (the CO line next to the CPU's name: "CO (read from the CPU): all-core -25" or "... per
    core, -25 to -18"; at most once a minute, never during a Core Cycler run, and not while a known SMU writer such as
    ZenTune runs: "CO: not read automatically while ZenTune runs (it shares the SMU buffer) - read at Start"), at Start
    and at Resume (always; with "- read while ZenTune runs ..." when one runs: warn, don't refuse). Each core keeps the
    CO it ran at: the CO column, the run record, Copy report, the summary, `cycle`'s report, and the FAIL verdict
    "core 2 failed at CO -25 ...". At Resume the finished cores keep their recorded CO (or none), the cores still to
    run take the CO read then ("At Resume: CO (read from the CPU): ..."), and a recorded value that changed is noted
    ("CO changed since the run began: core 2 -25 -> -22."). Two CCDs, disabled or offline cores: read, with "core
    numbering not verified on this CPU's layout" (the CCD of a core from its L3 cache).
  - Without the driver or the service the line says why - "CO: needs the ryzen_smu driver", "CO: needs the SRS GPU
    service (Setup on the SRS Burner page)" - and nothing else changes. `sysreport-search cycle` prints the CO line
    before the run. Test: tests/cycler_unit.c, tests/core-cycler-gui-test.sh, tests/core-cycler-cli-test.sh (with
    srs-burnerd's test build and the made-up ryzen_smu driver of tests/fake_sysfs.c; never the real driver).
- **Core Cycler: a pass whose wait for late errors was cut short is orange, not green** (the author's hands-on test of
  3.1.99-2). The grey note ("The wait for late errors was cut short: a core may still fail later.") stays; the tab's
  verdict line now takes the report's colour. Test: tests/cycler_unit.c, tests/core-cycler-gui-test.sh.
- **Stress & Burnin: unchanged.** Its SHA-256 and Square root loads moved into the file the Core Cycler shares
  (`cpu_loads.c`), unchanged. Test: tests/cycler_unit.c.
- **Fixes from the independent release check** (S1, S3, S4, N1):
  - A crash while no core was under test (in the wait for late errors, or before a load began) no longer ends as a
    green pass after Resume: the run counts it (`crashes_untied` in the run record) and a pass is orange with "The PC
    went down once during this run while no core was under test - a pass is less certain (an idle crash can also come
    from a CO that is too low)."; an SRS stop without Stop whose core then passes its retest counts the same way ("The
    run was cut short once without Stop and went on after Resume ..."). Test: tests/cycler_unit.c.
  - A Skipped core makes a pass orange: "1 core was skipped.". Test: tests/cycler_unit.c.
  - A ryzen_smu driver loaded after SRS's GPU service started: the CO line now names the cure ("read-only here: the
    ryzen_smu driver was loaded after SRS's GPU service started - restart it once (sudo systemctl restart
    srs-burnerd.service)"); the unit's comment no longer says the service ends itself when idle. Test:
    tests/cpu_smu_unit.c.
  - `sysreport-search cycle` keeps a quit signal it was started with ignored (nohup's SIGHUP; SIGINT in a background
    job of a script), as the window does: `nohup sysreport-search cycle --preset overnight &` survives the end of an
    SSH session. Test: tests/core-cycler-cli-test.sh (trap '' HUP).
- **AppImage: device name lists updated to hwdata v0.414** (pci.ids 2026.12.03, usb.ids 2026.11.25; pnp.ids
  unchanged). The distribution packages, the Flatpak and the snap use the system's lists, as before.
- **Paperwork:** User Guide 9.24, the section reference (Tools: Core Cycler), the CLI reference (`cycle`, and the
  `--help` copy brought up to date), the man pages, the glossary (Core Cycler, Curve Optimizer (CO), machine-check
  error, late error report, not tied to a core, SMT sibling), README, CREDITS (the ideas of CoreCycler by sp00n,
  ZenSMU's core cycler and a community Bash Curve Optimizer test script; no code; and, for the CO read, the SMU
  message IDs from ZenSMU and ZenStates-Core and the ryzen_smu driver's interface), 562 items everywhere. The CO
  read's real-hardware wording names both real values (-25 applied by a boot-time tool, -10 from the BIOS), and guide
  9.24 says the CO shown is the value in effect, which can differ from the BIOS. Test: tests/cpu_smu_unit.c
  (0xFFFFFFF6 -> -10).
- **Planned for later versions** (the author's hands-on test of 3.1.99; not in 3.2.0):
  - Alt+letter shortcuts for the 7 Core Cycler buttons;
  - an optional `srs-core-cycler.desktop` menu entry that opens SRS on the Core Cycler tab;
  - the other pages (Stress & Burnin, the benchmarks, GPU Compute) waiting for a Core Cycler run in another SRS
    window or on the command line too (today they wait for a run in their own window only);
  - letting SRS find each core's best CO (3.3).

## 3.1.1 - 2026-12-03

Fixes from the independent review of 3.1.0 (F2, F3, F4, F8 and one note on the fix round) and the author's notes.
Nothing was tried on a real graphics card: the SRS Burner fixes were tested on made-up cards only, the GPU Compute
changes with a made-up GPU runtime; no GPU benchmark, GPU load or SRS Burner search was run for this version.

- **SRS Burner, the safe return wrote the memory clock again** (review F2). When a search's start values had crashed
  the card and SRS put safer values back, it also sent the card's start memory clock again ("m 1 1375" after an
  undervolt search that never touched the memory clock). It is now sent only when the card reads another memory clock
  - a VRAM search that raised it - as SRS's GPU service does for its own return. Every memory clock write is a small
  risk of its own (the card retrains its memory), so SRS makes none it does not need. A memory clock that crashed the
  card is still put back as it was, never lowered by SRS on its own: lowering it is the change that froze the PC in
  the 3.1 test. Test: tests/burner-safe-return-test.sh (B and C: no memory clock line; G: the raised memory clock is
  still written back).
- **SRS Burner, a crash at an offset of 0 blamed every other offset** (review F3). When the kernel reported a GPU
  reset during a tuning session in which nothing had been changed yet, SRS's GPU service noted both offsets the card
  had - also an offset of 0, factory. For 24 hours every positive core clock offset (or every undervolt, after a note at
  0 mV) then counted as "as high / as deep as" that 0: a later session begun on +300 MHz whose client died got its core
  clock offset put back at 0 MHz, "crashed at +0 MHz". The same in the search's own records: a step at +0 MHz that
  crashed the card made every overclock a crashed value (the start CAUTION, the safe return). An offset of 0 is factory
  and now blames nothing, as 3.1.0 already said for start values; a VRAM search's memory clock is unchanged by this.
  Tests: tests/burnerd-session-test.sh (a reset on -100 mV / +0 MHz notes only the voltage offset; a later session on
  -50 mV / +300 MHz is put back as it was - the old build put +300 MHz back at 0), tests/burner-safe-return-test.sh I
  (no CAUTION for +400 MHz after a crash at +0 MHz; section G now puts the earlier results aside, as it tests the
  "no checked value known" path).
- **SRS Burner, the search page's header could show the run before** (review F4). The header's "started at -110 mV,
  now -130 mV (final check)" belonged to a run but stayed after it ended: when the next search began, anything that
  redrew the page before that search's first event showed the old run's values. The page now forgets them when a run
  ends and when the next one begins, and reads the card until the new run's start. Test:
  tests/burner-search-gui-test.sh (two runs one after the other in one window; the 3.1.0 window showed "started at
  -10 mV, now -20 mV (final check)" of run 1 while run 2 began).
- **SRS Burner, "about 0 min"** (review of the 3.1.0 fix round). A final check of a few seconds - only possible from the
  command line - made the search page say "the whole check takes about 0 min"; it now says "under a minute".
- **Sensors > Synthetic sensors setup: rows for chips this PC does not have now say "chip not present"** in Raw
  (greyed) instead of leaving Raw and Computed empty, and the note says that the stock /etc/sensors3.conf lists many old
  chips, so that is normal (the author asked whether an all-empty table was normal; it is).
- **GPU Compute comparison, the "how it ran" line read backwards.** It said "FP32 own kernels built for 64-wide
  waves ... (SRS_GPU_WAVE=32: the compiler's default)", which looked as if the kernels had been built the compiler's
  way. It now says "... (set SRS_GPU_WAVE=32 to use the compiler's default, 32-wide waves, instead)", and with
  SRS_GPU_WAVE=32 set: "built for the compiler's default wave width, 32-wide (because SRS_GPU_WAVE=32 is set)".
  Test: tests/gpu-stub-test.sh (a fake GPU runtime; no GPU).
- **GPU Compute comparison: a note on the vendor library rows.** At 1024 x 1024 the FP16 vendor library rows come
  out far below the card's matrix-unit peak, which looked like a fault. A note under the table now says that these
  matrices are too small to keep a big card busy, so the library rows (FP16 most of all) stay well below the rated
  peak. The size itself is unchanged (not run again for this change). The note is shown only when a column has a vendor
  library (release check; test: tests/gpu-stub-test.sh, OpenCL without CLBlast).
- **GPU Compute comparison: a note on ROCm OpenCL "debug" builds** (the author's question). Arch's ROCm OpenCL
  (rocm-opencl-runtime 10.2-1) reports its version as "OpenCL 2.1 AMD-APP.dbg (3686.0)". ROCm adds ".dbg" when the
  runtime was built without NDEBUG - its extra checks and asserts switched on (rocclr/utils/versions.hpp) - not
  necessarily without optimisation. Under an OpenCL column whose platform version contains ".dbg" a note line now
  says: "this OpenCL runtime is built with extra checks (".dbg" in its version; Arch's normal ROCm OpenCL package, for
  one, is built this way); builds without them may be a little faster (not measured)". No speed difference was measured. Test:
  tests/gpu-stub-test.sh (a fake OpenCL platform with that version text, and one without it; no GPU).
- **The window could not be made narrower than 1672 pixels with stock GTK 3 and the tabs in a side list** (the
  author's limit is 1600). With GTK 3 as most distributions ship it (Arch's gtk3 1:3.24.52-2.1 replaced gtk3-classic on
  the test PC) the window's smallest width went from 1591 to 1672 pixels in the tests (3.1.0 the same; its natural
  width grew about twice as much, which points at wider text rather than more padding - not checked further). What
  set it, measured: with Tab bar: Side list, the Benchmarks & Stress page's tab column, as wide as its widest tab
  name, "GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL" (351 pixels; 26 more with its close button when it is the tab
  in view), beside SRS Burner's row of page buttons (1061 pixels). In a side list, a name longer than 24 characters
  now gets the room of about 24 characters and ends in "..." when it does not fit (the tab's tooltip still has the
  whole name); shorter names are as before. One row that scrolls (the default; 1301 pixels at its smallest, before
  and after) and wrapped rows set no width this way and keep every name whole. The smallest width with a side list
  is now 1537 pixels, 1563 with the GPU Compute tab in view (1698 before). Test: tests/burner-expert-gui-test.sh (at
  most 1600 pixels as before, now also with the GPU Compute tab in view; its window script has a new command, tab-go
  NAME, that brings a tab into view by its name).
- **One item count everywhere** (review F8). The docs and the package descriptions said 558, 560 and 561 items at
  the same time; SRS has 561 (`sysreport-search --list`: 387 for Linux, 136 that this PC does not have, 38 for
  Windows only). All now say 561, and the new `make check-items` (also part of `make test-reports`) compares every
  such mention with the program's own `--list`, so the number can no longer drift. Older CHANGELOG entries and release
  notes keep their own version's count; the Flatpak submission notes keep their dated measurement (560 items, 2.7).
- **Tests: another package's broken menu file no longer fails the window checks.** The window tests fail on any GLib /
  GTK warning in SRS's standard error. A broken .desktop file of another installed package made libcloudproviders
  (loaded by GTK 3) print "Error loading .desktop file at ..." and failed them, though SRS had done nothing wrong. That
  one line is now allowed - except for a menu file whose path contains "srs" (tests/private-bus.sh).
- **Paperwork (release check):** the srs-burnerd(8) man page now says that an offset of 0 is never noted in the 24-hour
  crash record (F3); the release notes, guide and CLI reference say the start memory clock is sent back only when the
  card reads another one than at the start (F2); the ".dbg" note line says "(not measured)".

## 3.1.0 - 2026-12-01

- **New: Problems and errors** (Operating system page, second tab). This PC's warnings and errors from the kernel log
  and the system journal, each explained in plain words, in the same order every time: what it means, does it matter
  (Harmless, Worth a look, Fix soon, Serious), the detail, what you can do (safest first), which device it is, the
  words used and the sources. Lines SRS does not know yet are marked Unknown and say so. Read only: nothing is changed
  and nothing is sent anywhere.
  - The page: Period (this start-up, the start-up before, the last 24 hours, the last 7 days), From (kernel and
    services, kernel only, services only), Hide known harmless lines (on, with the count), repeats grouped with their
    count and first / last time, the most serious first. On the right the explanation, Open device page (SRS's USB
    tree, PCI, drive or volume page for the device the line names) and Copy for a bug report (always without
    identifiers). Below, **Explain a line**: paste up to 200 lines from any PC.
  - **Explain an Error...** (design 2.3) opens the tab on its Problems page with the cursor in the Explain a line box:
    in the window's Menu (Alt+X), the tray icon's menu, the classic Menu ("Explain an Error (Kernel and Service
    Logs)...", Alt+K; from the classic view it opens the main window, where the box is), the desktop entry's new
    action **Explain an Error** and `srs-gui --gui-open=explain` (CLI reference and man page). Tested under Xvfb: each
    menu's own entry and handler, its label, Alt+letter and accessible name, the page shown and the keyboard focus,
    also when the tab was open on its Report (tests/explain-gui-test.sh).
  - From a terminal: `sysreport-search explain` (the list; `--prev-boot`, `--since 24h|7d`, `--kernel`, `--services`,
    `--all`, `--json`) and `sysreport-search explain --line "<the line>"` (or `--line -` for standard input);
    `--entries` lists the explanations, `--data DIR` tries new ones. Exit 0 / 3 (no line explained) / 1 / 2.
  - The report item `[problems]` (the page's Report tab, Copy, Save Report). `-save=[all]` and Save All Items include it
    (the author's decision), redacted by default like the rest of a report and there also IP addresses and the user's name.
    In the window its Report tab (and an *Open in window* panel) reads the logs in a worker thread, like the page
    itself, so showing the report never makes the window wait for `journalctl`: "Reading the kernel log and the journal (read only)..." until
    the lines are in; Copy pressed meanwhile (the tab's, the panel's, Menu -> Copy This Tab) copies the finished report.
    Tested under strace: the kernel log is opened, and `journalctl` started, by another thread than the window's main
    thread; and Copy pressed during a slow reading copies the report, not "Reading ..." (tests/explain-gui-test.sh).
  - Where the lines come from: `/dev/kmsg` as your user; where only root may read it, srs-root's saved copy when it was
    saved after this start-up - srs-root now also saves `dmesg -r` as `dmesg-raw.txt`, with each line's level, which is
    used first (the author's decision); a cache from an older SRS has only `dmesg.txt` without levels (then only known
    lines and lines that look like problems are shown) - else the journal's copy; `journalctl -o json --priority=warning` with a fixed argument list (no
    libsystemd, no shell). Information lines are left out unless SRS knows them as a real problem.
  - Identifiers removed by default everywhere the text leaves the page (Copy for a bug report, the command line, a
    saved report): SRS's redaction plus IP addresses and the user's name; `--no-redact` keeps them. On screen the lines
    are shown as they are.
  - The explanations are a list in `data/explain/` (compiled in), each entry with a regular expression, sample lines
    the tests check, a level and its sources. **211 entries** in nine area files: USB (enumeration errors, over-current,
    xHCI host controller errors, resets, HID and UAS), drives (NVMe timeouts, resets and media errors, SATA / libata
    errors and link resets, SCSI sense data, block-layer I/O errors, md RAID), file systems (Btrfs, ext4 / jbd2, XFS,
    FAT / exFAT, NTFS3), graphics (amdgpu ring timeouts, GPU resets, page faults, PSP / SMU; DRM commit timeouts;
    i915; nouveau; NVIDIA's Xid and "fallen off the bus"), firmware and PCIe (ACPI BIOS errors and warnings - most of
    them harmless -, AER, BARs, power states, link bandwidth, IOMMU faults), processor and memory (machine checks,
    EDAC, thermal throttling, lockups and stalls, segfaults and traps, oops / panic / WARNING, split locks, OOM),
    devices (firmware loading, module taint / signature / version errors, Bluetooth, Wi-Fi, Ethernet watchdog,
    HD Audio), services (systemd unit, job and process results, timeouts, unit file problems, coredumps, journald,
    udev, AppArmor / SELinux denials, audit). Every entry's message text was found in the source it names (Linux
    v6.12 or systemd v257; older or newer tags where the wording changed, cited too) and its sources line quotes that
    text; all are marked source-checked (`checked: yes`). The ten starter entries were corrected on the way: the
    amdgpu ring timeout now matches v6.12's "amdgpu 0000:03:00.0: amdgpu: ring ..." form, and the USB over-current,
    NVMe timeout, Btrfs checksum and systemd unit-failed texts follow their source more closely.
  - After the independent review, the explanations also match the wording of newer kernels (checked against Linux
    7.3; the cited 6.12 wording still matches too): amdgpu device lines without the second "amdgpu:" (Linux 7.0 and
    newer; ring timeouts, resets, page faults, PSP and SMU), " Process ..." lines, "GPU reset(N) failed with error",
    "VRAM is lost" with the card's address, the new SMU "No response / I'm very busy ... msg_reg" and "bus error"
    lines; Btrfs scrub lines with "scrub: ", "Transaction N aborted (-EIO)" and (7.4) "read error corrected: root N ino
    ..."; jbd2 with the error number; the new
    WARNING and hard-lockup formats; hung tasks "blocked in I/O wait"; the TSC "frequency skew" lines; xHCI's "Event
    dma ... not part of TD". Also: NVIDIA's Xid 79 line counts as "fallen off the bus" (Fix soon), NVMe multipath
    path names (nvme0c1n1) are recognised (the commands name the drive, nvme0n1), and a systemd description with a
    colon ("LSB: ...") matches.
    Two details were checked in the source and added in plain words: before Linux 6.15 a program that changes its
    data during a direct-I/O write could make Btrfs store a checksum that does not match (a false "csum failed" on
    every read; 6.15 and newer prevent it), and an empty floppy drive gives a plain block-layer I/O error.
  - Commands in "What you can do" are safe to paste: unit names are quoted, with `--` in front where the command
    allows it (`journalctl -b -u 'NAME'`, `systemctl status -- 'NAME'`), so names with `\x2d` and the root mount
    `-.mount` work; long names (systemd allows 255 bytes) are kept whole, and a part too long even for that shows as
    `?`, never shortened. No suggested command that changes something holds text from a log line any more (any local
    user can write to the journal): the config-file permission advice is "chmod a-x" in words, never `chmod 644`, and
    says to keep key files (a WireGuard .netdev) private; "systemctl edit", "reset-failed" and "modprobe" name the
    unit or module in words.
  - New entry `systemd-config-world-writable` (Fix soon): systemd's "Configuration file ... is marked
    world-writable" line (systemd v255-v258, any systemd program, not only PID 1), which showed as Unknown. Any user
    may change such a file and systemd uses it - for a system unit, a program run as root. The advice is the same safe
    kind: look at the file first (read only), then `sudo chmod o-w` followed by the file's path, in words; no command
    holds the path from the log line.
- **MSRs: a second table, "Values in decimal (and units)"** (the author's request): under the hex table, the same
  registers and CPUs as plain numbers with thousands separators; MPERF / APERF as counts plus their ratio (and the average
  clock in MHz where SRS reads the nominal clock); the energy counters also in joules from `RAPL_PWR_UNIT`'s energy unit,
  with the 32-bit wrap explained; the P-state numbers of `PSTATE_STATUS`, `PSTATE_CONTROL` and `PSTATE_CURRENT_LIMIT`;
  the byte fields of `CPPC_CAP1` and `CPPC_REQUEST`; `n/a` kept. The P-state fields' bit positions (PstateMaxVal 6:4,
  CurPstateLimit 2:0, PstateCmd 2:0, CurPstate 2:0) were checked against AMD's PPR for Family 19h Model 61h (document
  56713) and the Family 15h BKDG (42301): unchanged, now cited in the section reference. In the window, Copy and saved reports alike; a report's
  redaction is unchanged (the item holds no identifier). Tested on a made-up cache (tests/msr-decimal-test.sh, make
  test-reports).
- **SRS Burner: the searches' temperature limit can be set** (the author's request: the searches kept stopping at the
  fixed 95 °C on a card built to run its hotspot hotter). A *Temperature limit (°C)* box on the four search pages
  (Options) and in Quick tune (Durations), one setting for all, remembered for you (SRSDEF.ini `Search Temperature
  Limit`); the default stays 95 °C for everyone. Range: 70 °C up to the card's own critical temperature of the watched
  sensor (hwmon `tempN_crit`: hotspot / junction, else edge) minus 5 °C, at most 110 °C; 100 °C at most when the card
  reports none. Above 100 °C a warning and the value typed to confirm it. In the VRAM speed search, where GPU Burnin
  also watches the memory's own sensor, the memory follows the same rule against its own critical temperature (for
  example memory critical 106 °C -> 101 °C; never below 100 °C), and the plan says so.
  - Command line: `burner search ... --limit C` 50..100 as before, 101..(critical - 5) with `--accept-high-limit`;
    `--plan` shows the card's critical temperatures and both limits; refusals say why (exit 2). GPU Burnin gets
    `--mem-limit C` (the memory's own limit with `--load vram`).
  - The runner checks the limit against the card itself, so a remembered or hand-edited value is refused there too;
    a window's remembered value above another card's highest is lowered to it.
  - Tests: made-up hwmon with and without critical files (tests/burner-search-test.sh), the page's range, the typed
    confirmation, Cancel and the remembered value (tests/burner-search-gui-test.sh), Quick tune's row
    (tests/burner-quick-test.sh).
- **SRS Burner: Find best efficiency can start above factory** (the author's request after his hands-on test: "I wish I
  could test over 304", RX 9070 XT at 374 W - LACT's - with a factory limit of 304 W and a maximum of 374 W). On a
  card whose power limit NOW is above its factory limit, a tick on the Efficiency page - **Start at your present
  limit, 374 W (above the factory 304 W) - Start asks you to type 374** - lets the table start there (or at any First
  power limit between factory and the limit now, in Options). Never above the limit the card has now (a search never
  raises it) and never above the card's maximum. The Start dialog shows the same warning as a power limit above factory
  in Try a setting (damage to the card, its cables and connectors and the power supply; warranty; your responsibility;
  how it is undone) and Start stays greyed until the first power limit is typed. The table still only goes down; every
  row above factory is sent with "above_factory_power"; the first row is the speed reference; **only a row below the
  factory limit is suggested** (a more efficient row above factory is shown in the table, never suggested). The
  default is unchanged: the table starts at the factory limit.
  - Command line: `burner search efficiency --start W --confirm start=W` (the same number typed twice; a start above
    factory without it is refused and says how; `--confirm start=` without `--start`, or with another number, is
    refused). The plan says plainly that it starts above factory; the run record has `start_above_factory_confirmed`.
  - Quick tune's power row: **Find best...** and **Test...** take a value up to the limit the card has now; above
    factory the Start dialog asks for the typed number.
  - Tests: tests/burner-power-above-test.sh (the author's card numbers: 212 / 304 / 374 W at 374 W), the page under
    Xvfb (tests/burner-search-gui-test.sh), Quick tune (tests/burner-quick-test.sh), tests/burner_search_unit.c.
- A new issue form, **Suggest an explanation**: the log line, what it means, the source link.
  - For developers: `make check-explain` (in the release workflow): every entry loads with SRS's own strict loader,
    every regex compiles, every sample matches its own entry and no other, no `do:` line puts a part (text from the
    log line) into a command that changes something; `make test-explain` (the loader, matcher,
    readers, grouping, the page under Xvfb, all on made-up logs; never this PC's logs, checked under strace),
    `make fuzz-explain` (libFuzzer).
  - The package tests (`packaging/test.sh`, `test-appimage.sh`, `build-flatpak.sh`) now also check that the built-in
    explanations work in each installed package, AppImage and Flatpak: `sysreport-search explain --entries` loads
    all of them and `sysreport-search explain --line` explains a sample line from `data/explain/`.
- Device name lists: hwdata v0.413 is still the newest release (checked on 2026-12-01), so the AppImage's pinned
  copies are unchanged.

### Fixed

- **Fixed: the final check looked endless, so it was stopped after its loads had passed.** (The author's hands-on test
  of 3.1.0 on 2026-12-01: two undervolt searches, 15:30 and 16:40, were stopped during the final check - after 5 of
  its 10 loads at −180 mV had passed, and after 1 at −130 mV - so both ended without a suggestion.) The final check is
  10 loads of 60 s with a 15 s pause between two loads (with a few seconds to start and end each load, about 13
  minutes; the author's runs: 65 s per load), but the running row showed only "running: 56 s
  of 60", which began again with every load, and "load 1 of 10" sat small in the line on top. Now the line on top
  shows the whole check: "Final check at -130 mV: load 4 of 10 - 3 passed - about 9 min left. Its length: Options,
  Final check (minutes).", and between two loads "load 3 of 10 passed (3 passed so far) - pause 15 s, load 4 of 10
  next"; each row names its load ("final check: load 4 of 10: 20 s of 60", "final check: load 3 of 10 passed"); the
  plan names the Options box. After a Stop during the final check the result says how far it got ("3 of its 10 loads
  at -20 mV passed before you stopped it", how long the whole check takes) and - as before - that the value is only a
  partial suggestion: SRS writes no search result for it, so Import a search result... cannot take it (the safety rule
  stays); the text names how to use it anyway (Try a setting, Apply, then Save current values as..., not checked).
  The runner says it too: the run record's `final_check` ("not finished after 300 s: 5 of 10 loads passed"), the
  summary ("(5 of its 10 loads passed)"), `search_start` gets `final_load_s` / `final_pause_s` and `search_end`
  `final_passed` / `final_total`. Tests: tests/burner_search_unit.c (the progress line: running, pause, the last load,
  an older log without the load length; the new fields), tests/burner-search-test.sh (Stop in the pause after load 1
  of 4: record, summary, events), tests/burner-search-gui-test.sh (a followed final check: the status, the rows, the
  pause, the result after Stop).
- **Fixed: Stop during the final check, after the steps had ended on a value that failed, was not named as a Stop.**
  (Review of the release build.) The usual undervolt / overclock path: a step fails, the search steps back, the
  suggestion gets its final check - and you press Stop during it. The runner then keeps the steps' own ending
  ("failure") and the failing step's reason (wrong results, a GPU reset ...), as the safe return and the suggestion
  depend on them, and the search page read only that reason: "3 of its 10 loads at -20 mV passed before it ended
  without a verdict (wrong results)" instead of "before you stopped it" (the same for the temperature limit). Now
  why the final check ended has its own field, `final_check_end` (stopped, temperature-limit, service-gone,
  session-ended), in `search_end` and in the run record; the page reads it (an older runner's log: as before), and
  `ending` / `failure` mean what they meant. Also the run record's and the terminal's `final_check` line after a
  Stop in the pause between two loads said "1 of 4 loads passed (passed)" - the last load's word; it now says why
  it ended ("(stopped (no verdict))"). The time the final check takes is now said one way: the whole check "about 13
  min" on the page (it said 14), "about N min left" rounded to the nearest minute (it rounded up: "about 14 min left"
  at its start, now 13), about 13 minutes in the User Guide and the release notes (they said 12 and 12.5). Tests:
  tests/burner-search-gui-test.sh (Stop and the temperature limit during the final check after a failing step: the
  result names them, never the step's failure - both fail on the code before), tests/burner-search-test.sh (the
  record, the event and the `final_check` line after Stop in the pause, with ending / failure unchanged; the
  temperature limit in the final check after a failing step; no `final_check_end` without a final check),
  tests/burner_search_unit.c (the new field read apart from ending / failure, an older log without it; the time
  left rounded to the nearest minute).
- **Fixed: the search page's header said the start value was the card's value now.** During the final check at
  −130 mV the header still read "voltage offset now -110 mV" (the value read before the search began). While a search
  runs, the header of every search page (undervolt, overclock, efficiency, VRAM speed - one builder) now names both:
  "voltage offset: started at -110 mV, now -130 mV (final check)" (also "(step 3 of 6)", "(stepped back)"), from the
  search's own events (`search_start`'s `now`); after the search it reads the card again ("... now ..."). Quick tune,
  which shows the card's values read before its run, says so while a run goes on ("the values below were read before
  this run began") and its rows say "at the start" instead of "now" until it reads the card again. Tests:
  tests/burner-search-gui-test.sh (during the run: start and now, no stale "now"; after the end: read again),
  tests/burner-quick-test.sh (during Find best voltage: the values named as read before the run; after it: read again).
- **Fixed: a search put back start values that had just crashed the card - and the card crashed again.** (The author's
  hands-on test of 3.1.0-0.1 on 2026-12-01, SRS's GPU service journal: a Quick tune stress test at −150 mV ended in a
  GPU reset at 12:17, and the search's end put its start values - −150 mV, +400 MHz - back at 12:17:42; the next
  undervolt search began from −150 mV, went −150, −160, −170 mV (a GPU reset), stepped back, suggested −140 mV and
  checked it - and its end put −150 mV back again at 12:22:33; the card crashed a third time at 12:24.) The cause: the
  end of every search asked SRS's GPU service for the session's start values, whatever they were
  (gpu_tune_run.c, the end of gtr_search). Now a search first checks whether a start voltage offset or core clock
  offset crashed the card (not the memory clock: a VRAM search never lowers it) - in this
  run, or in a run of the last 24 hours on this card (a GPU reset, a hang, the GPU no longer answering, wrong results,
  at a value as deep or as high), or a step that never finished is noted there - and then puts back, in this order:
  this search's own suggestion that just passed its final check, else the last value SRS checked on this card for that
  setting (only one checked with the same other values the card keeps now), else factory settings - also when the
  service does not take the chosen values; only when it takes neither does the session put the start values back,
  said loudly. The other start values stay as they were. The search_end event carries it in its own fields
  (`safe_return`, `safe_text`), so Quick tune and the search pages show what was put back instead of "back on the
  values it had". It says plainly what it put back and why
  ("The start values were NOT put back: −150 mV crashed the card at 12:17 (GPU reset in the kernel log; run ...). So
  SRS put back −140 mV, the value this search just checked"), in the window, the command line and the run record.
  - **Before the first step**, a search on a card that sits on such a value warns: "CAUTION: the card is on a value
    that crashed it: ... Set a safe value first?" - in `--plan`, at the start and in the page's Start dialog. A memory
    clock that crashed the card is named there too, with the words that it is put back as it was (the first version of
    this fix put a VRAM search's higher suggestion back instead and wrote the voltage and core clock lines - caught by
    tests/burner-vram-test.sh, which now checks the words and that nothing but the memory clock is written).
  - Try a setting stays free to set any value within SRS's limits by hand; only the automatic put-back changes.
  - **And when SRS itself dies** (a GPU reset often takes the desktop and SRS with it), **SRS's GPU service's own
    automatic return** no longer puts back a start voltage offset or core clock offset that crashed the card: it notes
    the values a card had when the kernel reported a GPU reset of it during a tuning session (blamed on the values the
    session had changed from its start - the memory clock and the power limit count as changed values too, so a reset
    during a VRAM or efficiency search never blames the offsets; when nothing was changed, on both offsets), keeps them
    for 24 hours, and at an automatic return (no heartbeat from its client) puts a start offset as deep / as high as
    such a value back at 0 (factory) instead, the other start values as they were (the memory clock too). It says so
    in its outcome (`last_return` in `status`) and in the journal ("its automatic return does not put back a start
    value that crashed the card - NOT the voltage offset -150 mV (the kernel reported a GPU reset of this card at
    12:17:27 while it had -150 mV, in an earlier session) ..."). A return the client asks for (`tuning_session_end`
    with `restore start`) puts the start values back exactly, as before: the client has already avoided crashed
    values itself. No new request or answer field (burnerd_session.c crash_note / crash_hit / do_return). Tests:
    tests/burnerd-session-test.sh (a reset on the start values, the client killed: both offsets 0, memory clock and
    power limit untouched; a reset at a deeper value: the start values back; a later session begun on a value that
    crashed the card in an earlier one: 0 mV; a VRAM session's reset: only the memory clock back, no offset line;
    the client asking: the start values exactly) - the first and third fail on 0212276.
  - An offset of 0 (factory) is never judged a crashed start value: there is nothing safer, so it is put back as it
    is and no search asks to set a safer value first. (Gate run 4 caught the first version saying "+0 mV crashed the
    card ... so it put the card to its factory settings" - the same value - and that record then made a later VRAM
    search's own return fall back loudly.) A VRAM search whose start voltage or core clock offset crashed the card puts
    that offset at 0 instead of "back to factory settings", which its memory-clock-up-only session refuses (it could
    lower the memory clock); the memory clock and power limit as they were. Tests: tests/burner-safe-return-test.sh
    (F: a crash at 0 mV; G: a VRAM search begun on a crashed -150 mV), tests/burner-search-gui-test.sh (the Start
    dialog's case on -50 mV, a 0 mV case; each case's own run records removed after it).
  - When the value chosen instead is the start value itself (an overclock search from +450 MHz that ends at the cap
    suggests +450 MHz and checks it, while an older run crashed the card at +50 MHz), nothing is replaced: the plain
    return, nothing said, no extra writes (the first version wrote every start value again and said "NOT put back").
    Test: tests/burner-safe-return-test.sh H. tests/burner-find-test.sh sets the crash records of its earlier cases
    aside before the pause cases (each case begins on a card with no such history, as written) and puts them back
    before the history check.
  - The tests' check that the real /run/user/UID/srs was not touched (tests/private-runtime.sh) no longer fails when
    only bench.lock came or went while the user's own installed SRS runs (its search takes the lock for each step):
    gate run 4 ran while the author's SRS searched on the real card. Any other change still fails.
  - Quick tune's result line says what was put back instead once, after its own sentence. (The first version of this
    fix broke the line: a dangling `else` after the new lines in gpu_tune_quick_gui.c run_end overwrote every result
    without such a text with "... found no suggestion: ...", so "Find a safe undervolt suggests -50 mV" and "Test of
    -50 mV: passed" were never shown - caught by tests/burner-quick-test.sh; a search's summary also begins with the
    text, so it would have been said twice. tests/burner-quick-test.sh now checks both: a search and a Test... whose
    start value crashed the card, the words said once.)
  - Tests: tests/burner-safe-return-test.sh replays the author's sequence on a made-up card (an earlier checked −100 mV;
    a stress test at −150 mV with a GPU reset: −100 mV put back, not −150 mV; a search from −150 mV with a reset at
    −170 mV and −140 mV checked: −140 mV put back, the warning before the first step; nothing checked known: factory
    settings; a start value that never crashed: put back as before) - it fails on the code before this fix
    (fb70da0: the card is left on −150 mV each time); tests/burner_search_unit.c.
- **Fixed: Quick tune's Test... of one power limit could never run** ("there is no lower power limit to compare
  with": a table of one row was refused). It now runs one row and measures it (speed, power drawn, work per watt), and
  suggests nothing, as a test should.
- **Fixed: Find best VRAM speed could start BELOW the card's current VRAM speed, and that change could freeze the PC.**
  (Found by the author's hands-on test of 3.0.99 on 2026-12-01: the card was at 1375 MHz, the search was started from
  1259 MHz, so its very first change LOWERED the memory clock - and the whole PC froze; the graphics card's display
  engine stopped answering while the memory was being retrained.) Where the 1259 came from: the run's own record shows
  the window handed the search a start of 1259 MHz, while the card read 1375 MHz; SRS never takes the start from the
  driver's clock levels (`pp_dpm_mclk`, top level 1258 MHz). Both the Quick tune *VRAM speed* box ("Find best...
  starts from the value in the box") and the page's *First memory clock* box took any value at or BELOW the card's,
  and 3.0 sent it as the first step. Now:
  - the search **always starts at the card's memory clock now** (OverDrive `OD_MCLK 1:`) and only goes up. Quick tune's
    VRAM row ignores its box for *Find best...* and its line says "Find best: 1375 MHz to 1500 MHz" before you press
    anything; the page's *First memory clock* box shows the card's value and cannot be changed; `burner search vram
    --start` below it is refused (exit 2, nothing written);
  - the **first step measures the card as it is, with no write**, so the first change is always one step UP (on that
    card with a 50 MHz step: 1425, then 1475 MHz; 1500 MHz is less than a whole step above 1475 MHz and is not
    tested);
  - **a second line in SRS's GPU service:** a VRAM search's tuning session is begun "memory clock up only"
    (`tuning_session_begin` `"memory_clock_up_only": true`), and `srs-burnerd` then refuses every highest memory clock
    below the session's start, and going back to factory settings, with `below-start` - nothing is written;
  - **a plain warning before any VRAM change**: "Changing the VRAM speed can freeze the whole PC on some cards - save
    your work first" - in the VRAM search's warning, its plan (`--plan` and the Start dialog: "from 1375 MHz up to
    1475 MHz ... the first change is one step up, to 1425 MHz", then "CAUTION: ..."), and Try a setting's memory clock
    dialog (also Quick tune's Apply and a profile's Apply). *Try a setting* can still set a lower memory clock by hand,
    with that warning.
  - An earlier search's note of a step BELOW the card's memory clock now (the frozen 1259 MHz step) is refused with its
    own words: forget it first (**Forget this step...**, `burner search forget-crash vram`).
  - After upgrading from 3.0, restart SRS's GPU service once (`sudo systemctl restart srs-burnerd.service`) or the PC:
    an older service still running does not know the "memory clock up only" field, so Find best VRAM speed does not
    start and says exactly that (nothing is changed).
  - Tests: the author's card's exact tables (OD_MCLK 500 / 1375 MHz, range 97 .. 1500 MHz, `pp_dpm_mclk` top 1258 MHz):
    `--start 1259` refused with nothing written, a 50 MHz search writes 1425 first and nothing below 1375 MHz, the
    service refuses 1259 / 1350 MHz and the factory reset in an up-only session (tests/burner-vram-test.sh); Quick
    tune with 1201 MHz in the box and the page's box both still start at the card's 1258 MHz, and Quick tune on the
    author's tables shows "Find best: 1375 MHz to 1500 MHz" before anything is typed (tests/burner-quick-test.sh,
    tests/burner-search-gui-test.sh); the plain warning in the plan, the search warning and the apply dialog. The 3.0
    test that pinned "a start below the card's own value is sent like any other" now expects the refusal. The new
    checks fail on the code before this fix (the 3.1.0 candidate 76dd5d8).

### Known limits and what was not tested

- **What SRS's GPU service sees for its own return (above):** only GPU resets the kernel reports as device events
  (a hang it sends none for is not seen), only during a tuning session, and only since the service started - its
  memory of them is kept 24 hours and is not written to disk (a restart of the service forgets it). It knows no value
  the window or a search checked, so a crashed offset goes back to 0 (factory). The window's and the search's own end
  reads the run records and markers of the last 24 hours and knows more.
- **Known risk - any live VRAM speed change:** on the author's RX 9070 XT a single live change of the memory clock (with
  LACT running and a -115 mV / +450 MHz setting) froze the PC; SRS cannot tell beforehand which cards or which changes
  do that. The fix above keeps a search from ever lowering the memory clock and warns before every change, but every
  step UP is still such a change. The fixed search was tested only on made-up cards, not yet on the author's card.

- **Not yet tried by the author on the real PC** (only in the automatic tests, under Xvfb and on made-up logs and
  made-up `/sys` files): the Problems and errors page on this PC's real kernel log and journal, the Explain an
  Error... entries (window Menu, classic Menu, tray, desktop action), the searches' temperature limit above 100 °C
  being reached (the author's searches on the 3.1 test builds ran with a 105 °C limit, but the card never got hotter
  than 98 °C) and its typed confirmation on the release build, Find best efficiency (and Quick tune's power row)
  starting above factory (the author's one efficiency search on the 3.1 test build began at the factory 304 W), and
  the MSRs item's decimal table on a real srs-root cache. The Burner changes made after the 3.1 test build
  3.1.0-0.1 (the final check's progress and Stop text, the header, the safe return, Quick tune's Test of one power
  limit, Find best efficiency above factory) were tested on made-up cards only (the author's searches on the 3.1 test
  builds found the problems).
- The explanations were checked against Linux v6.12, 7.3 and 7.4-rc5 and systemd v257 (older or newer tags where
  cited); older kernels, other systemd versions and NVIDIA drivers other than 560.35.03 were not checked, so some
  lines may show as Unknown there. USB network adapters' "NETDEV WATCHDOG" lines stay Unknown (the patterns need a
  PCI address), and the amdgpu `[drm] VRAM is lost` form names no device.
- The MSR P-state bit positions were checked against AMD's documents for Family 19h Model 61h and Family 15h
  Models 00h-0Fh only.
- Menu > Save All Items... still reads every item, `[problems]` included, on the window's main loop (only the
  Report tab and the panels read it in a worker thread).
- Tested on one PC (Ryzen 7 7800X3D, Radeon RX 9070 XT, KDE Plasma 6 Wayland), as for 3.0: Intel CPUs, NVIDIA
  cards, CUDA on NVIDIA hardware, Wi-Fi, laptops, ARM and other desktops were not tried. The snap is built only by
  the GitHub workflow (no snapcraft on the build PC).

## 3.0.0 - 2026-11-30

- **New licence: GPL-3.0-or-later.** From 3.0 on, SRS is licensed under the GNU General Public License
  version 3 or (at your option) any later version. Why: SRS 3.0 brings in the GPU tuning of Tux Burner, and
  Tux Burner is GPL-3.0-or-later; code under that licence can only go into a program that carries it too.
  What it means for you: SRS stays free software, you may still use, study, change and share it, and it still
  comes without any warranty (sections 15 and 16 of the new licence).
  SRS 2.7.0 and all earlier releases were published under GPL-2.0-or-later and stay under it.
  This step changes no feature: only the licence text and the places that name it.
  - `LICENSE` is now the GPL version 3 text. The file headers, **About**, `sysreport-search --version`, the
    notice of the load tests ("see the licence, GNU GPL v3"), the Power & Cost notice (sections 15-16), the
    README, CREDITS, the User Guide (PDF and HTML rebuilt), the CLI reference and the man pages (new COPYRIGHT
    section) name the new licence. So do the packages: Arch `license=`, the Debian `copyright` file, the RPM
    `License:` tag (both also list GPL-3.0-only for three files of the GPU service, below, and MIT, 0BSD and CC-BY-4.0
    for the third-party parts they ship), the AppStream metainfo of the AppImage, `INSTALL.txt` of the tarball and the version
    resource of the Windows images.
  - The work of others keeps its own notices and licences, unchanged: amdgpu_top (MIT), elksmart-comm (0BSD),
    IR Remote (MIT), the public price and CO2 data, the hwdata lists. The Cache & Memory engine came from
    Linux System Audit (LSA, same author) as GPL-2.0-or-later code; SRS uses it under its "or later" option.
    Details: [CREDITS.md](CREDITS.md).
  - **Three files of the GPU service are GPL-3.0-only.** `srs_burnerd.c`, `burnerd_req.c` and `burnerd_api.c` are
    ported from PenguinBurner's daemon by way of Tux Burner, and that daemon's own label (its `burnerd/Cargo.toml` in
    PenguinBurner 0.8.3) says GPL-3.0-only. So these three files are GPL version 3 only, and the program
    `srs-burnerd` as a whole can be shared under GPL version 3 only; the rest of SRS stays GPL-3.0-or-later. They can
    become GPL-3.0-or-later if PenguinBurner's author confirms that licence. The packages' licence fields read
    "GPL-3.0-or-later AND GPL-3.0-only AND MIT AND 0BSD AND CC-BY-4.0"; the AppImage, Flatpak and snap do not contain
    `srs-burnerd`, so they have no GPL-3.0-only part: their AppStream metainfo (`project_license`) and the snap's
    `license:` read "GPL-3.0-or-later AND MIT AND 0BSD AND CC-BY-4.0" (the third-party parts they do ship). `debian/copyright` has its own section for the three files (jpietek and
    the PenguinBurner contributors, and Eugene Flanagin), and the tarball's `INSTALL.txt` names the three files too.
    CREDITS and the README also credit Dhrystone 2.1
    (R. P. Weicker) and Whetstone (H. J. Curnow and B. A. Wichmann).
  - For developers: `make check-licence` (`tools/check-licence-strings.py`) fails when a file of SRS still names
    the old licence as SRS's licence, or when a package, About or `--version` does not name GPL-3.0-or-later.
    It also fails when a third-party notice (amdgpu_top, elksmart-comm, LSA) or the PenguinBurner credit in a ported
    file is missing, or when the GPL-3.0-only labels of the three service files and the packages disagree. History (this changelog,
    the release notes of 1.x / 2.x) and notes about third-party work are allowed, each with its reason in the
    script; `--self-test` puts known mistakes into copies of the files and checks that each is reported. The
    release workflow and the package builds run it.
- **SRS's own GPU service, `srs-burnerd`.** SRS 3.0 gets its own GPU tuning, called
  **SRS Burner**, and this is its first piece: a small service that runs as root in the background and that the
  window and the command line ask about the graphics cards. It is the only part of SRS that ever changes a card's
  settings, with every safety limit checked inside it. How it changes settings is described in the next entry.
  - **What you see:** GPU Tuning (and `sysreport-search gpu-tune status`) has a **GPU Service** line: not
    installed, installed but not set up, running, or why it does not serve you. With the service
    running, the **Limits** part also shows SRS Burner's limits: lowest allowed voltage offset −110 mV, deepest
    suggested −110 mV, highest core clock offset +1000 MHz, suggested cap +500 MHz (the defaults). Without the
    service the tab shows the card's own values exactly as in 2.6 / 2.7.
  - **Tux Burner is no longer asked.** The tab used to read Tux Burner's service; it now asks only SRS's own.
    The JSON of `gpu-tune status --json` has a `service` part instead of `tux_burner`, and the `limits` part gains
    `sclk_ceiling_mhz`, `sclk_ceiling_source` and `sclk_suggested_cap_mhz`. NVIDIA values that came through Tux
    Burner are not shown any more (NVIDIA support came later in 3.0, in SRS's own service: see *NVIDIA cards* below).
  - **Installing SRS never switches the service on.** The packages (Arch, Debian / Ubuntu, Fedora / openSUSE)
    install `/usr/lib/srs/srs-burnerd`, `srs-burnerd.socket` and `srs-burnerd.service` but enable nothing.
    `pkexec /usr/lib/srs/srs-burnerd --setup` (one administrator password) lets you ask it and switches it on;
    `--remove` switches it off again; with a tuning session still open it says so in a WARNING (the card keeps the
    values SRS was trying, its start values are not put back: restart the PC) and removes the session's record, so a
    later `--setup` does not write to the card by itself. The AppImage, Flatpak and snap do not contain it.
  - **Who may ask:** only the users listed by `--setup` (in `/etc/srs-burner/srs-burnerd.conf`). With nobody
    listed, nobody gets in, not even root. The service checks the caller's user id itself. Every user id up to
    4294967294 can be listed (4294967295 is refused at `--setup`).
  - **Safety of the service itself:** strict request reading (an unknown field or method is refused by name),
    at most 64 KB per request; a caller who is not on the list is refused at the door, takes no connection place
    and is logged at most once per 10 s; the list is checked again before every answer; 8 connections, 4 per
    user, 10 s without a request closes one; the settings file is opened first and then checked (owner, mode,
    no symbolic link, a folder only root may write); it never wakes a card the kernel has powered down; it ignores
    SIGHUP (nothing to reload: the settings and the limits are read again at every request; SIGTERM stops it in order);
    the systemd unit gives it no capabilities, no network and a read-only file system (`systemd-analyze security`:
    0.9, "safe"). New man page `srs-burnerd(8)`.
  - **Removing the package switches the service off completely.** Removing srs-sysinfo (Arch: a remove hook, Debian:
    prerm, RPM: `%preun`; not an update) runs `srs-burnerd --remove` when the service was set up: the list of allowed
    users with the accepted agreement, the start-up profile and the NVIDIA drop-in are deleted, and an open tuning
    session is warned about. A later install starts from nothing: run `--setup` and accept the agreement again. Before
    it removes anything, the removal says when SRS changed the graphics card since the PC was started (the card keeps
    those values until the PC restarts); afterwards it says that the list of allowed users and the accepted
    agreement were removed, and what stays (a limits file in `/etc/srs-burner`, the
    service's notes in `/var/lib/srs-burnerd`) and how to delete it. `apt purge srs-sysinfo` deletes both folders (a
    Debian postrm).
  - Packages: the RPM description says that the package ships the GPU service (not switched on, at your own risk); the
    tarball's INSTALL.txt says that the service's messages always name `/usr/lib/srs/srs-burnerd` (type
    `/usr/local/lib/srs/srs-burnerd` instead) and its uninstall part names `/var/lib/srs-burnerd`; the unit's comment
    says that the service also writes the fan curve and zero-RPM files.
  - `SRS_BURNERD_SOCKET` (tests) is honoured by the window and the command line only together with `SRS_TESTING=1`.
  - For developers: `burner_card.c` is the card reader shared by the window and the service. `make test-burnerd`
    runs the service's tests (its test build on a made-up /sys and a scratch socket, the refusals, the release
    build ignoring every test switch, the request reader's checks, a fuzz replay under ASan + UBSan);
    `make fuzz-burnerd` fuzzes the request reader and the OverDrive table reader with libFuzzer. The test build
    (`-DSRS_BURNERD_TEST`) works only with `SRS_TESTING=1` and is never packaged. `SRS_TUX_BURNER_SOCKET` is gone;
    tests name `SRS_BURNERD_SOCKET`. `make test-packaging` runs copies of the three removal hooks on a scratch system
    (bash and dash; `tests/package-hooks-test.sh`) and the release workflow's first check (`tests/release-info-test.sh`);
    the install test in a fresh container checks the service's files, that installing switches nothing on and that
    removing cleans up.
  - Credits: `srs-burnerd`'s socket rules, request rules and answer shape are based on Tux Burner's service
    (from PenguinBurner's daemon by jpietek, which its own Cargo.toml labels GPL-3.0-only; see the licence entry
    above), ported to C with the changes listed in CREDITS.md.
  - Not yet tested on a real system as a running systemd service: the first real start is still to be checked.
- **`srs-burnerd` can change AMD card settings (3.0) - at your own risk.** The service now changes an AMD
  card's voltage offset (undervolt), core clock offset, highest memory clock and power limit, and puts a card back to
  factory settings. (The window's and the command line's controls are described in the entry *Try a setting* below;
  `sysreport-search burner plan` shows what the service would write.)
  **Warning:** changing a card's voltage, clocks or power limit can freeze the screen, crash programs, restart the PC,
  lose unsaved work and give silently wrong results. A raised power limit can overheat or **permanently damage the
  graphics card, its power cables and connectors, and the power supply**, and may void the warranty. SRS comes
  with no warranty; you alone are responsible for what you change. Switching the PC fully off and on returns the card
  to factory settings.
  - **Changes stay locked until you accept the GPU tuning agreement:** `pkexec /usr/lib/srs/srs-burnerd --setup
    --accept-agreement=1` (read it with `srs-burnerd --agreement`; `--setup` without the flag shows it and keeps
    changes locked). Until the agreement is accepted the service only reads.
  - **What the service checks before every change** (the first that fails refuses the whole
    request and nothing is written): the card named by PCI address **and** its four PCI ids; **LACT** running =
    refused unless the request says "test anyway" (`override_lact`); the **driver's own range** (a range the driver
    does not report is a refusal); the **undervolt floor −110 mV** (SRS's rule) and **no positive voltage offset**;
    the **core clock ceiling +1000 MHz**, and above the **suggested cap +500 MHz** the request must say the user
    confirmed it; the **memory clock** inside the driver's range; the **power limit never above the card's own
    maximum** (there is no setting for more) and above the **factory limit** only when the user confirmed it; Tux
    Burner's service not running at the same time.
  - **How it writes:** one request at a time; memory clock, core clock, voltage, commit, power limit last (the
    kernel's own commands); a value the card already has is not written again; after a commit the power limit is
    checked and written back if the commit reset it. **Every value is read back.** If one does not read as written,
    the change fails ("another program may be changing this card") and the earlier values are put back - but never
    a value outside SRS's limits: for example LACT's −121 mV on the developer's card, below the −110 mV floor, is not
    written by SRS, and the answer says so.
  - **Limits:** `/etc/srs-burner/limits.conf`, changed only with `pkexec /usr/lib/srs/srs-burnerd --set-limit
    voltage-floor=MV` or `sclk-ceiling=MHZ` (or `=default`). Moving a limit past its default shows a strong warning
    and needs `--i-accept-the-risk`; no request over the socket can change a limit. A limits file that cannot be
    trusted locks every change. `srs-burnerd --limits` shows them.
  - **New requests** (protocol 1.1): `gpu_apply_voltage_offset`, `gpu_apply_clock_offsets`, `gpu_apply_memory_clock`,
    `gpu_apply_power_limit`, `gpu_apply_settings` (several values in one commit), `gpu_reset_defaults`. `status`
    says whether changes are allowed (`mode`: `tuning` / `read-only`, `writes_locked` with the reason);
    `gpu_capabilities` lists what can be changed per card.
  - **`sysreport-search burner`** is the new name of `gpu-tune` (both work): `burner status` as before, and the new
    **`burner plan`** shows the writes the service would make for given values, by the service's own checks, with
    the damage warnings; it changes nothing. The GPU Tuning tab says whether the service's changes are locked.
  - **Service hardening for writes:** still **no capabilities**; `/sys` read-only except its device tree, the
    kernel's tunables under `/proc` read-only, a state folder `/var/lib/srs-burnerd` (`StateDirectory=`);
    `systemd-analyze security`: 1.1, "OK" (on a PC with an NVIDIA card and an accepted agreement the unit's NVIDIA
    drop-in, which came later in 3.0, adds one capability, `CAP_SYS_ADMIN`: see *NVIDIA cards* below). A refused
    caller's request is read away before the socket is closed.
  - Not supported yet (refused): RDNA 3's highest core clock, older OverDrive tables, Intel cards, a card
    the kernel has powered down (it is not woken to be changed, and no other sleeping card is read); NVIDIA cards, the
    tuning session with automatic return, the reset watch, profiles and the fan curve (they came later in 3.0, see
    below).
  - **Tested** only on made-up cards (a made-up amdgpu driver that behaves like the kernel's and records every
    write), never on a real GPU; the first real write is still to be checked. Please report what you see
    on other cards.
  - For developers: `burner_plan.c` (the checks and the write order, shared by the service and `burner plan`),
    `burnerd_write.c` (the write path). `make test-burnerd` also runs `tests/burnerd-write-test.sh` (every check of the service has a test that tries to break it), the planner's unit tests, the fuzz replay with the
    write requests, and a **conformance run** against Tux Burner's service (`tests/burnerd-conformance.py`: 40
    requests, 30 the same in result, writes and final values, 10 differences declared with their reason) on its
    recorded answers; `make test-conformance TUX_BURNERD=...` runs it against a live `tux-burnerd`.
  - Credits: the write path is based on Tux Burner's service (`amdgpu.rs`, `gpu/mod.rs`) and its plan
    (`plan.py`), ported to C with the changes listed in CREDITS.md.
  - **How the driver really stages and commits, from the kernel's own code** (`smu_v14_0_2_ppt.c`, `amdgpu_pm.c`, Linux 7.4):
    - amdgpu **stages** `m` / `s` / `vo` and its file shows the staged table, so a read-back cannot see whether a value
      reached the card; only the commit's answer can. The service stages and commits every value it is asked for
      (also one the file already shows). A refused stage means **nothing reached the card**: it then stages the
      earlier values back (no commit), so its values do not wait for the next commit by LACT or anyone, and says so if
      that fails. A commit (`c` or `r`, also a fan commit) that the driver took and then answered with an error **may
      have reached the card** (amdgpu sends the table to the card first and can report an error of the step after it,
      and its file shows the staged values either way): SRS then puts the earlier values back with a commit and reads
      them back (only values inside its limits), keeps the note of how the card was, and says that the commit's result
      is not known; when the card is asleep or cannot be read by then, the answer says the earlier values were not put
      back. After that put-back (also on the zero-RPM path) it reads the power limit again, because a commit can move
      it on RDNA 4, and writes the earlier one back if it moved; the answer says "put back" only when the power limit
      reads as before too, and otherwise what it reads. A write-back that fails is named in the answer.
    - Above the factory power limit SMU 14 keeps the limit in **whole percent** (330 W on a 304 W card reads
      328 W): that counts as taken, not as a read-back error. A power range with a fraction of a watt is read never
      wider than the driver's: the lowest limit rounded up, the highest and the factory limit down.
    - A failed **back to factory settings** is never undone (no tuned value is written back); the answer says what
      the card shows.
    - The card's device folder and hwmon folder are **opened once and held**; every read and write goes through them
      (no path resolved again), the ids are compared again right before the commit, and the sleep state before every
      write (`suspending` / `resuming` count as asleep).
    - A second change waits at most 5 s (`busy`); a change stuck in the kernel for 20 s stops the watchdog (systemd
      restarts the service); at SIGTERM a running change is finished first, before the reset watch stops. A read error
      of the settings, limits or session file counts as an unreadable file (never as its end), so no part of it is
      used. The power limit written back after a
      commit goes through the planner's checks.
    - **LACT:** detected by its socket alone (before: socket and a process name), and **"test anyway" while LACT runs
      is honoured only when the administrator allowed it** (`srs-burnerd --set-limit allow-lact-override=1
      --i-accept-the-risk`; off by default). CoreCtrl's helper running also refuses every change.
    - The unit keeps `/sys/devices/system`, `virtual`, `platform`, `software` and `tracepoint` read-only too.
    - Tests: the made-up driver now behaves like the kernel's (staged table shown, the commit, `r` commits at once,
      whole-percent power limits, refused stages, sleep and another card mid-change); new tests for a stage failing
      mid-plan, a failed reset, SIGTERM mid-change, the ids changing before the commit. The fuzz target also reads
      every input as the limits file and the settings file. Conformance against Tux Burner: 41 requests, 29 the same,
      12 declared differences.
  - **More from the kernel's code:**
    - **The commit sends the driver's whole table.** amdgpu's `c` sends every staged value, not only the ones SRS
      wrote. So the service now checks every OTHER value the table shows (voltage offset, core clock offset, highest
      and lowest memory clock, on RDNA 3 the lowest and highest core clock) against the same limits, when it plans
      and again right before its commit, and refuses (`foreign-value`, the value named) rather than commit one
      outside them; if another program staged one meanwhile, nothing is committed and SRS's own lines are staged
      back. **What this means:** while a value outside SRS's limits sits in a card's table - on the developer's card,
      LACT's -121 mV, below the -110 mV floor - SRS refuses every voltage, clock or memory-clock change that does not
      set that value too, and **a power-limit change alone is refused too** while it is there (also on a card marked
      `fan-staged`, below): a power-limit write needs no commit, but on some kernels it may also send the driver's
      staged values to the card (Linux 7.4 sends only the committed ones; other kernels and SMU 13 were not checked),
      and SRS cannot tell a value another program only staged from one the card already runs. The refusal says what to
      do: bring that value inside SRS's limits in the program that set it (LACT, for example), or *Go back to factory
      settings*. So on a card where LACT keeps an undervolt below SRS's floor, SRS does not change the power limit
      either. The table is read again right before the power-limit write (a table that cannot be read then refuses
      too); *Go back to factory settings*, the tuning session's automatic return (also on a card marked `fan-staged`,
      when it puts back a power limit alone: putting start values back must always work) and the service's own
      write-backs of a power limit are not affected; `burner plan`,
      the window's check before sending and the profile checks say the same as the service (the rule lives in the
      planner). A successful answer lists the other values
      the commit sent along (`also_committed`, and in its note); `burner plan` shows them. The OverDrive fan
      settings belong to the same table and are committed too (they are checked too, below).
    - **A refused memory clock can stay in the driver.** amdgpu assigns a highest memory clock before it refuses one
      below the lowest (the developer's card: lowest and highest both 1375 MHz), so a refused `m 1 N` changed the staged
      table while the answer said nothing was staged. The planner now reads the lowest memory clock (`OD_MCLK` `0:`)
      and refuses a highest one below it before writing; after any refused staging write that line is set back too,
      and the file (the staged table) decides what is set back and whether that worked.
    - **A card whose power state cannot be read counts as asleep** for a write: only `active` in
      `power/runtime_status` counts as awake.
    - **No made-up numbers:** the service's messages never print a value the card does not report ("-2147483648"):
      "the card's file now shows ..." leaves such a value out (an RDNA 3 card has no core clock offset), a power limit
      that cannot be read after a commit is "not reported" (for example when the card falls asleep right after a fan
      change), and a staged line that is gone from the table is said as such.
    - **The unit's writable part is narrower and its comment true:** instead of all of `/sys/devices` (which also
      left the ACPI, PNP and PMU folders writable), only the cards' own device folders are writable
      (`ReadWritePaths=-/sys/class/drm/card0/device` .. `card15`, resolved by systemd at the start to the card's
      PCI folder); systemd does not expand patterns such as `pci*`. `systemd-analyze security`: still 1.1, "OK".
      (Narrowed further below.)
    - **Power limit above the factory limit:** the driver's step is 1 % of the firmware's own message limit
      (`MsgLimits`, not shown in sysfs), not of the factory limit; the read-back now accepts at most one such step
      lower (at most 1 % of the value read, plus a watt), never higher than asked, never above the card's maximum.
    - Tests: the made-up driver assigns a memory clock before refusing it, as the kernel does, and can play another
      program staging a value mid-change (`FAKE_SYSFS_FOREIGN`); new tests for each of these.
  - **The fan settings, a refused power limit and the unit:**
    - **The fan settings go along with every commit.** amdgpu's `c` also sends the card's OverDrive fan settings
      (`gpu_od/fan_ctrl`: fan curve, acoustic limits, minimum fan speed, target temperature, zero RPM), which SRS
      never read. This write path never sets them (only the fan requests do, see *The fan* below); the service reads
      them at the start of a change and again right
      before every commit (afresh after `r`, which commits the factory ones); if one changed in between - another
      program staged a fan value - or cannot be read, nothing is committed (`foreign-value`, each file named with its
      old and new value) and SRS's own lines are staged back. A fan value staged before the change started cannot be
      told from the one the card runs (the driver shows only its staged table).
    - **A refused power limit is read again.** amdgpu sets the firmware's own limit before the step that can fail,
      so a refused power-limit write can still move the limit. The service now reads it again, writes the earlier
      value back (through the same checks) if it moved, and says what the card reads.
    - **The stage-back message is accurate.** Setting SRS's staged lines back also replaces a value another program
      staged on one of those lines meanwhile; the answer says so. Values on other lines and the fan settings are left
      alone.
    - **Staging back below the floor:** a failed stage stages back exactly
      what the driver held before, also a value outside SRS's limits such as LACT's -121 mV - only staged, never
      committed.
    - **The unit's writable part is narrower again:** instead of the cards' whole PCI folders (with `config`,
      `remove`, `reset`, `rom`), only `.../device/pp_od_clk_voltage` and `.../device/hwmon` of card0 .. card15 are
      writable (the whole hwmon folder, also its fan files, because the `hwmonN` number cannot be named; the service
      writes only `power1_cap` there). Checked with `systemd-analyze verify` and a throwaway user unit that reads its
      own mount table.
    - Tests: the made-up driver has fan settings (staged, committed, factory), another program staging one
      (`FAKE_SYSFS_FOREIGN="N:fan NAME VALUE"`), and a power limit that moves before failing
      (`cap-moves-then-fails`, `-once`); unit tests for the fan comparison.

- **Try a setting: the window and the command line change GPU settings (3.0) - at your own risk.** The
  GPU Tuning tab is now **SRS Burner (GPU Tuning)**, a tool tab with two views: **Try a setting** (where it opens) and
  the **Report** (the read-only text of 2.6 - 3.0, what Copy and Save Report give). **SRS's window and command line
  still never write to a graphics card themselves:** a change is one request to SRS's GPU service `srs-burnerd`,
  which checks it again against every limit, and it is sent only after you confirmed its warning.
  **Warning:** changing a card's voltage, clocks or power limit can freeze the screen, crash programs, restart the PC,
  lose unsaved work and give silently wrong results. A raised power limit can overheat or **permanently damage the
  graphics card, its power cables and connectors, and the power supply**, and may void the warranty. SRS comes with
  no warranty; you alone are responsible for what you change.
  - **The one-time agreement, per user.** Until you accept "GPU tuning is at your own risk" (what can go wrong,
    warranty, your responsibility, how to undo - in plain words what the go-back buttons can and cannot do: "how it
    was" exists only after SRS's first change and never puts back a value outside SRS's limits, and the service
    refuses both while LACT runs unless the administrator allowed it), Try a setting shows only the card, the badge and **Unlock GPU
    tuning...**. Unlocking needs a tick **and** typing `I ACCEPT`; Cancel is the default. Stored in your SRSDEF.ini
    (`GPU Tuning Agreement = 1, DATE`); on the command line `sysreport-search burner agree` (on a terminal; without
    one it refuses and says how), `--show`, `--withdraw`; `burner apply` / `restore` on a terminal show it and ask
    for I ACCEPT first. The administrator's acceptance for the service
    (`srs-burnerd --setup --accept-agreement=1`) is still needed as well; it is the same text (one source for both).
    The text is version 1 and frozen from here on: any later change of its words gets a new version, asked again.
    The version in SRSDEF.ini is read strictly (`1x, z`, `1.9` and `1 2` are not accepted).
  - **One row per setting, staged:** voltage offset, core clock offset, highest memory clock, power limit, each with a
    plain line, a slider with its range at both ends, a number box, "now" and "new". **Nothing changes until you
    press Apply.** A row starts as "no change"; moving its control stages a value, and its **Apply this value** box
    stages the value it shows (the card's file shows the driver's *staged* values, so one may never have been
    committed; with the box ticked Apply sends and commits it). **Every value that goes with Apply is sent**, with its
    warning and, past a rated limit, its typed number, also one the card already shows; only an unchanged power limit
    (the firmware's own value) is left out. The sliders end at the **limits**: the undervolt floor (−110 mV), the
    clock ceiling (+1000 MHz, the suggested +500 MHz marked), the driver's memory range, and for the power limit the
    **card's own maximum** - there is nothing above it, and SRS never suggests more power (F marks the factory
    limit). A card that runs a value outside SRS's limits (LACT's −121 mV on the developer's card) shows it as it is,
    stages nothing, and offers **Stage −110 mV (nearest allowed)**. Exact clock floor / ceiling (needs a patched
    kernel) and memory fast timings (no Linux driver support) are shown greyed, with the reason.
  - **Show what would change** shows the service's own plan for the staged values (its order, its checks, the
    values the commit sends along) and writes nothing; with nothing staged it says so. **Cancel changes** puts every
    row back.
  - **Apply... shows a warning for every change, every time** (never "do not show again"; the default button is
    Cancel, so Enter cancels): what can go wrong, what can be damaged, warranty, your responsibility, how to undo.
    **Power limit above the factory limit:** the cable ratings (PCIe 8-pin 150 W, slot 75 W, 12V-2x6 600 W; two
    8-pin plugs = 375 W in all), how far above factory, and you **type the new number** - every time the new value
    is above factory, also when it lowers one that was higher still. **Clock above +500 MHz:** its own warning and the
    typed number. **Below your suggested floor** (only if an administrator moved the floor deeper): a tick box.
    **Lowering the power limit** at or below factory: a short question ("this direction is safe"). **While LACT
    runs:** "This is a test only: LACT puts its own values back" and a **Test anyway** tick, asked every time and
    only offered when the administrator allows it (`allow-lact-override`); otherwise Apply stays greyed and the text
    says why.
  - **Before anything is sent, the service's own checks run** (as `burner plan`): a change it would refuse is not
    sent, and the reason is shown in plain words - on a card where LACT left -121 mV in the table, every voltage,
    clock or memory change that leaves it there is refused this way, before a request is made.
  - **Refusals in plain words, with the service's own sentence under them:** another value in the card's table
    outside SRS's limits (`foreign-value`, usually LACT's undervolt below the floor - include it in the change, or
    go back to factory settings; a power-limit change alone is refused too), LACT running, a sleeping card (never
    woken), the agreement not accepted for the service (with the command that fixes it), a value outside the
    driver's range, and the others (busy, another tuning program, wrong card, no answer in 30 s: "not known whether
    the card changed").
  - **Three ways back:** **Go back to how it was** (the card's values right before SRS's first change since the PC
    started, kept by SRS's GPU service - see "Kept by the service" below - and taken back if that first change never reached the card; every noted
    value is sent; a value outside SRS's limits is not written back and the dialog says so), **Go back to factory
    settings...** (the driver's own reset, then the factory power limit; when the card does not report its factory
    limit inside its range, the reset alone decides the power limit and the answer says what it moved it to), and **Go back to LACT's settings...** (only
    while LACT runs and its file names the profile in force: LACT's own command `lact cli profile set -- NAME`, run as
    you; with no profile named the button is greyed with the reason beside it - SRS never guesses a name; SRS never
    edits LACT's file or restarts its service).
  - **"Modified from stock" badge:** an orange bar on the page and an orange dot on the tab whenever the card's
    voltage offset, core clock offset or power limit differs from the driver's defaults - whoever set them (SRS,
    LACT, another program; "(set by LACT)" when LACT's saved values are on the card). Read from the card itself, so
    it is right after a crash, and it cannot be switched off. At factory values it reads "Factory settings" in the
    normal colour. The same line is at the top of `burner status` (JSON: `modified_from_stock`, `badge`) and in the
    GPU Information item of saved reports. (The factory memory clock is not known to SRS, so it is not judged.)
  - **Command line:** `sysreport-search burner apply [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ]
    [--power-limit W] [--override-lact] [--confirm WHAT=VALUE]... [--yes]` and `burner restore start|stock|lact`. They
    print the same warnings, check the change the service's way first, and ask on the terminal; scripts pass `--yes`
    and, past a rated limit, one `--confirm WHAT=VALUE` per item (`power=350`, `clock=650`, `voltage=-120`: the same
    number the window makes you type, and it confirms only its own item). Every value named is sent, also one the
    card shows; only an unchanged power limit is left out. Without a terminal and without those, or when the service
    would refuse the change, nothing is sent (exit code 2); a refusal by the service is exit code 1, in plain words.
    When the check before sending cannot be made (the card cannot be read again), nothing is sent: exit 2. `burner
    apply`, `restore` and `profile apply` do not take `--wake` (exit 2, nothing asked or sent): reading a sleeping card
    can wake it, and SRS never wakes a card to change it; `burner status`, `plan`, `profile save` and `search
    forget-crash`, which only read the card, take it. With `--pci ADDR`, `--wake` wakes only that card (the command line
    reads the other cards only when they are awake, and the GPU service, asked with `wake` and a `pci`, wakes only the
    named card, NVML included); without `--pci` (or with `--all`) it wakes every sleeping card. `burner restore start` that has to leave a start value out (below
    SRS's floor, such as LACT's -121 mV, or an NVIDIA start power limit above factory) ends with exit 1 and "Not fully
    back". A factory or highest power limit the card does not report reads "not reported" in `burner plan`, the NVIDIA
    status lines and the power warnings. The main `--help` names `burner profile ...` and `burner startup
    status|on|off|run`.
    Saved reports say "Your Agreement: accepted" without the date.
  - **The pages and their dialogs:** a dialog of an SRS Burner page goes safely with its window (for example when the
    tray's *Quit SRS* closes the window while the dialog is up). Try a setting reads the card again only when none of
    its dialogs is open: a re-read asked for meanwhile waits until the dialog, and the change it confirmed, is done, so
    a confirmed change always goes to the card it was confirmed for, also on a PC with several cards. *Show what would
    change* on an NVIDIA card counts a staged memory clock offset too.
  - Menu -> Benchmarks & Stress -> **SRS Burner (GPU Tuning)...** (was GPU Tuning (Read-Only)...); `--gui-open=gputune`
    and `gpu-tune ...` still work.
  - **Tested** only on a made-up card, with a stand-in service that records every request and with `srs-burnerd`'s
    test build on the made-up driver, and with a stand-in for LACT's command (named `lact`, first on PATH; in a test
    SRS refuses any `lact` installed on the system); never on a real GPU, and `lact cli profile set -- NAME` not yet
    against a real LACT. A read-only look at a real card is next.
    Please report what you see on other cards.
  - For developers: `gpu_tune_gui.c` (the page), `gpu_tune_gui_dlg.h` (the one way the pages run a dialog, and the
    gate of their test scripts: only with `SRS_TESTING=1`, an absolute made-up `SRS_TEST_SYSFS_ROOT` and, for the pages
    that talk to the GPU service, an absolute test socket that is not `/run/srs-burnerd.sock`; `tests/gui_hooks_unit.c`),
    `burner_warn.c` (the warnings and the refusal words, shared by the
    window and the CLI), `burner_agree.h` (the agreement text, shared with `srs-burnerd`); `gpu_tune.c` gains
    `gtune_send` (the only place a change request is built), the agreement, the badge, "how it was" and the LACT
    command. New test `tests/burner-try-test.sh` (`make test-burner-try`): the CLI on a pseudo-terminal, every dialog
    of the page under Xvfb driven by a test script (`SRS_TEST_BURNER_SCRIPT`, honoured only with `SRS_TESTING=1`, a
    made-up /sys and a test socket), the default button of every dialog checked, nothing sent before Apply, the
    flags each confirmation adds, and an end-to-end run through `srs-burnerd`'s test build. `tests/private-bus.sh`
    now starts the private D-Bus bus of the GUI tests with a scratch runtime folder and home, no display, and a
    configuration that activates no service at all (a test run had shown a portal back end, a secret service and
    the document portal started on a test's bus with the real home or display; they were ended, nothing of the
    user's was changed).
- **A crashed window puts the card back by itself: tuning sessions, automatic return and the reset watch
  (3.0).** If SRS's window dies in the middle of tuning - a crash, a freeze, a kill - the card no longer stays on
  the last value it tried. SRS's GPU service notices, waits until no GPU reset has been reported for 15 s, and puts back what the driver's
  table showed when the window began changing it - or, when its own checks would refuse that, says so before the
  first change and asks you to type NO RETURN.
  - **The tuning session.** Before the window's first change, the window opens a *tuning session* with
    `srs-burnerd`; the service notes what the driver's table shows at that moment (the session's *start values*; amdgpu
    shows its *staged* table, which is normally what the card runs) and gives the
    window a name for the session. The window sends a heartbeat ("I am still here") every 5 s, whatever its last
    status read said (one slow status answer does not stop it); every change names
    the session. While a session is open, **only the program that holds it may change that card** (another window,
    `burner apply` or another user is refused with the reason, `session-active`). Closing the window normally ends
    the session and **keeps** what you applied. The page shows a line: "Tuning session: open. If this window closes
    unexpectedly...".
  - **Automatic return.** No heartbeat for **20 s**: the service gives the session up. Then it waits the **quiet
    wait** - 15 s after that, 15 s after the service started (it knows no resets from before), and 15 s after the last
    GPU reset the kernel reported for the card - reads the card, and writes the start values back where they differ.
    **One attempt, as an ordinary change through every check** (its commit is tried once more when the driver
    answers it with an error, see *in detail* below): the driver's ranges, the undervolt floor, no
    overvolt, the clock ceiling, the card's power maximum, every other value the commit sends along
    (`foreign-value`), a sleeping card is not woken, and the LACT gate - with "test anyway" **only if the session
    itself was begun with it** (LACT ran then and the administrator allows it), else not (nobody is there to confirm
    it). **A refusal that passes by itself, with nothing written, is not that attempt:** the service is busy, the GPU
    was just reset, the card is asleep, LACT runs, another GPU tool runs, the agreement or the limits file cannot be
    used, the state folder cannot be written - then it tries again after each quiet wait, **for at most 1 hour**
    (then FAILED, said loudly); meanwhile the card stays held and `burner status` says what it waits for. If it
    cannot - a start value is outside the limits in force now, another program staged a value outside them, the
    card is gone or another card, or the hour is over - **it says so loudly** (an error line in the service's log,
    "Last Automatic Return: FAILED, CHECK THE CARD" in `burner status` and on the page) **and leaves the card
    alone**. The attempt is spent only when its writes begin: right before them the session's record gets
    `returning = 1` (synced to disk); if that cannot be written, nothing is written to the card. So a service that
    stops during the return (a write that hangs, the watchdog) does not try again after its restart: it reports the
    return as failed.
  - **No session that promises a return it cannot make.** When the session begins, the service checks that the
    return of exactly those start values would pass its checks (each value alone, as the return names only those
    that differ). If not - for example LACT left −121 mV in the driver's table, below the −110 mV floor, so no
    voltage or clock value could be committed back; or the floor was moved since - the page says "No automatic return
    for this card now: ..." **before any change**, and the first Apply asks you to **type NO RETURN**; otherwise
    nothing is sent. Then the page shows "Tuning session: open WITHOUT an automatic return" in orange
    (`burner status`: Automatic Return, and the session's `auto_return`). While LACT runs, a session is begun only
    with "test anyway" (every change needs it anyway). Above the factory power limit the card keeps whole percent of its firmware limit, so a start
    value there may come back one step (about 1 %) lower, as for every change.
  - **The reset watch.** The service listens for the kernel's own device events for graphics cards: in Linux 7.4
    amdgpu has a "WEDGED" event sent after it recovered a card from a reset of one ring (queue), a soft reset of one
    IP block, a full reset (gpu_recover), or a reset of user queues or compute (kfd) queues; a removed card
    sends "remove". A hang the driver settles by "soft recovery" (nothing reset) sends none, nor does a recovery that
    failed, so the watch is one source of the quiet wait, not the only reset detector. **After a reset nothing is
    written to that card for 15 s** (`reset-wait`: "the GPU was just reset"); the page says so. A reset reported
    **during** a change stops its remaining writes, and SRS does not write anything back into the card then either. Only events the kernel itself sent count, so no program can fake one; events
    the kernel could not deliver count as a reset of every card. `sysreport-search burner events` lists them.
    *Why not the kernel log:* reading `/dev/kmsg` would need the service's device sandbox opened, its kernel-log
    protection switched off and, where `kernel.dmesg_restrict = 1`, a capability; the device events need none of that
    (the unit only adds the address family `AF_NETLINK`). *What it cannot see:* a reset the driver could not recover,
    a kernel whose amdgpu does not send the event yet (older kernels), and anything before the service started -
    which is why the return always waits the quiet time anyway.
  - **"Go back to how it was" lives in the service now:** the card's values right before SRS's first change since
    the PC started, noted by the service right before a change that passed every check, and taken back when nothing
    of that change reached the card. The window and `burner restore start` read it from the service
    (`burner status --json`: `how_it_was`). A `~/.local/state/srs/burner-start-*.txt` file left by a development
    build of 3.0 is not used; you may delete it.
  - **Kept over a restart of the service:** the open session and "how it was" are kept in `/var/lib/srs-burnerd`
    (root's only) with the boot's id. A session goes on after a restart (its window has 20 s to answer, else it is put
    back); a record of an earlier boot is dropped (the PC restarted, so the card started at its factory or LACT values),
    and so is one whose last heartbeat is more than **10 minutes** old (the service was stopped, `systemctl stop`,
    for that long: nothing is put back hours later; an error line says so).
  - **LACT fingerprint:** before a change SRS keeps a copy of LACT's settings file (`/etc/lact/config.yaml`, world
    readable) in `~/.local/share/srs/lact-backups/` (only when it differs from the last copy). If the file changed
    after SRS's last change of this boot, the page and `burner status` show a red line with the copy's name and the
    lines that differ. SRS still never writes that file.
  - **`burner status`** shows "How It Was", the tuning session, the last automatic return and the reset watch (JSON:
    `how_it_was`, `session`, `last_return`, `reset_watch`, `lact.changed_since_srs_change`, `lact.backup`).
    **New: `sysreport-search burner events [--pci ADDR] [--json]`.**
  - **`srs-burnerd` protocol 1.2:** `tuning_session_begin` / `_heartbeat` / `_end` (`restore`: `start` or `keep`),
    `gpu_reset_events`; every change request may carry `session`; `gpu_capabilities` gives `start_values`,
    `session`, `reset_wait_s`; `status` gives `session`, `last_return`, `reset_watch`. New refusal codes:
    `session-active`, `session-returning`, `no-session`, `not-yours`, `reset-wait`, `no-auto-return`,
    `state-unwritable`. `tuning_session_begin` takes `override_lact` and `accept_no_return`; `gpu_capabilities` gives
    `auto_return` (`yes`, `test-anyway`, `no`) and `auto_return_why`; the session in `status` gives `auto_return`,
    `override_lact`, `return_tries`, `return_waits_for`, `return_gives_up_in_s`. See `srs-burnerd(8)`.
  - **Tested** only on a made-up card with `srs-burnerd`'s test build and the made-up driver: clients killed with
    `kill -9` (also the window, under Xvfb), made-up kernel device events (the test build reads them from a file and
    never opens the kernel's socket), the real 20 s and 15 s waits, every refused return checked to write nothing.
    Not yet seen on a real PC: that the kernel's events reach the service inside its sandbox, and the first real
    automatic return (still to be checked). Please report what you see.
  - For developers: `burnerd_session.c` (sessions, the return, "how it was", the records), `burnerd_watch.c` (the
    reset watch); `tests/burnerd-session-test.sh` (part of `make test-burnerd`, about 2 minutes); the fuzz target
    also reads its input as a kernel device event; the test build's switches `SRS_BURNERD_STATE`,
    `SRS_BURNERD_TEST_UEVENTS`, `SRS_BURNERD_TEST_HEARTBEAT_MS`, `SRS_BURNERD_TEST_QUIET_MS`,
    `SRS_BURNERD_TEST_STALE_MS`, `SRS_BURNERD_TEST_GIVE_UP_MS` (all compiled out of a release build, the feed of
    made-up device events included; `make test-burnerd` checks the release binary). Tux Burner had planned this for a later version; it was built here, in SRS only.
  - **The automatic return, in detail:** it never puts the values you were trying back on the card. When the driver
    answers its commit with an error (the commit may or may not have reached the card), it commits the start values
    once more while the card still shows them staged; when that fails too, it writes nothing more, ends as FAILED and
    says that the start values may or may not have reached the card, with the way back (`burner restore start`,
    `burner restore stock`, or restart the PC). A power limit the return's own write moved is written back to its
    start value, never to the trial one. A fan "r" of the return answered with an error counts as the attempt unless
    the curve then reads as the card's own. The return waits for a change still being written before it reads the
    card, and so does ending a session with "start values", so a change still landing is never missed (and never
    reported as "already had the start values"). A change that names a session must name the card
    the session began on (its PCI address and its four ids). A passing refusal (the service busy, a GPU reset just
    now, the card asleep) never uses up the one return attempt; the begin's dry run and NO RETURN above; the record's "returning" note is
    checked before anything is written; a user id above 2^31 in a record is read correctly (also on 32-bit
    builds); a session record left by a stopped service is dropped after 10 minutes instead of returning later;
    resets reported during a change or its set-back stop the writes; the write lock waits on the monotonic clock
    (a clock change cannot make it wait longer or give up at once); the fuzz target reaches the open session again
    (the session name lost its first digit); the unit says why `PrivateUsers=` must never be added (the kernel's
    device events would no longer reach the service). The window's heartbeat stays on the GTK main loop on purpose
    (a frozen window counts as gone, logout and kill lead to the return), so nothing in the window may block that
    loop for 20 s. Checked: the GPU Tuning page's own paths, and every place that waits for a person or for
    `systemctl`: the password prompts of **Refresh root data at boot** and **ACPI method evaluation** now keep the loop
    turning, and `systemctl --user` calls (Startup Apps, the power recorder) are cut off after 10 s. Not checked yet:
    report sections that run their tools from the main loop (a section that took 20 s while a session is open would
    still give it up; still to be checked).

- **Find a safe undervolt (3.0) - at your own risk: this search CAN CRASH THE PC OR THE GRAPHICS DRIVER.
  Save your work first.** SRS lowers the card's voltage offset step by step and loads the card with GPU Burnin at
  every step, until a step fails; then it suggests the deepest value that passed plus a safety margin. A new page of
  the SRS Burner tab (**Find a safe undervolt**, beside Try a setting) and a new command,
  `sysreport-search burner search undervolt`.
  - **How a search goes.** By default 0 mV, −10, −20 ... down to SRS's GPU service's undervolt floor (−110 mV), 60 s
    of GPU Burnin at every value, stop at the **first failure**. Then nothing is written until the reset watches were
    quiet for 15 s, the card is **stepped back to the last value that passed**, and the **suggestion** - that value
    plus **20 mV** back toward factory, **never deeper than −110 mV and never above 0 mV** - gets a **final check**
    (10 minutes of load at the suggestion, 60 s load / 15 s pause). At the end the tuning session's return puts the
    card back on **the values it had when the search began**. The suggestion counts as "checked" only after the
    final check passed; if the final check fails, nothing is suggested.
  - **Every step goes through `srs-burnerd`** (one tuning session for the whole search, every value through its
    planner and all its checks: the floor, the driver's range, no overvolt, the LACT gate, the card's identity,
    read-back). A value the service refuses because of a limit ends the search there - a limit, not a failure. The
    search changes **only the voltage offset: never the power limit** (it never raises it), the clocks or the fans.
  - **What fails a step** (every source a normal user can read): wrong results (GPU Burnin exit 11, or wrong
    results counted with exit 0); the GPU stopped answering, device lost or a runtime error (exit 13); a GPU reset or
    ring timeout in the kernel log, seen by GPU Burnin itself (exit 14) **or by the search's own reader of the kernel
    log**; a reset of **this card** (or a lost event) reported by SRS's GPU service's reset watch (on a PC with one
    graphics card, a reset SRS cannot pin on a card counts as this card's); the test **hung** (no result within the
    planned seconds + 35 s: it is ended); the test did not end even after SIGKILL (**stuck** in the graphics
    driver); the test **crashed**; the **card disappeared** from `/sys` (during a step, or between two steps). Exit 0
    counts as a pass only with a JSON result that says so. *Without a verdict* (the search ends and nothing is marked
    bad; nothing is suggested, except - after Stop or the temperature limit - at most a labelled partial suggestion):
    the temperature limit (95 °C by default: a cooling limit, not a stability verdict), Stop, a test that could not
    start or did not run as asked, the service ending the session, another card's reset, a reset SRS cannot pin on
    this card (two or more cards), the service restarting or stopping. *The kernel log* (`/dev/kmsg`) is readable by a
    normal user only when `kernel.dmesg_restrict = 0`; otherwise the search says so plainly and relies on the
    service's reset watch and the test's own checks. The kernel-log line "Failed to initialize parser" (a program
    still using a GPU context that an earlier reset took away; amdgpu writes it at every try) is listed but does not
    count as a GPU reset - not in a step, a pause, the quiet wait or the final check.
  - **The floor stays where it is.** A search never goes past −110 mV by default. Deeper only when the administrator
    moved the service's floor (`srs-burnerd --set-limit`, with its strong warning) **and** you type the last value
    again (`--to -130 --confirm to=-130`; the window offers no deeper value).
  - **A step that never finished is remembered.** Before every step a marker is written to disk. If the PC locks
    up or restarts (or the search is killed) during a step, the next search shows "The last search did not finish:
    the step at −70 mV was running" and **stops one step above it** until you forget it (**Forget this step...** /
    `burner search forget-crash`, which warns that the value was not proven safe). If SRS itself dies, SRS's GPU
    service puts the start values back by itself (see the tuning session above).
  - **One search at a time**, and none on a card whose values the service could not put back by itself (for
    example while LACT's −121 mV is in the driver's table), none while LACT runs unless the administrator allows
    "test anyway" (command line: `--override-lact`), none without your one-time agreement.
  - **The page:** the numbers filled in (values, seconds, margin, final check, the most minutes of full load - the
    whole search takes somewhat longer), the warning (it can crash the PC or the driver; save your work first; full load; damage; warranty; your decision;
    how it is undone), Options (seconds per step, final check minutes, first and last value), Start only after
    "I have saved my work" is ticked and the warning confirmed (Cancel is the default), Stop, a live table (value,
    result, seconds, hottest, power, speed), a plot (value and speed over time), the result, the history. The
    search runs as its own process: **the window can be closed and opened again** during a search and follows it
    again. While a search runs, Try a setting is locked and says why. A search started from the window opens its
    `start.txt` once (`O_NOFOLLOW`) and hands the search that open file.
  - **Command line:** `burner search undervolt [--pci ADDR] [--start MV] [--step MV] [--to MV] [--seconds N]
    [--margin MV] [--final-check S] [--final-load S] [--final-pause S] [--backend B] [--limit C] [--override-lact]
    [--confirm to=MV] [--plan] [--yes] [--events]`, `burner search stop` (it takes nothing after it: `stop --help`
    prints the help and stops nothing, any other word is a wrong option, exit 2), `burner search forget-crash`,
    `burner history [--json]`. `--plan` shows the values and limits and changes nothing; `--events` prints one JSON
    line per event (the same lines the window reads). Exit codes: 0 a suggestion, 1 none (or only a partial one,
    or the card is not confirmed back on its start values), 2 not started. The end says whether the card reads its
    start values again; if not (the card disappeared, the return failed or is still pending), the page says so in orange, the summary and
    the run record (`card_returned`) say so, and the exit code is 1.
  - **Files:** `~/.local/state/srs/burner-runs/RUN.json` (the run record: every step), `RUN.jsonl` (the event
    log), `RUN.log` (GPU Burnin's messages); `~/.local/share/srs/burner-results/RUN.json` - **the result record**
    (format `srs-burner-result` 1: the card's identity, the value, checked or not and how) that SRS's profiles
    (a later version) will import; until then SRS keeps it, and you can use the value with Try a setting.
  - **Tested** only on a made-up card with `srs-burnerd`'s test build: a scripted stand-in for GPU Burnin ended every
    step every way listed above, and each search gave the expected suggestion; one whole search with the real GPU
    Burnin on lavapipe (Mesa's CPU renderer, 3 steps of 2 s); the page under Xvfb on a private bus. **Not yet run on
    a real graphics card** (the first real search is still to come: a short one, 0 to −60 mV with 30 s steps, then a
    full one).
  - **Lock-ups, markers and the step back.**
    - *A lock-up right after a failure is remembered too.* The marker now stays until the card is confirmed off the
      value: the step passed, the step back worked, or the start values are confirmed back. Before, it was removed as
      soon as the step ended, so a lock-up in the wait after a failed step left nothing. The run record is written
      when the session opens and after every step ("not finished"), so the history shows such a search as well.
    - *Another card cannot hide this card's trouble.* The search's own reader of the kernel log counts each card's
      lines without a cap (before, it went blind after 32 lines of any card); GPU Burnin's `--watch-kernel` too.
    - *Another card's reset no longer fails a step*: SRS asks the GPU service which card a reset was
      about. This card's reset, or a lost event, fails the step; another card's, or one SRS cannot pin on this card,
      gives it no verdict. A service that restarted during a step gives no verdict. One slow answer
      of the service no longer switches its reset watch off for the whole step, and a step says when the watch could
      not be read.
    - *When SRS's GPU service stops running*, the search ends within about 30 s (15 s to notice, up to 15 s for the
      step test) and says plainly that nothing can put the card back until the service runs again (a restart of the PC
      gives factory values, or LACT's if LACT applies its own at start-up). Before, it promised a return that could
      not happen.
    - *Stop is prompt and honest.* Stop and Ctrl+C no longer turn a request to the service into a false "no answer"
      (a failed change, a skipped step back, a false "NOT confirmed back"). Stop ends the step at once, with no quiet
      wait, step back or final check of its own: the session's return puts the start values back (the service waits
      for quiet first after a reset). The guide, the CLI reference and the man page now say so.
    - *A partial suggestion after Stop or the temperature limit*: the deepest value that passed
      plus the margin, never deeper than −110 mV, labelled "partial - not checked by the final check". It is not the
      suggestion: no result record, exit code 1. The 95 °C limit stays; messages and the guide say that GPU Burnin
      compares the **hotspot (junction)** temperature when the card has that sensor.
    - *A search that did not start* no longer shows "card NOT confirmed back". It says which values the card is on
      now and, when Start ended a Try a setting trial first, how to put the card back. A failed step back is shown as
      failed.
    - Smaller: `--plan` makes no file, folder or lock and works while a search runs; a marker SRS cannot read is
      kept as "a step at an unknown value never finished" (no search until it is forgotten) instead of being
      deleted; forgetting a step happens under the search lock; a step test that does not end even after SIGKILL is
      killed again and reaped, and no second GPU Burnin starts beside it; the step test dies with its runner
      (parent-death signal); the runner reads at most 64 KiB of the step test's output per tick; the final check's
      pause asks the service every 2 s (not 4 times a second) and names a reset the service saw correctly;
      `--events --yes` prints the warning too (on standard error); the made-up `/sys` of the tests is used only with
      `SRS_TESTING=1`; event lines are shortened before escaping (never cut in an escape), and the page reads lines
      of any length; a suggestion is never deeper than −110 mV, whatever the service reports.
    - Tests: `tests/burner-search-test.sh` adds 40 other-card ring timeouts, another card's reset, the marker after
      a lost card, 70 resets of another card (more than the service keeps), Stop in the quiet wait, signals during the return, a kill in the quiet wait, the service stopping
      and restarting, a stuck step test (test switch `SRS_TEST_STEP_STUCK_S`), the parent-death signal, `--plan`
      during a search and without folders, a damaged marker, control characters in a reason, the partial suggestion;
      the page test follows a failed step back, a 30000-byte line and a search that did not start; the unit test
      the new judge words and event fields.
  - **The final check and the steps judge alike, and smaller fixes.**
    - *The final check and the steps judge alike*: a GPU reset SRS cannot pin on this
      card, or a restart of SRS's GPU service, during the final check now **withdraws** the suggestion (no result
      record, exit 1, said plainly); only another card's reset keeps it, as "not checked". The pause between two
      loads is judged by the same rules, in the same order, as a step.
    - *A restart of SRS's GPU service is always seen.* Its status now carries a new random `start_id` at every start
      (an added field; the agreement stays at version 1, the protocol at 1.2, an older service still works); a lower
      reset or event count counts too. Before, a restart with no reset before or after went unnoticed.
    - *A test that does not end even after SIGKILL* is a failure of its own (`stuck`), judged before the endings
      without a verdict: another card's reset at the same moment can no longer hide it.
    - *The marker is kept whenever the card may have changed.* Only a refusal that comes before SRS's GPU service
      writes anything removes it; `write-failed`, `read-back`, no answer and unknown codes keep it. A card gone between
      two steps leaves the marker of the value set last. After a step back that did not work, the marker names the
      suggestion once it is set. A search that ends without the card confirmed back says so in the marker, so the
      note reads "the search was stopped" or "ended" instead of "the PC locked up".
    - *Stop after the steps gives only a partial suggestion.* Stop (or the temperature limit) in the wait after a
      failure, the step back or the final check, before the final check passed: a partial suggestion, labelled, no
      result record, exit 1. Before, it gave a full suggestion with exit 0.
    - *On a PC with one graphics card,* a reset SRS cannot pin on a card counts as this card's (a failure).
    - *The kernel log never gives a blank reason:* when this card's lines were pushed out by another card's, GPU
      Burnin names this card's first line (kept apart) and how many there were ("older lines no longer kept").
    - *A return the kernel keeps postponing is bounded.* SRS's GPU service counts its 1 hour from the first time the
      return fell due, also when it only waited for quiet; a card reset more often than every 15 s is given up after
      1 hour (an error line, nothing written); `burner status` shows the postponed return. `burner status` shows a
      given-up session (and "none open") again (a development build of 3.0 showed a Tuning Session line only while one
      was open).
    - Smaller: forget-crash takes the search lock first and removes nothing while a search runs; the lock file's
      process id is cleared when a search ends (so `burner search stop` never signals an old id); a note with a
      value no search writes counts as an unknown value; the time of a reset-watch reading is taken before the
      request; a step whose test could not be started always says why; a service found gone gets one last request
      to put the card back, and the search's words say it ends within about 30 s (15 s to notice, up to 15 s for the
      step test to end).
    - Tests: the search test adds a 0 -> 0 restart of the service (seen by the start id), two cards
      (unknown resets: no verdict) and one card (the same resets: a failure), the final check with resets of another
      card (kept) and resets SRS cannot pin (withdrawn), a refused step back and the marker during the final check,
      Stop in the quiet wait (partial only), forget-crash during a search, the lock text, a 99999 mV marker, a card
      gone between two steps (test switch `SRS_TEST_GONE_BEFORE`), Stop while the service is gone; the session test a
      return postponed by resets that never stop; the unit test the stuck input, the pause and the kernel-log
      summary after a flood.
  - **A pass is confirmed, the reset watch must listen, the files must be writable.**
    - *The search never sends a value without its tuning session.* Before, when SRS's GPU service had ended the
      session while the search waited to set a value (it was stalled for more than 35 s), the next try went out
      without the session and the card could end on that value with nothing to put it back. Now nothing more is sent
      once the session has ended; the end says whether the service's own return put the card back, and if it cannot
      tell, that nothing else will. "SRS's GPU service puts them back by itself" is said only while the service still
      holds a session for the card.
    - *A pass is confirmed.* A step (or a load of the final check) passes only when, after its test ended, the service
      answers a heartbeat of the session with "open", its reset watch was read and the card reads the tested value;
      otherwise the step has no verdict (`session-unconfirmed`). Before, a search stalled past the session's timeout
      could count a step as passed although the card had been put back in the middle of it. A session lost (or the
      service gone) before the final check that was asked for passed gives no more than Stop: a partial suggestion at
      most. The end and the page say "puts them back by itself", "nothing will put them back" or "cannot tell", as the
      service's session for the card is. After a step ends `session-unconfirmed` because another program changed or
      staged another of the card's values, the search does not step back (that commit would send the other program's
      value to the card too) and runs no final check; the session's return writes every start value, and the window
      and the event log say the step back was skipped. One unreadable read of the card's folder during a pause gives no
      verdict (`card-unreadable`); a card that was gone for a moment stays a failure.
    - *The service's reset watch must listen.* A search does not start when it does not (or cannot be read);
      `--without-service-watch` searches anyway, less safely, and says so at the start. The page never offers it.
    - *The search's files must be writable.* The state folder, the runs folder and the results folder are tried
      before the session opens (no search when one cannot take a file); a marker, event log or run record that cannot
      be written during the search ends it without a verdict (`files-unwritable`, nothing suggested), and a record path
      is printed only when the record was written. The page says "did not start" only when the search really did
      not start, and says so before it ends a Try a setting session when the runs folder cannot be written.
    - SRS's GPU service: `kept_on_disk` now says whether the session's record was really written (a search does not
      start when it was not); a return whose first write never reached the driver (a GPU reset or sleep right before
      it) is not counted as its one attempt; a session that was given up stays given up across a restart of the
      service, and its hour runs on (before, it opened again, or was dropped after 10 minutes with a wrong reason);
      the last return names the session it was of (`session_id`, a public id; never the secret name), so a search no
      longer takes another session's return, or none at all, for its own; the postponement names lost events and the
      service's own start too, clears once the return is tried, and is logged also when the program asked for the
      start values right after a reset; a long change counts as a heartbeat when it ends; the list of running
      programs and a card's power state now fail closed when they cannot be read.
    - Smaller: a folder of the card that cannot be read (no file descriptor left) gives no verdict
      (`card-unreadable`) instead of "the card disappeared"; a helper the step test leaves behind can no longer keep
      the search in the step (its process group is ended, its output read for at most 1 s more); a result line
      without its newline counts, a later line that merely contains "tool" does not; a PCI address with a 5-digit
      domain is read whole (`10000:03:00.0` is not `0000:03:00.0`); standard input, output and error are opened on
      /dev/null when they are closed; Stop just before a value is sent stops it; `burner search stop` signals only the
      process that holds the lock; the made-up kernel log of the tests is read only with `SRS_TESTING=1`; a second
      GPU reset within 10 s is counted (the quiet wait follows the last one); a strerror after a failed write names
      the right reason; the Stop button's tooltip says what Stop does; the page no longer prints "No suggestion"
      twice; "passed (65 s)" instead of "passed: passed (65 s)".
    - Tests: the runner stalled past the session's timeout in a step and in the step back's retries; the watch that
      does not listen and `--without-service-watch`; `kept_on_disk` false; read-only folders before and during a
      search; an unreadable card folder; a helper left behind (in the group, and in a session of its own), a last line
      without newline, a stray "tool" line, another PCI domain; no new process, no pipe; SIGINT, SIGHUP, Stop with a
      test that ignores SIGTERM; standard output closed; five searches at once; a reset, a restart of the service and
      Stop in the final check's pause, a restart during one of its loads; the service gone and back before the last
      try. The session test: the public id and `session_id`, `kept_on_disk` false, a given-up session across a restart
      (within and past its hour), a reset between the return's note and its first write, the postponement cleared and
      logged, the fail-closed readers. The unit test: the confirmed pass, the unreadable card, the reset watch's
      decisions (moved into `burner_search.c`), the 5-digit domain, the merged reset lines and GPU Burnin's print of
      this card's lines (moved into `kmsg_watch.c`). The page's test sees the portals again (it read the 15-character
      process names) and tries a runs folder that cannot be written. `make test-asan` skips the lavapipe chain
      (`SRS_TEST_SKIP_LAVAPIPE=1`), so the two targets run it once. New test switches: `SRS_TEST_STEP_NOPIPE`,
      `SRS_TEST_CARD_UNREADABLE` (runner), `SRS_BURNERD_TEST_RETURN_PAUSE_MS` (the service's test build).
  - **The kernel log, the quiet wait and the plan, checked once more** (every search).
    - *After a failure*, when the reset watches are still not quiet after 5 minutes (a reset or ring timeout again and
      again), nothing more is written - no step back, no final check ("not run ... - the suggestion is withdrawn") -
      and **the suggestion is withdrawn** (no result record, exit 1, also with `--final-check 0`), as a reset SRS cannot
      rule out in the final check withdraws it; the session's return puts the start values back.
    - *The kernel log:* a GPU reset or ring timeout logged while a value is being set counts for that value's step (the
      search's reader keeps one position from before the first change). Lines a reader lost - the search's own, or GPU
      Burnin's watch in the step - give the step no verdict (`kernel-log-gap`). A line with no PCI address counts for
      every card; with All GPUs every GPU's lines count; the host name and UUIDs are masked in the lines kept.
    - *A step whose GPU Burnin set-up took more than half of it* has no verdict (`load-too-short`): make the steps longer.
    - *`burner search`:* the search that runs is the plan shown before "Type yes" - the same card and values, else it
      does not start (exit 2); a `--run-id` used before is refused (exit 2), so an older checked result cannot sit
      beside a newer run; the step marker counts as written only when its folder was synced too (a folder that cannot
      be synced ends the search without a verdict); a test-mode search needs a made-up /sys and a test socket.
  - For developers: `gpu_tune_run.c` (the runner), `burner_search.c` (the pure part: axes, plan, judge,
    suggestion, event lines, records; a memory-clock or core-clock axis is one more row of its axis table plus its
    own judge), `tjson.c` (the JSON reader, moved out of `gpu_tune.c`), `gpu_tune_search_gui.c` (the page);
    `make test-search` (unit test, `tests/burner-search-test.sh` with `tests/fake-step.sh`, the lavapipe chain,
    `tests/burner-search-gui-test.sh`); the search test is also run under ASan (`make test-asan`); the fuzz target
    also reads its input as a step result, an event line and a run record. Test switches (only with
    `SRS_TESTING=1`): `SRS_TEST_STEP_CMD`, `SRS_TEST_STEP_NO_PCI`, `SRS_TEST_SEARCH_QUIET_MS`,
    `SRS_TEST_SEARCH_GRACE_S`, `SRS_TEST_STEP_STUCK_S`, `SRS_TEST_GONE_BEFORE`, `SRS_TEST_STEP_NOPIPE`, `SRS_TEST_CARD_UNREADABLE`, `SRS_TEST_KWATCH_TAIL_S`, `SRS_TEST_SEARCH_QUIET_MAX_S`. Based on Tux Burner's AMD Auto-UV ladder (`auto_uv/amd_sweep.py`), rewritten in C
    (see CREDITS).
- **Find a safe overclock and Find best efficiency (3.0) - at your own risk: the overclock search CAN CRASH THE
  PC OR THE GRAPHICS DRIVER, and overclocking can shorten a card's life and void its warranty. Save your work
  first.** Two new pages of the SRS Burner tab and two new commands, `sysreport-search burner search overclock`
  and `burner search efficiency`. They are the same search runner as Find a safe undervolt, on another value:
  the same tuning session, the same checks by SRS's GPU service for every value, the same failure list, marker,
  quiet wait, step back, final check and endings.
  - **Find a safe overclock.** The core clock offset goes up in 25 MHz steps from the offset the card has now (0
    if it has none), with GPU Burnin at every step, up to the service's clock ceiling at the latest. The
    suggestion is the highest value that passed minus a 50 MHz margin, with a final check; the card ends on the
    values it had.
    - **It changes only the clock offset.** It never raises the power limit and never raises the voltage - it
      sends neither - and SRS never suggests more power.
    - **The speed rule.** A step that passes but is more than 2 % slower than the step before (or 4 % slower than
      the fastest step so far) ends the search: a faster clock with a lower speed means the card is past its
      useful point. The suggestion comes from the values before it. `--drop` changes the 2 %.
    - **The pause at the suggested cap (+500 MHz).** Before the first value above +500 MHz the search stops and
      waits, with the card on the last value that passed. It goes on only when you type a number then - the
      search's last value, the same typed confirmation Try a setting asks above the cap: in the window's dialog
      (its default button decides nothing), on the search's terminal, or with `burner search continue --confirm
      to=MHZ`. Nothing given before the pause answers it (not `--yes`, no option, nothing typed ahead on the terminal). No answer in 10 minutes, or
      "End the search here" / `continue --no`, ends the search at the cap with its suggestion. A GPU reset
      during the wait counts as a failure of the value the card waited on.
    - **A suggestion above +500 MHz** exists only after that typed number. The result says so, and such a value
      still asks for the typed number when it is applied, cannot be a start-up profile and cannot be saved for
      LACT.
  - **Find best efficiency.** A table, not a hunt for a failure: a few **lower** power limits, the speed and the
    power the card draws at each, and the work per watt. SRS suggests the limit that did the most work per watt
    while keeping 90 % of the first row's speed (`--keep`), with a final check.
    - **It only lowers the power limit.** No value above the limit the card has now, and none above its factory
      limit, is planned, sent or suggested. When another program raised the limit above factory, the table
      starts at the factory limit; the higher limit comes back only as "the values the card had" at the end.
    - A row that fails ends the search with no suggestion (lowering power does not make a card unstable, so the
      card is not stable as it is set). A stopped or unfinished table gives no suggestion, not even a partial one.
    - A card that reports no power draw or no factory power limit is not searched.
  - **Results as profiles.** Import a search result now takes the result of each search - only the value that
    search finds. A clock offset above +500 MHz is imported only when its record says the number was typed at
    the pause; a power limit only when it is below the limit the card had and at or below the factory limit, and
    the factory limit is read again from the card itself (a result for a card that is not there is refused).
  - **A step that never finished is kept per search.** The marker is still one file per card, but it names its
    search: a marker left by an overclock search becomes the overclock search's note before any other search
    writes its own (before, a second kind of search would have overwritten it unread). `burner status`, the
    pages and `burner search forget-crash [undervolt|overclock|efficiency]` show and forget each one by itself.
    An overclock search stops one step **below** its note. A marker SRS cannot read counts for every search.
  - **The window.** Each search has its own page of the SRS Burner tab, beside Try a setting, Profiles and Report
    (short tab names, each page headed with its full name; the tabs' names now are those of the VRAM speed entry
    below).
  - **Command line.** `burner search overclock [--start MHZ] [--step MHZ] [--to MHZ] [--margin MHZ] [--drop PCT]`,
    `burner search efficiency [--start W] [--step W] [--to W] [--keep PCT]`, `burner search continue --confirm
    to=MHZ | --no`, `burner search forget-crash [undervolt|overclock|efficiency]`. New words in the records and
    event lines: failures `speed-drop`, `no-speed`, `no-power`; ending `cap`; events `pause` and `pause_end`; a
    step's `watts`; `past_cap_confirmed` in the records and `past_cap` in the `search_end` event. `burner auto-oc` and `burner efficiency` (never built) now name the new
    commands.
  - **Tested on a made-up card only.** Every search of these two kinds ran against the GPU service's test build
    on a made-up card, with a stand-in for GPU Burnin that loads nothing and reports the speeds and power draws
    the test asks for. **The real GPU Burnin was not run in these searches - not on a real card and not on a
    software renderer - and no real graphics card was changed.** Still to be checked on a real card: whether
    GPU Burnin's speed readings are steady enough for the 2 % rule (if not, the search ends too early, never too
    late), the power draw a real card reports under load, and how a real card behaves at and above +500 MHz.
    Other AMD generations, NVIDIA and Intel cards are not searched; if something looks wrong, please open an
    issue with what the page showed and which card it was.

- **The overclock and efficiency searches and the profiles, checked once more (3.0).** Fixes to the two new
  searches and the profiles.
  - **"Checked" no longer adds up.** A search tests one value while the card's other values stay as they are. A
    profile made from its result now keeps those other values as **checked with** (in its file, `checked_with`,
    and in its note; `profile show` and the import show them), and *checked* holds only with them. Before, an
    undervolt profile (−90 mV) and an overclock profile found at 0 mV could both be applied, and the card ran a
    pair no search had tested, with both called checked. Now, when a checked profile is applied and the card's
    voltage offset is lower, its clock offset or memory clock higher, or its power limit different than during
    its search, SRS says so plainly and that apply counts as **not checked** (it is still allowed, with every
    warning of an unchecked change). **Use at start-up...** / `burner startup on` refuses such a profile (it
    compares with the card's factory values: 0 mV, 0 MHz, the factory power limit), and at login `burner startup
    run` compares again with the card as it is then and skips the apply, saying why, when they differ or the
    profile's file is gone or has other values. A checked profile made by a development build of 3.0 has no
    *checked with* values: it counts as not checked and cannot be a start-up profile. These checks are made by
    SRS's window and command line; SRS's GPU service is unchanged.
  - **The pause's answer.** The first confirmation stands (a second is not sent: "... was already sent (the first one stands)"),
    and a decline always wins over a confirmation the search has not read yet - before, the last answer written
    won while both callers reported success. `burner search continue` now says **Sent**, waits about 3 s for the
    search's own outcome and prints it (exit 1 when the search did the other thing or has not answered yet); the
    window's dialog says *Sent* too. A decline is its own file (`RUN.decline`). Left-over pause and answer files
    are removed at the next search's start.
  - **The search's own terminal.** A line longer than 79 characters is no longer split (its end could be taken
    as the number): the whole line is not the number. Ctrl-D now says that the terminal gave up. The terminal is
    asked only when both the search's input and its output are the terminal it runs in the foreground of (with
    its output going to a file, the question went into the file before); typed-ahead text is thrown away right
    before the question.
  - **Readings SRS does not trust (efficiency).** A row whose mean power draw is below 30 % or above 110 % of
    its power limit, or whose power readings cover less than half of its samples or stop before half of the row, has no verdict (new failure word
    `power-implausible`) and nothing is suggested - before, one row reporting 1 W became a checked suggestion. A
    speed that is not a finite number, or is above 100 million GFLOPS, counts as no speed. Only a whole table gives a
    suggestion (not one that ended at a limit of the service). The default table stops at the higher of the
    card's lowest power limit and half of its factory limit (a driver that reports 0 W as its lowest no longer
    gives a table down to a few watts); the step is a fifth of the way to the last row.
  - **A card above its factory power limit (efficiency).** The plan, the start message, the page and the result
    now say it in one line: the table starts at the factory limit, the share of full speed is measured against
    the factory row, and at the end SRS's GPU service puts the higher start limit back (the card's own start
    value, not a suggestion).
  - **The efficiency result's numbers were cut** in the summary, `burner history` and the page ("... (100.0
    GFLOPS, 300;"). They are whole now.
  - **"Back on its start values"** no longer needs a readable voltage offset: each value is compared only when it
    was readable at the start, and the search's own value must read back. An efficiency search on a card without
    a voltage-offset line could never be confirmed back before.
  - **Steps that never finished.** A marker SRS cannot read is now forgotten once per search (before, one
    `forget-crash undervolt` also unblocked the other two). A search does not start when an earlier search's
    marker could not be turned into its note, so it is never overwritten. A search killed while it waits at the
    pause leaves a note that says so. `burner status` and `--plan` now take the more careful of a note and a
    marker (they took the less careful one).
  - **The page and the history.** The search page follows a search started from the command line while it is
    open (and says which search runs when it is another kind); the pause dialog closes by itself when the search
    ends. `burner history`'s Range column is as wide as its longest range, and the efficiency range shows the last
    planned row. `--help` lists the overclock, efficiency and continue commands.
  - **Words.** The text that said a checked profile is "a Find a safe undervolt result", that every later search
    stops "one step above" a step that never finished, and that a result naming "another value than the voltage
    offset" is refused now says what the three searches do. The overclock part of the guide no longer promises
    that a higher clock cannot draw more than the power limit. The guide now carries SRS's copyright line.

- **Find best VRAM speed and GPU Burnin's VRAM pattern load (3.0) - at your own risk: the search CAN CRASH THE PC
  OR THE GRAPHICS DRIVER, video memory clocked too fast can give wrong data without any error message, and
  overclocking the memory can shorten a card's life and void its warranty. Save your work first.** A new page of the
  SRS Burner tab (**VRAM speed**), a new command `sysreport-search burner search vram`, and a new GPU Burnin load,
  `gpu-burn --load vram`.
  - **GPU Burnin's VRAM pattern load (checked).** Most of the free video memory is filled with changing
    patterns - an address hash, its inverse, a checkerboard, a walking one - part by part. How much: on a graphics
    card 70 % of what the driver reports free; half of the video memory when the driver gives no free figure; on an
    integrated GPU at most 512 MiB; on a software renderer 32 MiB. A driver that says nothing is free: the run does
    not start (exit 12). On a graphics card it needs at least 512 MiB to fill (checked on the size worked out and on
    what the driver gave), else it does not start (exit 12), because a smaller fill can sit in the GPU's cache; from
    512 MiB to 1 GiB it runs, and the result says plainly that only part of the video memory was tested and how much
    (report, history line, CLI note, JSON `partial_fill`, VRAM search step). With All GPUs, a card whose fill is
    refused is marked COULD NOT START and the others go on. Every value is read back and compared with what was written there the pass before; **the
    first wrong value fails the run at once**, like the matrix load's wrong results (exit 11 with `--json`). At the
    end a **bandwidth probe** times seven runs of copies of a 256 MiB buffer inside video memory and reports the
    median in GB/s; a probe whose buffer had to shrink below 256 MiB measures no bandwidth (the verdict stands; the
    Benchmark History line says "bandwidth not measured"). The wrong-value counter carries its overflow into a second
    word, so a badly failing run never reports a wrapped (or zero) count. Vulkan only (`--backend vulkan` or auto); the other back ends
    say so. Its report and history line say "wrong values", the fill and the bandwidth. The matrix load is
    unchanged.
  - **Why two tests.** Graphics memory checks its data on the wire and silently sends again what arrived wrong.
    Memory clocked too fast therefore often shows **no wrong value at all** - it only gets slower. A step that
    passes with no wrong values but whose bandwidth is **not clearly higher** than the best step before it (more
    than 0.5 %, or a quarter of the memory clock's rise if more; it fell, or stopped rising) **fails** too.
  - **The search.** The highest memory clock goes up in 25 MHz steps (`--step` 5 to 100) from the value the card
    has now (on a card above 2500 MHz the default step is 1 % of the start, rounded up to 5 MHz: 30 MHz at
    2518 MHz, because a step below 1 % cannot show a bandwidth rise and is refused; the page has a **Step** field,
    never below that value, and `--step` still takes any step of at least 1 %) (SRS cannot read the factory memory clock; `--start`) to the driver's highest (`--to`). At least three
    values are planned. The suggestion is **one step below the step with the best bandwidth**, never the start
    itself, with the usual final check (the VRAM pattern load again). There is no `--margin` (the step is the
    margin) and no typed confirmation (the memory clock stays inside the driver's range).
    - **It changes only the memory clock.** Never the power limit, the voltage or the core clock; the memory
      timings are not touched (Linux has no control for them).
    - **Memory error counters.** On cards whose driver offers them (`ras/umc_err_count`, mostly server cards),
      the counts are read before and after every step; a rise fails the step. Most desktop cards have none, and
      the plan says so.
    - The same runner as the other searches: tuning session, every value through SRS's GPU service and its checks,
      the marker, the quiet wait, the step back, Stop, the endings, the partial suggestion after Stop or the
      temperature limit, the history. A step that never finished is kept as the VRAM search's own note (`burner
      search forget-crash vram`); the next VRAM search stops one step below it.
  - **Results as profiles.** Import a search result takes a VRAM result too - only the memory clock, and only when
    it is above the memory clock its search started from. The profile is *checked with* the other values the card
    had (voltage offset, core clock offset, power limit).
  - **The window.** The SRS Burner tab's pages are Try a setting, **Undervolt**, **Overclock**, **Efficiency**,
    **VRAM speed**, Profiles and Report - one word for each search (each page is still headed with its full name),
    and each page button only as wide as its name, so the window stays narrower than a 1600-pixel screen with seven
    pages. The VRAM page shows each step's bandwidth in its table and draws the bandwidth over the memory clocks - the
    "hill" the search climbs.
  - **Command line.** `burner search vram [--start MHZ] [--step MHZ] [--to MHZ] [--seconds N] [...]`, `burner
    search forget-crash vram`, `gpu-burn --load compute|vram`; `burner status` has a "Last VRAM Search" line. New
    words in the records and event lines: failures `vram-errors`, `memory-errors`, `bandwidth-flat`,
    `bandwidth-fell`, `no-bandwidth`, `probe-changed`, `vram-incomplete`, `memory-counters-unclear`; a step's
    `bandwidth_gbs`, `probe_mb` and `probe_reps`; the result record's `start_mclk_mhz`, `best_mhz`, `best_gbs` and
    `bandwidth` (the curve). GPU Burnin's JSON with `--load vram`: `load`, `pattern_gbs_avg`, `fill_mb`,
    `fill_parts`, `passes`, `closing_check`, `bandwidth_gbs`, `probe_mb`, `probe_runs`, `probe_reps`. The VRAM load
    is not in the Stress & Burnin window yet (command line and the VRAM search only).
  - **Tested on a made-up card and a software renderer only.** Every search ran against the GPU service's test
    build on a made-up card, with a stand-in for GPU Burnin that loads nothing and reports the bandwidths the test
    asks for (also "no wrong values but falling bandwidth", which is judged a failure). GPU Burnin's VRAM pattern
    load itself ran only on Mesa's software renderer (lavapipe, 32 MiB of the PC's memory): three runs - two clean
    runs (one with the search's own options) and one with three wrong values put into the memory on purpose, which
    it found. Those runs were made before the changes below. **No real graphics card was loaded or changed.** Still
    to be checked on a real card: the fill size and the time a pass takes, whether the bandwidth probe is steady
    enough that a 25 MHz step shows as a rise (if not, the search ends early, never late), how far a real card's
    memory clock goes, the memory error counters on a card that has them, and the stop at the memory's own
    temperature. Other AMD generations,
    NVIDIA and Intel cards are not searched; if something looks wrong, please open an issue with what the page
    showed and which card it was.
  - **How a VRAM step is judged, in detail.**
    - **"Faster" means clearly faster.** A step passes only when its bandwidth beats the best step before by
      **more than 0.5 %**, or by more than a quarter of the memory clock's own rise in percent when that is more
      (a 100 MHz step at 1375 MHz needs 1.82 %). A smaller rise is inside the probe's noise and counts as
      `bandwidth-flat` (stopped rising); `bandwidth-fell` still means more than 1 % below. A marginal rise is not
      measured again: it counts as flat. A step too small to show such a rise is refused: it must be at least 1 %
      of the start (14 MHz at 1375 MHz), and the message names the smallest one. The plan says *faster means: more
      than 0.5 % above the best step before (or a quarter of the memory clock's rise, if more)*; the run record's
      plan has `min_gain_percent`.
    - **Never a start above the present memory clock.** A start above the card's present memory clock is refused
      (its first step would be a jump, and its first bandwidth would not be a clean reference); a start below it is
      still allowed. The page's First memory clock cannot go above it. A card that does not show its present memory
      clock is never searched, also with `--start`.
    - **The same bandwidth probe in every step.** From the second step on the search passes the copies per timed
      run of its first passing step to GPU Burnin (new option `gpu-burn --probe-reps N`, 1 to 256, only with `--load
      vram`). Another buffer size or another count is `probe-changed` (no verdict). The probe times only the copies:
      the compare of each run's last copy with its source is a GPU submission of its own. A probe that does not say
      its size and its copies gives no verdict (`no-bandwidth`). A bandwidth must be the whole JSON value as a
      number (`612.5abc` is not one) and at least 0.01 GB/s.
    - **GPU Burnin's VRAM load stops at the first wrong value**, and it reads every part back at least once (one
      whole pass) and then once more without a new pattern (the *closing check*) before the probe. A run too short
      for that ends early without a verdict: JSON end word `incomplete`, exit 13; in a search `vram-incomplete` (no
      verdict). A "pass" without one whole pass and the closing check is no verdict either. New JSON fields:
      `passes`, `closing_check`, `probe_reps`, and `devices[].passes`, `devices[].closing_check`. The report has a
      **Passes** line, and the bandwidth line now says what was measured: "the median of 7 timed runs of N copies of
      M MiB inside video memory (the last copy of each run compared with its source)" (it said "7 checked copies").
    - **The memory's own temperature.** With the VRAM load the temperature limit also watches the memory's own
      sensor when the card has one; the run then ends at the temperature limit (in a search: no verdict). The plan
      says whether the card reports one; the run record's plan has `memory_temperature`.
    - **The fill.** An integrated GPU (or a device of another kind) gets at most 512 MiB. The first fill is one GPU
      submission per part, so no single long piece of work holds the desktop up. The question before a `gpu-burn
      --load vram` run says how much it fills and that the desktop can stutter; the search's warning says the same.
    - **Memory error counters over the whole search.** They are compared with the last good reading of the whole
      search: a rise during a step or between two steps fails it (`memory-errors`). Counters that become unreadable
      after a good reading, appear in the middle of a search, or go down give no verdict (`memory-counters-unclear`).
      Counters that are never readable in a search are not judged, as before.
    - **Every search checks the card's other values after each step.** All four searches now also check that the
      card's voltage offset, core clock offset, highest memory clock and power limit (with its usual one-percent-step
      tolerance) are still those it had when the search began. Otherwise the step has no verdict
      (`session-unconfirmed`): another program changed or staged a value, and the next commit would send it to the
      card. A value another program staged *before* the search began still cannot be told apart from one on the card
      (the driver shows only its staged table).
    - **Smaller fixes.** A step withdrawn because the card disappeared before the next one is no longer named as the
      best bandwidth (summary and `best_mhz`). Import of a VRAM result also needs `best_mhz` and the value exactly one
      step below it; its messages say "the memory clock its search started from". The VRAM page names the best
      bandwidth at the search's own best step. The pattern's checkerboard now comes in both of its forms and the walking one
      reaches all 32 bit places over the passes, and two parts that see the same word numbers never hold the same pattern.
    - **Tests.** `make test-vram` checks that the committed SPIR-V matches its shader source (`shaders/gpu/build.sh
      --check`; skipped without glslangValidator). A new CPU-only test, `tests/gpuburn_vram_unit.c` (in `make test-vram`), runs GPU Burnin's VRAM load
      through a fake back end in the PC's memory: the stop at the first wrong value, the closing check, a run too
      short, the memory temperature stop, the probe's copies, the pattern and the fill sizes. Every test now runs
      with a private runtime folder (`tests/private-runtime.sh`) and checks that the real `/run/user/UID/srs` is not
      touched. New test switches `SRS_TEST_VRAM_WRONG_PART`, `_WORD`, `_PASS` and `SRS_TEST_VRAM_PART_KB` (only with
      `SRS_TESTING=1` on a software renderer). **Not run yet:** the new lavapipe runs of
      `tests/gpu-burn-vram-test.sh` (32 parts of 1 MiB, a wrong value put in before the closing check). So the
      closing check, the stop at the first wrong value and the fill one part at a time have run only through the
      fake back end, not on lavapipe or a real card; how much a real card's bandwidth spreads at one memory clock is
      not measured.

- **The fan, the live strip, "limited by", the voltage / clock chart, CSV export and launch options (3.0) - the fan
  curve at your own risk: a curve that is too slow can overheat the graphics card.**
  - **The fan** (Try a setting's new **Fan** box; `sysreport-search burner fan ...`). The card's OverDrive fan curve
    (every point: hotspot temperature and fan speed) and **zero RPM** (fans may stop when the card is cool, and the
    stop temperature), through SRS's GPU service only (new requests `gpu_apply_fan_curve`, `gpu_apply_zero_rpm`,
    `gpu_reset_fan`; protocol 1.4, ability `fan-curve-v1`). **Fan curve...** shows a large warning (damage, warranty,
    your responsibility, how to undo) and needs the **full-speed temperature typed**; **Fans may stop when cool...**
    and **Fans back to automatic...** show their own short warning; Cancel is the default everywhere.
    - **SRS's fan rules**, checked by SRS and again by the service (`fan-unsafe`): every point at least **15 %** and
      inside the driver's range; on or above a line from 15 % at 40 C to **100 % at 85 C**; never slower when hotter;
      the **first point at 40 C or lower** (or the driver's lowest temperature: what the firmware does below the first
      point is not known); the **last point 100 % at 85 C or lower** - from there up the curve asks for full speed,
      a fallback that lives in the curve the card's firmware runs; a zero-RPM stop temperature of **50 C or lower** -
      also the card's own one when zero RPM is turned on without a new one (a card that shows none cannot have it
      turned on); no curve while zero RPM is on above 50 C or with a stop temperature that is not known. A curve is
      always written whole. How a real card's firmware follows a curve between and above its points is not checked
      yet: the curve dialog, `burner fan curve` and `--suggest` say "from N C (hotspot) up the curve asks for full
      speed (not checked on a real card)". With zero RPM, when the fans start again is decided by the card's firmware,
      which has a start temperature of its own that the driver does not show and SRS cannot set (not checked on a real
      card); the warning says so. On a card whose driver allows no stop temperature of 50 C or lower, the zero-RPM
      dialog says so and greys "on" (off works).
    - **Never while LACT runs or is set to start** (LACT owns the fan then: its socket, a program named `lact...`, or
      its service set to start under `/etc`, `/run` or `/usr/lib`) **or while CoolerControl runs or is set to start**
      (also its open window) - with no "test anyway" at all, and checked again right before every commit. Never the
      fan speed file `pwm1` / `pwm1_enable` (read-only on RDNA 4 cards; on RDNA 3 a fan program's fixed speed there
      means no curve), the minimum fan speed or the target temperature; the service's unit makes exactly the three
      fan files it writes writable. A fan commit sends the driver's whole table, so the usual whole-table check
      applies. If a curve does not reach the card as asked, the card's own automatic fan control is put back; if even
      that is not possible, the card is marked `fan-staged`: no voltage, clock, memory-clock or power-limit change on
      it until the fan or the card is put back (*Fans back to automatic* or *Go back to factory settings*; while LACT
      or CoolerControl controls the fan neither is possible, so the answer says to quit that program first, or to use
      its own reset). The automatic return of a power limit alone is not refused on such a card (putting start values
      back must always work). The mark survives a restart of the service (not of
      the PC). A card whose fan curve is outside SRS's rules when the service starts is marked the same way - but not
      for the card's own curve as it showed right after *Fans back to automatic* (noted, kept across restarts of the
      PC), so a card whose factory curve is outside the rules needs that once.
    - **Fan changes, checked like the others:** Tux Burner's service and CoreCtrl's helper are looked at again right
      before every fan commit (`other-service`; not for *Fans back to automatic* or a set-back, which only move the fan
      back). When LACT or CoolerControl starts in the middle of a fan change, SRS writes nothing more to the fan, also
      no set-back. A fan change is refused while the card's OverDrive table opens but cannot be read (every file the
      service reads through the card's held folder counts a read error as "not read"), and the fan files are read only
      after the card's sleep state is looked at again (a card found asleep then is refused).
    - **Zero RPM** stages the stop temperature before "on" (and *Fans back to automatic* puts the stop temperature back
      before zero RPM itself), so a change cut off in the middle - the service killed, a refused write - never leaves
      "on" waiting in the driver beside an earlier stop temperature above 50 C. Like a fan curve, a zero-RPM change
      marks the card `fan-staged` (on disk) before its first write and takes the mark off when it worked or its earlier
      values were staged back; right before its commit it reads both values again and commits nothing when another
      program changed one (`foreign-value`). A card that was asleep when the service started is checked at its first
      change also when that change is a fan change: zero RPM is refused on such a card (`fan-staged`), and *Fans back to
      automatic* works and clears it. *Fans back to automatic* also works while a start-up profile is on and the service
      cannot write its note (a full or read-only disk), like *Go back to factory settings*. A zero-RPM file that is
      there but cannot be read is not reset and is named in the answer (it never says "the card's own fan settings are
      back" then).
    - *Go back to how it was* and the automatic return do not change the fan - with one exception: on a card marked
      `fan-staged` by an SRS change that did not finish, the automatic return first puts the card's own automatic fan
      back, because it could not commit anything otherwise; it then checks the power limit right after that commit and
      writes the earlier one back if it moved, and its outcome names that commit, also when the return is then refused.
      *Go back to factory settings* puts the card's own fan settings back too - except while LACT or CoolerControl
      controls the fan (running or set to start): SRS changes fans only when LACT and CoolerControl do not control
      them, so it does not use the driver's own reset then (that resets the fan too). It sets the voltage and core
      clock offsets to 0, commits them and writes the factory power limit; the fan, the memory clock and on RDNA 3 the
      core clock limits stay as they are (only the driver's own reset knows their factory values). The answer says
      plainly what was NOT reset and why, and how to reset it too: quit that program (and turn its service off), then
      *Go back to factory settings* again. `burner plan --factory` shows that reset (JSON `fan_left_as_is`), and the
      confirmations of `burner restore stock` and of the window's *Go back to factory settings* say what is reset and
      what is left as it is. On a card marked `fan-staged` that reset is refused (its commit would send the staged fan
      values).
      Profiles and the start-up profile carry no fan settings. Save for LACT copies the fan settings LACT already has
      for the card, unchanged, and adds none of its own. The driver does not say whether the
      firmware runs the curve or its automatic control, so SRS does not claim it; the badge does not judge the fan.
  - **The live strip** (under every page of the tab; `burner live`): clock, voltage, hotspot (edge on a card
    without one) and memory temperature, power, fan and **limited by** - what the card's firmware says holds it back
    now (power, current, temperature, other, nothing; *not reported* when the card does not say). Once a second
    while the tab is on screen, the chosen card's sensors only; a card that may sleep (no screen on it) only every
    few seconds, so that it can; nothing while the window is minimised (where the desktop says so); a card that is
    asleep is not read or woken. When a reading fails it says "the card cannot be read at the moment ... SRS tries
    again" and reads it again (a card that comes back at another PCI address needs the tab closed and opened again).
    Its fold draws the **voltage against the clock**, keeps
    sets of readings under a name (`~/.local/share/srs/burner-samples/`) to compare with later ones, and **exports
    CSV**. `burner csv RUN` turns a search's steps into CSV (a broken run record is refused before anything is
    written; only a plain file is read). Files are always new (never written over), and a text a spreadsheet would
    read as a formula stays text. A full disk is an error (exit 2). The *Export CSV...* file chooser goes with its
    window. All of this only reads.
  - **Launch options** (Profiles > **Launch options...**; `burner launch-options NAME`): the text for a game's launch
    options, `sysreport-search burner profile apply 'NAME' --until-exit --yes -- %command%` (new: `--until-exit`
    keeps the profile on the card in a tuning session while the game runs and puts back what the card had when it
    ends; the game always starts, also when the profile is not applied, its exit code is passed on, and everything
    SRS prints goes to standard error). A program path that is not a plain word is single-quoted. A launcher that
    exits at once ends the session at once. SRS only shows the text and never edits Steam's or a launcher's files.
    Everything after `--` belongs to the program, so a game's own `-h 1080` or `--help` is passed to it. When the game
    ends and SRS's GPU service answers that putting the card back failed, the line says `putting the card back FAILED
    (CODE): ...` and the way back (`burner restore start` / `restore stock`); the end of a session whose change did not
    go through is reported too, without keeping the game waiting. The session's heartbeat and end reach the service
    whatever the last status read said, so one slow answer while a game loads does not make the service put the start
    values back in the middle of the game. Beginning a session needs a running service.
  - **Try a setting's Limits box** now sits below the settings: beside them the page made the window wider than
    1600 pixels (1734); now 1493.
  - A start-up profile is skipped, not turned off, while its card is marked `fan-staged`.
  - Tested on a made-up RX 9070 XT only (fan files as the driver shows them, a made-up LACT and CoolerControl, every
    write recorded; the launch line run by a shell; the made-up driver can create another program's file right after
    the service's N-th write, `FAKE_SYSFS_CREATE`, so the mid-change checks need no sleeps, and the Ctrl-C checks pass
    also when the test is started in the background); no real card's fan has been changed by SRS, and a real Steam was
    not tried. Other cards (RDNA 3 too) may have bugs - please report them. A curve LACT set that is outside SRS's
    fan rules marks the card `fan-staged` at every start of the service; while LACT controls the fan, SRS does not
    change it (see *Go back to factory settings* above).
- **NVIDIA cards (3.0) - UNTESTED: no NVIDIA card was ever used to build or test this; please report what you see.**
  SRS's GPU service `srs-burnerd` now also changes an NVIDIA card, through NVIDIA's own management library (NVML,
  `libnvidia-ml.so.1`), with the same agreement, the same per-change warnings and the same ways back as for AMD
  cards. **At your own risk; a change can crash programs or the PC, and warranty may not cover it.**
  - **What it changes:** the **core clock offset** (inside NVML's range, at most **+300 MHz**; above **+150 MHz**
    you type the number), the **memory clock offset** (at most **+1000 MHz**), the **power limit** (from the card's
    lowest to its **factory** limit - **never above factory** on NVIDIA cards) and a **core clock lock** (between two
    clocks the card supports; *Remove the lock* takes it off). **What it only shows:** the card's **voltage / clock
    curve** (read through the driver's NVAPI; SRS has no way to change it). These limits are fixed in this version.
  - **Never needed, never loaded on other PCs:** for tuning, NVML and NVAPI are loaded only by SRS's GPU service, and
    only for an NVIDIA card it found itself (vendor 0x10de, the `nvidia` driver, awake). SRS is not linked to them and
    needs neither to install or start; on a PC without an NVIDIA card the service loads nothing NVIDIA (a library of
    that name can be another program's stand-in on AMD PCs, ZLUDA's for example). Without NVML the NVIDIA card says
    why, plainly, and nothing else changes. For tuning, SRS's window and command line never load NVML: they ask the
    service (the Big Top's GPU tabs and `gpu-top` read an NVIDIA card through NVML themselves, read only, as since 2.5).
  - **NVML only when it is the driver's own:** the library file that was loaded and its folder must be root's alone,
    and the driver version NVML reports must be the loaded `nvidia` kernel module's (`/sys/module/nvidia/version`);
    otherwise it is closed again and the card says why (another program's copy - ZLUDA's, a CUDA compat copy - or a
    driver updated without a restart). NVAPI's file is checked the same way. These checks run after the library is
    loaded; what keeps another program's library out is that only root controls the service's library search path and
    that NVML is loaded only for a card the service found itself. A failure to load or start NVML is kept for 5 s.
  - **The checks before every NVIDIA change**, besides every one of the AMD path that fits (the agreement, the limits
    file, the tuning session, the quiet wait, Tux Burner's service and CoreCtrl's helper, the card by PCI address and
    ids, never woken, the LACT gate with "test anyway"): GreenWithEnvy or nvidia-settings running refuses it; NVML must
    name the same card as the kernel (its PCI ids) and still the same card right before every write (its UUID, which
    SRS never shows, logs or saves; no serial number is ever read); no clock offset while another program shaped the
    card's curve (it could wipe that shape). **Before every step** of a change of several steps it looks again: the
    card's sleep state, the reset watch, gwe / nvidia-settings, Tux Burner's service, CoreCtrl's helper, LACT (unless
    "test anyway") and NVML's identity of the card; before the power step it reads the factory limit again. (On AMD
    cards the other tools are looked at again right before the commit and the power write.) The offsets and the power
    limit are read back; an offset may read back up to 15 MHz from what was written (a driver that rounds to its own
    step; a guess, untested), never above SRS's limit, and the note says so; *another program may be changing this
    card* only for a real mismatch. A card found asleep is not read through NVML again. **A clock lock cannot be read
    back** (NVML has no call for it): the service keeps its own record of the lock it set, for this start of the PC,
    written to its state folder **before** the lock is set (no record, no lock; removing a lock always works); a
    record outside the card's clocks or of another boot is dropped. Power is kept in milliwatts: whole watts are
    rounded down and "never above factory" compares NVML's exact default; numbers that cannot be true are not
    believed ("not readable", never -2147483648). When NVML says the card was lost or needs a reset, nothing more is
    written to it (a `gpu-lost` reset event, one per card in 5 s, and the quiet wait). A change that stops part way
    because the card is found asleep (or cannot be read) names the steps already taken and says they were NOT put
    back (SRS writes nothing to a sleeping card), with the way back. When NVML answers an error for a step but that
    value (an offset or the power limit) reads differently afterwards, SRS puts it back too, with the steps NVML took,
    and says so; a refused step that reads as before is not rewritten.
  - **The ways back:** *Go back to factory settings* (`burner restore stock`) removes the clock lock and a memory clock
    lock, sets both offsets to 0 and the factory power limit (NVML's exact default, read again right before) - every
    step on its own; a lock reset NVML does not support is *nothing to remove* (a note), unless SRS set a lock. *Go
    back to how it was* (`burner restore start`) and the tuning session's automatic return put back the values before
    SRS's first change and remove a lock SRS set since (the removal is sent even when the other values were refused).
    All of them try every step and undo none (*... did not fully work: ... Nothing is undone (each step that worked
    moves the card back)*). A start power limit above factory (another program's) is left out of *Go back to how it
    was* and said; at the automatic return a start power limit above the factory limit **now** is left out and said,
    and the rest goes back; a session on a card that already starts above factory needs NO RETURN. GreenWithEnvy or
    nvidia-settings running does not block back to factory or the automatic return (they go ahead and say so);
    *Go back to how it was* by hand and every other change are still refused while they run. When NVML answers an
    error for a moment inside the automatic return, before anything was written, the return waits and tries again after
    the next quiet wait (as when its first read finds NVML unavailable); a one-off NVML error when a step looks the
    card up again is asked once more at once, so it does not leave that step untried. A tuning session keeps its start
    power limit in milliwatts, so the automatic return and a put-back after a failed change write it back exactly
    (250.5 W set with nvidia-smi comes back as 250.5 W, never as 250 W called "put back"). *Go back to factory
    settings* leaves the power step out, and says so, when the factory limit cannot be read right before it. A card
    that falls asleep right after the last write is not read back through NVML.
  - **The window:** on the SRS Burner tab an NVIDIA card gets a yellow line - *NVIDIA tuning in this version has not
    been tested on real hardware - untested: no NVIDIA card was ever used* - its own rows (core and memory clock
    offsets, power limit; no voltage offset), the NVIDIA limits, **Lock the core clock...**, **Remove the lock...** and
    **Voltage / clock curve...**; every warning ends with the untested line, and its undo line has no start-up profile
    (NVIDIA has none) and hedges the factory start (as NVIDIA's driver documents it; not checked on a real card). The
    AMD-only line about the exact clock floor / ceiling and memory fast timings is hidden on an NVIDIA card.
  - **The command line:** `burner apply --memory-offset MHZ`, `--clock-lock MIN:MAX`, `--clock-unlock`
    (`--sclk-offset` is the core clock offset on NVIDIA), the same in `burner plan`; `burner restore start|stock`;
    new `burner curve [--json]` (read only). `burner status` shows NVML's values and the NVIDIA limits (`--json`: a
    new `nvidia` object, `gpu.backend` `srs-burnerd-nvidia`). Values and a clock lock are two requests: if only the lock
    is refused, `burner apply` says *The other values WERE changed and stay on the card: it reads ... Only the clock
    lock was not set.* (exit 1).
  - **The service:** protocol **1.5**, ability `nvidia-tuning-v1`; new requests `gpu_vf_snapshot` (read),
    `gpu_apply_locked_core_clock`, `gpu_reset_locked_core_clock`, the field `memory_offset_mhz`; new codes
    `nvml-unavailable`, `above-factory`, `curve-shaped`, `curve-unavailable`. `gpu_vf_snapshot` needs the accepted
    agreement (`no-agreement`: it loads NVAPI as root and calls undocumented entry points) and shows no curve when
    another NVIDIA card has the same PCI bus number in another PCI domain (NVAPI tells cards apart by the bus number
    only). Tux Burner's curve write (`gpu_apply_vf_offsets`) stays an unknown method.
  - **The unit's NVIDIA drop-in:** on a PC with an NVIDIA card (only there) `srs-burnerd --setup` writes
    `/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf` in one of two forms: until the GPU tuning agreement
    is accepted only the NVIDIA device files under `DevicePolicy=closed` (the service can read the card and has no
    capability); once it is accepted also `CAP_SYS_ADMIN`, which the NVIDIA driver asks for (as its open kernel
    module's source reads - not yet checked on a real card), and `SystemCallFilter=capset` so the service can drop it
    again. A set-up that does not keep the agreement takes the capability away. The file is written only when it
    changes, then `systemctl daemon-reload` and `systemctl try-restart srs-burnerd.service`; its folder must be root's
    alone; a failure prints a WARNING and the set-up goes on. When `daemon-reload` or the restart fails, the set-up
    notes it in the drop-in's folder (`.srs-burnerd-reload-pending`), and the next `--setup` runs both again although
    the file is already as it should be. `--remove` removes it (and that note) first, and so does removing the
    package (Arch, Debian, RPM). At its start the service drops `CAP_SYS_ADMIN` when it finds no NVIDIA card or no
    accepted agreement, or cannot read its own capabilities (it says so) (not yet checked in a running unit: the tests run without privileges). `CAP_SYS_ADMIN` is the widest of root's split-off powers: with it the service is less tightly
    locked in (`systemd-analyze security` 1.1 without the drop-in, 1.3 with the device files only, 1.7 with CAP_SYS_ADMIN); the unit's comments say which lines
    must never change while the drop-in exists. An AMD-only PC never gets it. See `man 8 srs-burnerd`, NVIDIA.
  - **Not on NVIDIA cards in this version:** the searches (planned), the fan, a curve change, profiles (and with them
    the launch options), the start-up profile and Save for LACT, a power limit above factory.
  - **Tested only against a stand-in:** a scripted stand-in for NVML and NVAPI (`tests/nvml_stub.c`: NVML's ranges and
    values, refused calls, *no permission*, the reset, a card that is lost, wrong ids, a shaped curve, every struct's
    version, a second card - `NVML_STUB_STATE2` - and scenario hooks written in C) on a made-up NVIDIA card, with
    `srs-burnerd`'s test build, the command line and the window under a virtual display (`make test-nvidia`, which
    also runs `cuda-libs-test`, `gpu-top-test`, `cuda-toolkit-test`, `gpu-stub-test` and `gpu-burn-json-test`, the
    last one's lavapipe part skipped with `SRS_TEST_SKIP_LAVAPIPE=1`;
    `tests/burnerd-nvidia-test.sh` and the new `tests/burnerd-nvidia-scenarios-test.sh` - what happens between two NVML
    calls of one change - are part of `make test-burnerd`; shared helpers in `tests/nvidia-test-lib.sh` and
    `tests/nvidia-maps.sh`, which checks the files really mapped, links resolved, so that no real NVIDIA, CUDA or ZLUDA
    library was loaded; `tests/nvml_release_harness.c` tries the release build's way of finding NVML by name through a
    test link with a name of its own). The drop-in's two forms and its failure paths were tested with a stand-in
    `systemctl`; the unit with the drop-in (its form with `CAP_SYS_ADMIN`) was only parsed (`systemd-analyze verify`), and dropping the capability only tried
    in the test build (`SRS_BURNERD_TEST_CAPDROP=1`). The window's start-up GPU back-end probe now loads only the
    libraries a test names when `SRS_TESTING=1` (and in software-only mode), and `tests/private-bus.sh` names CUDA /
    HIP libraries and a system bus that do not exist, so a GUI test never maps the system's libcuda (ZLUDA's on an AMD
    PC). **Still to be checked on a real NVIDIA card:** that NVML works in the
    service's unit with the drop-in, that the offsets, the power limit and the lock behave as NVML documents them, the
    memory offset's unit, the undocumented curve calls, and a real card at the limits. **If you have an NVIDIA card,
    please report what you see** (which card, which driver, what SRS showed).
- **Expert GPU pages (3.0): Power stages (VRM), Exact clock floor / ceiling, Driver power details - read only.** Three
  pages for people who want to see more of what the driver and the card's firmware report. **They only read: they
  change nothing, and nothing on them can change anything.** Tested on made-up system files only (see *Tested on*).
  - **Off by default.** **Options -> Show expert GPU pages in SRS Burner** (or `sysreport-search burner expert on`)
    shows the GPU tuning agreement again with one more paragraph about the expert pages and asks you to type
    **I ACCEPT**; then a second row of tabs, **Expert pages (read only)**, appears on the SRS Burner tab, and the menu
    gets **Benchmarks & Stress -> SRS Burner: Power stages (VRM), expert...**. Turning the option off hides them again
    (`burner expert off` in a terminal too; a window that is open notices it at once). Stored for you in `SRSDEF.ini`
    (`Expert GPU Pages = 1, <date>`); accepting it does not accept the GPU tuning agreement itself.
  - **Power stages (VRM), detection only.** It explains what the regulator chips that feed the graphics card are,
    and what the kernel shows about them: the card's running GPU firmware version, the firmware file the driver
    asks for and its date, the I2C adapters the driver made for the firmware (by **name** only), the regulators'
    temperatures when the firmware reports them, and the motherboard's sensors labelled VRM (for example from the
    `asus-ec-sensors` driver). A sensor chip on an I2C bus (a regulator controller with its own driver, memory
    modules' temperature chips), on USB (a power supply such as corsair-psu, whose "vrm temp" is its own regulator,
    not the board's VRM) or on a graphics card is **not read at all** - reading it would make its driver talk over the
    bus; it is only listed by its driver's name under *Not read* (JSON `board.not_read` with its `why`, for example "on
    USB"). A power-supply driver found anywhere else is shown after the board's sensors, marked *another device* (JSON
    `on_board: false`). A chip whose device has just gone adds no entry. A card that is asleep gets only its name and ids: nothing
    more of it is read (and its sleep state is asked again just before its readings). For RX 9070 series cards it
    says, with its public sources (linux-firmware's history of `smu_14_0_3.bin` and `smu_14_0_2.bin`, the amdgpu bug
    report 4735, fpsflow's public notes), that the GPU firmware is reported to have closed the path to the regulator
    chips since late 2025 (14.0.2 cards get more careful words: their file's update was not separately confirmed) -
    and only that your firmware file's date *suggests* your system has that change (on or after 2025-12-01, the day
    the change was put back; a file dated in between, or with a date no such file can have, gets no before / after;
    a file's date is not the firmware's age; SRS cannot confirm it without asking the chip, which it never does). A
    card on the "kicker" firmware file, and every other card, gets no closed / open verdict. Which regulator controller a card or a motherboard has is shown as *not known to SRS*. It also explains
    the method other tools use (making the regulator report less current than flows, so the power and current limits
    stop working) and why SRS does not offer it. **There is no VRM write code in SRS and no VRM store of any kind.**
  - **A large warning every time.** Each time the VRM page is opened - from its tab, the menu entry,
    `srs-gui --gui-open=gputune-vrm`, coming back from another tab or from the tray - a large warning comes first: what
    the VRM is, that this page never talks to the VRM controller, the risk of tools that do (damage, warranty), with a
    single **OK** button, greyed for its first 2 seconds ("OK (in 2 s)") and never the default, so a key held down or
    pressed by accident cannot close it unread. The page appears only after OK; closed any other way (Escape, the
    window's close button) the page is not shown and the tab goes back to where it was. It is never remembered and has
    no "don't show again". `sysreport-search burner vrm` prints the same warning first, every time - also before
    `--help` or a wrong option is answered (with `--json` on standard error first, and as the object's first member;
    exit 3 if it cannot be written, and then nothing more). No other page shows it.
  - **Exact clock floor / ceiling.** The stock amdgpu driver has no exact lowest and highest core clock; a kernel patch
    by fpsflow (`debugfs.patch`) adds two root-only debug files for it, `amdgpu_soft_min_sclk` and
    `amdgpu_soft_min_max_sclk`. The page says whether they are there - looked at directly when the kernel's debug folder
    can be opened (the cards told by its folder names; nothing inside it is opened), else from a list **Run as root**
    now makes (`dri-debugfs.txt`: the two names only; the two files are never opened; a list from before this start
    of the PC is marked so, and one that is a link is never followed). It never reads or writes the two files, and says that the
    same patch also raises the driver's highest clock level for everything. SRS ships no kernel patches.
  - **Driver power details.** Which limit holds the card back right now (and the firmware's limiter bits), the power
    limits (now, factory, the driver's range, the draw), the temperatures and the driver's critical and emergency
    marks, the performance level, the power profile, the active clock levels and every value of the firmware's
    readings (`gpu_metrics`). AMD cards; a card that is asleep is not woken up to be read.
  - **The command line:** `burner expert [status | on | off]`, `burner vrm [--json]` (= `burner expert vrm`),
    `burner expert clock-limits [--json]`, `burner expert power-details [--json] [--pci ADDR]`. Without the expert
    pages turned on, the three pages are refused (exit 2; with `--json` a JSON object with `"error":
    "expert-pages-off"`) - `burner vrm` after printing its warning. Exit 3 when the output cannot be written. A
    symbolic link in place of `SRSDEF.ini` is never replaced (refused with a message).
  - **What these pages never do** (and the tests prove for every page, every command and the whole window, with
    `strace`, against made-up system files that hold bait `/dev/i2c-*` files): open any `/dev/i2c*` device, send I2C or
    SMBus traffic, load a kernel module, start a program (no `modprobe`, no `srs-root`, no `pkexec`), open a file for
    writing, ask SRS's GPU service anything, or wake a sleeping card. (SRS's opt-in *Read DIMM voltages from their PMIC
    chips* in Run as root, from 2.4, is unrelated and unchanged.)
  - **Tests:** `make test-expert` (`tests/burner_expert_unit.c`, `tests/burner-expert-test.sh`,
    `tests/burner-expert-gui-test.sh`: the warning on 14 visits by every way in, Escape and the close button, no other
    page, the tab closed and opened again (under `G_DEBUG=fatal-criticals`), the menu entry shown only while the pages
    are on, the OK delay with clicks and keys, every window's standard error free of GLib / GTK warnings), the
    command-line test also under AddressSanitizer in `make test-asan`, and the fuzz target reads the new parsers and
    pages. In a test on made-up system files the window's report engine starts no program and reads the made-up
    `/sys/class/hwmon` and `/sys/class/drm`.
  - **Tested on:** made-up system files only (a made-up RX 9070 series card with a real card's `gpu_metrics` and
    sensor files, a "kicker" card, a 14.0.2 card, a sleeping RDNA 3 card, a card that falls asleep while it is read,
    an NVIDIA card, firmware files dated by hand, a made-up board with VRM sensors, an MP2975 regulator controller on
    an I2C bus and a chip on the card's own bus, the debug folder open, closed, absent and under several names) and the
    window under a virtual display. **Not yet checked on a
    real PC:** what a real card's driver shows in `fw_version` and `ip_discovery`, a real patched kernel's debug files,
    a real Run as root list, real VRM sensors of a board driver, RDNA 3 and older cards, other boards and NVIDIA cards.
    If something looks wrong, please open an issue.
- **Profiles, Save for LACT, import from Tux Burner and a start-up profile (3.0) - at your own risk.** The SRS
  Burner tab gets a fourth view, **Profiles**, and the command line `sysreport-search burner profile ...` and
  `burner startup ...`.
  - A **profile** is a named set of values for one card (any of voltage offset, core clock offset, highest memory
    clock, power limit) with a tier label (Efficiency, Balanced, Performance: a label only) and how it was checked;
    one small file of yours each, `~/.config/srs/gpu-profiles/NAME.json`. Make one from the card's values now
    (**Save current values as...**, `burner profile save NAME --from-card`), from typed values (command line only:
    `burner profile save NAME --voltage-offset MV ...`), or from a **Find a
    safe undervolt** result (**Import a search result...**, `burner profile import-result RUN`): that takes **only
    the value the search found** - the other values the card had during the search (for example a power limit LACT
    had raised) are never part of it - and shows exactly what it sets before it asks. Only such a result whose final
    check passed is **checked**; everything else says "not checked" and how it was made. ("Checked" is a mark in a
    file of yours: SRS cannot tell whether the file was edited afterwards.) A result that names another value than
    the voltage offset is refused. The list shows up to 200 profiles and says so when there are more. A value the
    search could not read (null in *checked with*, or an empty `{}`) matches nothing: while the card shows that value,
    the profile counts as not checked for apply, start-up and login.
  - **Apply...** puts the profile's values on Try a setting (any other change you had staged there is dropped) and
    opens its Apply dialog: the same warning for every change, the typed number past a rated limit, the LACT
    question; nothing is sent before Apply there. `burner profile apply NAME` is `burner apply` with the profile's
    values (the same `--confirm`, `--override-lact`, agreement and sandbox rules). A profile is never applied to
    another card (PCI address and all four ids must match), and a value outside what Try a setting allows now is
    refused, never cut to fit. For a checked profile the warning's last line says how it was checked instead of
    "This value has not been checked on your card" (only while the values are exactly the profile's). **Rename...**,
    the tier and **Delete...** change the file only.
  - **Save for LACT...** (`burner profile save-for-lact NAME`) writes a **new** file of SRS's own,
    `~/.local/share/srs/lact-export/NAME.yaml`, with a LACT profile of the profile's values under the card's key (the
    values it names and the card's fan settings copied unchanged from LACT's main settings - no performance-level
    setting), and comments that say how to add it to LACT. The dialog
    shows the path and every line first. **SRS never writes LACT's own settings file and never restarts LACT**: a name
    LACT's file already has is refused (every name is compared; the file is read again right before writing), and so
    are a LACT file that cannot be read or is not written the way LACT writes it, and an existing file. SRS tests
    every value first, as if LACT did not run: a value outside the card's ranges or SRS's limits, a raised voltage,
    **a power limit above factory and a clock offset above the suggested limit (+500 MHz) are refused** (a file
    cannot carry a typed confirmation; SRS never hands another program more power), and so is a card that is asleep
    or not in the PC. While the card's table holds a value outside SRS's limits that the profile does not name, nothing
    is written either. While that profile is chosen in LACT, LACT uses only this entry for the card (LACT 0.10.1's
    source shows that a chosen profile's settings replace the main ones; not tried with a real LACT). The fan settings
    (fan control on or off, mode, curve, zero-RPM values) are copied from LACT's main settings for that card, so
    choosing the profile keeps the fan as it is; SRS never makes up fan values and never copies another card's; when
    LACT has none for the card, the entry has none, and SRS says that LACT then leaves the fan to the card. SRS takes
    LACT's key for the card only when it matches the card's own key (all four ids and the PCI address); a key left by
    an earlier card in the same slot is never used, and SRS says so. The file's line *Passed SRS's final check* says
    that the profile passed only together with its *checked with* values and names any that could not be read. The
    LACT name is written in quotes. SRS keeps a copy of LACT's file first, as before every
    change. Not yet tried with a real LACT: keep your copy of LACT's file, and put it back if LACT does not start or
    does not show the profile.
  - **Import from Tux Burner...** (`burner profile import-tux-burner`, also `burner import-tux-burner`) reads Tux
    Burner's saved profiles (`~/.config/TuxBurner/auto-uv-profiles/`, the older `PenguinBurner` folder, or `--dir`),
    shows what it would import and asks: each AMD profile becomes an SRS profile with its voltage offset, core clock
    offset and memory clock, its tier and Tux Burner's own words as a note, bound to the card at its PCI address. It
    is **never checked** (SRS did not check it) and its power limit is **not** taken over (only named in the note).
    A profile made for another card model than the one at that address now is skipped (Tux Burner's file names the
    model; one that does not is skipped too), and so is one with a raised voltage; a number with a fraction is cut
    toward 0, never to a deeper undervolt.
    NVIDIA curve profiles cannot be imported yet. Tux Burner's folder is not changed; its limits files are shown,
    not taken over. It reads at most 200 files per folder (the first 200 by name) and says how many more were not
    read, names each profile that could not be saved and why, and notes a value below SRS's undervolt floor.
  - **The start-up profile** (off unless you choose it): **Use at start-up...** / `burner startup on NAME` makes
    SRS's GPU service apply one **checked** profile again after every start of the PC - **once, after you have logged
    in**, never while the PC starts - with no value past a rated limit (no power limit above factory, no clock offset
    above +500 MHz, no undervolt deeper than −110 mV), so no typed confirmation is ever implied. It shows a large
    warning (damage, warranty, your responsibility, how to undo) with a tick box; then the service keeps the profile
    and SRS writes the autostart entry `~/.config/autostart/srs-burner-startup.desktop`, which asks the service about
    30 s after login (`burner startup run`; it asks again for about 30 s if the service is not there yet). The
    service applies it at most once per boot as an ordinary change with every check and never "test anyway";
    **skips** it while LACT runs or is set to start - on a PC where LACT starts with the system that is every time,
    and SRS says so: use Save for LACT there; **skips it once** after the PC went down without shutting down (a
    freeze, a hard reset, a power cut) after SRS had changed the card - it stays on and the start after a clean one
    applies it again (`burner startup run` says `skipped: not applied in this start of the PC ...`, code
    `unclean-shutdown`; `burner startup status` shows "This boot  SKIPPED once" and the last outcome says why; a start
    in which SRS changed no card does not count, a restart of the service in that start skips too, and while the record
    cannot be written the earlier start's note is kept and skips again; so values that freeze the PC after every apply
    freeze it every second start until you turn the start-up profile off); and **turns it off by itself** - until
    you turn it on again, saying why - when the kernel reports a reset of the graphics card in a start of the PC in which it was applied,
    after a start-up apply that began and never finished, after an apply that failed or was refused for a reason
    that would not pass, and when another card is at its address (a start-up profile applied in this boot and chosen
    again in the same boot - a rename, or Stop using and Use at start-up again - is still turned off by a later GPU
    reset in that boot, also after a restart of the service). After an apply that failed part way, the reason and the
    last outcome say what became of the card ("the earlier values were put back (and read back)", "nothing was
    committed", or "the earlier values were NOT (fully) put back", then what to do), in `burner startup status`, the
    Profiles page and the report. `burner startup run` exits 1 after `failed` and after an `off` caused by this run, and
    0 when the profile was already off. The earlier start's boot id stays in the service's own root-only state files;
    it is never written into the service's log, the reason, the last outcome or the status answer (`unclean_shutdown`
    is `{}` there). **After a normal shutdown or restart it stays
    on** (also after a short press of the power button): if it misbehaves, turn it off before you log in to the
    desktop, from a text console (Ctrl+Alt+F3, log in, `sysreport-search burner startup off`). **Stop using at
    start-up** / `burner startup off` makes the service forget it and removes the autostart entry; the card is not
    changed by that - use Go back to factory settings or restart the PC. While a start-up profile is on and the
    service cannot note in its own folder that it changes a card, it refuses every change except Go back to factory
    settings (a freeze after the change would otherwise not be seen). Renaming, deleting or replacing
    (`save --replace`) the start-up profile turns it off first; `[START-UP]` is shown only while the service's
    values are the profile's own. There is one start-up profile per PC. `srs-burnerd --remove` deletes what the
    service kept; `--remove --user NAME` that user's, also in the running service.
  - The search's result text and `burner search undervolt` now say how to make a profile of a result.
  - For developers: `burner_profile.c` (profile files, result and Tux Burner readers, LACT's names and the LACT
    entry, the autostart entry; no GTK), `gpu_tune_profile_gui.c` (the page), `burnerd_boot.c` (the service's
    start-up profile and its guards); the service's protocol is 1.3 (`set_boot_profile`, `clear_boot_profile`,
    `apply_boot_profile`, capability `boot-profile-v1`; `status` has `boot_profile` and `unclean_shutdown`), with
    records in its state folder (`boot-profile`; `tuned` with its `skip_boot` line; `applied-card`, the card a
    start-up apply wrote to in this boot). `make test-profiles` runs `tests/burner_profile_unit.c`,
    `tests/burner-profile-test.sh` (the command line with the service's test build: clean stops, kills and new
    made-up boots, made-up kernel reset reports, a made-up LACT running or set to start, made-up Tux Burner files) and
    `tests/burner-profile-gui-test.sh` (the page under Xvfb); `make test-asan` also runs the command-line test
    under AddressSanitizer and UBSan; the fuzz target also reads its input as a profile file,
    a result record, a Tux Burner profile, LACT's settings file and the service's start-up record. Test switches
    (only with `SRS_TESTING=1`): `SRS_TEST_PROFILE_SCRIPT`, `SRS_TEST_PROFILE_LOG`, `SRS_TEST_STARTUP_WAIT_S`. The shape of Tux Burner's saved
    profiles and of the LACT entries it wrote was read from its source (facts only, no code copied; see CREDITS).
  - **Tested on the made-up card only.** A real start-up apply after a real login, a real LACT importing a file SRS
    wrote, and real Tux Burner profiles are still to be checked. Also still to be checked on a real PC: that a
    normal shutdown is seen as clean (otherwise the start-up profile would be skipped at the start after every
    shutdown that followed a change), when the autostart entry really runs on KDE Plasma and GNOME, that the kernel's GPU
    reset reports reach the service, and what the driver leaves on the card after a reset.
- **SRS says when it runs in a virtual machine or a sandbox, and what that limits.** SRS works out once, read-only,
  where it is running and says it in plain words:
  - the **Overview** has a line above "Is my PC OK?" - "Running in a virtual machine (QEMU / KVM): some readings
    show the virtual hardware or nothing", "Running inside a Flatpak sandbox: parts of this PC are hidden from
    SRS" - with a **What is limited** button; the **classic main window** starts with the same sentence, and
    **saved reports** (`-save`, Save Report) carry it right under their first line;
  - **Processor > Hypervisor** has a new part, **Where SRS is running**: Virtual machine yes / no and its name,
    how SRS knows, Sandbox yes / no, and the list of what is limited (virtual machine: sensors, SMART, memory
    modules and timings, processor clocks and voltages, graphics and GPU tests, SRS Burner, power, benchmarks;
    sandbox: processes, Run as root and the root-only data, start-up options, helper programs, operating system
    pages, files, SRS Burner);
  - a virtual machine is recognised by the processor's hypervisor flag, the hypervisor's CPUID signature (x86)
    and the machine's name in DMI, and named: QEMU / KVM, VMware, VirtualBox, Microsoft Hyper-V (also as Windows
    Subsystem for Linux 2), Xen, Parallels, bhyve and the common cloud machines. Xen's control domain (dom0)
    counts as the real PC. The machine's maker is matched as a whole word (a maker called "Xenia Systems" is not
    Xen) and a model name only when it is exactly a virtual machine's ("KVM", "KVM Virtual Machine", "VMware..."; a
    "KVM Switch Pro" is a real PC). A Flatpak is recognised by `/.flatpak-info`, a snap by `SNAP` with SRS's own file
    inside it and the snap's own `meta/snap.yaml`. On a real PC with a normal install only two lines appear in the Hypervisor item (Virtual
    machine: no, Sandbox: no).
  - Inside a Flatpak or a strict snap: **Run as root** explains why it cannot work there instead of failing; the
    badge reads **Limited (sandbox)** and the Run as root button is hidden; **Refresh root data at boot** and
    **Start with the desktop** are greyed out with the reason; the Overview's drive health and free disk space
    lines say they cannot be checked in a sandbox; the distribution's name is the PC's (from
    `/run/host/os-release` in a Flatpak, from the host's copy under `/var/lib/snapd/hostfs` in a snap -
    untested), not the runtime's.
  - **SRS Burner inside a sandbox changes nothing.** Every change goes through SRS's GPU service `srs-burnerd`, a
    root service outside the sandbox; SRS does not use it from inside a Flatpak or a strict snap (and neither
    package contains it). The SRS Burner tab still shows the card's values; Try a setting and Find a safe
    undervolt say why nothing can be changed ("SRS runs inside the Flatpak sandbox ...") and their buttons stay
    greyed; for a first-time user (the Flatpak keeps its own settings, so no agreement yet) the locked view says
    the same and **Unlock GPU tuning...** is greyed: no damage agreement is offered for something that cannot work
    there; `burner apply`, `burner restore` (all three: `start`, `stock` and `lact` - LACT's command is not run either)
    and `burner search` give the sandbox reason first (before asking for the agreement) and refuse before anything
    is sent (exit 2); SRS does not even contact the service there;
    `burner status` names the service as "not used inside the Flatpak sandbox" and suggests no set-up command
    (it cannot work from there). **In a virtual machine** SRS Burner is not blocked (a graphics card passed
    through to the virtual machine is a real card); `burner status` adds one line on what a virtual machine
    means for it. Not tried with a passed-through card.
  - Tests: `tests/runenv-test.sh` (75 checks on made-up machines, now also the SRS Burner lines of the lists and the stricter DMI and snap rules);
    `tests/burner-try-test.sh` checks SRS Burner in a made-up Flatpak and a made-up virtual machine, on the
    command line and on the page (33 new checks, the three restores included). The 2.7-based version of the notice was also seen in a real
    Flatpak sandbox; **the 3.0 development build was not built or run as a Flatpak or a snap, and none of it
    was tried in a real virtual machine** - please report what you see there.
- **Flatpak and snap packaging (prepared, not in any store).** A Flatpak manifest (`packaging/flatpak/`, GNOME 51
  runtime, no extra modules) and `packaging/build-flatpak.sh`; the release workflow builds
  `srs-sysinfo-VER-x86_64.flatpak` and adds it to the GitHub release (set up; those jobs have not run on GitHub yet). The sandbox's permissions and their reasons
  are in the manifest; what the sandbox hides is in the user guide (3.7). SRS is not on Flathub;
  `packaging/flatpak/SUBMIT.md` says what stands in the way (among others: Flathub does not take manifests
  written with AI help). A snap recipe, `snap/snapcraft.yaml` (core24, strict confinement, the gnome extension;
  interfaces hardware-observe, system-observe, mount-observe, network-observe, network, home, opengl, x11,
  wayland, desktop; licence GPL-3.0-or-later AND MIT AND 0BSD AND CC-BY-4.0, as the metainfo; grade `devel` until 3.0.0). The workflow builds the snap; it
  uploads it to the Snap Store only for a version tag, only when the repository variable `SNAP_PUBLISH` is
  `true`, and only after a person approved the run (environment `snap-store`, which must exist with its required
  reviewer BEFORE the variable is set: GitHub would otherwise create it without one; `packaging/snap/SETUP.md`),
  and then **always to the edge channel** (there is no channel setting), never to stable by itself. The steps for setting this up are in
  `packaging/snap/SETUP.md`. Both leave out SRS's GPU service and its units, and the workflow checks
  it for both (`build-flatpak.sh` for the Flatpak; the snap job lists the snap with `unsquashfs -l` and fails when
  it holds `srs-burnerd` or `lib/systemd`). A manual run ("Run workflow") on a tag makes no release and uploads
  nothing: the release, Flatpak-release and snap upload jobs run only for a pushed tag. **Not built or run
  yet:** the four new workflow jobs (`flatpak`, `flatpak-release`, `snap`, `snap-publish`) have not run on
  GitHub, the snap was written without snapcraft at hand, and the Flatpak manifest's source is a placeholder
  (the `v3.0.0` tag and a sum of zeros) that is set at the 3.0 release. `make check-licence` now also checks the
  snap's `license:` line and the metainfo's `project_license` (the full expression above) and that the Flatpak installs
  the licence text, and its self-test tries six more mistakes in these files. The Flatpak and snap "What is limited"
  lists end: "For everything, install the SRS package for your distribution. The AppImage shows everything too, but GPU
  tuning needs the package's GPU service (the AppImage has none)".
- **For developers: GUI tests leave the PC's Flatpak alone** (found while making the Flatpak). A
  document portal started on a test's private D-Bus session with the real `XDG_RUNTIME_DIR` mounted over
  `/run/user/UID/doc` and took the real mount away when the test ended (Flatpak apps then failed to start until
  `xdg-document-portal` was restarted). 3.0's `tests/private-bus.sh` already gives the bus a scratch runtime
  folder and a configuration that starts no service; now it also removes that folder only when nothing is mounted
  inside it any more, gives a scratch runtime folder without `dbus-run-session` too, and refuses to run a test on
  the private bus with the real runtime folder. `tests/perf-tray-test.sh` and `packaging/test-appimage.sh` use a
  throw-away runtime, config, cache and data folder and switch portals and gvfs off.
- `packaging/build-flatpak.sh` never empties an output folder it did not make (it refuses `/`, the home folder,
  the repository, and a non-empty folder without its marker file), fails when `srs-burnerd` is in the app, and also
  swaps in a quoted `sha256:` (the placeholder is quoted: 64 unquoted zeros are a number in YAML).
- **Changed compared with 2.7.x (outside the new SRS Burner parts).**
  - **Saved system reports are redacted by default.** `-save` masks the host name, serial numbers, MAC addresses (the
    vendor half is kept), UUIDs and the boot and machine IDs unless you add `--no-redact`; `--redact` still works, and
    both at once are refused (exit 2). The report's second line says what was removed and how to keep it. In the
    window, *Options -> Redact identifiers in saved reports and copied text* is on by default and covers Copy / Ctrl+C
    too; it is switched on once also when an earlier SRS saved your settings with it off (SRSDEF.ini then gets
    `Redact Reports Default=3`, and an untick made with 3.0 is kept). Untick it to save or copy everything. For
    developers: `make test-reports` (`tests/redact-test.sh`, `tests/runenv-test.sh`).
  - **GPU Burnin: wrong values always win.** A device that read back wrong values makes the run FAIL (exit 11)
    whichever device comes first and whatever ended the run (with All GPUs, a temperature stop, a hang or a runtime
    error on another device no longer turns it into "ended early"); a hot card's temperature note does not replace a
    FAILED device's state and note.
  - **GPU Burnin's temperature limit fails closed.** A sensor that cannot be read at the start (a card asleep) is
    still watched once it answers; a sensor that could be read and then fails 4 reads in a row (about 1 s) ends the run
    like the limit (exit 15), with the plain reason "a temperature sensor stopped answering (the GPU was not reported
    too hot)" - unless the GPU then reports a lost device, a hang, a runtime error or wrong values, which replace it as
    the run's end (a GPU reset makes the sensors fail first). The short exit-code lists (`gpu-burn --help`, the man
    page, the CLI reference) name both for exit 15. In 2.7 a sensor that stopped answering left the run going without a temperature watch.
  - **`gpu-burn --watch-kernel`:** the kernel-log line "Failed to initialize parser" (a program still using a GPU
    context that an earlier reset took away; amdgpu writes it at every try) is listed but does not count as a GPU
    reset: no exit 14 for it alone.
  - **CUDA libraries: NVIDIA's own only with an NVIDIA card.** On a PC without an NVIDIA graphics card SRS never loads
    NVIDIA's `libcuda`, `libnvrtc` or `libcublas` (nvidia-utils or the CUDA toolkit can install them next to ZLUDA):
    each name is first looked up as a file (LD_LIBRARY_PATH, /etc/ld.so.conf and its includes, the system folders;
    only an ELF of SRS's own kind) and loaded by that full path only when it is ZLUDA's; a ZLUDA copy in a later folder
    is found past an NVIDIA one, and a refused NVIDIA `libcuda` is named with the reason. With an NVIDIA card the names
    load as before. Opening GPU Burnin or the GPU Compute comparison on such a PC only looks for the library; ZLUDA's
    `libcuda` is loaded when CUDA is used. An NVIDIA card counts here (and for the CUDA toolkit below) only when it
    uses NVIDIA's driver `nvidia` (not one passed to a virtual machine on `vfio-pci`, or on `nouveau`). When the CUDA
    driver refuses SRS's built-in kernels on a PC without such a card, GPU Burnin and GPU Compute say to update ZLUDA
    (or the driver). A failed CUDA event creation frees the CUDA context it made (a retry keeps none). Not tried on a
    real NVIDIA PC or with NVIDIA's real libraries.
  - **NVIDIA's Vulkan driver is skipped without an NVIDIA card.** Without an NVIDIA card on NVIDIA's driver, SRS
    tells the Vulkan loader to skip NVIDIA's Vulkan driver (`VK_LOADER_DRIVERS_DISABLE=*nvidia*`, also for the
    programs SRS starts), unless you set a loader driver variable yourself. The OpenCL loader is not filtered (see
    *Known limits* below).
  - **The CUDA toolkit is offered only on a PC with an NVIDIA graphics card.** Without one there is no question
    before a CUDA run and no note after it, the Options window says "not offered" and why (and to update ZLUDA or
    the driver when the CUDA driver refuses SRS's kernels; its greyed button reads *Install...*), and `cuda-toolkit
    --install` does not start.
  - **GPU Top** (the window, `gpu-top` and the performance monitor) loads NVIDIA's library (`libnvidia-ml.so.1`) only
    for an NVIDIA card on NVIDIA's own driver, as SRS's GPU service does: an NVIDIA card on `nouveau` or passed to a
    virtual machine (`vfio-pci`), or without a driver link, does not load it (on a PC with ZLUDA that library is
    ZLUDA's stand-in). It does not show the NVIDIA card's UUID in Device Info (window and `gpu-top` text): SRS shows
    no serial numbers or UUIDs of the GPU.
  - The GPU reading of the tray title and of Stress & Burnin skips a card the kernel has powered down (reading it
    woke the card).
  - SRSDEF.ini is read and rewritten in whole lines of any length and replaced only when every read and write worked.
  - **Startup Apps keeps its copies out of `~/.config/autostart`.** Removed entries are kept in
    `~/.local/share/srs/autostart-removed` (2.7: `~/.config/autostart/.srs-trash`) and the originals of your own
    autostart files, kept once before SRS first changes one, in `~/.local/share/srs/autostart-originals`
    (2.7: `<name>.desktop.srs-bak` beside the entry), where security scanners (an autostart check) reported them as
    suspicious autostart entries. Those of 2.7 and older move there by themselves the first time Startup Apps lists or
    changes the entries: plain files only, names kept (a removed entry whose name is taken gets `NAME-1.desktop`; an
    original whose name is taken stays where it is and is still used), no symbolic link followed, an autostart folder
    that is a symbolic link left alone, the old trash folder removed only when empty. Undo, Restore Removed and Restore
    Default keep working (the undo log follows the move; an Undo of a 2.7 Restore moves the entry on too).
  - **`gpu-burn` number options must be one whole finite number.** `--seconds`, `--limit`, `--cool`, sizes and the
    other number options of `gpu-burn`, `burn`, the benchmarks and `ir` exit 2 on `nan`, `inf` or `10x` (`--limit nan`
    switched the temperature stop off, `--seconds nan` never ended); GPU Burnin refuses such a time or limit itself too,
    and `burn --cool` below 0 exits 2.
  - **GPU Burnin gives no verdict instead of a doubtful PASS.** A run whose own numbers passed ends without a verdict
    (exit 13 with `--json`, `"end":"incomplete"`; else 1; NO VERDICT in the report and the history) when the matrix
    load's set-up (opening the GPU, sizing the work) took more than half of `--seconds` ("only N s of the M s were
    sustained load, under half - run it longer"; not on a software renderer), or when `--watch-kernel` lost kernel-log
    lines (the log overran it, a read error, a line too long): "kernel log lines were lost - a GPU fault could have
    been missed", and the JSON gains `kernel_records_lost`. Wrong results (11) and a reset (14) keep their codes.
  - **`gpu-burn --watch-kernel` reads the kernel log more carefully.** A reset, ring timeout, Xid, hang or lost device
    line with no PCI address counts for every card (it was taken for the card of the line before it; only follow-up
    lines - a lost context, a reset's "succeeded" - still are); with All GPUs every GPU of the run counts (only the
    first did); the host name and UUIDs are masked in the lines it keeps; records up to the kernel's 8 KiB are read
    whole; a failed seek to the log's end opens no watch.
  - **GPU Burnin's VRAM load:** the bandwidth probe judges the buffer size the driver gave (a shrunk 128 MiB probe no
    longer counts as 256 MiB); Stop or the temperature limit during the first fill sends no more work; Vulkan opens the
    listed device by its PCI address (a hot-plug cannot change which one); a failed wait for the GPU leaves the device
    alone; the window's GPU Burnin closes its status file once.
  - The AppImage builds again on Ubuntu 22.04's GLib 2.72 (the search window used a GLib 2.74 spawn flag; older GLib
    gets the same /dev/null input through the window's own child set-up); no other GLib / GTK call newer than GLib 2.72
    / GTK 3.24.33 is used.
  - The Windows images' version resource follows SRS's version (it said 1.0). The CI copy of the Arch PKGBUILD has the
    AUR file's optional dependencies `libdrm` and `elksmart-comm-git` and the NVML words of `nvidia-utils`;
    packaging/README's AUR step gives the full licence list (with GPL-3.0-only) and its bump step lists every file the
    3.0.0 bump changes. The GPU Tuning test and its fake service read the version from srs.h. The guide's example
    values use a made-up login (`alex`, `/home/alex`).
  - **Device name lists updated to hwdata v0.413** (the AppImage's own `pci.ids` 2026.10.31, `usb.ids` 2026.06.26,
    `pnp.ids`); packaging/README has a release step that refreshes them before every release, and the Makefile's data
    target takes `HWDATA_DIR` for the Windows copies.
  - Packages: the Arch package ships all man pages (srs-gui(1), sysreport-search(1), srs-sysreport(1), srs-root(1)
    beside srs-burnerd(8)), stamped with the version and month like the Debian and RPM ones. The release page gets its
    own release notes (`packaging/release-notes/v3.0.0.md`) instead of this whole changelog; the release workflow's
    first step stops when the notes are 100,000 characters or longer or this heading still says "unreleased".
  - Profiles and search results: a card's PCI address and its four PCI ids must be hex digits in every place. A file
    with spaces, + or - signs or a second "0x" in them (for example "-001:-1:-1.0" or "0x+123") is now refused with
    "the card's PCI address is missing or wrong" / "the card's four PCI ids are missing or wrong" instead of being
    listed. Nothing reached the card before either (the service checks the address again).
  - Import a search result: a name over 48 characters is refused ("a profile name has at most 48 characters")
    instead of being saved cut short.
  - srs-root: the small file it uses for the memory-controller (SMN) reads is made inside its root-only collecting
    folder, so it is removed even when srs-root is stopped part-way; before, it was left in /tmp.
  - The searches: when SRS's GPU service answers the return of the start values at the end with an error (its one
    attempt failed), the search now says "SRS's GPU service could NOT put the start values back (...). It does not
    try again, and nothing else will put them back by itself: check the card (burner status)" and how to put them back.
    Before, that line said the service would still put them back by itself after the search, which it does not (the
    summary below it already said so). No answer in time, a session the service had ended already and any other
    refusal each get their own plain line.
  - Unlock GPU tuning: Enter in the I ACCEPT field no longer closes the agreement without a word (it pressed the
    default button, Cancel, so the page stayed locked and nothing said why). Enter there now unlocks once the box is
    ticked and I ACCEPT is typed exactly; otherwise it says "Not yet: tick the box above and type I ACCEPT exactly
    (capital letters), then press Enter or Unlock GPU tuning." and never cancels. The dialog says "Type I ACCEPT (in
    capital letters) to unlock:". The words must still match exactly; Cancel stays the default button.
  - **New: Limits and LACT...** (the author: "the gui needs to make it easier to override lact"). The Limits box of Try a
    setting has a button in place of the hint: it shows srs-burnerd's undervolt floor, core clock ceiling and whether
    Test anyway may be used while LACT runs, with where they come from, and changes them (each number with a Default
    button). A limit past its default (a floor below -110 mV, a ceiling above +1000 MHz, Test anyway allowed) shows
    srs-burnerd's own strong warning - one text now, shared by `--set-limit` and the window - and needs the tick and
    I ACCEPT typed exactly (Enter as in the agreement); a stricter limit or the default needs a normal confirmation.
    It then runs `pkexec /usr/lib/srs/srs-burnerd --set-limit NAME=VALUE [--i-accept-the-risk]` once per changed limit
    (an argument list, no shell; srs-burnerd itself when the window runs as root), shows srs-burnerd's answer in plain
    words ("not changed: the administrator password was not given" when the prompt is closed) and reads the page
    again. The window never writes the limits file and keeps no password. Greyed inside a Flatpak or Snap. In SRS's
    tests (SRS_TESTING) it never runs the real pkexec, only the test's stand-in, as Switch them off...; a test root of
    "/" is not taken as a made-up one (second Fable check L3).
  - A search that ends at SRS's undervolt floor or clock ceiling - the last value it may test passed, or the next was
    refused as below the floor / above the ceiling - now says so in its result: "it reached SRS's floor of -110 mV
    (the deepest undervolt SRS's GPU service writes), so it went no deeper", and that Limits and LACT... (or
    `srs-burnerd --set-limit`) moves it. Before, a search that stopped at -110 mV looked broken.
  - The LACT refusals of Try a setting, the searches and the service now name Limits and LACT... (Allow testing while
    LACT runs) beside the command.
  - **A search while LACT runs, from the window** (the author's report: with tests allowed, Try a setting offered Test
    anyway but the search pages only said "only possible from the command line", and Start did nothing). When the
    administrator allows tests while LACT runs, the four search pages show the same warning as Try a setting's Test
    anyway (one text) and a box **Test anyway while LACT runs**; Start the search... works only with it ticked, the
    Start dialog says it once more, and the search runs with `--override-lact` (its tuning session is begun with
    "test anyway", so the automatic return uses it too; SRS's GPU service still decides at every request). The tick
    counts for one search. Without the administrator's permission the page says the search does not start and names
    Limits and LACT... on Try a setting (no more "Go back to factory settings first" for LACT). The service's
    automatic-return answer no longer reads "LACT is running (LACT is running ...)". Changing a number on a search
    page no longer turns Start on past the orange line that says why it cannot start (Start looked usable and did
    nothing); whenever Start is grey, the page shows why.
  - **The fan and CoolerControl (the author's report):** SRS no longer refuses every graphics-card fan change just because
    CoolerControl runs. Many people run CoolerControl only for their case fans and use the card as a temperature
    source. SRS's GPU service now reads CoolerControl's own settings (`/etc/coolercontrol/config.toml`, root only, with
    a small, strict line reader - no network, no API) and leaves a card's fan to CoolerControl only when a
    `[device-settings.<uid>]` section sets a channel of a device it lists as a graphics card (`amdgpu`, an NVIDIA or
    Radeon name, `gpu`, or a device it does not list). CoolerControl does not say which card a device is, so with
    several cards one such setting keeps SRS off the fans of all of them. Settings that cannot be read (missing, a
    link, changeable by other users, a layout the reader does not take) keep the old block and say "SRS could not
    read CoolerControl's settings (...)". A channel setting written another valid way (a key right under a bare
    `[device-settings]` heading, or `device-settings....` at the top of the file; second Fable check M1) is "unknown"
    too, never "reads-only", and so is a file with no `[devices]` section (an empty or cut-off file; M2). SRS reads
    CoolerControl's saved file, not the running program: a hand edit while CoolerControl runs is seen only after
    CoolerControl saves it (guide, srs-burnerd(8)). The same rule for every fan change, the check right before its commit and
    *Go back to factory settings*. `status` reports it (`coolercontrol`: none / reads-only / controls / unknown), and
    the window and the command line follow only that answer: they never relax it on their side. `burner status` has
    a CoolerControl line ("running, does not control this card's fan (it only reads its temperature)" or "running,
    controls a graphics card's fan (device settings for amdgpu)"). LACT's rules are unchanged. SRS never changes
    CoolerControl or switches it off.
  - **The undervolt search follows a moved floor** (the author's decision). When the administrator moved SRS's floor
    below −110 mV (`srs-burnerd --set-limit voltage-floor=MV`), the window's **Last value** now goes down to that
    floor (before, it stopped at −110 mV and only the command line could go deeper); past −110 mV, **Start the
    search** asks for the last value typed (as `--confirm to=MV`), and Enter in that field starts only when it is
    right - otherwise it says what is missing and never cancels. The suggestion (still the deepest value that passed
    plus the margin) and the start-up profile may then go down to that floor, never past it. SRS's GPU service works
    this out from its own limits and reports it (`burner status`: *Deepest Suggested Voltage Offset*); a floor moved
    back up turns a deeper start-up profile off at its next apply. With the default floor nothing changes: −110 mV.
    Try a setting keeps its tick for a value deeper than −110 mV.
  - **Programs that conflict with GPU tuning** (the author's request: SRS 3.0 replaces Tux Burner, and the two cannot
    run together). Unlock GPU tuning... and `sysreport-search burner agree` name, above the tick box, the programs
    that must not change a card at the same time as SRS: Tux Burner's service `tux-burnerd` (also when it is only
    installed and enabled, not running), CoreCtrl's helper and, with an NVIDIA card, GreenWithEnvy or
    nvidia-settings. Only after the tick and I ACCEPT, SRS switches Tux Burner's services off (CoreCtrl and
    GreenWithEnvy are only named: you quit them) with ONE `pkexec systemctl
    disable --now -- UNITS` (full paths, no shell; systemctl itself when SRS runs as root) and says per unit whether
    it is off. If the password is not given, the agreement is still saved and SRS says the programs still run and
    changes stay refused; the Try a setting page then shows an orange line with **Switch them off...** (only once the
    agreement is accepted: second Fable check L5; systemctl's two questions behind it give up after 3 s and are
    remembered for 10 s, so a stuck systemctl never freezes the window: L4), which does
    the same step on its own after a question. Afterwards SRS looks again (second Fable check M3): when systemctl says
    off but Tux Burner is still there - a `tux-burnerd` process started without its unit, or only its socket file
    `/run/tux-burnerd.sock` left over -, it says so ("But Tux Burner still runs ..." / "... is not gone yet: its
    socket file ... is left over ...", with what to do) instead of "switched off"; `--setup` too, never "was switched
    off" and then "is running too" in a row. `srs-burnerd --setup --accept-agreement=1` switches an enabled or
    running `tux-burnerd.service` (and `tux-burnerd.socket`) off too, one line per unit ("Tux Burner's GPU service was
    switched off (systemctl disable --now tux-burnerd.service): SRS 3.0 replaces it. Tux Burner's files are kept.");
    without the agreement it only says so. Nothing is deleted or masked - Tux Burner's files and profiles stay, so
    Import from Tux Burner... still reads them. LACT and CoolerControl are never switched off: SRS works alongside
    them and only names them; the CoolerControl line takes SRS's GPU service's answer (it "does not control this
    card's fan", or it "controls a graphics card's fan: SRS leaves that fan to CoolerControl"). The other-service
    refusal points to Switch them off... Tests: the window and the command line with stand-ins for pkexec and
    systemctl (nothing found: no section and no call; Tux Burner found: the text and exactly one call after I ACCEPT,
    none without it; the password not given; LACT and CoolerControl never in the call; Tux Burner's files unchanged;
    the CoolerControl line for each answer of the service) and the set-up path.
  - **New: Quick tune, the first page of SRS Burner** (the author, after testing the RTM build: "an easier to understand
    setup to test different GPU limits, like Tux Burner", "for every item like VRAM, GPU clock testing etc", and "we
    just need to get the auto testing to an easier working status"). One screen, after Tux Burner's tuning page:
    **Card now** on the left (the voltage offset, core clock offset, highest memory clock, power limit with factory and
    maximum, fan, temperatures, a live line, and one line each for SRS's GPU service, LACT, CoolerControl, conflicting
    programs and SRS's limits) and **Your plan** on the right: one row each for the voltage offset, core clock
    offset, VRAM speed (memory clock) and power limit, with a box ranged to SRS's limits and the driver's range, a
    **change** tick, **Test...** and **Find best...**. Find best... starts the matching search (Find a safe undervolt,
    Find a safe overclock, Find best VRAM speed, Find best efficiency) from the row's value with the pages' defaults -
    to −110 mV (or the administrator's deeper floor once its tick is typed), to the suggested cap +500 MHz, to the
    driver's highest memory clock, down to about half of factory power - so one click and the search page's own
    Start dialog start it. Test... is the same search with one value and no final check (a memory clock test steps
    from the card's memory clock up to the value). A search that cannot start says why next to the row, with the one
    button that fixes it (*Tick "I have saved my work"*, *Tick "Test anyway while LACT runs"* - each tick button
    says which box it ticks -, Limits and LACT..., Unlock GPU tuning...); no button is greyed without a reason.
    While it runs: step N of M, the value, the time left, the hottest temperature, passes and failures so far, and
    Stop; at the end one plain sentence and **Use in plan**, **Apply now...**, **Save into LACT...**, **Save as
    profile...** (shown only when there is a value to use). A test's run id carries "test" (the plan's stress test
    "plan"), so the history lists it as a test with its value and whether it passed; the search page's boxes are put
    back after a Start from Quick tune. A test (or the plan's stress test) is never offered as a search result (the
    author's answer): its record has a search's suggestion (the tested value plus the margin), so Profiles -> Import a
    search result and the search pages' history leave it out, `burner profile import-result` refuses it, and
    `burner history` lists it as a Quick tune test with no suggestion (`--json`: `quick_tune`, `suggestion` null);
    the runner still writes the record (gtr_run_is_test: the window's own AXIS-test- / AXIS-plan- run names). Ticks: *Allow values past the suggested floor (your floor: X mV)* (typed floor), *Test anyway while
    LACT runs* (only when the administrator allows it; it counts for ONE test or search, as on the search pages, and
    is unticked when the run starts or its Start is cancelled: third Fable check M3), *I have saved my work*; **Limits and LACT...** beside them.
    Durations: stress test seconds, search seconds per step, final check minutes (60 s, 60 s, 10 min). Buttons:
    **Preview** (what the service would write; nothing sent), **Apply...**, **Stress test the plan...**, **Save as
    profile...**, **Export to LACT...**, **Apply through LACT...**, **Load current values** and the two go-back
    buttons. An output box and a history of every test and search (double-click a suggestion: *Use in plan*). It is
    a front end only: Apply goes through Try a setting's own Apply dialog, Test and Find best through the search
    pages' own Start (their dialogs, the typed value past −110 mV, the runner's argv and every detector, the
    put-back), the profile and LACT file dialogs are the Profiles page's own, the go-back buttons and Limits and
    LACT... are Try a setting's own. One search or test at a time. AMD cards only (NVIDIA: Try a setting, where the tab
    opens with an NVIDIA card: third Fable check L11). After Apply... or Apply now..., Quick tune's output says how
    Try a setting's Apply ended (done and what the card reads, not made and why, cancelled) (L11); Stress test the
    plan... on a card without a voltage offset says so instead of a meaningless number (L11).
  - **New: Apply through LACT...** (the author: "keep the ability to manually adjust settings like lact. Make it where
    it can override lact, change lacts values"). While LACT runs, Quick tune can write the plan INTO LACT, so LACT
    owns and keeps the values (no conflict, no Test anyway). SRS checks the values against its own limits first (as
    Save for LACT: the card's ranges, the floor and ceiling, no raised voltage, no power limit above factory, no clock
    offset above the suggested cap), shows LACT's value now and the new one per field and the LACT profile in force,
    with the same warnings as Apply. LACT applies its whole settings block again, so the dialog shows **all four**
    values LACT will apply, now -> new, the unticked ones marked "unchanged, LACT re-applies it" (and where the card
    differs now), and SRS refuses - nothing sent - when the voltage offset, core clock offset or memory clock, LACT's
    own unticked ones too, is outside its limits, naming the value ("LACT would apply its own voltage offset again
    (-150 mV, a row you did not tick) ...") (third Fable check M2, the author's default); the warnings cover what
    changes on the card. The author's decision "Keep LACT's own power": with the power row not ticked, LACT's own
    power limit is kept as it is, even above factory (on the author's PC 374 W against a factory 304 W) - it is
    LACT's setting re-applied, not SRS raising it - and the power line says "374 W (unchanged: LACT's own setting,
    above the factory 304 W; SRS does not change it)"; a ticked power row is still at most the factory limit, also
    below LACT's own ("SRS only sets a power limit up to the factory 304 W; leave the power row unticked to keep
    LACT's own 374 W"). Save for LACT (the file export) keeps its rule. (Fourth Fable check M1, the coordinator's
    default under the author's rule "never more power without an explicit choice") When the power row is not ticked
    and the card's power limit is not LACT's value just now (set with Try a setting, or after Go back to factory
    settings), the click makes LACT set the CARD to its own value: the power line says so ("Power limit: LACT will
    set the power limit to 374 W (the card has 290 W now; factory 304 W). This is LACT's own setting, not SRS's."),
    and when that raises the card above factory (LACT's value above factory and above the card's), the dialog has a
    warning and a tick of its own, "I know LACT raises the power limit above factory" - Apply through LACT stays
    greyed until it is ticked, it is never ticked for you and counts for that one dialog only (it is read again
    before anything is sent). LACT's revert puts its old values back, which have the same power limit, so after
    *Put the old ones back* SRS says plainly where the card is left ("The card's power limit is now 374 W, not the
    290 W it had before ..."); after Keep it says "The card's power limit went from 290 W to 374 W: LACT's own
    setting." When the card already has LACT's value (the author's PC today), nothing changes: no tick, "unchanged".
    A LACT value lower than the card's is said on the line, with no tick. If the card's power limit changes while the
    dialog is open, nothing is sent. Fourth Fable check L1: after a refused confirmation or revert, the wait for
    LACT's own timer counts from when LACT answered the change (LACT starts its timer only after its apply), not from
    before the send. L4: the second look at SRS's GPU service right before the change refuses when the card is not in
    the fresh reading (asleep or removed) instead of letting it through. L6: tests/burner-quick-test.sh's check that
    the one-click run got --override-lact is a real check now (the service's log shows its changes made while LACT
    runs, override_lact); new tests against srs-burnerd's test build for Apply through LACT's refusals while another
    user's tuning session is open, while an automatic return is pending (session records written as the service
    writes them) and while a change of Try a setting is on its way (the service pauses after its checks), and for
    Save into LACT... refusing a result that no longer fits its row (SRS's floor moved) with nothing sent to LACT;
    the M1 cases (card 290 W / LACT 374 W / factory 304 W: the line, Apply greyed until the tick, the tick asked again
    in the next dialog, the revert's sentence; card = LACT 374 W: no tick, "unchanged"; card 300 W / LACT 280 W: the
    line, no tick). The guide's Working with LACT says "refuses" (not "waits") for the service-state reasons.
    Then it asks LACT's own daemon over its socket (LACT 0.10.x only: `system_info`,
    `list_devices`, `list_profiles`, `get_gpu_config`, then `set_gpu_config` with the card's whole settings and only
    `voltage_offset`, `gpu_clock_offsets` "0", `max_memory_clock` and `power_cap` changed - the fan block and every
    other field byte for byte). LACT applies them and waits for a confirmation: SRS asks **Keep these settings?** with
    the seconds left and sends `confirm_pending_config` with `{"command":"confirm"}` ONLY on the click; *Put the old ones
    back*, closing the dialog or the time running out send `{"command":"revert"}` (or LACT reverts by itself). (Third
    Fable check H1: the first build sent the bare word `"confirm"`, which LACT 0.10.1's serde refuses - its
    ConfirmCommand is an internally tagged enum, an object - so LACT's timer put every change back; the stand-in LACT
    took the wrong shape, so the tests passed.) LACT's error words are read from its `description` and the innermost
    `source` (L3), and an answer without its final newline or not one whole JSON object is an error, not an answer
    (L4). LACT is read once more right before the change (a profile or settings changed while the dialog was open:
    nothing is sent), and afterwards LACT and the card are read back and compared: the message says what they show,
    and plainly when it is not what was kept or put back. "Kept" is said only when LACT answered the confirmation
    with "ok"; after a confirmation or revert LACT did not take, SRS waits until LACT's own timer has certainly ended
    (its seconds plus 2 s) and then lets the read-back say what happened ("Not kept: LACT put the old values back",
    or "Kept") (third Fable check M1). LACT's confirmation timer is read from its settings file:
    `apply_settings_timer: 0` refuses Apply through LACT before anything is sent (LACT 0.10.1 would put the values
    back at once), and a 0 s answer from LACT is reported as not kept (L1). SRS sends revert only after LACT took
    SRS's own change: after a refusal or no answer it sends nothing more (LACT's timer does it), and "There is an
    unconfirmed configuration change pending" (another program's change waits in LACT) refuses with "confirm or
    cancel it in LACT first" (L2). Every request to LACT runs in a worker thread with 5 s for a whole read, so the
    window, the tray and the tuning session's heartbeat go on while LACT answers (L7); after a change LACT did not
    answer, the wait for its timer counts from when SRS gave up (LACT's timer may start only when its apply ends). It refuses with the same plain
    reasons as SRS's GPU service - another user's tuning session on the card, a pending automatic return (it would
    write old values over what LACT takes), the wait after a GPU reset - and while a change of Try a setting still
    runs, checked again from a fresh read right before the change (L5; `gtune_session_block`, shared with
    `gtune_can_write`).
    LACT not reachable, not letting the user in (its `admin_group`), switching profiles by itself, another version,
    or an answer SRS does not expect: a plain message, nothing kept. SRS never writes LACT's settings file and never
    restarts lactd. **Tested only against a stand-in LACT** (`tests/fake-lactd.py`, made-up values) that follows LACT
    0.10.1's source: it reads every request line as LACT's serde types do (request.rs, config.rs: the tag and args
    of each command, struct and newtype variants, the type of every field of the card's settings) and answers an
    unreadable line with LACT's own "Failed to deserialize" before it looks at anything pending; the test proves it
    refuses SRS's old confirm line. The first real use is the author's, with LACT's own revert timer as the backup.
  - Under the hood: `gtune_search_begin` starts a search page's own Start from another page; `gtune_tool_press` presses
    Try a setting's own buttons; `gtune_profiles_offer` opens the Profiles page's Save and Save for LACT dialogs for
    values that are not a profile yet; `lact_api.c` is the LACT client (its test seam: `SRS_TEST_LACTD_SOCKET`, only
    with `SRS_TESTING=1` and a made-up root, never the real socket; third Fable check L6: any other mix of the test
    settings - `SRS_TESTING` set to anything else, a made-up root or a test socket alone - uses neither socket, and
    the real `/run/lactd.sock` only when it is a socket owned by root, as LACT's own is; `tests/lact_api_unit.c`, in
    `make test-quick` and `test-burner-try`, checks every mix, the owner check and the reader without a window). Try a setting's test script shows its own page
    first (Quick tune is the tab's first page now). *Save into LACT...* stops when the result's value no longer fits
    its row, instead of going on with what was ticked before (L8); the window destroyed under a search page's Start
    dialog that Quick tune opened leaves the gone widgets of both pages alone (L9). Tests: `tests/burner-quick-test.sh` (also in `make
    test-burner-try`; `make test-quick` alone): the page on the made-up card, each row's Test... and Find best...
    opening the right search page's Start with the right numbers, Preview sends nothing, the deep tick needs the typed
    floor, the LACT tick only while LACT runs and the administrator allows it, a one-click search to its end with LACT
    running, Apply through Try a setting's dialog with its typed confirmation, and Apply through LACT (confirm only after
    the click, revert when not kept, no click in time, a refused change, another version, SRS's limits first, LACT
    not reachable). Guide: *Quick tune (start here)* first in the SRS Burner chapter, with *Working with LACT: test
    anyway, apply through LACT, export* and a new screenshot of the made-up card; glossary, README, release notes.
    (Third Fable check L10: srs-gui(1) names Quick tune as the page the tab opens on, with a paragraph on it;
    sysreport-search(1)'s `burner history` and `import-result` say how a Quick tune test is listed and that it is
    refused as a search result; the guide says that LACT re-applies all four values and that the tick counts for one
    run; the guide, glossary, tools section, README and release notes say "tested only against a stand-in that
    follows LACT 0.10.1's source".)

### Known limits and what was not tested

SRS 3.0 was built and tested on one PC (Ryzen 7 7800X3D, Radeon RX 9070 XT, ASUS X870, KDE Plasma 6 Wayland). These
parts were **not tried on real hardware** and may have a bug or two; please report what you see
([GitHub issues](https://github.com/eugenesflanagin-spec/srs-sysinfo/issues)):

- **Every change SRS Burner makes, apart from one manual change** (voltage, clocks, memory clock, power limit, fan,
  profiles, the start-up profile, the searches, Apply through LACT): made-up cards only (a made-up amdgpu driver that
  behaves like the kernel's and records every write). On the author's RX 9070 XT (the author's report, 2026-11-29), one
  manual change with Try a setting (LACT running, Test anyway) was set correctly, and the author checked the value in
  LACT; GPU Compute ran on that card on all 5 back ends. The searches, the start-up profile, the fan controls, Apply
  through LACT and NVIDIA cards were not tried on a real card.
- **AMD cards other than the RX 9070 series** (RDNA 4). RDNA 3 cards (RX 7000) were not tried on a real card either;
  SRS Burner does not change older AMD cards or Intel cards.
- **NVIDIA cards and NVIDIA's libraries:** untested on any real card or real NVIDIA PC. NVIDIA's real `libnvidia-ml`,
  `libcuda`, `libnvrtc` and `libcublas` were never loaded (only made-up stand-ins), and the CUDA toolkit offer was not
  tried on a PC with an NVIDIA card. How SRS finds ZLUDA's CUDA library (LD_LIBRARY_PATH, /etc/ld.so.conf and the
  system folders) was tried on made-up folders only: if SRS no longer finds ZLUDA on your PC, please report it.
- **OpenCL on an AMD PC with nvidia-utils installed:** an OpenCL run lets the OpenCL loader map NVIDIA's OpenCL
  library (`nvidia.icd`); SRS's Vulkan runs skip NVIDIA's Vulkan driver there. Not tested on such a PC.
- **The GPU service on a real PC** beyond that one manual change, LACT and CoolerControl in real use, a real LACT
  importing an entry SRS saved for it (what LACT does with it was read in LACT 0.10.1's source, not tried), and
  installing or removing the packages on a real system (the removal steps ran as copies on made-up folders).
- **Four new parts of the last round, never run against the real programs:** the reader of CoolerControl's settings
  against a running CoolerControl 5.x (it was only checked on made-up files and on two real saved files of
  CoolerControl 5.1.2), **Switch them off** against a real systemctl, pkexec and Tux Burner (stand-ins only), the
  password prompt of **Limits and LACT...** against a real pkexec (a stand-in only), and **Apply through LACT...**
  against a real LACT (only a stand-in that follows LACT 0.10.1's source).
- **GPU Burnin's new checks on a real card:** the VRAM load's 512 MiB floor and its "only part tested" note (also the
  check after the driver gave less memory than asked, which was only read, not run), and the stop when a real card's
  temperature sensor stops answering (made-up sensors only).
- **The fan on a real card:** when the firmware starts the fans again after zero RPM (its own start temperature, not
  shown by the driver), and the sixth fan curve point the firmware's table holds but the driver does not show.
- **Sandboxes and virtual machines:** the 3.0 Flatpak was built once on the author's PC and only its `--version` was
  started in the sandbox (it was not used), the snap was not built, and 3.0 was not tried in a real virtual machine
  or with a graphics card passed through to one.
- **Network tests on Wi-Fi, a VPN or a metered or mobile connection:** run on one wired Ethernet connection only.
- **The 32-bit (i686) and ARM (aarch64) command-line builds** (from source): built and checked by the compiler only,
  not run on such a machine.
- Laptops, Intel CPUs, ARM, desktops other than KDE Plasma 6.


## 2.7.0 - 2026-11-24

**Text size** for all of SRS (Ctrl + Plus / Minus / 0, Ctrl + mouse wheel), and **more stress loads in Stress & Burnin**, after s-tui's
stress options (SRS's own code): the CPU workers can run a
checked **Matrix multiply** (double precision, with the CPU's widest vector units - the hottest load), **SHA-256** or
**Square root** instead of Whetstone, and new **memory**, **sync** and **disk-write** loads run beside them or on their
own. Every new load except sync and disk write checks its results, so a wrong answer fails the run.

### Added

- **CPU load** chooser in Stress & Burnin (`burn --load whetstone|matmul|sha256|sqrt`):
  - **Matrix multiply**: 288 x 288 double-precision matrices, over and over, with the best code path the CPU has
    (AVX-512, AVX2 + FMA, SSE2 or plain C - the CPU Compute benchmark's kernels). The inputs make every answer exact,
    so each element is checked; a wrong one fails the run and names the first CPU it came from. Score in GFLOPS.
  - **SHA-256**: a 64 KB block hashed with the CPU's SHA instructions when it has them; every digest checked. MB/s.
  - **Square root**: square roots of whole-number squares, every result checked (the classic `stress -c` load). M/s.
  - **Whetstone** stays the default, as before.
- **Memory, sync and disk loads** (a folded line under the GPU options; `burn --memory N --memory-mb MB`,
  `--sync N`, `--disk N --disk-mb MB`, `--disk-dir DIR`, `--cpus none` for these alone):
  - memory workers write their own block with a pattern that changes every pass and read it all back; a wrong value
    fails the run. All together at most 75 % of the free memory - more is refused before anything starts;
  - sync workers rewrite 64 KB of a file and flush it to the disk, over and over;
  - disk workers write a file of the chosen size over and over with data that cannot be compressed, flushed every
    16 MB; the free space (plus 1 GB) is checked first. An SSD wears with every write (a fast NVMe drive can take 1-2 TB
    in 15 minutes): the start question, the tooltip, `burn --help` and the guide say so;
  - the files have no name in their folder (default `~/.cache/srs`) and are gone when the run ends, even if SRS is
    killed. The side loads follow the burn / cool phases (Timed works for them alone too) and stop with Stop or the
    temperature limit: the CPU load at once (measured: under 0.1 s), a disk or sync worker after the write or flush it
    is in.
- The summary (window, Copy, saved `burnin-*.txt` and `burn`'s output) names the load and its code path
  ("Matrix multiply (AVX-512)"), shows each thread's score in that load's unit and its wrong results, and has a line
  per side load. The new choices are remembered in `SRSDEF.ini` (`Stress CPU Load`, `Stress Memory Workers`, ...).

- **Text size** (Options -> Text size, **Ctrl + Plus / Minus / 0**, or **Ctrl + mouse wheel**: forward larger, back
  smaller): all of SRS's text - reports, buttons, menus,
  headings, in the main window and the classic view - from 50 % to 300 %, remembered (`Text Size` in `SRSDEF.ini`).
  The reports' columns grow with the text, so tables stay lined up; only SRS changes, not the desktop.

### Changed

- "Same CPU (Whetstone)" is now just **Same CPU**: the CPU load chooser beside it says what runs.
- When SRS's program file was replaced while SRS was running (a package update or a rebuild), GPU Burnin and the GPU
  Compute comparison failed at once with "exit code 127" and an empty log. They now say "Not started: SRS was updated
  or rebuilt while it was running ... close SRS and start it again".
- `burn` exits 2 with the reason when a side load is refused (too much memory, not enough disk space, a folder that
  cannot be used), and its per-thread table's last column is **Check** (`ok`, `FAIL (affinity)` or `N wrong`).

## 2.6.0 - 2026-11-23

**GPU Tuning (read-only)**: a new tab and `gpu-tune status` that show what each graphics card is set to right now
(voltage offset, clock offset, memory clock, power limit), the driver's ranges, and the state of Tux Burner and LACT -
it only shows, changing settings comes in a later version through Tux Burner. Also: GPU Burnin for other programs
(`gpu-burn --json`, exit codes, `--pci`, and `--watch-kernel`, which fails a run on a GPU reset in the kernel log), a
fairer GPU Compute comparison for ROCm / HIP, CUDA and OpenCL that no longer closes SRS when a GPU runtime crashes
(measured on one Radeon RX 9070 XT: the FP32 multiply-add chain on ROCm / HIP and OpenCL (ROCm) about twice as fast, the
launch round trip 5 to 8 times shorter, Rusticl's upload and download level with the others; other GPUs not
measured), CPU telemetry from the SMU PM table, five more
DDR5 timings and the AGESA version, CPU speeds at the measured base clock (BCLK / eCLK), and The Big Top from the tray
with its own Tray Meter Speed.

### Changed

- **GPU Compute comparison: HIP, CUDA and OpenCL lose less speed to SRS's own code (measured on one Radeon RX 9070
  XT; other GPUs not measured).** The work, its size and every result check are unchanged on every back end; what
  changed is how SRS has it compiled, how it waits, and how it copies. Vulkan is untouched. The numbers in brackets
  in the points below are the gaps **before** these changes, from the author's 60 s GPU Compute comparison run of
  2026-11-23 04:58 on that card (Vulkan = 100%; recorded in EVIDENCE.md). The changes were written on the compiler's
  output and the fake GPU runtime, and then measured on the card:
  - **Measured (one Radeon RX 9070 XT, RDNA 4; Mesa 27.0-devel RADV and Rusticl, HIP 7.16, ZLUDA CUDA 13.0, ROCm
    OpenCL).** `sysreport-search gpu-compare --seconds 10`, once with the build from before these changes and once
    with this one, one after the other in the same session with the same GPU settings; every result checked in
    both, no GPU reset in the kernel log. Vulkan = 100% in each run. One run of 10 s per test each, so a few
    percent either way is noise.
    - FP32 multiply-add chain: ROCm / HIP 19715 -> 40680 GFLOPS (38% -> 78% of Vulkan), OpenCL (ROCm) 19918 ->
      39156 (38% -> 75%). CUDA (ZLUDA) 19913 -> 20801 (38% -> 40%) and OpenCL (Rusticl) 35572 -> 34094 (68% ->
      65%) did not really move.
    - Kernel launch round trip: ROCm / HIP 105 -> 17.1 µs, CUDA (ZLUDA) 105 -> 17.4, OpenCL (ROCm) 106 -> 21.0,
      OpenCL (Rusticl) 310 -> 40.4 (Vulkan 24.4 and 23.7).
    - OpenCL (Rusticl): upload 25.91 -> 53.00 GB/s, download 5.25 -> 52.58 GB/s (Vulkan 55.8 and 52.6); FP32
      matrix multiply, own kernel, 3526 -> 4083 GFLOPS (58% -> 69%); through CLBlast FP32 5278 -> 9073 and FP16
      5689 -> 13738.
    - FP32 matrix multiply, own kernel, stayed about where it was on ROCm / HIP (3443 -> 3582, 57% -> 61%),
      OpenCL (ROCm) (3569 -> 3409, 59% -> 58%) and CUDA (ZLUDA) (5389 -> 5378, 89% -> 91%): **the 64-wide waves
      and the lighter barrier did not close that gap on this card.**
    - Lower in the second run, and not explained: OpenCL (ROCm) FP64 (own kernel 889 -> 827 GFLOPS, CLBlast 882
      -> 817, multiply-add chain 937 -> 870) and CLBlast FP32 (12786 -> 11521); hipBLAS FP16 (13003 -> 12173).
      FP64 was within 1% on every other back end.
    - To be fair to both runs: the desktop shell (plasmashell) began to crash and restart over and over, for
      reasons that have nothing to do with SRS, about a minute before the second run ended - while its last
      column (Rusticl) was most likely running. That can only have lowered the second run's numbers. The first
      run was the installed 2.6 pre-release package of 2026-11-07 (an AVX-512 build), the second this source as a
      baseline x86-64 build; the GPU kernels are the same either way. The full table is in EVIDENCE.md.
  - **FP32 multiply-add chain and FP32 matrix multiply, own kernel, on ROCm / HIP and OpenCL (ROCm)** (35% and
    54%): AMD's compiler builds a kernel for 32 GPU threads per *wave* unless told otherwise; the Vulkan driver
    builds compute shaders for 64. On RDNA 3 and 4 one 64-wide instruction uses the whole vector unit, a 32-wide
    one half of it, and the instructions these two tests are made of cannot pair up to fill the other half. SRS
    now asks AMD's compiler for 64-wide waves for these FP32 kernels (`-mwavefrontsize64`, the option the ROCm
    runtime itself uses in its 64-wide mode). The option and the tuned kernel text (the next two points) are
    tried independently, down to the kernels as they were before, so a refusal of one never costs the other or
    a column. The column's new **how it ran** line says which happened and, after a refusal, what the compiler
    said; `SRS_GPU_WAVE=32` keeps the compiler's default. FP64 is built 32 wide as before.
  - **FP32 multiply-add chain on ROCm / HIP, OpenCL (ROCm) and CUDA** (ZLUDA 35%): the loop is now compiled four
    passes per branch. AMD's compiler ended every pass of 16 multiply-adds with 4 more instructions (count, wait,
    compare, branch); now there are 64 multiply-adds between them. The built-in CUDA kernels (PTX) were rebuilt
    the same way. The same number of multiply-adds, the same results.
  - **FP32 / FP64 matrix multiply, own kernel, on ROCm / HIP**: its barrier now guards the shared tile memory only,
    which is all this kernel shares between threads. HIP's `__syncthreads()` also guarded global memory, which
    on RDNA 4 added a cache invalidate after every barrier (twice per tile step). OpenCL, Vulkan and the CUDA PTX
    never had it.
  - **Kernel launch round trip on ROCm / HIP, CUDA and OpenCL** (155 to 436 µs against Vulkan's 48): these
    runtimes have no wait with a time limit, so SRS asks "finished?" in a loop - and slept 100 µs between the
    questions, which was most of what the row showed. Now the loop does not sleep for the first 2 ms of a launch
    (the 5 s watchdog is unchanged). HIP / CUDA also had a second timing event and a GPU-timer read inside the
    timed part; OpenCL used a queue with profiling switched on, which makes a driver take timestamps around every
    command. Both are gone from this row: one launch, one wait, timed on the host from the launch call.
  - **Upload and download on OpenCL (Rusticl)** (17 and 4.9 GB/s against about 55 / 52): Rusticl's
    `clEnqueueWriteBuffer` / `ReadBuffer` copy on the CPU straight into and out of mapped video memory, and reading
    video memory that way is very slow. The Vulkan test and the other runtimes let the GPU copy between system
    memory and video memory. On Rusticl SRS now does the same: a buffer in system memory
    (`CL_MEM_ALLOC_HOST_PTR`) and `clEnqueueCopyBuffer`, timed to the end of the last copy and checked through a
    separate read. Only on Rusticl, where Mesa's source says such a buffer is kept in system memory;
    `SRS_CL_XFER=plain` keeps the old way, and so does a driver that refuses the copy (the line says so).
    Every other OpenCL driver is measured as before.
  - **Every kernel row on OpenCL (Rusticl)** (FP32 matrix multiply 50%): SRS timed OpenCL kernels with the
    driver's event times, which need a queue with profiling. On such a queue Rusticl reads two GPU timestamp
    queries back for every command and waits for each, so a run of many short kernels (a matrix multiply and its
    check, over and over) spent about as long waiting between kernels as computing. On Rusticl the kernels now go
    to a queue without profiling and the run is timed on the host, from the first kernel queued to the last one
    finished; that can only make a speed look lower, never higher. Other OpenCL drivers keep the event times.
    `SRS_CL_TIMING=events` / `host` forces one or the other (for comparing).
  - **GPU Burnin is not changed at all.** Everything above applies only when the GPU Compute comparison opens
    a back end. GPU Burnin (with its register-blocked kernel, its simple kernel or the vendor library) builds
    the kernel text of 2.5 with no extra option - AMD's compiler makes the same instructions from it as before
    - and on Rusticl keeps the profiling queue and the driver's event times.
  - **If a 64-wide column shows WRONG RESULT**: run it again with `SRS_GPU_WAVE=32`. Wrong there too points
    at the card or the driver; wrong only 64 wide points at the runtime's 64-wide mode, not at the card -
    please report it.
  - **Not changed, and why**: CUDA through ZLUDA stays 32 wide (ZLUDA compiles SRS's PTX itself and offers no
    switch), so its multiply-add chain can gain only from the loop change. Rusticl's multiply-add chain (65%) is
    one long kernel, so the timing change does not touch it. By Mesa's source Rusticl should already build
    this kernel 64 wide on RDNA 3 / 4 (it goes 32 wide only for a loop whose length differs between threads,
    which this one does not), so the wave width should not be the reason; what Mesa's compiler really makes
    of the loop can only be seen by running it on the card (`AMD_DEBUG=cs,asm` prints it, `AMD_DEBUG=w64cs`
    forces 64 wide), which was not done for this change, and the kernel text was not altered on a guess. FP64 rows were already within 2% everywhere.
    The measurement agrees: ZLUDA's chain went from 38% to 40% and Rusticl's stayed at 65 to 68%.
  - Tests: `tests/gpu-stub-test.sh` covers the 64-wide option and the tuned text refused singly and together
    (HIP, OpenCL) with the refusal shown, that GPU Burnin (register-blocked and simple kernel, also on Rusticl)
    and NVRTC get the plain build, a GPU that is still busy when asked, Rusticl's host timing (no kernel on the
    profiling queue), and the Rusticl copy path including a copy that delivers one wrong byte (shown as WRONG
    RESULT) and a copy the driver refuses (falls back to read / write).

- **The Big Top from the tray, like a task manager**: the SRS tray icon's right-click menu has **The Big Top (Task
  Manager)** right under Show SRS / Hide to Tray, and every tray meter's menu has it at the top; it opens The Big Top's
  Performance tab without the main window (a meter's left click already did). Closing or minimising the main window
  to the tray now leaves The Big Top open; the tray's Hide to Tray still hides every window.
- **Tray Meter Speed**, apart from the Performance tab's (Task Manager Settings > Notification Area; `[Task Manager]
  Tray Meter ms`): the tray meters update their icons and tooltips at their own rate (0.25 s to 5 s), and
  "Performance and Tray Update Speed" is now **Performance Update Speed**. While the Performance tab is open SRS reads
  the PC at the faster of the two, the meters still change only at theirs; with only the meters it reads at their
  rate. Until it is set it follows the Update Speed, so nothing changes on upgrade. Slower meters are lighter on the
  desktop's tray (a Plasma tray crash while tooltips were being rebuilt is being looked into).
- **Tray meters are lighter on the desktop's tray**: they signal one after another across the interval (at most
  2 s) instead of all at once, and each meter's NewToolTip goes out at most every max(Tray Meter Speed, 3 s) while the
  tooltip it serves is always the latest. Icons were already sent only when the picture changes.

### Added

- **GPU Tuning (read-only), a new tab on Benchmarks & Stress** (right after Stress & Burnin; Menu -> Benchmarks &
  Stress -> GPU Tuning (Read-Only)..., `srs-gui --gui-open=gputune`, item `gpu-tuning`). It shows what each graphics
  card is set to right now - voltage offset, core clock offset, highest memory clock, power limit - the driver's own
  ranges, live temperature / power / clock, whether **Tux Burner** (a separate program that changes GPU settings and
  holds the safety limits) is installed and running, the voltage floor Tux Burner's service reports, and whether
  **LACT** is running, with LACT's saved values for the card and whether the card is at them. It is the first step of
  GPU tuning inside SRS; **this version only shows**. No button on the tab changes anything.
  - AMD cards with a voltage offset in their OverDrive table are read from the kernel's files with no extra program:
    RDNA 4 (voltage offset and core clock offset) and RDNA 3 (voltage offset and highest core clock). Older AMD cards (clock and voltage points) are recognised and marked "not
    supported yet". NVIDIA cards show their values through Tux Burner's NVIDIA back end when its service runs. Other
    cards get a read-only "not supported yet" note. A card that is asleep is not woken (and while one sleeps, Tux
    Burner's service is not asked about the cards); the page reads once and on Refresh, never by itself.
  - Without Tux Burner the tab still works and says in two sentences what Tux Burner adds and how to install it; with
    the command line tool but no service, a service that does not serve this user, or a service of another protocol
    version, it says exactly that and what to do.
  - **SRS never writes to a graphics card.** It sends Tux Burner's service two read requests (`status` and
    `gpu_capabilities`) and nothing else; it reads LACT's settings file and never contacts LACT's service.
    Values Tux Burner does not report yet (the suggested voltage floor, a clock ceiling) are left empty, not guessed.
  - Command line: **`sysreport-search gpu-tune status [--json] [--pci ADDR | --all] [--wake]`**.
  - Tested with made-up `/sys` trees and a fake service (`tests/gpu-tune-test.sh`). On the author's real card (Radeon
    RX 9070 XT, with LACT) `gpu-tune status` was read and showed the same settings as LACT. **Not tried with a real
    Tux Burner service** or on any other card, so it may have bugs there; please report what you see.
- **GPU Burnin for programs: `gpu-burn --json`, `--json-live`, `--pci ADDR`, `--watch-kernel`.** With `--json` the
  command prints one JSON object when the run is over (`--json-live`: also one line every half second) and exits
  with a code a program can act on: 0 PASS, 10 stopped, 11 FAIL (compute errors), 12 could not start, 13 ended early
  (the GPU did not answer, device lost, runtime error), 14 a GPU reset in the kernel log, 15 the temperature limit.
  **Without `--json` nothing changes** (0 / 1 / 2 as before). `--pci` picks the GPU by its PCI address.
  - **`--watch-kernel`** reads the kernel log (`/dev/kmsg`, read only) during the run and for 5 seconds after it. A
    GPU pushed too far often does not fail inside the test: the driver notices that the GPU stopped answering (a
    *ring timeout*), resets it, and the program that was hit is the desktop. With the watch on, such a reset fails
    the run even when the test's own numbers were right. It knows amdgpu's messages (ring timeout, GPU reset, MODE1
    / MODE2 reset, video memory lost, device lost from the bus, parser error), NVIDIA's `Xid` reports and, best
    effort, i915 / xe. A reset of another card is not counted; a driver error line it does not know is listed, not
    hidden; a kernel log that cannot be read (`kernel.dmesg_restrict=1`) is said plainly instead of reporting
    "nothing seen".
  - Tested on lavapipe (Mesa's software renderer), the fake GPU runtime and made-up kernel log lines
    (`tests/gpu-burn-json-test.sh`, `tests/kmsg_fixtures`). The kernel messages of a real reset were written from
    the drivers' wording, not captured from one in this test; NVIDIA and Intel lines are untested on real hardware.
- **Memory Timings**: five more DDR5 fields on every channel, tMODPDA, tMRDPDA, tTRCPAGE, tWRPRE and tRDPRE (register
  fields as listed by QTuxTimings / TuxTimings, facts only). **AGESA version** (from SMBIOS type 40, after Run as root
  once) on the summary's BIOS line, BIOS Maker and the firmware page.
- **AMD SMU / PM Table layout**: the ryzen_smu codename number with its name, e.g. "20 (Raphael: Ryzen 7000, Zen 4)"
  (the driver's own numbering, 26 generations).
- **CPU telemetry from the SMU PM table** (Zen 4 desktop, table 0x540104, up to 8 cores; ryzen_smu, read-only): CPU
  Voltages adds VCORE, VID, package power with its limit and one voltage per core; AMD Temperatures adds the hotspot
  and one temperature per core; CPU Speeds adds each core's effective clock. Every value is range-checked; any
  other table version or core count says "not known" instead of guessing. Positions as listed by QTuxTimings /
  TuxTimings (facts only), checked on a 7800X3D against the board's Vcore sense, k10temp and cpufreq. Untested:
  16-core Ryzen 7000 and every other table version (shown as not known).
- **Memory Timings: the AOD table through QTuxTimings' `aod_voltages` module.** When srs-root could not read the BIOS's
  AOD table (kernels with IO_STRICT_DEVMEM keep it from /dev/mem), the page reads it from
  `/sys/kernel/aod_voltages/full_raw` if that module is loaded, and the Source line says so; srs-root's own copy still
  wins when both exist. SRS never loads the module itself; the "not readable" status now names it as the other way.
- **Tests**: every GUI test runs on a private D-Bus session bus (tests/private-bus.sh), never the desktop's. Three tests
  (bench-stop, bench-lock, gpu-top) also cleared the bus address when they started srs-gui, which made GLib fall back to
  the desktop's own bus; they no longer do, and the guard's no-dbus-run-session fallback points at a bus that does not
  exist instead of clearing it. The fake-GPU fixtures now carry a `dev` file in each DRM node: git does not keep empty
  folders, so a fresh checkout's fake RX 9070 XT looked unbound and its VRAM read -1 (perf-view "GPU sampled" failed).

### Fixed

- **`srs-root` no longer overwrites the cache when run without root or with an unknown option, and closes a
  symlink issue.** Started without root, with `--help`, with any unknown option or with `--user` and no name,
  srs-root ran a full collection anyway; without root every collector then wrote "Permission denied" over the good
  cached file and several files were deleted. Now the arguments and root are checked before anything is created or
  changed: only no arguments, `--user NAME`, `--acpi-eval ...` and `-h` / `--help` (usage, exit 0) are accepted,
  everything else exits 2, and without root it says "needs root (use: pkexec srs-root). Nothing was changed.".
  `sudo srs-root` now collects for the user who ran sudo (`SUDO_UID`), not into root's own home. Second, root no
  longer writes inside the user's home at all: the data is collected in a new root-only folder in `/run`, and only
  when it is complete is it handed to the user and put in place of `~/.cache/srs/root` by a process running as
  that user (`runuser` / `setpriv`). A failed or interrupted run leaves the earlier data as it was, `acpi-calls.txt`
  is carried over, and a link planted in the cache folder can no longer make root overwrite the file it points to
  (with the boot unit enabled that needed no password; the issue is as old as the helper). One srs-root runs at a
  time (a lock in `/run`), so the boot unit and Run as root cannot mix their files. The older lock for the memory
  controller read moved from `/run/lock/srs-smn.lock` to `/run/srs-smn.lock` for the same reason (`/run/lock` can
  be written by everyone on some systems), and the two options srs-root looks up in the user's settings file are
  now read by a process running as the user, with a time limit. New exit codes 4 (another
  srs-root is still running) and 5 (collected, but the cache could not be replaced). The part that runs as root was
  checked by reading, by tests of its pieces as a normal user (`tests/srs-root-args-test.sh`: the checks, a dry
  run, and the install step on throw-away folders) and by one run through sudo on the author's PC; see "Tested"
  below.
- **GPU Tuning crashed on a PC with Tux Burner's service running and no AMD card** (found in the pre-release review,
  never released): `gpu-tune status`, the GPU Tuning tab and a full report read the service's answer after freeing
  it. It did not show with an AMD card, because an earlier, larger read happened to keep the memory alive. Fixed;
  `tests/gpu-tune-test.sh` now has an NVIDIA-only made-up PC and runs it with glibc told to return freed memory
  at once, and the GPU Tuning tests were run once under AddressSanitizer.
- **GPU Compute comparison window, "Seconds per test" in languages with a decimal comma** (German, French ...;
  found in the review, never released): 0.5 became 0 and 1.5 became 1 on the way to the comparison's own process.
  The number is now written and read with a decimal point in every language.
- **`gpu-burn --watch-kernel`: a run that failed on the kernel log was saved as PASS** (found in the review, never
  released). The exit code was right, but `bench-gpuburn.txt` and Benchmark History were written before the kernel
  log was looked at. The kernel log now has its say before anything is saved: the report has a red "Result of the
  run: FAIL - kernel log: ..." line and the history line starts with FAIL and ends with the reason.
- **`--json` output is always valid JSON** (`gpu-burn`, `gpu-tune`): quotes, backslashes and control characters
  are escaped everywhere (Tux Burner's vendor word was not), and bytes that are not UTF-8 - also a letter cut in
  the middle, as in a long LACT profile name - are written as U+FFFD instead of breaking strict parsers.
- **GPU Compute comparison closed SRS when a GPU runtime crashed.** With ROCm 10.1, opening a GPU test made SRS vanish:
  CUDA's start-up (ZLUDA's cuInit) crashed inside AMD's HIP library (hipStreamCreateWithFlags / hipMemcpyHtoD). The
  comparison now runs in a child process (`srs-gui --gpu-compare-child`, like GPU Burnin): a crash ends only the child,
  the status line names the step, Stop still works, and a back end that crashes while starting is left out and the
  run retried once without it. Software-renderer-only runs no longer probe the HIP / CUDA runtimes.
  New test: tests/gpucompare-child-test.sh (crash, normal run, Stop, start-up crash + retry).
- **CPU speeds on a PC with a base clock other than 100 MHz** (BCLK, or eCLK on AM5): the kernel works out the
  cpufreq limits at a 100 MHz base, so Base Speed, Maximum Speed, the CPU Speeds table's Minimum / Maximum / HW Min /
  HW Max and the CPU Power States frequencies were too low by the base-clock factor (with eCLK 104: Maximum Speed
  5.05 GHz while the CPU ran at 5.12 GHz). They are now shown at the measured base clock (TSC x 100 / CPPC nominal,
  the method the Stock and in effect now table already used), with a note saying so; the current and average clocks
  were already measured and are unchanged. The Big Top's Performance tab also shows **Base Clock** on such a PC, and
  its Base Speed falls back to ACPI CPPC nominal_freq (it said "Not reported" on amd-pstate kernels without
  amd_pstate_nominal_freq).

### Tested, and what was not

Tested on one PC: Ryzen 7 7800X3D, Radeon RX 9070 XT, ASUS X870 board, KDE Plasma 6 on Wayland. The CPU telemetry
from the PM table was checked there against the board's Vcore sense, k10temp and cpufreq. The base-clock error
(eCLK 104) and the ROCm 10.1 crash that the GPU Compute comparison's child process is for were found on that PC; the
child process itself was tested with a crash made on purpose (`tests/gpucompare-child-test.sh`). **Not tried on
real hardware**, so please expect a bug or two:

- **GPU Tuning** with a real Tux Burner service: it was built and tested on made-up `/sys` trees and a stand-in for
  Tux Burner's service; on the real card (with LACT's settings file) `gpu-tune status` was read and matched what LACT
  shows. RDNA 3 (RX 7000)
  and NVIDIA (through Tux Burner) are untested, older AMD cards are only recognised, and Intel GPUs only get a note.
- **`gpu-burn --json` / `--watch-kernel`**: run on lavapipe, a fake GPU runtime and made-up kernel log lines, plus one
  passing run on the real card; never with a real GPU reset. The NVIDIA Xid and Intel i915 / xe lines are written from
  the drivers' wording. When the kernel log cannot be read the exit code stays 0 with `"kernel_watch":"unreadable"`:
  callers must treat that as "not watched".
- **The new `srs-root`** (collect in `/run`, hand over as the user, the lock): its checks and its install step are
  tested as a normal user on throw-away folders. The tests never run it as root; it was run as root once by hand
  on the author's PC, through sudo: exit 0, the cache folder owned by the user with mode 700, every file there.
  That run was before the last small change (the memory controller lock's new place and the options read as the
  user), which was tested as a normal user only. Through pkexec and the boot unit the new script has not been
  run yet.
- **The GPU Compute comparison speed-ups**: measured on the one Radeon RX 9070 XT (see "Changed" above), one run
  before and one after; on real NVIDIA CUDA, Intel, and RDNA 3 or older AMD cards they are not measured.
- The PM table telemetry on 16-core Ryzen 7000 and every other table version (shown as "not known"), Intel and
  NVIDIA GPUs in general, laptops and PCs with two graphics cards, ARM and 32-bit builds (built, not run on such
  hardware), and real installs on other distributions (the release packages are install-tested in containers).

If something looks wrong on your PC, please open an issue on
[GitHub](https://github.com/eugenesflanagin-spec/srs-sysinfo/issues) with your hardware and the report SRS made.

## 2.5.0 - 2026-10-31

**The Big Top**: a live window for the whole PC and each graphics card - a task manager with process actions, startup
apps, users and services, and a GPU view modelled on amdgpu_top - plus live tray meters (off by default), an IR Blaster
tab for USB infrared dongles, one startup manager, an All Cores toggle on the CPU benchmarks, benchmark times up to
60 s and a Cache & Memory fix for kernel page merging. (2.4.1 was never released on its own; its changes are part of
2.5.0.)

### Added

- **The Big Top** (window "SRS - The Big Top"; the button between the search box and the menu, Ctrl+G, the Tools
  page's **The Big Top...**, Classic Menu > **The Big Top (Live GPU and System Activity)...**, `--gui-open=gputop`).
  One window, opened on its Performance tab; it also opens without a graphics card. Hide to tray hides it too. Its
  threads and timers run only while it is shown.
- **GPU tabs**, a C reimplementation of amdgpu_top by Umio Yasuno (MIT) for AMD cards, with NVIDIA cards through NVML
  (loaded only when an NVIDIA card is present). **GPU**: Device Info, XDNA NPU Info, Hardware IP, IP Discovery,
  Video Caps, VBIOS, Firmware and Connector Info in a side panel; GRBM / GRBM2 with 30 s graphs, VRAM / CPU-visible
  VRAM / GTT, GFX / Memory / Media activity, per-process fdinfo (sortable, Full List), sensors with graphs (clocks,
  VDDGFX, power, fan, edge / junction / memory temperature, CPU Tctl, PCIe link, power state, profile, throttle
  status, DPM levels), PCIe bandwidth and ECC counts where reported, every gpu_metrics field (v1.0-1.5, v2.0-2.4,
  v3.0) with units, and a throttling log. **SMI** (every card on one line, processes of all cards), **DRM Info**
  (connectors, modes, properties via libdrm), **PowerPlay Table** (RX 5000 / 6000 / 7000) and **NPU (XDNA)**.
  Top row: device list (a sleeping card is woken only when picked), Info, Pause, **Performance Counters (GRBM)** (its
  tooltip says the register reads can keep the card out of power saving), **Update** (every 0.25 / 0.5 / 1 / 2 / 5 s,
  saved as `[GPU Top] Update ms`), **Settings...**. Temperatures in °C (the CLI and JSON keep amdgpu_top's text).
  Read-only: never changes a clock, voltage, fan or limit.
- **Idle cards are left asleep, and only those**: a card that can really sleep (runtime power management `auto` and
  no monitor connected; not an APU) is not read in ways that would wake it while no program uses it, as amdgpu_top
  does; the GPU Metrics panel says "Not read while the card is idle, so it can go to sleep; it comes back when the
  card is used." and the status line says the card is asleep (D3). A card that drives a monitor or has runtime PM off
  is always read in full (during development the D3 rule blanked those cards' panels at desktop idle). The Power &
  Cost sources and the Performance tab never read a runtime-suspended card ("Suspended (not woken)").
- **`sysreport-search gpu-top`** (also **`big-top`**): `--list`, `--dump` / `-d`, `--gpu-metrics`, `--drm-info`,
  `--pp-table`, `--process`, `--xdna`, `--smi`, `--tui` (the default on a terminal, else `--smi`), `-J` / `--json`
  (amdgpu_top's JSON; alone one sample per interval, `-n COUNT`), `--device N [--wake]`, `--pc`, `--interval MS`
  (100-60000). Exit 0 / 1 (no GPU, cannot open) / 2 (usage, or `--device N` on a sleeping card without `--wake`). libdrm_amdgpu, libdrm and libnvidia-ml are loaded at
  run time: no new build or package dependency.
- **Performance tab** (a task manager): **Summary** (LED meters, CPU Overview, Top CPU Processes, Memory Utilization,
  System Pressure / Network / Disk / GPU tiles, Settings...), **Performance** (CPU with a graph per logical CPU,
  memory, CPU power, thermals, every disk, adapter and GPU), **Processes** (Applications and Background Processes,
  sortable, filter, detail pane), **Startup Apps**, **Users** and **Services**, with **Run New Task...**. Graphs keep
  their history for the window's lifetime; time while the tab was hidden shows as a shaded gap.
- **Process actions** on the Processes page and Summary's Top CPU Processes: End Task (SIGTERM, then a Force Kill offer
  after 3 s), Force Kill, End Process Tree, Suspend / Resume, Priority (Very High ... Very Low), CPU Affinity,
  Properties, Open File Location, Copy Command Line; Delete / Shift+Delete. Ending a process always asks first (Suspend
  asks only for SRS's own session and desktop parts), with stronger warnings for SRS itself, the session SRS runs in and
  desktop parts; PID 1 and kernel threads are never touched, SRS never
  suspends itself, a reused PID is never signalled. Zombies are explained, with End Parent Process. Other users' and
  root's processes through pkexec (polkit asks for the password).
- **Startup Apps**: XDG autostart (yours over the system's), systemd user units, Plasma login scripts and
  autostart-scripts, with Source and Notes (why an entry is hidden or will not start); Show Hidden; sortable columns;
  a dash for "on, but will not start here". One-click on / off, Add (installed application, program or script,
  command; delay; only in this desktop), Remove to `~/.config/autostart/.srs-trash` (Restore Removed...), Disable for
  Me on system entries, Properties, Undo (the last 50 changes, also after a restart), Open File Location, Copy
  Command. Never writes `/etc` or needs root; atomic writes; `.srs-bak` of your own file once; asks before turning
  off a part of the desktop session.
- **Users** (logind sessions with their processes; Disconnect, never for the session SRS runs in) and **Services**
  (system or user units; Start / Stop / Restart ask first, warn for core units, run through polkit for system units).
- **Live tray meters**, **off by default**: CPU Meter, CPU Cores, CPU History, CPU Temp, Memory Used, per card GPU
  Meter / History / Temp / VRAM Used, Disk Activity, Disk Space and Network, each its own notification-area icon
  (StatusNotifierItem over D-Bus, no libappindicator needed), updating while SRS is hidden. Left click opens The Big
  Top's Performance tab; right click: Open SRS, Settings..., Notification Area Items, Quit SRS. The SRS icons stay
  together in the settings' meter order (titles "SRS 01 CPU Meter", ...; stable ids `srs-meter-<id>`, so a tray's
  "Always shown" choice sticks). **Tray Position** (`[Task Manager] Tray Position`): Normal (with the hardware icons:
  volume, network, battery) or First (the group Plasma sorts first, after Notifications); the desktop decides the
  final order. The settings point to Plasma's Configure System Tray > Entries > Always shown.
- **Task Manager Settings** (Menu > Options > **Customize Task Manager (Performance tab, tray meters)...**, Settings...
  in The Big Top, the meters' menu, `--gui-open=traysettings`): Performance and Tray Update Speed, Big Top Update
  Speed, Default Start Page, Per-Core CPU Units, **Live Telemetry Icons**, the meters, Disk Space Mount, Keep Running
  in the Tray When the Window Is Closed, Start Minimised to the Tray at Login, and a summon shortcut bound through the
  desktop's GlobalShortcuts portal. Saved in `SRSDEF.ini`, group `[Task Manager]`.
- **`srs-gui --tray`** = `--gui-tray`: start with only the tray icons.
- **All Cores (Max)** (Alt+X) beside Threads on SRS Pi, Prime Sieve, CPU Compute, Everyday Work, Cache & Memory and
  Crypto, and on Stress & Burnin's CPU list: every logical CPU for this run; the page's own values come back when it
  is off; nothing is saved. On Crypto, CPU Compute and Everyday Work it runs **only the all-threads pass** (about half
  the time): the 1-thread cells say "skipped", the result says "1-thread pass skipped (All Cores)", and Benchmark History
  stores "-" (never 0) with `all-threads-only` / `1-THREAD-SKIPPED`. Command line: `--all-threads-only` on `crypto`,
  `compute` and `work` (not together with `--single`).
- **IR Blaster** (USB & PCI devices > IR Blaster, item `ir-blaster`; `sysreport-search ir`): ELK Smart / OCRUSTAR USB
  infrared dongles (045c:0132 / 0184 / 0195 / 0134) as a remote control. The Remotes view: status with Test (identify,
  no infrared) and Reset Dongle, remotes (Add / Rename / Delete), codes (Button, Type, Bytes, Frequency, Shortcut),
  Send (Repeat 1-20, Dry Run shows the USB packets only), Learn Code (20 s countdown, Cancel resets the dongle, then
  name it and pick its remote), Type Code (hex or NEC), Rename, Delete, Import (Add or Replace All) and Export; a
  Report view for Copy and Save Report. The codes are IR Remote's `~/.config/irremote/remotes.json`, shared with that
  app: read fresh before each change, unknown fields kept, written atomically, a one-time `remotes.json.before-srs`
  copy, never written over a file that cannot be read; the view reloads when IR Remote changes it. Without access it
  shows the udev rule `70-elksmart-ir.rules` (`TAG+="uaccess"`) and a Copy Install Command button. The tab is in the
  Enthusiast and Expert lineups, greyed while no dongle is plugged in (checked every 2 s), and never hidden as empty.
  The protocol is a port of elksmart-comm by Přemysl Eric Janouch (0BSD) over the kernel's usbfs: no libusb, no new
  dependency; it includes the 045c:0132 learn-acknowledgement fix, and learning can be cancelled and has a deadline.
  `sysreport-search ir`: `--status` (default), `--list`, `--send REMOTE BUTTON`, `--send-code HEX [--nec]`, `--learn
  [--save REMOTE BUTTON]`, `--probe`, `--reset`, `--export` / `--import [--replace]`, `--repeat`, `--frequency`,
  `--timeout`, `--dry-run`, `--yes` (send and learn ask first). `tests/ir-test.sh` checks that the packets are
  byte-identical to `/usr/bin/elksmart-comm`. Used for real with one OCRUSTAR / ELKSMART 045c:0132 dongle (plain
  protocol) and one TV: status, probe, send, repeat and learn worked.
- **Startup Apps: Restore Default** (button and right-click menu; asks first; Undo takes it back): a system entry
  loses your per-user copy, your own entry gets its original back (`.srs-bak` or the old Startup manager's saved
  original), a systemd user unit gets `systemctl --user preset`. **Restore Removed** also lists the copies the 2.2
  Startup manager saved in `~/.config/srs/startup-backup` ("Saved by the old Startup manager") and brings them back
  as copies, never deleting them or replacing an entry that is there; a one-time bar says how many exist. Open File
  Location and Copy Command are icon buttons.
- **Guide buttons**: The Big Top's Guide button and F1 open the user guide at the tab shown (on the Performance tab, at
  the page shown); the Task Manager Settings have their own Guide button. `guide` accepts a `#section` anchor.
- Tests: `tests/gpu-top-test.sh` (fixtures: a captured RX 9070 XT and a made-up five-GPU PC with an NVML stand-in),
  `tests/perf-view-test.sh` (sampler on `/proc` + `/sys` fixtures, every page under Xvfb, process actions on
  test-started processes only), `tests/autostart-test.sh` (Startup Apps on a throw-away HOME with a fake systemctl),
  `tests/perf-tray-test.sh` (the meters on a private bus with a fake tray).
- **One load at a time.** While any benchmark or Stress & Burnin runs, every other page's Run / Start / Run All is
  greyed, its tooltip naming the running test ("Crypto Benchmark is running - wait for it or press Stop on its page");
  browsing, The Big Top and the non-load tools stay usable. A lock file (`$XDG_RUNTIME_DIR/srs/bench.lock`, or
  `~/.cache/srs/bench.lock` without a runtime folder - never `/tmp`; a folder only this user can write, no symlinks
  followed; PID + test, stale-PID aware) covers other SRS windows and `sysreport-search`: the window asks "Another SRS benchmark
  (..., PID n) is running - start anyway?"; the command line refuses without a terminal, asks in one, and warns and
  starts with `--yes`.
- **Stop on every benchmark page**: CPU Benchmark (next CPU set), IPI Delay (next pair; a stopped run keeps the last full
  matrix), Latency (next block size) and Crypto (next measurement) now have Stop too; what was measured is shown and
  marked stopped (Crypto's history line gets STOPPED). **Run All** on Everyday Work (every group and library) and the
  GPU Compute comparison (every installed back end).
- Tests: `tests/all-threads-only-test.sh`, `tests/bench-lock-test.sh` (stale PID, two holders, CLI, GUI under Xvfb),
  `tests/bench-stop-test.sh` (Run then Stop on eight pages under Xvfb, tiny settings).

### Changed

- **One startup manager.** Operating System > Startup programs > **Manage** now opens The Big Top > Performance >
  Startup Apps (the Manage page keeps a short note and an Open Startup Apps button). The 2.2 Startup manager is
  removed; its Restore Default and its saved copies live on in Startup Apps (above), and entries it marked
  `X-SRS-Override` / `X-SRS-Added` work as before. System services are started and stopped on the Services page;
  Startup Apps never writes `/etc`. `SRS_STARTUP_DRY_RUN` is gone with it.
- **The Big Top's Performance Counters (GRBM) are off by default**: turn them on when you need the GRBM panels.
  Reading the GRBM registers 100 times a second can keep the card out of its power-saving states.
- **Longer test times**: every benchmark's time per measurement (or per test) now goes up to 60 seconds, in the
  window and on the command line. Before, the limits differed: Compute, Everyday work, Cache and memory and Crypto
  stopped at 10 s, Storage, OS latency's tick test and Network at 30 s, and the GPU and GPU Compare pages at 2 s
  (command line 10 s). Longer runs give steadier numbers and hold a load longer. The benchmarks have no temperature
  limit (Stress & Burnin has one); Stop ends a run at any time.
- **The ten "Benchmark: <mode>" items are gone from the window** (benchmark-ac ... benchmark-pp: all CPUs
  concurrent, D+D then W+W ...). They only showed the last result and pointed to the CPU Benchmarks tab, whose Mode
  list runs the same ten modes, so in the Expert lineup they filled the Benchmarks & Stress page with tabs that did
  nothing (28 items there, now 20). They are left out of the page tabs, the Classic menus and the search; the CPU
  Benchmarks tab still shows the last result of every mode. sysreport-search and saved reports keep them.
- The SRS tray menu's **Exit** and the close-to-tray notice now say **Quit SRS**, like the meter icons. Hide to tray
  also hides The Big Top; Show brings it back. The meter icons count as a way back, so SRS can hide with only them.
- `gpu-top --smi` prints one sample (amdgpu_top's `--smi` is live; use `--tui`).
- **`gpu-top` reads the GRBM counters only with `--pc`** (off by default, as in the window; `--no-pc` is accepted and
  does nothing). **Sleeping GPUs are not opened**: a runtime-suspended card is listed as "asleep (runtime suspended) -
  not read"; `--device N --wake` wakes and reads it. `--interval` is kept exactly (the counters are read in 10 ms
  steps). The Big Top starts on the first awake card and opens a sleeping one only when you pick it.
- Performance tab, Startup Apps, Users, Services and Task Manager Settings: Alt letters that do not clash with The Big
  Top's top row or tab row (End Task Alt+T, End Process Tree Alt+O, Force Kill Alt+K, Resume Alt+M, Priority Alt+Y,
  Affinity Alt+F; Startup Apps Undo Alt+O, Restore Default Alt+F, Remove Alt+V, Restore Removed Alt+M, Show Hidden
  Alt+H; Disconnect Alt+O; Services Stop Alt+O, User Services Alt+V; Stop Using the Shortcut Alt+H). The Startup
  right-click menu has its own letters.
- IR Blaster: the udev rule is found in `/etc`, `/run`, `/usr/local/lib` or `/usr/lib` `udev/rules.d` (a copy made
  by Copy Install Command counts); when the rule is there but access is still denied SRS says to replug the dongle,
  and a missing device file gets its own message. **Dry Run** in Title Case.
- The Power & Cost sources never read a runtime-suspended graphics card (no wake-up of a laptop's second GPU).

### Fixed

- **Cache & Memory could report impossible memory speeds on long runs** (1,037,181 MB/s "memory read" on DDR5 in a
  60 s run). Its buffers were filled with one byte value, so every page was the same, and when kernel same-page merging
  (KSM) is on for all programs (animaksm, ksmtuned, PR_SET_MEMORY_MERGE) the kernel had time to fold the whole buffer
  into one page, which then came from the cache. The buffers now hold different data on every page and are marked
  not to be merged, and every benchmark takes SRS out of process-wide page merging before it starts (other benchmarks
  give each thread its own copy of the same data, which KSM could merge the same way).
  A KSM governor can switch merging back on in a program that stays open, so the window got it again on later runs
  (787,451 MB/s): Cache & Memory now leaves merging and splits any merged buffer pages again before **every** test,
  and a RAM result faster than the installed memory can deliver (speed x 8 bytes x channels, from the srs-root data;
  without it, a read far above the copy speed) is shown as "not valid" in red with a Check line, never as a number.
- The Big Top: per-process GPU use falls back to `drm-total-*` fdinfo keys when a driver has no `drm-memory-*`
  ones; card names in JSON are UTF-8 safe; an unknown VRAM size shows n/a; gpu_metrics v3.0 GFX activity is
  scaled the same in the metrics panel, `--gpu-metrics` and Activity; a slot's state is read under its lock.
- Sensors: no sort on an empty sensor chip (qsort guard).
- Processes: a row is the PID plus its start time and name, so a reused PID or an `exec()` gets a new row; the
  elevated renice names every thread; the zombie bar's End Parent Process and Copy Command Line got clash-free
  letters. Users: Disconnect copies the session's id and user before the confirmation and checks them again after.
- Benchmarks: a stopped Crypto run shows "-" for cells it never measured; a stopped CPU Benchmark's total reads
  "Total (partial)". Cache & Memory's "not valid" limit counts each stick as a channel when not every stick names
  its channel (an upper bound), so a real result is never painted "not valid".
- IR Blaster: `--probe` (and Test) fail with exit 1 when the dongle is busy instead of reporting success; the
  identify flush is bounded; Learn / Send / Test / Reset come back at once after a failed or discarded Learn; each
  save writes its own temporary file (the mode is kept); a kernel driver detached from the dongle is given back; an
  incomplete learned code says "received N of M bytes".
- **Build warnings with GCC 16**: the GPU VBIOS status page's part-number check is written so that GCC 16 no longer
  warns about it in LTO and FORTIFY package builds (no change in what it shows).

### Tested, and what was not

Tested on one PC: Radeon RX 9070 XT, Ryzen 7 7800X3D, ASUS X870 board, KDE Plasma 6 on Wayland. The GPU view matched amdgpu_top 0.11.5
there (`--list`, `--dump`, `--gpu-metrics`, `--process`, `--no-pc --smi`). **Untested** on real hardware, so please
expect a bug or two: NVIDIA cards (a stand-in library only), Intel GPUs, other AMD generations (the RX 5000-7000
PowerPlay tables on made-up data), APUs (gpu_metrics v2.x / v3.0 on made-up data), NPUs / XDNA, several GPUs in one
PC, the GRBM counters on real hardware (recorded samples), laptops and hybrid graphics, other desktops' trays (GNOME
with AppIndicator, XFCE, waybar) and the GlobalShortcuts portal, HiDPI screens and panels, Intel CPUs in the
Performance tab, remote and multi-seat sessions, Startup Apps on desktops other than Plasma, the pkexec path of the
process actions, Disconnect and Start / Stop / Restart for real, and the IR dongle models 045c:0184, 0195 and 0134
and the compressed (Huffman) protocol (one 045c:0132 dongle with plain protocol was used). If something looks wrong on your PC, please open an
issue on [GitHub](https://github.com/eugenesflanagin-spec/srs-sysinfo/issues) with your hardware and the report SRS
made.

## 2.4.0 - 2026-10-30

A Memory Timings page with the live DDR5 timings, a GPU Burnin that loads the card much harder, stop limits up to
110 C, pages that said "not read" now showing their data, Update hardware lists, and ACPI method evaluation for
experts.

### Added

- **Memory Timings** (Memory page, `mem-tweak`; was an SMBIOS speed summary). Everything on it is only read.
  - **AMD Ryzen 7000 / 9000 desktop** (family 19h models 60h-7Fh, 1Ah models 40h-4Fh): srs-root reads the memory
    controller (UMC) registers through the `ryzen_smu` driver's `smn` file into `umc.txt`. Writing exactly 4 bytes
    (an address) there only selects what the driver reads; SRS never writes 8 bytes (a register write). Each value
    is read twice under a lock (`/run/lock/srs-smn.lock`) and left out if the two differ. The page decodes 38
    timings plus tRFC / tRFC2 / tRFCsb per channel, with the time in nanoseconds for the main ones and a short
    plain-English meaning for each, and the controller settings: channels with a DIMM, Gear Down Mode, command
    rate, power down, bank groups, refresh mode and Nitro mode.
  - **Clocks and voltages** from the ryzen_smu PM table (readable without root): memory speed, MEMCLK, UCLK with
    the UCLK:MEMCLK ratio, FCLK, VSOC, VDDP, VDDG and VDD MISC. PM table 0x5401xx layouts were checked; 0x6211xx /
    0x6212xx (Ryzen 9000) not yet.
  - **Modules (SPD)**, no root: every DDR5 module's SPD through the kernel's `spd5118` driver - slot, maker, part
    number, size, ranks and chip size, DRAM maker, manufacturing date, temperature, and its JEDEC, EXPO and XMP 3.0
    profiles (speed, CL-RCD-RP-RAS-RC, tRFC1 / 2 / sb, VDD / VDDQ / VPP, profile name).
  - **BIOS memory settings (AMD AOD table)**: ProcODT, processor / DRAM data and CAD bus drive strengths, RttNomWr /
    RttNomRd, RttWr, RttPark / RttParkDqs, the set DIMM VDD / VDDQ / VPP and CPU VDDIO. srs-root reads the table
    (named by an SSDT, `OperationRegion AODE`) into `aod.bin` only when the kernel allows it: it lies in ACPI NVS
    memory, which kernels built with IO_STRICT_DEVMEM keep from `/dev/mem` unless booted with `iomem=relaxed`. SRS
    does not ask you to change that; the page says why the table could not be read. Shown only when the table's
    own timing block matches the live timings, so a layout that does not fit a BIOS is never shown.
  - **DIMM voltages from their PMIC chips** (opt-in, off by default): **Options > Read DIMM voltages from their PMIC
    chips** asks first (an SMBus read can, rarely, collide with the BIOS or the board's controller); srs-root then
    reads each DDR5 PMIC's registers 0x00-0x3F with `i2cdump` (byte reads, no `-f`, nothing written) into
    `pmic-*.txt`, and the page shows the set VDD / VDDQ / VPP (JESD301-2 voltage codes; the high-voltage
    overclocking mode is told apart by the module's profile voltage) and whether the PMIC is locked. The live
    voltage meter is not read: it needs a write to the PMIC.
  - **Intel Core 6th gen to Core Ultra (experimental)**: Skylake to Comet Lake, Rocket Lake, Alder / Raptor Lake,
    Meteor / Arrow Lake. srs-root runs `sysreport-search intel-imc-dump` (root only), which takes the memory
    controller's register window (MCHBAR) address from the host bridge, maps it read-only from `/dev/mem` and
    reads the timing registers with aligned 32-bit reads into `intel-imc.txt`. The window is never switched on.
    The page shows speed, type, channels and CL-RCD-RP-RAS, marked experimental.
  - Register maps and layouts: ZenStates-Core / ZenTimings by Ivan Rusanov (AMD UMC, SPD and AOD layouts) and
    memtest86+ by Sam Demeulemeester and contributors (AMD and Intel memory controllers); facts only, no code
    copied.
- **Stop limits up to 110 C** in Stress & Burnin: the CPU and the GPU stop limits go 50..110 C (the GPU's was
  50..120). A value over 100 C asks once ("Stop limits over 100 C: at your own risk", **Yes, I accept the risk** /
  **No**); No puts both limits back to 100, Yes is kept (`Accepted High Temperature Limits`). A limit over 100 in
  `SRSDEF.ini` without that yes loads as 100. The CPU limit is now remembered (`Stress CPU Limit`). Command line:
  `burn` and `gpu-burn` take `--limit` 50..100, and 101..110 only with the new `--accept-high-limit`.
- **Update hardware lists** (Tools page, and `sysreport-search update-lists [--list] [--yes]`): downloads
  `pci.ids` (pci-ids.ucw.cz), `usb.ids` (linux-usb.org) and `pnp.ids` (hwdata) only when you ask, into
  `~/.local/share/srs/lists` (no root), with curl or wget. Each download must look like the list (its header,
  enough entries) or the copy in use stays; the previous copy is kept as `.old`. Every name lookup (device names,
  monitor makers, the Lookup and data-file rows) then uses the newer of your copy and the system's, by the list's
  own version (by entry count for `pnp.ids`, which has none). The window downloads in the background and reports
  each list.
- **ACPI method evaluation** for experts (Tools page; Menu > ACPI method evaluation (experts)...): type one ACPI
  method and its arguments (numbers, simple "strings", bHEX buffers, at most 7); `srs-root --acpi-eval` checks the
  name path and every argument again as root, evaluates it through the `acpi_call` kernel module (one password
  prompt per call) and logs the time, the call and the result to `~/.cache/srs/root/acpi-calls.txt`. Off until you
  accept a warning once (`Accepted ACPI Evaluation`). The ACPI Method Evaluation page shows the module's state and
  the last 30 evaluations. This is the one SRS feature that can change hardware state.
- **ACPI embedded controller register dump** (opt-in, off by default): **Options > Read the embedded controller**
  asks first (on some laptops reading an EC register clears a pending event); srs-root then loads `ec_sys` with
  `write_support=0`, copies the 256 EC registers once into `ec.bin` and unloads the module again if it loaded it.
  The ACPI Embedded Controller page shows the dump, or how to turn it on.
- Pages that said "not read" now show their data:
  - **System CMOS**: the CMOS RAM (0x0E-0x7F) from the kernel's `cmos_nvram0` device - no root, no port I/O - as a
    hexdump with CMOS addresses, the standard AT bytes decoded (diagnostic and shutdown status, floppy types, base
    / extended memory, checksum, century). The bytes are masked as `XX` when Redact Reports is on.
  - **System EBDA**: srs-root reads the BIOS Data Area pointer at 0x40E and, when there is an EBDA, its size and
    contents (below 0xA0000, at most 64 KiB) into `ebda.txt` / `ebda.bin`; the page shows pointer, size and dump
    (on UEFI PCs usually "no EBDA").
  - **GPU VBIOS status**: srs-root copies amdgpu's own copy of the VBIOS from debugfs (`vbios-<pci>.bin`; the GPU's
    ROM is not touched); the page checks the 55 AA signature and the first image's checksum, lists the images
    (PCIR) and the part number and build strings, and says when the driver's copy ends before the last image.
  - **I/O GPIO**: srs-root copies the kernel's debugfs GPIO table (`gpio.txt`), shown under the controllers.
  - **AMD Fuses**: the per-core factory values readable without root (amd_pstate highest performance,
    preferred-core ranking, max and lowest non-linear clock), the best-ranked CPUs and a plain-English note. The
    fuse registers themselves stay unread.
  - **MSR Setup**: package and per-core power in watts from the RAPL energy counters, which srs-root reads twice,
    one second apart (`rapl.txt`). The **MSRs** page explains each register in plain English.
  - **Firmware**: the UEFI System Table's ACPI / SMBIOS pointers and, for each ESRT entry, what it updates, its
    class GUID, version, lowest allowed version and the last update attempt, from srs-root (`efi-systab.txt`,
    `esrt.txt`). An AMI-style hex version is shown as the BIOS version it encodes (0x1805 = BIOS 1805).
- GPU Burnin's result shows which matrix multiply kernel ran. `SRS_GPUBURN_SIMPLE=1` forces the older, simpler
  kernel (for comparing).
- Tests: `tests/hot-limit-test.sh` (the 110 C question in the window and the command line); the GPU stub test runs
  the new kernel thread by thread and checks it in full against a plain multiply, and checks its launch shape on
  HIP and OpenCL and that the CUDA burn uses it from the built-in PTX; the Vulkan start-up check now also compares
  two whole rows with the host's sums (a deliberately broken shader is caught). New: `tests/mem-timings-test.sh`
  (the UMC, SPD, AOD and Intel decoders and the Memory Timings page from made-up data), `tests/lists-test.sh`
  (Update hardware lists from local files, no network), `tests/root-pages-test.sh` (the pages that read the root
  cache) and `tests/srs-root-args-test.sh` (what `srs-root --acpi-eval` accepts); test-only settings
  `SRS_TEST_LISTS_DIR` and `SRS_TEST_CMOS_FILE`.

### Changed

- **GPU Burnin loads the GPU much harder**: a register-blocked matrix multiply (64 x 64 tiles, 4 x 4 results per
  thread, the same summation order) on all four back ends - ROCm / HIP and OpenCL (`gpu_kernels.h`), Vulkan (new
  `gemm32b` / `gemm64b` shaders) and CUDA / ZLUDA (in the built-in PTX). ROCm's compilers turned the old 16 x 16
  tiled kernel into code that reached only about 3.4 TFLOPS FP32 on a Radeon RX 9070 XT; with the new one ROCm /
  HIP reached about 13.0 TFLOPS and OpenCL about 13.4 TFLOPS on the same card, Vulkan 6.2 -> 16.2 and CUDA via
  ZLUDA 5.3 -> 17.2 TFLOPS, 0 errors on every back end. It falls back to the old
  kernel (and on HIP then to hipBLAS) when it cannot be used. The GPU Compute comparison keeps the old kernel on
  every back end, so its numbers stay comparable with 2.3.
- Stress & Burnin: the closed **GPU options** line shows what it holds - back end, precision and the GPU stop
  limit (for example "GPU options: Auto (Vulkan), FP32, stop at 100 °C") - so the GPU's own limit is never hidden.
- System CMOS and AMD Fuses no longer need root data.
- srs-root also collects `umc.txt`, `aod.bin` / `aod.txt`, `intel-imc.txt`, `rapl.txt`, `ebda.txt` / `ebda.bin`,
  `vbios-<pci>.bin`, `gpio.txt`, `efi-systab.txt` and `esrt.txt`, and with the opt-ins `pmic-*.txt` and `ec.bin`.
  It still writes nothing to devices; the opt-ins and ACPI method evaluation are described above.
- Redact Reports: hexdump lines are masked in copied text too (System CMOS can hold the BIOS password check value).
- CPU Description: the flags are wrapped to about 90 characters a line; the empty `vmx flags` line is left out
  on AMD.
- BIOS option ROMs: the note points at the GPU VBIOS page, which shows the driver's copy of the GPU's image.

### Fixed

- GPU Burnin's live readout showed 0.0 multiplications/s (the rate was only worked out at the end).
- Power & Cost: the estimates note opened taller than the screen, with its text at the bottom and the button off
  screen (the wrapped label had no reading width). It now has a fixed width, the text at the top, and scrolls on
  small screens. The other dialogs with wrapped text got a minimum reading width for the same reason.
- OpenCL Information was empty when SRS found the cross-vendor `clinfo` (`/usr/bin/clinfo`, as when started from
  the desktop) instead of ROCm's: both output layouts are read now, each platform shows its own version, and
  clinfo's NULL-platform lines at the end are skipped.
- I/O GPIO: the pin table's tabs are expanded so the rows stay aligned.
- GPU VBIOS: the Option ROM line points at the image shown below when it is cached.

### Known limits

- Tested on one PC (Ryzen 7 7800X3D, Radeon RX 9070 XT, DDR5-6000 EXPO on an ASUS X870 board).
- **Intel memory timings are experimental**: there was no Intel PC to check them on; the decoding was tested
  only with made-up register values. DDR3 generations (Sandy Bridge to Haswell) are not covered.
- AMD memory timings: checked on one Ryzen 7 7800X3D (PM table 0x540104); the Ryzen 9000 PM table layouts
  (0x6211xx / 0x6212xx) are not checked, so some clocks or voltages may be missing there. Other AMD processors
  (Ryzen 5000 and older, laptops, Threadripper) say "not supported yet".
- The AOD table layout was checked on one BIOS; on other boards it is shown only when its timings match the
  live ones. It needs `iomem=relaxed` on kernels with IO_STRICT_DEVMEM; SRS never asks you to change that.
- The PMIC and embedded controller opt-ins were not checked on real hardware yet; the EBDA dump was not either
  (the author's UEFI PC has no EBDA).
- GPU Burnin's new kernel was run on the real card (RX 9070 XT) with all four back ends, CUDA through ZLUDA only:
  NVIDIA's own CUDA driver was not tried.
- ACPI method evaluation runs BIOS code and can change hardware state: evaluate only methods you know.
- The fuse registers on AMD Fuses are still not read, and MSR Setup still shows no voltages.

## 2.3.1 - 2026-10-29

One Stress & Burnin window for the CPU and the GPU, every tool as a tab of the new main window, a "use at your
own risk" agreement for the load tests, columns that line up on every page, and smaller fixes.

### Added

- **Stress & Burnin**: CPU Burnin, CPU Stress and GPU Burnin in one window. CPU part: **CPU load**, **Timed**
  (burn / cool cycles, Pass or Fail) or **Until Stop**, temperature limit, Same / Swap CPU, the CPU tick boxes. GPU
  part: **GPU Burnin (built-in)** with **Time (min)** and **Sync to CPU stress / burn time** (Until Stop: until Stop;
  Timed: during each burn phase), and **GPU options** folded away (back end, GPU, FP32 / FP64, GPU temperature limit;
  defaults Auto, first GPU, FP32, 100 C). **Custom GPU command** (the old GPU Load command) is the third choice;
  it and the built-in one are either-or. CPU load off = a GPU-only run. The built-in GPU Burnin runs as its own
  process (`srs-gui --gpu-burn-child`): a hung GPU driver cannot freeze the window, Stop ends it (it ends cleanly
  on SIGTERM and is killed after 20 s), it ends with SRS (PR_SET_PDEATHSIG), and its exit code says PASS, stopped,
  FAIL, not started or ended early; compute errors or a GPU safety stop make the whole run Fail. Its live page
  (errors, GFLOPS, temperatures, power, clock, fan) and its result show in the same results area as the CPU
  numbers. The old menu entries open the window in their layout. New SRSDEF.ini keys `Stress GPU Burnin`,
  `Stress GPU Minutes`, `Stress GPU Sync`, `Stress GPU Backend`, `Stress GPU Precision`, `Stress GPU Limit`,
  `Stress Until Stop`, `Stress GPU Options Open`.
- **Tools as tabs** (new main window): on the Benchmarks & Stress page every tool is a tab with its controls and
  live results - Stress & Burnin, CPU Benchmarks, Cache & Memory, Storage, OS Latency, CPU Compute, Everyday Work,
  Network, GPU Benchmark, GPU Compare, SRS Pi, Crypto, Prime Sieve, IPI Delay, Memory Latency - built by the same
  code as the windows. The page's sections are compact (one short line each, two per row; full text in the
  tooltip) and open the tool's tab; the Tools page's sections are compact too. The Basic lineup keeps the full
  descriptions. Classic View keeps the separate windows. Leaving a running tool's tab, its page or the window
  asks **Stop it** / **Keep running**; Quit (Ctrl+Q) and the tray's Exit ask too.
- **Load test terms** ("use at your own risk"): shown once before the first stress test or benchmark (both
  views), **I Agree** / **I Disagree**; agreeing is kept (`Accepted Load Test Terms`, terms version 1), I Disagree
  starts nothing and Start asks again. A short notice with a **Terms...** link under every tool's controls;
  **Options -> Load test terms (warranty)...** reads them again or withdraws. Command line: the start question
  and `--help` of every load command carry the notice; `--yes` counts as agreeing; `burn --help` is new and
  `burn` prints the notice.
- **NUMA memory speed** runs the Memory Latency benchmark right on the page (new main window) and says when the
  shown run was made.
- **MSR Setup** shows how SRS reads MSRs (driver built in or module, root or not, cache time and size) and
  decodes the cached ones: P-state MHz (checked on a 7800X3D: 4200 / 3000 MHz), Core Performance Boost, SVM in
  EFER, CPPC on and CPPC_CAP1 per CPU ranked by highest performance, the RAPL units. Read-only as always.
- **Side tabs and the mouse wheel**: over a side tab list the wheel goes to the tab above or below, one notch per
  tab, no wrap-around; it never starts or stops a test (leaving a running tool still asks). With the tab list
  focused, **Home / End** go to the first / last tab and **Page Up / Page Down** 10 tabs back / on (no wrap-around);
  lists keep their own Home / End / Page Up / Page Down.
- **Close to tray**: the first time the close button only hides SRS, a notice says so and how to quit (Don't
  show this again; `Tray Close Notice Off`).
- Tests: `tests/stress-burnin-test.sh` (the GPU child and the window on lavapipe, 1 CPU for 3 s),
  `tests/load-terms-test.sh`, `tests/tab-wheel-test.sh` (xdotool), `tests/columns-test.py` (with the
  `SRS_TEST_ALIGN_DUMP` hook: 509 items with tables, 0 misaligned). Test hooks `SRS_TEST_GPU_BACKEND`,
  `SRS_TEST_GB_NMAX`, `SRS_TEST_BURN_AUTOSTART`, `SRS_TEST_TERMS_ANSWER`, `SRS_TEST_TAB_LOG`,
  `SRS_TEST_FIXED_COLS`, `SRS_TEST_ALIGN_MAIN`, `SRS_TEST_TRAY_NOTICE`.

### Changed

- **Columns line up on every page**: each block of tab stops gets columns as wide as their longest cell (at least
  the item's own widths, at most 380 px); a longer cell ends in "..." with the full text in its tooltip, in Copy
  and in a copied selection (Save Report is unchanged). Rows with more cells than stops get extra columns, and
  command output with tabs in it is cut into cells. 2.3.0 had 38 misaligned items in Classic View and 55 in the
  new main window's font (PCI bus, PnP Manager, USB bus, Processes, Software, ...).
- Page names: **Benchmarks & Stress**, **Power & Cost**, **Graphics & Audio**.
- Tool tabs and tool windows of the new view use compact controls (`srs-compact`) so the results get the height.
- srs-root lists the CPUs in the MSRs cache in order (CPU-0, 1, 2 ... instead of 0, 1, 10, 11 ...).
- The **SRS Stress & Burnin** menu entry replaces "SRS CPU Burnin & Stress"; the main entry's Stress and GPU
  Burnin actions are folded into Stress & Burnin.

### Fixed

- Start-up abort ("buffer overflow detected") in builds with FORTIFY_SOURCE (the AppImage and distro packages):
  the Network Benchmark, now built as a tab when SRS starts, looked up a wired adapter with `realpath()` into a
  buffer smaller than `PATH_MAX`. Found by the release start-test before 2.3.1 shipped. Builds from the Makefile
  now use `-D_FORTIFY_SOURCE=2` unless the packager sets it, so this kind of bug shows in every build.
- Tool titles in Title Case like the tab names: Cache & Memory Benchmark, Storage Benchmark, OS Latency
  Benchmark, CPU Compute Benchmark, Everyday Work Benchmark, Network Benchmark, GPU Benchmark, Crypto Benchmark,
  Prime Sieve, Benchmark History.
- GPU Burnin's live-status file (`~/.cache/srs/gpuburn-live-<pid>.bin`) is deleted when its window or tab
  closes; ones left by an SRS that crashed are removed at the next GPU run.
- Stress & Burnin, Timed with the GPU part synced: with a short Cool Time the GPU run of the next burn phase is
  started as soon as the last one has ended (it was skipped when that one was still stopping).
- Copy gives a "..." cell's full text once, also when a colour starts inside the cell.
- MSR Setup decodes P-state MHz only on AMD family 17h / 19h (Zen 1-4), where the layout is checked; other
  CPUs show the raw value. The AMD-V (SVM) line is AMD only.
- No benchmark is started (it says why) while the GPU part of a Stress & Burnin run is still ending (GPU Benchmark,
  GPU Burnin and GPU Compare check it on the command line too).
- `--help` lists the `stressburn` and `loadterms` panels; a few more names in Title Case (OS Latency, GPU Compute
  Comparison, Benchmarks and Stress).

### Known limits

- Tested on one PC (Ryzen 7 7800X3D, Radeon RX 9070 XT). The built-in GPU Burnin in Stress & Burnin was tested
  on lavapipe (software Vulkan) only, not on the real card; the custom GPU command path (gpu-burn-rocm) was run
  by the author with a CPU Burnin and passed.
- The mouse-wheel tab change was tested with synthetic clicks on Xvfb, where a tab's tooltip opens under the
  pointer and takes the wheel, so long runs of notches were checked on a real desktop only by hand.
- MSR Setup shows no voltages: the VID encoding of newer AMD CPUs (SVI3) could not be checked.

## 2.3.0 - 2026-10-29

CUDA without the NVIDIA runtime compiler (so ZLUDA runs every CUDA test), clearer OpenCL FP64 results, and an
optional, explained NVIDIA CUDA toolkit install.

### Added

- CUDA: SRS's own GPU kernels are built in, pre-compiled to PTX (NVIDIA's portable GPU code) with clang
  (`tools/gen-cuda-ptx.sh`, `make cuda-ptx`; `gpu_kernels_ptx.inc` is committed, so building SRS needs no CUDA
  tools). They are the same source and kernels NVRTC builds (`gemm_r`, `fma_r`, `copy_u4`, `cmp_u32`, `tick`, FP32 and
  FP64), PTX ISA 6.0 for `sm_50` and newer. The driver (or ZLUDA) is given the PTX first; NVRTC is only used when
  the driver refuses it. GPU Burnin and every CUDA row of the GPU Compute comparison, including the cuBLAS rows
  (their error check is one of the own kernels), now run without `libnvrtc` - which ZLUDA does not have.
- The optional NVIDIA CUDA toolkit: a plain-English explanation of what it is for; a question before the first
  CUDA run when its runtime compiler is missing (Install / Not now / Don't ask again, asked once, only when an
  NVIDIA card or a CUDA library is there); **Options -> NVIDIA CUDA toolkit for GPU tests...** (state, install
  command, Install, Ask me again); `sysreport-search cuda-toolkit [--check|--install|--ask-again|--never-ask]`.
  The install shows the exact command first (Arch `pacman -S --needed cuda`; Debian / Ubuntu `apt-get install
  libnvrtc12` or `libnvrtc11.2`; Fedora, openSUSE and others: instructions for NVIDIA's repository), runs it in a
  terminal window with sudo (or pkexec) only after you confirm, refuses while a benchmark or burn-in runs, with a
  locked package database, without network or without a password tool, and reports the result. With ZLUDA it
  warns that the toolkit can break or remove ZLUDA, defaults to Cancel and asks twice. The "Don't ask again"
  choice is `Ask CUDA Toolkit` in SRSDEF.ini.
- Packaging: the toolkit is an optional dependency (Arch optdepends `cuda`, plus `nvidia-utils` for libcuda;
  Debian Suggests `libnvrtc12 | libnvrtc11.2`; the RPM spec explains why it names none).
- Tests: `tests/gpu-stub-test.sh` checks the built-in PTX offline (header, entry names, order, parameter types
  against the NVRTC source, no outside calls; recompiled with clang when available) and runs CUDA with no NVRTC,
  with the PTX refused, and both; the fake runtime takes PTX and now also fakes OpenCL and CLBlast.
  `tests/cuda-toolkit-test.sh` covers detection, the command per distribution, the refusals, the typed yes,
  "Don't ask again" and the GUI windows on Xvfb with fake package managers (nothing is installed).
  Test-only overrides `SRS_CLBLAST_LIB`, `SRS_CTK_DRY_RUN`, `SRS_CTK_TOOL_DIRS` (read only in a dry run),
  `SRS_OS_RELEASE`, `SRS_PCI_SYSFS`, `SRS_CTK_ROUTE`, `SRS_CTK_PACMAN_LOCK`. The toolkit test also checks that a
  pacman / sudo planted in `~/.local/bin`, an empty or relative `PATH` entry or the current folder is never chosen,
  that the terminal script survives a `'` in `XDG_CACHE_HOME`, runs its typed-yes cases with every GPU library
  override and the `LD_DEBUG` check, and searches every trace once more for the real libcuda / libcublas.
  `tests/gpu-stub-test.sh` adds a GEMM library that says "not supported" only during the run
  (`STUB_DGEMM_UNSUP_AFTER`).

### Changed

- Dark theme: warning text ("not recommended", failed checks) uses a brighter red; Adwaita dark's error colour was
  hard to read on the dark background.
- A GEMM library that answers "not supported" for a precision (ZLUDA's cuBLAS has no FP64 GEMM; cuBLAS 15 /
  hipBLAS 7) gives a "not available" row with that reason instead of "failed" (seen on the RX 9070 XT with ZLUDA).
- The CUDA / HIP column's software line says how the own kernels are made: "own kernels built in (PTX)" with
  "NVRTC as fallback" or "no NVRTC" for CUDA, "no runtime compiler (libhiprtc), own kernels unavailable" for HIP.
- When the driver refuses the built-in kernels and NVRTC is missing, the CUDA rows say so and point to
  Options > NVIDIA CUDA toolkit; after a CUDA run without NVRTC the command line prints one note with the menu path
  and the command (not after "Don't ask again").

### Fixed

- Security (review finding, before release): the toolkit install ran the package manager - and the GUI `pkexec` /
  `sudo` themselves - by a bare name, so `pkexec` looked it up in the user's `PATH`: a `pacman` or `apt-get`
  planted in `~/.local/bin` would have run as root after the password. The package manager, `sudo`, `pkexec` and
  `apt-cache` are now taken only from `/usr/bin`, `/usr/sbin`, `/bin` or `/sbin` and run by their full path (GUI
  pkexec and terminal, CLI `execv`); otherwise SRS refuses and shows the command to type. Empty and relative
  `PATH` entries no longer mean the current folder. The confirmation and `cuda-toolkit --check` show the full
  paths ("Programs used").
- The toolkit install's terminal script quotes every path and word for the shell, so a `'` in `XDG_CACHE_HOME`
  no longer breaks it; terminals start `/bin/sh` by full path.
- The GPU Compute comparison: a GEMM library that says "not supported" during the run (after it took the size in
  preparation) now marks that one row "not available" instead of ending the column as if the GPU had hung.
- The GUI no longer waits for `apt-cache` (Debian / Ubuntu, up to a few seconds) when Run starts a CUDA test: the
  answers are asked on the GPU window's worker thread and kept for the session (asked again after an install).
- The toolkit question no longer loads the CUDA library in the test mode (`SRS_GPU_SOFTWARE_ONLY=1`) unless
  `SRS_CUDA_LIB` names one; the rule "before Yes only dlopen / dlsym, no cuInit / hipInit / OpenCL query" is
  written down where the code relies on it.
- "Asked once": Install... followed by Cancel in the question no longer asks again at the next CUDA run in the
  same session.
- Status files of terminal installs SRS stopped waiting for are removed at the next install and when SRS exits.
- `Ask CUDA Toolkit` in SRSDEF.ini: a longer key that starts the same (`Ask CUDA Toolkit2`) is left alone.
- OpenCL drivers without double precision (often Mesa's Rusticl) showed the FP64 rows as "failed" with an empty
  reason. FP64 own-kernel, CLBlast and multiply-add rows are now "not available: this OpenCL driver has no FP64
  (double precision)" when the device reports neither `CL_DEVICE_DOUBLE_FP_CONFIG` nor `cl_khr_fp64`, and a kernel
  that does not build always shows the OpenCL error code (and says when the driver gave no build log).

### Known limits

- The built-in PTX was checked offline and against a fake driver, and run through ZLUDA (preview build, no
  NVRTC) on a Radeon RX 9070 XT in the GPU Compute comparison on 2026-10-29: every CUDA row ran from it
  (own-kernel FP32 matrix multiply 5377 GFLOPS, cuBLAS FP32 16392, cuBLAS FP16 77046, own-kernel FP64 860 GFLOPS); cuBLAS FP64 is "not available" there because ZLUDA's cuBLAS has no FP64 GEMM (error 15). GPU
  Burnin with CUDA was not run on the real card, and nothing was run on NVIDIA hardware.
- Without a terminal program the install uses `pkexec` with pacman's `--noconfirm` (apt `-y`): the default
  answers, which for pacman means no to removing a conflicting package. With ZLUDA `pkexec` is never used.
- HIP still compiles its kernels with hipRTC: HIP code objects are per GPU generation and per ROCm release, so
  shipping them would bloat SRS and still miss GPUs.
- The toolkit install was tested with fake package managers only; the terminal programs other than their names
  in PATH were not started in a test.

## 2.2.2 - 2026-10-27

Fix for a crash in the GPU Compute comparison and GPU Burnin, found by a user running CUDA through ZLUDA.

### Fixed

- GPU Comparison/GPU Burnin: fixed a crash when the vendor GEMM library (hipBLAS/cuBLAS) was measured
  before the own kernels (found by a user running CUDA via ZLUDA). The library variant checks every
  result with one of SRS's own kernels, which was only loaded for the own variant, so the driver got
  a NULL kernel. The kernels are now always loaded for GEMM, a kernel launch with a missing kernel
  is refused with a message (HIP, CUDA and OpenCL), and a half-loaded module is never kept.
- Without libnvrtc / libhiprtc the library test says it needs the runtime compiler for the error
  check; GPU Burnin shows that reason instead of "cannot run that precision".
- GPU Comparison lists why a test is "not available" under the table.

### Added

- `tests/gpu-stub-test.sh` and `tests/gpu_stub.c`: the HIP and CUDA back ends run against a fake GPU
  runtime that aborts on any NULL kernel launch (no GPU needed). Test-only overrides
  `SRS_HIP_RTC`, `SRS_CUDA_RTC`, `SRS_HIP_BLAS`, `SRS_CUDA_BLAS` (see docs/CLI-REFERENCE.md).

## 2.2.1 - 2026-10-27

Fixes from the final review of 2.2.0: GPU Burnin messages, the All GPUs verdict, and the window size.

### Fixed

- After a GPU driver call that never returned (the 15-second path), the next GPU test said "GPU
  Burnin is running; wait for it to finish" and CPU Burnin Start did nothing. They now say "a GPU
  call did not return earlier; restart SRS (or the PC) before the next GPU test", and a refused
  CPU Burnin start shows its reason in the status line.
- GPU Burnin with **All GPUs**: a card that cannot start is marked COULD NOT START and the verdict
  comes from the cards that ran, with a note (GUI status line and `gpu-burn` on stderr). Before,
  the whole run was reported as ended early by a safety rule although the others passed.
- The flag that keeps CPU Burnin and the GPU tests from starting together is now an atomic
  (seq_cst), so it no longer relies on x86 memory ordering (aarch64 and others).
- GPU Compute comparison: Run while the back-end check is still going says "Checking which back
  ends are installed..." instead of asking for a tick on greyed boxes.
- The default size of windows is limited to about 90% of the monitor's work area (the main window
  asked for 1240 x 800 on every screen). A window still cannot shrink below what its content needs
  (the main window about 990 px wide).
- User guide: new screenshots of the Benchmarks and Tools pages and the classic menu.

## 2.2.0 - 2026-10-26

Power & cost, new benchmarks, and a main window you can arrange: tab lineups, sortable tables,
a Startup manager, CPU clocks at stock and in effect, and a badge that shows what SRS can read.

### Added

**Power & cost**

- **Power & cost: how much power the PC uses and what it costs.** A new page in the sidebar,
  right under Sensors (Alt+9). **Estimates only, not a meter reading and not a bill**: the page
  says so in full the first time it opens, then in a banner and at the top of every export.
  - **Now:** the whole PC's power at the wall with its likely range (for example "about 160 W,
    likely between 116 W and 205 W"), the cost per hour, day, month and year at your price, a
    10-minute graph with the range as a band, and where the watts go. The processor is measured
    (zenergy, amd_energy, or the RAPL counter when it is readable), the graphics card as its
    driver reports it (amdgpu, Intel, nouveau); everything else is estimated from a parts list
    and the power supply's efficiency.
  - **Recording:** off, for a set time, or always, one row per minute in a local SQLite file
    (`~/.local/share/srs/power.db`, readable only by you). Energy counters that run round are
    unwrapped; sleep (from the clocks) and shut-downs (from the boot ID) are noticed and counted
    at the "asleep" and "off" watts you set; time SRS was not running is a gap, never made-up
    data. Optional **background recorder** (a systemd user service running
    `srs-gui --power-recorder`) for when SRS is closed.
  - **History:** energy or cost by hour, day, week or month with the likely range, the busy vs
    idle split, a table, **CSV export** (any resolution, decimal point or comma) and re-pricing.
  - **Sessions:** stretches of heavy use such as games or renders, with length, energy, cost,
    peak and CO2.
  - **Price:** any currency; flat, tiered (with the rest of the home's use counted first) or
    time-of-use (a 24-hour weekday/weekend grid); taxes and an optional standing charge.
    **Typical prices for your area, offline:** US state averages (EIA), the utility for a US ZIP
    code (NREL), European countries (Eurostat), the GB price cap (Ofgem). Nothing is sent
    anywhere. What-ifs (left on 24/7, this month's forecast) and an optional CO2 estimate from
    grid averages (Ember).
  - **Setup:** the power supply (presets for the 80 PLUS levels at 115 V and 230 V, and the
    Montech CENTURY II 1200W; or type a curve from a Cybenetics report), the parts list SRS
    detects on this PC, editable, with typical parts to add; sleep and off watts; how often to read.
  - **Alarms:** power now or on average over a limit, energy or cost per day or month, and month
    forecasts, as desktop notifications; limits in W, kW, BTU/h, Wh, kWh, MWh, kJ or MJ with the
    conversions shown.
  - **Sources:** what can be measured on this PC and why. SRS never loosens the RAPL permission
    that Linux 5.10 made root-only (PLATYPUS).
  - Guide section 6.11 explains all of it in plain words, with a glossary of W, Wh, kWh and the
    rest; [CREDITS.md](CREDITS.md) lists the data sources and their licences.

**Benchmarks**

- **SRS Pi**: works out pi to 128 thousand, 1, 2, 4, 8, 16 or 32 million decimal places and checks
  every digit against built-in SHA-256 checksums of the true digits. Two methods: Chudnovsky (fast,
  can split its work over threads) and Gauss-Legendre / AGM (the method SuperPi uses, one thread).
  Window with Digits, Method, Threads, Run and Stop, and a status line showing the current step;
  command line `sysreport-search pi [--digits 1m] [--threads N] [--method chudnovsky|agm]
  [--save-digits FILE]`. Times are SRS Pi times, not SuperPi times (SuperPi's "1M" is 1,048,576
  digits). Example, Ryzen 7 7800X3D, package build, one thread: 1 million digits 3.1 s.
  **SuperPi sizes**: a tick box (and `--digits 16ki` ... `32mi` on the command line) switches to the
  power-of-two digit counts SuperPi uses, 16K = 16,384 ... 1M = 1,048,576 ... 32M = 33,554,432,
  each with its own built-in checksum.
- **Cache & Memory benchmark** - Linux System Audit (LSA), the author's own project, is now part
  of SRS. Read / Write / Copy bandwidth and Latency of the RAM and the L1, L2 and L3 caches, with
  the measuring engine of LSA 0.2.0 unchanged (same results), in an SRS window and SRS's own
  wording: Threads, Seconds per test, Run (asks first: about 20 s on every thread), Stop, live
  status. Below the table: threads and vector code, RAM write method, measured clock, the
  **measured base clock** (105 MHz on boards that raise it), multiplier, **Infinity Fabric clock**
  (Ryzen 7000 desktop with `ryzen_smu`), memory type / speed / channels (root data), cache sizes.
  Command line `sysreport-search cachemem` with LSA's options (`--threads`, `--seconds`, `--isa`,
  `--mem-mib`, `--only`, `--tests`, `--mib`, `--mem-write`, `--yes`). x86-64 only.
- **Storage benchmark**: read and write speed of the drive that holds a folder you choose -
  Sequential 1 MiB (Q8T1), 4K random (Q32T16, or Q8T4 in the Light profile) and 4K random (Q1T1),
  each read and write, with average, peak, IOPS, 4K response times (mean, median, 95% / 99%,
  slowest), drive model and connection (never the serial number), file system and drive
  temperature before / after. Works only on its own temporary test file (created new and unlinked
  at once, so nothing can be left behind - also after Stop, a crash or a kill); `O_DIRECT` with
  Linux native AIO for real queue depths. Refuses RAM (tmpfs), network and FUSE folders and too
  little free space; USB drives only when allowed; asks before it starts. Test file 256 MB - 16 GB,
  1-30 s per test. Command line `sysreport-search storage --dir FOLDER`.
- **OS Latency benchmark** (`sysreport-search os-latency`, Benchmarks & stress -> OS Latency,
  `--gui-open=oslatency`): how quickly the operating system answers a program - system calls
  (getpid, vDSO and real clock_gettime, 1-byte read, sched_yield), pipe context switches between
  threads and processes on one CPU and on two cores, thread create, fork and posix_spawn, futex and
  condition-variable wake-ups, sleep overshoot and a periodic 1 ms tick (missed ticks counted),
  4 KiB and 2 MiB page faults, mmap / munmap, and small-file create / stat / unlink, each as
  median / 95% / 99% / worst / best. Shows the CPU scheduler in use (sched_ext ops such as
  scx_lavd, BORE, EEVDF), preemption mode, CONFIG_HZ, clock source, timer slack and THP mode.
  Light (one or two CPUs, about 6 s), changes no system setting, asks before it starts (`--yes`
  skips the question), Stop works; its temporary file folder in `~/.cache/srs` is always removed.
- **CPU Compute benchmark** (`sysreport-search compute`, Benchmarks & stress -> CPU Compute,
  `--gui-open=compute`): floating-point work in GFLOPS / Mpixels/s on 1 thread and N threads -
  matrix multiply SGEMM / DGEMM (288 x 288), peak multiply-add (single, double), FFT 4096 points
  (single, double), N-body (1,024 bodies), Mandelbrot (640 x 480) and a small ray tracer
  (320 x 240). Plain C, SSE2, AVX2 + FMA and AVX-512 code chosen at run time (a generic x86-64
  package still uses AVX-512; `--code` forces one). Every answer is checked against a reference
  (exact for matrix multiply and multiply-add); a wrong one is shown as WRONG, not as a score.
  Asks before it starts and warns that an unstable overclock or undervolt can crash the PC under
  this load; `--single` / "1 thread only" keeps it light. Stop works.
- **Everyday Work benchmark** (`sysreport-search work`, Benchmarks & stress -> Everyday Work,
  `--gui-open=work`): compression and decompression with the system's zlib (-1/-6/-9), zstd
  (-1/-3/-19), lz4 and xz (-1/-6) in MB/s with the ratio on text, records and random data;
  sorting (qsort vs radix sort, qsort vs multikey quicksort) in Mkeys/s; CRC32, CRC32C (also the
  CPU instruction on x86-64), xxHash64 and FNV-1a in GB/s; substring search, JSON and UTF-8
  checks in GB/s; a bytecode interpreter (switch and threaded dispatch) in Mops/s - on 1 and N
  threads, every result checked (round trips, sorted order, known answers). The compression
  libraries are loaded at run time (`dlopen`), so they are optional; a missing one shows "not
  installed". Generated data only. Asks before it starts with the expected time; Stop works; one
  history line per test group.
- **Network benchmark** (`sysreport-search net`, Benchmarks & stress -> Network,
  `--gui-open=netbench`): loopback TCP throughput with 1 and N streams, UDP throughput and packet
  loss, TCP and UDP round trip time (nothing leaves the computer); optional internet test with
  DNS lookup (first, repeated, uncached), TCP connect and HTTPS (connect, TLS, reply) times and
  download / upload speed with 1 and N streams against Cloudflare's public speed test. The
  internet test asks separately (No is the default; `--yes` does not answer it, `--yes-internet`
  does), stating the server, the data use (up to about 1000 MB with the defaults) and that the
  server sees the public IP. libcurl is optional (loaded at run time). No addresses, host names or
  network names in the results. Stop works.
- **GPU Benchmark** (`sysreport-search gpu`, Benchmarks & stress -> GPU Benchmark,
  `--gui-open=gpubench`): through Vulkan, FP32, FP16 and FP64 multiply-add (GFLOPS), INT32
  multiply-add (GIOPS), video memory read, write and copy and upload / download (GB/s, 1 GB =
  10^9 bytes), and dispatch latency (µs, median, best and 95%). Every result is checked against a
  value SRS works out itself; a wrong one is shown as WRONG RESULT, never as a speed. Timed with
  GPU timestamps when the device has them. The Vulkan loader is opened at run time (`dlopen`), so
  Vulkan is optional and SRS needs no Vulkan headers to build; the shaders are pre-compiled into
  SRS (`shaders/gpu/`, `make gpu-shaders`). Work is cut into pieces of about 25 ms, one at a time,
  each with a 5 s watchdog; a lost or stuck GPU ends the run cleanly. Asks before it starts
  (the GPU, the time, full GPU load, overclock / undervolt warning); Stop works; one history line
  per run. Vulkan overlay layers such as MangoHud are kept out of the run. `--list` lists the
  Vulkan devices without running anything.
- **GPU Burnin** (`sysreport-search gpu-burn`, Benchmarks & stress -> GPU Burnin,
  `--gui-open=gpuburn`): keeps one GPU or all GPUs fully busy with repeated large matrix
  multiplications (FP32 or FP64) and counts compute errors - the first result is the reference and
  every later one is compared with it on the GPU (idea from gpu-burn by Ville Timonen; SRS's own
  code); 0 errors = PASS. Back end Vulkan, ROCm / HIP, CUDA (labelled "CUDA (ZLUDA)" when the CUDA
  library is ZLUDA) or OpenCL (each driver its own entry), or Auto; all loaded at run time, a
  missing one says "not installed" with a hint. Own kernel through hipRTC / NVRTC / the OpenCL
  compiler, else hipBLAS / cuBLAS / CLBlast. Live readout of GFLOPS, errors, edge / hotspot /
  memory temperature, power, clock and fan (hwmon by PCI address; "not available" when not
  reported). Ends by itself at the temperature limit (default 100 °C, hotspot when reported),
  on any driver error, device lost, or a piece of work that takes more than 2 s; never changes
  clocks, voltages or fans. Asks before it starts (No is the default in the window). Default 60 s,
  up to 24 hours. One GPU test at a time, and CPU Burnin / Stress refuses to start while a GPU
  test runs (and the other way round).
- **GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL** (`sysreport-search gpu-compare`, Benchmarks &
  stress -> GPU Compute comparison, `--gui-open=gpucompare`): the same workloads with the same
  sizes through every installed back end on the same GPU (matched by PCI address), in one table:
  FP32 / FP16 / FP64 matrix multiply with SRS's own kernel and with the vendor library (hipBLAS,
  cuBLAS, CLBlast), FP32 / FP64 multiply-add chain, video memory copy, upload, download and kernel
  launch round trip; the fastest marked per row and every column as a percentage of Vulkan.
  "CUDA (ZLUDA)" when the CUDA library is ZLUDA; one column per OpenCL driver (CPU drivers marked);
  "not installed" with a hint for missing back ends. Every result checked. Asks before it starts;
  HIP / CUDA / OpenCL runtimes start only after Yes; Stop works.
- **Crypto benchmark**: AES-128-CTR and SHA-256 speed in MB/s on one thread and on N threads, with
  AES-NI / SHA-NI and in plain C; the FIPS 197 / FIPS 180-4 test vectors are checked before every
  run. `sysreport-search crypto [--threads N] [--seconds S]`.
- **Prime Sieve**: counts the primes up to 10^8 ... 10^11 on N threads and checks the count.
  `sysreport-search prime [--limit 1e10] [--threads N]`.
- **Benchmark history**: every run of Cache & Memory, Storage, OS Latency, CPU Compute, Everyday Work,
  Network, GPU Benchmark, GPU Burnin, GPU Compute comparison, SRS Pi, Crypto and Prime Sieve adds a line to
  `~/.cache/srs/bench-history.tsv`, shown newest first on the new Benchmark history tab. Each
  result carries a **Build** line (compiler, CPU code level), because a generic package build and a
  `-march=native` build of the same version score differently.
- Benchmarks & stress page: Cache & Memory, Storage, OS Latency, CPU Compute, Everyday Work, Network, GPU Benchmark,
  GPU Burnin, GPU Compute comparison, SRS Pi, Crypto and Prime Sieve buttons and tabs; Menu -> Benchmarks &
  stress entries (classic view); desktop-menu actions;
  `--gui-open=cachemem|storagebench|oslatency|compute|work|netbench|gpubench|gpuburn|gpucompare|pi|crypto|prime`.
  Every benchmark asks before it starts, saying what it does, for how long and how much load (see
  Changed). 558 items in all.

**Main window**

- **Tabs you can arrange.** On every page: **+** (or Ctrl+T) adds a tab that stays; right-click a
  tab for **Keep this tab**, **Replace with...**, **Move left / right**, **Close tab**, **Tabs on
  this page...** and **Reset this page's tabs to the lineup**; drag to move; close with its x,
  Ctrl+W or a middle-click. SRS remembers each page's tabs and their order. Items opened from the
  item list, the search, Details or a device lookup are temporary (in italics) until you keep them.
- **All N items is a searchable jump list**: type to filter, Enter or a click goes to the item's
  tab or opens it.
- **Which tabs a page opens with** (Options -> Tabs on each page...): the standard tabs, the ones
  you tick, or every item; **Show every item as a tab** does it for all pages at once.
- **Tab bar layouts** (Options -> Tab bar): one row that scrolls, wrapped rows (every tab visible),
  or a side list. Ctrl+PageUp / Ctrl+PageDown step through the tabs in every layout.
- **Lineups**: saved arrangements of every page's tabs, their order and the tab bar. Built in:
  **Basic** (a few friendly tabs), **Enthusiast** (the standard tabs, as in 2.0) and **Expert** (the default)
  (every item as a tab, side list). Save your own, save changes to it, export and import
  `.srslineup` files, reset to the default. Menu -> Lineup, Options -> Lineup, or a tab's
  right-click menu; the sidebar shows the lineup in use and "(changed)".
- **Items that cannot show anything here are hidden**: SIV's Windows-only items and hardware that
  is not present, always. Items that come out empty on this PC are hidden too once SRS has checked:
  **Options -> Check now** (in a separate process), or **Check daily**, which is off unless you turn
  it on. The check never runs the network items or Ping. **Options -> Show hidden items** lists
  them greyed with the reason.
- **Sortable tables**: click a column heading in a tab's table to sort it, first click ascending
  (▲), second descending (▼). Numbers sort by value with their units (KB / MB / GB, MHz / GHz,
  °C, RPM, %, V, W, times), dates by date, process numbers by number, names naturally. **Reset
  view** (only on tabs with tables) puts the item's own order back. Copy and Save Report keep the
  item's own order. Options -> Sortable tables turns it off.
- **Startup manager** on Operating system -> Startup programs. The tab opens on **Report** (the
  item as text, read-only); **Manage**, one click away, lists every autostart entry, systemd user
  unit and, if you tick it, system service with a switch. Nothing is deleted: a system autostart entry is turned off with a copy in your autostart
  folder that says Hidden=true, your own entries get Hidden=, and files SRS moves aside or changes
  are kept in `~/.config/srs/startup-backup`. **Undo**, **Restore default** (systemd: the
  distribution's preset) and **Add to startup...** for an installed program or a command, with an
  optional delay. Desktop essentials (Plasma, KWin, KWallet, PipeWire, portals, polkit agent ...)
  ask before they are turned off; system services ask and use pkexec. `SRS_STARTUP_DRY_RUN=1`
  shows the systemctl / pkexec commands instead of running them.
- **Privilege badge** in the title bar: **Full access** when SRS runs as root or srs-root's data is
  there (the tooltip says when it was collected), else **Limited (user)** with a **Run as root...**
  button and a tooltip listing what root unlocks.
- **CPU Clocks: stock and in effect now.** A second table: the base clock measured (TSC x 100 /
  CPPC nominal frequency, once per run), core base, boost and the fastest core now, each at stock
  (100 MHz reference) and in effect, with the difference; FCLK, UCLK and MCLK from the SMU's PM
  table (ryzen_smu, Zen 4 desktop layout, values checked) shown without a difference, because
  software cannot measure them. Also in Save Report and the command line.

**Tests**

- `make test-power`: unit tests of the estimate, counter unwrapping, sleep/reboot handling,
  prices, sessions, alarms and the history database with synthetic counter data; the Debian and
  RPM builds run them.
- `tests/bench-test.sh`: correctness tests (digit for digit against mpmath when installed), and
  for `bench`, `ipi`, `latency`, `pi`, `crypto` and `prime`: asks first (no terminal and no `--yes`:
  exit 2, nothing written), unknown option / missing value refused, `--help`, the `y` / `n` answer
  on a terminal, and tiny `bench` / `ipi` / `latency` runs.
- `tests/bench-os-test.sh`: OS Latency engine test (tiny runs, ordered statistics, Stop, no child
  process or temporary folder left, ask-first in the CLI). `make test-bench` runs all benchmark
  tests against `dist/native/sysreport-search`.
- `tests/bench-compute-test.sh`: CPU Compute self-test on every code path the CPU has, detection
  of a spoilt result on every kernel, each code path forced, Stop, sanitizer run, CLI.
- `tests/bench-work-test.sh`: Everyday Work under AddressSanitizer + UBSan: known answers, every
  codec round trip, the "not installed" path, Stop, result file, history lines, CLI.
- `tests/bench-net-test.sh`: Network loopback test, no addresses or host name in the output,
  Stop, refusals (http:// server, nothing chosen), strace check that only 127.0.0.1 is contacted,
  and that `--internet` never starts without its own yes.
- `tests/bench-gpu-test.sh`: the GPU benchmarks on lavapipe (Mesa's software Vulkan renderer)
  only - the test refuses to run anything unless every Vulkan device it sees is the software
  renderer - with the GPU files built under AddressSanitizer + UBSan; Vulkan type layouts checked
  against the Khronos header for 64-bit and 32-bit; the pre-compiled shaders checked against their
  sources; Vulkan / driver missing paths; Stop; result file, history line; the CLI (help, unknown
  option, no terminal, `--yes`). GPU Burnin: PASS with 0 errors, live callback, FP64, Stop, a
  second run right after (lock released), CPU Burnin refused while a GPU test runs; HIP, CUDA and
  OpenCL only as far as loading the libraries and finding every function (`dlopen` + `dlsym`;
  no HIP, CUDA or OpenCL work is run) and the "not installed" / "no OpenCL platform" paths. GPU
  Compute comparison: the Vulkan column with the own-kernel rows, "not available" library rows,
  the fastest marker, three "not installed" columns, Stop, and the CLI; outside the test mode a
  software renderer is refused by GPU Burnin.
- `tools/check-mnemonics.py` (`make check-mnemonics`): no two entries of a menu or window page share
  an Alt+letter. `packaging/test.sh` (run in every distro container) checks the `--help` and the
  not-started path of every benchmark command and `gpu --list` on a system without GPU libraries.

### Changed

- **Every benchmark now asks before it starts.** The Benchmark (Dhrystone / Whetstone), IPI Delay,
  Latency, SRS Pi, Crypto and Prime Sieve windows used to start the moment you pressed Run; now Run
  asks first, like the newer benchmarks, saying what runs, about how long, how many CPU threads are
  busy and (SRS Pi) how much memory it needs. Heavy runs - SRS Pi from 8 million digits, Prime
  Sieve from 10 billion, all-thread runs and the CPU Benchmark modes that load many threads at once
  (`ac`, `pc`, `lc`) - warn about unstable overclocks and undervolts and have **No** as the default
  answer, like GPU Burnin and the internet speed test. On the command line `bench`, `ipi`, `latency`, `pi`, `crypto` and `prime` ask the same
  question (`Start now? [y/N]` on stderr); `--yes` (`-y`) starts at once; without a terminal and
  without `--yes` they exit 2 and start nothing. `--help` prints the usage; an unknown option or a
  missing value exits 2 without starting (`bench`, `ipi` and `latency` used to ignore unknown
  options). The CPU Burnin and CPU Stress windows already asked and are unchanged; the `burn` command
  is the burn-in itself and starts at once, as before.
- Page keys: the Alt keys follow the sidebar order with Power & cost under Sensors, so USB & PCI
  devices moves to Alt+0, Operating system to Alt+-, Benchmarks & stress to Alt+= and Tools to
  Alt+Backspace (Overview ... Sensors keep Alt+1 ... Alt+8; Power & cost is Alt+9).
- The first time the 2.2 main window opens it asks which tab lineup you want (Basic, Enthusiast or
  Expert, the default) and says where to change it later (menu button or Ctrl+M, then Lineup). If
  you used SRS before, your pages keep the standard tabs of 2.0 (Enthusiast) unless you pick another
  lineup.
- Classic view: the classic Menu keeps its benchmarks and stress tests in a **Benchmarks & stress**
  submenu (it had more entries than there are letters, so Alt+letter could not reach them all).
  Every menu and page now has one Alt+letter per entry; some letters changed (for example
  Options -> S_ortable tables, Upd_ate interval, Chec_k daily, Hide to Tra_y).
- `srs-gui` now needs SQLite (all packages and the AppImage). The command-line program does not.
- The user guide's Tools chapter no longer sends readers to the separate lsa-sysinfo project for
  memory bandwidth: the Cache & Memory benchmark is in SRS (9.11).
- Every tab can be closed now, the standard ones too (All N items and Reset bring them back); the
  close button shows on the tab in view and on temporary tabs.
- The Startup programs item reads `$XDG_CONFIG_HOME/autostart` when that is set (before: always
  `~/.config/autostart`).

### Known limits

**Tested on one PC.** I build and test SRS on a single machine: a Ryzen 7 7800X3D with a Radeon
RX 9070 XT, on a wired connection. I've done everything I can for the rest (checks that don't need
the hardware, careful reading of the docs, test builds), but I can't try what I don't own. So
anything that needs other hardware, such as NVIDIA CUDA (and ZLUDA), Intel graphics, any ROCm/HIP or
OpenCL setup other than mine, Wi-Fi or VPN network tests, or ARM and 32-bit builds, may have a bug or two I haven't met yet. If you find one, please
tell me: open an issue on GitHub (https://github.com/eugenesflanagin-spec/srs-sysinfo/issues)
with your hardware and the report SRS made, and I'll fix it. Not tried on real hardware so far:

<!-- untested areas: each benchmark adds its line; the GPU pass adds the GPU lines here -->
- GPU benchmarks (GPU Benchmark, GPU Burnin, GPU Compute comparison): the Vulkan tests, GPU
  Burnin and the GPU Compute comparison were run on lavapipe (the Mesa software renderer, which
  runs on the CPU), with small sizes, so the logic, the error counting, Stop and the result pages
  are checked; the Vulkan type layouts were checked against the official Khronos header for 64-bit
  and 32-bit builds. ROCm/HIP, CUDA and OpenCL were tried only in part: I checked that the
  libraries load and that every function SRS needs is found in them (including on my own ROCm, my
  ZLUDA and my OpenCL loader), and that a missing library or an OpenCL loader with no driver is
  handled cleanly, but I did not run any HIP, CUDA or OpenCL work on a GPU. Not run on real
  hardware: Vulkan on a real GPU, GPU Burnin on a real GPU, CUDA on NVIDIA, ZLUDA, ROCm/HIP on AMD,
  OpenCL on AMD (ROCm) and Mesa Rusticl, anything on Intel graphics, and the temperature, power,
  clock and fan read-outs for NVIDIA and Intel.
- ARM (aarch64) and 32-bit (i686) builds: compile-checked only (plus self-tests where a benchmark
  says so), not used day to day.
- OS Latency: run only on Linux 7.x with the scx_lavd scheduler; BORE, EEVDF and CFS are recognised
  from the kernel's settings but were not run here.
- CPU Compute: the AVX-512 code has only run on a Zen 4 CPU (Ryzen 7 7800X3D); the SSE2, AVX2 and
  plain C paths were checked by forcing each one on that same CPU (self-tests), not on older CPUs.
  The 32-bit (i686) self-test passed; the aarch64 build ran its plain C self-test only.
- Everyday Work: run with one Arch Linux system's compression libraries (zlib-ng in zlib mode,
  zstd 1.5, lz4 1.10, xz 5.8); its time estimate is rough. The CPU-instruction CRC32C row is
  x86-64 only (the i686 and ARM builds show it as "not built into this image").
- Network: run on one wired Ethernet connection only; Wi-Fi, VPN and metered or mobile
  connections are untested. The internet speed test has been run once by the author on that wired
  connection, against Cloudflare, with sensible results (download several hundred Mbit/s, upload
  about 60 Mbit/s; the report showed no IP address, host name or MAC address). Cloudflare's speed
  test endpoints are not a documented API; if they change, the speed rows fail and DNS / connect
  times still work.

A GPU back end that is not installed shows as "not installed" with a one-line hint; CUDA that is
really ZLUDA is labelled "CUDA (ZLUDA)"; every OpenCL driver is its own column (CPU drivers such as
PoCL are marked CPU); speeds are only comparable between alike SRS builds and the same GPU driver /
runtime versions. Opening a GPU window's list of GPUs, or pressing Run, reads the GPU list through
Vulkan the way `vulkaninfo` does (the GPUs are named, no work is sent until you answer Yes); ROCm /
HIP, CUDA and OpenCL start only after Yes. A card that reports no temperature to SRS cannot be
stopped at the temperature limit: GPU Burnin says so in the live readout and the result.

### Fixed

- Only one benchmark runs at a time across all windows (before, two benchmark windows could run at
  once and spoil each other's results), and CPU Burnin / Stress will not start while a benchmark
  runs. The window says why it did not start.
- A live tab's refreshed line could take the colour of the text next to it.


## 2.0.0 - 2026-10-26

This is SRS 2.0, with a new main window: an Overview that answers "Is my PC OK?", one page per
topic and a search box. The classic SIV-style windows are still there, one click away.

### Added
- **A new main window: easier to find your way, nothing taken away.** One window with a sidebar of
  pages: **Overview**, Processor, Memory, Motherboard & BIOS, Graphics & audio, Storage, Network,
  Sensors, USB & PCI devices, Operating system, Benchmarks & stress, and Tools. It follows the
  desktop's light or dark theme.
  - **Overview** answers "Is my PC OK?" with a status light per check: CPU and graphics
    temperature, drive health (SMART) and drive temperature, hardware errors (machine checks, ECC
    memory errors, faulty memory pages), free space on the system disk, memory in use, sensor alarm
    flags, and CPU throttling on CPUs that count it. Each line says what it means in plain words;
    hover over it for the limits, press **Details** for the readings behind it. Below are cards
    for the processor, graphics, memory, storage, operating system and motherboard with the
    numbers people look for, each with a button to its page.
  - **Each page** starts with a short explanation and the key facts as tiles, then the same panels
    as before as tabs, with the same text, colours and live updates. Every tab has Refresh, Copy,
    Guide (F1), a Live switch where the item updates by itself, and **Open in window** for the
    classic panel. **All N items** lists every item of the page, the expert ones too, and opens
    them as extra tabs (Processor also has each CPU and its caches).
  - **Search** (Ctrl+F) in the title bar: type a name such as "temperature", "SMART" or "BIOS"
    and pick an item from the list; Enter finds the text on the current tab (F3 / Shift+F3 for the
    next / previous match). Item ids work too, with an argument: `processor:3`, `volumes:/`.
  - **Menu**: Save Report, Save All Items, Copy This Tab, Options, Run as root, Find in System
    Report, Device ID Lookup, Classic View, the Classic Menu (every item and tool, as before), User
    Guide, About, Quit.
  - Keys: Alt+1 ... Alt+0, Alt+- and Alt+= jump to a page, F5 reads the page again, Ctrl+W closes
    an extra tab, Ctrl+Shift+F opens Find in System Report. Every button has a plain-English
    tooltip and an underlined Alt key.
- **Classic view** keeps the SIV-style windows exactly as they were: **Menu -> Classic View**, the
  **Classic view** button under the sidebar, `srs-gui --gui-classic`, and the menu entry's
  **Classic View** action. **Options -> Start in classic view** makes it the default (saved as
  `Classic View=1` in `SRSDEF.ini`); `--gui-new` opens the new window anyway.
- **"Is my PC OK?" uses each sensor's own temperature limits**: the CPU's maximum (Intel's own
  report, or AMD's specification for desktop Ryzen models), the graphics card's critical
  hotspot temperature, and each drive's own warning temperature. General limits only where none
  is known.
- **AppImage for any distribution, can update itself**: `srs-sysinfo-2.0.0-x86_64.AppImage` is one
  file with everything inside; make it executable and run it, nothing is installed. It runs on
  distributions with glibc 2.35 or newer (built on Ubuntu 22.04). AppImageUpdate fetches only the
  changed parts of a new release. With arguments it is the command line (`--version`, `find ...`,
  `srs-sysreport`). **Run as root** works from it: the helper script is copied to a private
  folder first, because the administrator account cannot look inside a running AppImage. The
  boot-time refresh needs the distribution package. The release workflow builds it, starts it in
  fresh Debian 12 and Fedora 44 containers, and attaches it with its `.zsync` file.

### Changed
- **About SIV** is now called **About SRS** (ID still `about`).
- **About** now starts with who made SRS, its licence and its home page: "Created by Eugene
  Flanagin", "Licensed under GPL-2.0-or-later", https://github.com/eugenesflanagin-spec/srs-sysinfo.
- The **Windows (OS) panel** is now called **General Info**, in the new window, the classic menu and
  reports. Its ID is still `windows`, so `--gui-open=windows`, `-save` reports and saved links keep working.
- Without a `Theme=` setting the new window follows the desktop's light / dark setting; the classic
  view still starts light. A saved Theme is used as before.
- In the new window the panel text is 9 pt instead of 8 pt (the classic panels keep 8 pt).
- `--gui-open=ITEM`, the tray menu's Sensors / Processors and a double-clicked device ID open the
  item on its page in the new window, and as a panel in the classic view.
- The command line, `-save` reports and their format are unchanged.
- **User guide and Section Reference updated for the new window**: a new tour of the main window
  (section 6) with screenshots of the Overview (light and dark), the Processor and Sensors pages
  and the search box; every tool, troubleshooting row and FAQ answer says where to find it in the
  new window and in the classic view; each group of the Section Reference names its page.

## 1.1.4 - 2026-10-25

### Changed
- **"Redact identifiers" now also covers copied text.** With **Options -> Redact identifiers in saved
  reports and copied text** on, the Copy button and right-click Copy / Ctrl+C mask serial numbers,
  UUIDs, MAC addresses (vendor half kept), boot / machine IDs and the host name, the same way Save
  Report does. Before, only saved reports were masked. The panels still show everything.

## 1.1.3 - 2026-10-25

### Changed
- **User guide: example screenshots and example values use a generic computer name (MYPC).**
  Seven screenshots (main window, Machine, CPUs, PCI Bus, USB Bus, Sensor Status, CPU Benchmarks)
  and two "typical values" examples (Graphics, Linux OS) now show MYPC as the computer name.

## 1.1.2 - 2026-10-25

### Added
- **User guide: "Reading the CPU IPI Delay table - a worked example"** (section 9.2.2). A real
  16 x 16 result from one Ryzen 7 7800X3D (one CCD, 100,000 rounds per pair), step by step: row =
  from, column = to, the `-` diagonal; partner threads (CPU n and n+8) are the fastest pair in each
  row at 23-25 ns, other pairs 27-34 ns through the shared L3, the farthest pairs 33-34 ns; why
  one-CCD CPUs give an even table and two-CCD CPUs typically show a second block around 70-80 ns;
  what to use it for, and that Curve Optimizer / voltage changes do not change it. Linked from the
  CPU IPI Delay item, so Guide (F1) on the IPI Delay window leads there.

## 1.1.1 - 2026-10-25

### Fixed
- **CPU Burnin / CPU Stress: GPU Frequency "Rolling Average" always showed 0 MHz.** The GPU clock was
  never added to the rolling average; the other six rows were not affected.

### Added
- **Burn-in results are saved.** Each finished CPU Burnin or CPU Stress run (Pass, Fail or Stopped,
  also when the window is closed during a run) is saved to `~/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt`:
  the same text as the window's Copy button (status, sensor table, thread table). The status line
  names the file. `sysreport-search burn` saves its summary the same way and prints the path.
  One file per run, so runs can be compared (`diff`, `meld`).
- **User guide: "What hyperthreading (SMT) really does - a worked example"** (section 9.2.1). Real
  benchmark results from one Ryzen 7 7800X3D, step by step: the two threads of a core are equally
  fast, all-core runs score about 5 % lower because of boost, a second thread adds 66-80 %, mixed
  integer + floating-point work shares a core better than identical work, and why one core can score
  a little lower than the rest.

### Changed
- `--version` shows the project's home page.
- The generic Linux tarball is made from the Ubuntu 24.04 package, so it runs on glibc 2.38 and
  newer (1.1.0's needed glibc 2.42).

## 1.1.0 - 2026-10-25

### Added
- **A full user guide and section-by-section reference, also as a PDF.** The guide explains every
  window, option and command, and every one of the 545 items in plain words (what you see, normal
  and unusual values, where Linux gets it). Installed in `/usr/share/doc/srs-sysinfo/`:
  `SRS-User-Guide.pdf`, an HTML copy in `html/`, and the Markdown sources. New menu entry
  **SRS User Guide (PDF)**.
- **Guide links everywhere.** Every panel has a **Guide** button (and **F1**, and "Open guide for
  this item" in its right-click menu) that opens the guide at that item's section: in Okular,
  Evince or Papers at the right page, otherwise the HTML guide in your web browser. **Menu -> User
  Guide...** opens the start. Shift+F1 still opens the Help panel.
  - Command line: `sysreport-search guide ITEM` (`--print` shows the command instead of running it).
- **Redact identifiers in reports you share.** `sysreport-search -save ... --redact`, or **Menu ->
  Options -> Redact identifiers in saved reports** for Save Report / Save All Items. Serial
  numbers, UUIDs, WWNs, GPU and Thunderbolt unique IDs, boot and machine IDs and the host name
  become `XXXX` (same length, so columns stay lined up); MAC addresses keep their vendor half
  (`04:7c:16:XX:XX:XX`). The report header says `(identifiers redacted)`. Normal reports are
  unchanged and complete. IP addresses and Wi-Fi names are not masked.
- `--help` now lists every command: `-save`, `--list`, `guide`, `burn`, `bench`, `ipi`,
  `latency`, and srs-gui's `--gui-open` / `--gui-tray` / `SRS_OPEN`.

### Changed
- **No more notes written for the author's PC.** Several items printed sentences that were only
  true on the PC SRS was developed on. They now check your system:
  - GPU Fans names the fan-control program only if one is really running (LACT, CoolerControl,
    CoreCtrl, fancontrol), instead of always saying "owned by LACT".
  - GPU LEDs looks for LED devices the kernel exposes for your GPU, instead of naming one
    graphics card.
  - Thunderbolt lists the Thunderbolt / USB4 routers and domains the kernel found, and no longer
    names one motherboard's USB4 chip.
  - GPU I2C no longer says the SMU was hung "here".
  - Sensors: Super-I/O inputs are marked "probably not connected" when they read far above the
    board's own SYSTIN / CPUTIN temperatures, instead of from a list for one board model. A real
    probe on a temperature header is no longer greyed out.
  - Memory Latency labels blocks L1 / L2 / L3 / DRAM from your CPU's own cache sizes (they were
    fixed at 32 KB / 1 MB / 96 MB).
  - Benchmark modes `ec` / `ep` find efficiency cores on Intel hybrid CPUs, and `pc` / `pp` leave
    them out (they always said "not a hybrid processor"). The Processors page counts them too.
- `CHECKLIST.tsv` now matches the program: a new `sync_checklist.py` copies each item's root flag
  and data source from the code. DIMMs, Storage spaces, SIO debug, I/O GPIO and Fake MCHBAR no
  longer claim to need root.

### Fixed
- **SPD was empty on DDR5 PCs.** `decode-dimms` cannot read DDR5 SPD hubs and reports 0 DIMMs;
  SPD now shows the SMBIOS memory summary in that case.
- **Double-clicking a USB ID opened a PCI lookup.** USB is now recognised from the item, the
  line, `VID_xxxx PID_xxxx` pairs and HID names (`0003:046D:C52B.0001`); PCI slot addresses are
  no longer taken for IDs.
- AMD SMU / CPU SMU: the SMU firmware version was always `-` (it is in the driver's `version`
  file). Fake PM tables showed the binary table version and size as garbage. AMD PM Table now
  shows the table layout; AMD PM Table 0 keeps the values.
- Groups: with more than 256 groups the current user's groups were not found (showed `(-1)`).
- ACPI tables: the FACS table was read as if it had a standard header (revision 137, OEM `$X`);
  `acpi-tables:FACS` now lists its real fields.
- Device names: 8-character ACPI IDs were looked up as 3-letter PNP vendors (`AMDI0015` showed
  "Amdek", `ACPI000C` "Aspen Tech"); they now use ACPI vendor IDs, and unregistered PNP prefixes
  are shown as such.
- SIV setup listed only 4 of the 12 settings.
- RAID items counted a JMicron USB-NVMe enclosure as a RAID controller; SMART counted skipped
  USB drives as cached; `ntfs:<mountpoint>` was titled "NTFS" for btrfs; Volumes, Drive Geometry
  and Environment had no title line.
- Desktop PCs showed "Battery Present" / an empty "Battery %" because of a mouse or game
  controller battery; peripheral batteries no longer count.
- Network: adapters in state "unknown" without a link no longer count as up. DNS cache no longer
  calls dnsmasq a libvirt helper when `/etc/resolv.conf` uses it as the system cache. mDNS names
  (`\032`) and mount paths (`\040`) are decoded.
- CPU timer shows the real kernel tick rate (`CONFIG_HZ`) next to `USER_HZ`; Processors shows each
  CPU's NUMA node and a "Sub-ID" column header; family / model print as `0x` hex.
- Benchmarks: changing the seconds per measurement now takes effect in the same session; the GUI
  allows the same ranges as the command line (60 s per measurement, latency up to 4096 MB);
  `bench --seconds` error text matches the accepted range.
- `find --report DIR` with a missing folder names that folder; udev "priority" label no longer cut;
  "1 port" singular; file locks show full paths.

## 1.0.8 - 2026-10-24

### Added
- **Menu -> Options -> Refresh root data at boot.** Root-only panels (SMBIOS serials, DIMM SPD,
  SMART, ACPI tables, MSRs, full PCI config) are filled at every boot without a password prompt.
  - New systemd unit `srs-root@.service` (in `/usr/lib/systemd/system`). Enabled per user as
    `srs-root@<user>.service`, it runs the existing read-only `srs-root` collector once per boot
    as root, at Nice 19 and idle I/O priority, and hands `~/.cache/srs/root` to that user.
  - Ticking the option asks for your password once (pkexec) and collects straight away;
    unticking disables the unit. A cancelled prompt leaves the tick as it was.
  - SRS itself keeps running as your user; only the collector runs as root.
- `srs-root --user NAME` (root only) collects for that user; the boot unit uses it.

## 1.0.7 - 2026-10-24

### Fixed
- **No more flicker on live updates** (Sensors, the main window, clocks, CPU Burnin / Stress…).
  Every refresh used to clear the whole text view and rebuild it, so GTK re-laid out and repainted
  everything and the scroll position had to be put back afterwards.
  - Each refresh is now drawn into an off-screen copy that shares the window's styles.
  - Just before GTK paints, only the lines whose text changed are replaced (text and colours);
    unchanged lines are never touched, and an unchanged panel isn't redrawn at all.
  - The scroll position no longer jumps, since nothing above it is rebuilt.
  - Less work per refresh: with the Sensors panel open, SRS went from about 4% to 2% CPU.
  - One-off output (Find, Device ID Lookup, benchmark results) still draws directly.

### Added
- **Menu -> Options -> Update interval**: Default (each panel's own rate), 0.5 / 1 / 2 / 3 / 5 /
  10 seconds, or Paused (F5 refreshes by hand). Applies to every open window at once; saved as
  `Update Interval=` in SRSDEF.ini.

## 1.0.6 - 2026-10-16

### Fixed
- **Memory Latency: small blocks no longer show false spikes.** 1.0.5 timed each block size once,
  for about 2 ms at L1 sizes, so a single interrupt or clock change could make a block read
  several times too slow (e.g. 8 KB = 4.54 ns on a 7800X3D whose L1 is ~1 ns).
  - Each block size is now timed 5 times and the fastest pass is kept. Interruptions only ever
    make a pass slower, so the fastest pass is the true latency.
  - A ~200 ms warm-up runs first, so the CPU is at full clock before the first block.
  - Each block is walked once in full before timing, so the cache and TLB are filled for every
    size, not just the first 10,000 lines.
  - Result on a 7800X3D, 3 runs each: L1 4-32 KB 0.95-1.09 ns (was 1.02-1.27 with outliers);
    64 MB, which still fits in the 96 MB L3, 11.1-11.6 ns (was 13.8-19.2).
- **aarch64 build:** `burner.c` included `<errno.h>` and `<fcntl.h>` only on x86, so the
  GPU Load command code added in 1.0.5 failed to compile on aarch64.
- Help and error text now name `srs-sysreport` instead of the old `sysreport.sh`.

## 1.0.5 - 2026-10-15

### Added
- **CPU Burnin / Stress: GPU Load command diagnostics** - a wrong or misspelled command no longer
  fails silently.
  - Before starting, SRS checks the command's program exists (PATH or full path). If not, an
    error dialog names it and nothing is started.
  - New "GPU Load" status line while running: running (pid), finished (exit 0) after N s - the
    CPU run continues, failed (exit N), not found (exit 127), not executable (exit 126), killed by
    signal N, or stopped with the CPU load. Failures show in red.
  - The command's own output (stdout + stderr) is saved to `~/.cache/srs/gpu-load.log`, so its
    error messages are kept.

## 1.0.4 - 2026-10-15

### Added
- **Dark mode.** Menu -> Options -> Theme (also in the tray's SRS Menu):
  - *Light (SIV classic)* - default, unchanged SIV look.
  - *Dark* - dark panels, light text, SIV's blue / purple / teal / orange / green / red palette
    brightened for a dark background; dark buttons, inputs, menus (Adwaita dark) and graphs
    (Burnin / Stress history, Latency curve).
  - *Follow desktop* - uses the desktop colour scheme from xdg-desktop-portal
    (`org.freedesktop.appearance color-scheme`; KDE Plasma and GNOME set it) and switches live when
    the desktop scheme changes. Falls back to `GTK_THEME` / `~/.config/gtk-3.0/settings.ini`.
- Switching applies immediately to every open window; saved as `Theme=Light|Dark|System` in
  `~/.config/srs/SRSDEF.ini`. Find highlights keep dark text in dark mode so they stay readable.

### Changed
- srs-gui no longer forces `GTK_THEME=Adwaita:light`; the Theme option drives Adwaita light / dark
  for the SRS process itself (a dark `GTK_THEME` such as adw-gtk3-dark no longer half-themes it).

## 1.0.3 - 2026-10-15

### Added
- **System tray icon, like SIV's Icon Tray** (StatusNotifierItem via `libayatana-appindicator`,
  loaded at run time - optional; KDE Plasma, XFCE, GNOME with the AppIndicator extension).
  - Live tooltip: CPU temperature and load, GPU temperature and load (every 2 s).
  - Tray menu: Show SRS / Hide to Tray, Sensors, Processors, CPU Burnin, CPU Stress, Benchmark,
    Find, the full SRS Menu, Exit. Middle-click toggles show / hide.
- **Menu -> Options** (also in the tray's SRS Menu), saved in `~/.config/srs/SRSDEF.ini`:
  - System tray icon (default on)
  - Close button hides to tray (default off)
  - Minimize hides to tray (X11 / XWayland - native Wayland apps are not told when they are minimised)
  - Start hidden in tray
  - Start with the desktop - writes `~/.config/autostart/srs-gui.desktop` running `srs-gui --gui-tray`
  - Hide to Tray
- `srs-gui --gui-tray` starts hidden in the tray.
- Safety: SRS never hides its windows unless a tray icon actually exists, so it cannot get lost.

## 1.0.2 - 2026-10-15

### Changed
- Running as root (`sudo sysreport-search -save`) uses the invoking user's root-data cache
  (`SUDO_USER` / `PKEXEC_UID`), or collects one first with `srs-root` if none exists.
- `srs-root` skips SMART on USB-attached disks (set `SRS_SMART_USB=1` to include them) - SMART
  pass-through is meaningless on USB sticks and can upset flaky USB enclosures.

### Fixed
- SMBIOS structure count with dmidecode 3.6+ (it no longer prints the summary line).

## 1.0.1 - 2026-10-15

### Added
- Menu entries: **SRS CPU Burnin & Stress**, **SRS Benchmark**, **SRS Full System Report**, and
  jump-list actions on **SRS System Information** (Sensors, Processors, CPU Burnin, CPU Stress,
  Benchmark, Device ID Lookup, Find).
- `srs-gui --gui-open=ITEM[,ITEM...]` opens panels / tools at start.

### Fixed
- Clean builds under Arch's hardening flags (`_FORTIFY_SOURCE=3`, LTO): `realpath` buffers sized to
  `PATH_MAX`; uninitialised-pointer warnings.

## 1.0.0 - 2026-10-15

First release.
- All **538** SIV64X 5.87 report items (364 with Linux data, 136 "not present", 38 Windows-only
  with Linux equivalents) - see `CHECKLIST.tsv`.
- GTK3 GUI laid out like SIV: main window and button row, every panel's sub-buttons, Menu.
- SIV-format `-save` reports; device-ID lookup (Tree / Scan / Info); regex Find over system reports.
- CPU Burnin / CPU Stress, Dhrystone 2.1 / Whetstone benchmarks in SIV's modes, IPI delay and
  memory latency tools.
- `srs-root` helper for root-only data (dmidecode, SPD, SMART, ACPI tables, MSRs, PCI config space).
