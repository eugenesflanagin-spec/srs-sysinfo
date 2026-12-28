# SRS - Command-Line Reference

[Back to the User Guide](USER-GUIDE.md) - [Section Reference](SECTIONS/README.md) - [Glossary](GLOSSARY.md)

I wanted a Linux version of SIV (System Information Viewer) for myself, so I built one and set out to improve on it along the way. SRS is free and open source for the Linux and open-source community. (SRS is an independent project, not affiliated with SIV or its author.) SIV is the
work of Ray Hinchliffe, RH Software (rh-software.com).

---

## In plain words

SRS has four programs:

| Program | What it is |
|---|---|
| `srs-gui` | The window. **Given arguments, it behaves exactly like `sysreport-search`** (except arguments starting with `--g`, which are window options). |
| `sysreport-search` | The command line: text reports, device-ID lookup, report search, burn-in, benchmarks. Needs no desktop. |
| `srs-root` | The root helper that saves root-only data to `~/.cache/srs/root`. |
| `srs-sysreport` | Writes a full text report folder to `~/sysreports/`. |

So `srs-gui -save` and `sysreport-search -save` do the same thing.

> **Note:** `sysreport-search --help` lists every command, including `-save`, `--list`, `burn`, `cycle`, `co-search`, `memtest`,
> `bench`, `ipi`, `latency`, `pi`, `crypto`, `prime`, `cachemem`, `storage`, `os-latency`, `compute`, `work`, `net`, `gpu`, `gpu-burn`, `gpu-compare`, `gpu-tune` (also `burner`), `cpu` and `cpu-tune` (4.0), `cuda-toolkit`, `gpu-top` (also `big-top`), `ir`, `update-lists`, `explain`, `sensors`, `resets` (4.2.1) and `boot-check` (4.3).

> **zsh users:** quote anything with square brackets: `sysreport-search '-save=[cpuid]'`.
> Without quotes zsh treats `[...]` as a file pattern and says "no matches found".

> **In a virtual machine or a sandbox** every `-save` report says so right under its first line, for
> example `Running in a virtual machine (QEMU / KVM): some readings show the virtual hardware or
> nothing - see what is limited (item [hypervisor])`. `sysreport-search '-save=[hypervisor]'` prints
> the details. On a real PC with a normal install the line is not there. Inside a Flatpak or a snap,
> `burner apply`, `burner restore` and `burner search` change nothing (see `burner` below). See
> [User Guide 6.16](USER-GUIDE.md#616-in-a-virtual-machine-or-a-sandbox).

## Quick list

```
sysreport-search -h | --help
sysreport-search --version
sysreport-search --report-issue
sysreport-search --list
sysreport-search -save[=FILE] [--no-redact | --redact]
sysreport-search '-save=[item][item]...[=FILE]' [--no-redact | --redact]
sysreport-search guide [ITEM] [--print]
sysreport-search id VVVV[:DDDD[:SSSS:ssss]][:RR] [--bus pci|usb] [--mode tree|scan|info]
sysreport-search find PATTERN [--report DIR] [-i] [-F] [--max N] [--color auto|always|never]
sysreport-search devices [--bus pci|usb|all]
sysreport-search sensors --log FILE|- [--interval S] [--duration D] [--sensors PATTERN[,PATTERN...]] [--pm-table]   (4.2.1, read only)
sysreport-search sensors --columns [--sensors PATTERN[,PATTERN...]] [--pm-table]
sysreport-search burn [--threads N | --cpus 0,2,5] [--seconds S] [--mode same|swap] [--load NAME] [--limit C] [--accept-high-limit] [--cool S] [--cycles N] [--memory N [--memory-mb MB]] [--sync N] [--disk N [--disk-mb MB]] [--disk-dir DIR]
sysreport-search cycle [--preset quick|standard|overnight] [--minutes N] [--loads int,fp,avx2,avx512,sha,steps] [--threads one|both|cycle] [--cores 0,2,3] [--resume] [--skip-late-wait] [--no-redact] [--yes]
sysreport-search co-search [--cores 0,2,3] [--floor N] [--resume | --start-over] [--skip-late-wait] [--ignore-smu-tool] [--accept-current-co] [--yes]
sysreport-search co-search agree [--show | --withdraw]  |  co-search status  |  co-search --check-write CORE
sysreport-search memtest [--profile quick|light|standard|heavy|extreme|FILE] [--cycles N] [--time-pct P] [--workers N] [--memory-gb G | --per-worker-mb MB] [--headroom-mb MB] [--stop-on-error] [--no-lock] [--resume] [--skip-late-wait] [--no-redact] [--yes]
sysreport-search memtest --list-profiles | --import FILE.cfg --print | --discard-record [--yes]
sysreport-search bench ac|as|dd|dw|ec|ep|lc|lp|pc|pp [--seconds S] [--run-on all|ccd0|ccd1] [--yes]
sysreport-search ipi [--cpus N] [--rounds R] [--yes]
sysreport-search latency [--max MB] [--yes]
sysreport-search pi [--digits 128k|1m|..|32m|16ki|..|1mi|..|32mi|N] [--threads N] [--method chudnovsky|agm] [--save-digits FILE] [--yes]
sysreport-search crypto [--threads N] [--seconds S] [--all-threads-only] [--yes]
sysreport-search prime [--limit 1e8|1e9|1e10|1e11|N] [--threads N] [--yes]
sysreport-search storage --dir FOLDER [--size MB] [--seconds S] [--profile standard|light] [--allow-usb] [--yes]
sysreport-search storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]
sysreport-search cachemem [--threads N] [--seconds S] [--isa avx512|avx2|sse2] [--mem-mib M] [--only mem,l1,l2,l3] [--tests read,write,copy,latency] [--mib] [--mem-write auto|clzero|stream] [--run-on all|ccd0|ccd1] [--yes]
sysreport-search os-latency [--samples N] [--tick-seconds S] [--only syscall,switch,spawn,wake,timer,memory,files] [--yes]
sysreport-search compute [--threads N] [--seconds S] [--tests sgemm,dgemm,...] [--code auto|c|sse2|avx2|avx512] [--single | --all-threads-only] [--yes]
sysreport-search work [--threads N] [--seconds S] [--only compress,sort,hash,text,interp] [--libs zlib,zstd,lz4,xz] [--single | --all-threads-only] [--part-kib K] [--yes]
sysreport-search net [--local] [--internet] [--seconds S] [--streams N] [--samples N] [--max-mb MB] [-4|-6] [--server URL] [--hosts HOST[:PORT],...] [--yes] [--yes-internet]
sysreport-search gpu [--device N] [--seconds S] [--only fp32,fp16,fp16s,fp64,int32,read,write,copy,upload,download,latency] [--mem-mib M] [--list] [--yes]
sysreport-search gpu-burn [--seconds N] [--backend vulkan|hip|cuda|opencl|auto] [--device N|all | --pci ADDR] [--fp32|--fp64] [--load compute|vram] [--probe-reps N] [--limit C] [--accept-high-limit] [--pulse ON:OFF] [--list] [--yes] [--json] [--json-live] [--watch-kernel] [--allow-rocm-rdna4 | --skip-rocm-rdna4]
sysreport-search gpu-compare [--backends vulkan,hip,cuda,opencl] [--seconds S] [--device N] [--yes] [--matrix-large off|4096|8192|auto] [--allow-rocm-rdna4 | --skip-rocm-rdna4]
sysreport-search burner status [--json] [--pci ADDR | --all] [--wake]          (gpu-tune = burner)
sysreport-search burner plan [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W] [--memory-offset MHZ] [--clock-lock MIN:MAX | --clock-unlock] [--factory] [--override-lact] [--past-suggested-cap] [--above-factory-power] [--wake] [--json]
sysreport-search burner agree [--show | --withdraw]                               (3.0)
sysreport-search burner apply [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W] [--memory-offset MHZ] [--clock-lock MIN:MAX | --clock-unlock] [--override-lact] [--confirm WHAT=VALUE]... [--yes]
sysreport-search burner restore start|stock|lact [--pci ADDR] [--override-lact] [--confirm WHAT=VALUE]... [--yes]
sysreport-search burner events [--pci ADDR] [--json]                               (3.0)
sysreport-search burner curve [--pci ADDR] [--json]                                (3.0, NVIDIA, read only, untested)
sysreport-search burner search undervolt [--pci ADDR] [--start MV] [--step MV] [--to MV] [--seconds N] [--margin MV] [--final-check S] [--final-load S] [--final-pause S] [--pulse ON:OFF] [--backend B] [--limit C] [--override-lact] [--confirm to=MV] [--without-service-watch] [--plan] [--yes] [--events]   (3.0)
sysreport-search burner search overclock [--pci ADDR] [--start MHZ] [--step MHZ] [--to MHZ] [--margin MHZ] [--drop PCT] [--seconds N] [--final-check S] [--final-load S] [--final-pause S] [--backend B] [--limit C] [--override-lact] [--without-service-watch] [--plan] [--yes] [--events]   (3.0)
sysreport-search burner search efficiency [--pci ADDR] [--start W [--confirm start=W]] [--step W] [--to W] [--keep PCT] [--seconds N] [--final-check S] [--final-load S] [--final-pause S] [--backend B] [--limit C] [--override-lact] [--without-service-watch] [--plan] [--yes] [--events]   (3.0; --confirm start=W 3.1.0)
sysreport-search burner search vram [--pci ADDR] [--start MHZ] [--step MHZ] [--to MHZ] [--seconds N] [--final-check S] [--final-load S] [--final-pause S] [--backend vulkan] [--limit C] [--override-lact] [--without-service-watch] [--plan] [--yes] [--events]   (3.0)
sysreport-search burner search continue --confirm to=MHZ | --no                   (3.0)
sysreport-search burner search stop | forget-crash [undervolt|overclock|efficiency|vram] [--pci ADDR] [--yes]           (3.0)
sysreport-search burner history [--json]                                           (3.0)
sysreport-search burner fan [status] | curve T:S,... [--confirm fan=C] | zero-rpm on|off [--stop C] | auto  [--pci ADDR] [--yes]   (3.0, AMD)
sysreport-search burner live [--seconds N] [--interval-ms MS] [--csv FILE|-]  /  burner csv RUN [--out FILE]   (3.0, read only)
sysreport-search burner launch-options NAME                                       (3.0; only prints the text)
sysreport-search burner profile list | show NAME | save NAME ... | import-result RUN | apply NAME [...] | rename | tier | delete | save-for-lact NAME | import-tux-burner   (3.0)
sysreport-search burner startup status | on NAME [--yes] | off | run            (3.0; off by default)
sysreport-search burner expert [status | on | off] | clock-limits [--json] | power-details [--json] [--pci ADDR]   (3.0, read only)
sysreport-search burner vrm [--json]                                               (3.0, detection only; prints its warning first)
sysreport-search cuda-toolkit [--check|--install|--ask-again|--never-ask]
sysreport-search update-lists [--list] [--yes]
sysreport-search explain [--boot|--prev-boot|--since 24h|7d] [--kernel|--services] [--all] [--json]   (3.1, read only)
sysreport-search explain --line TEXT [--line TEXT ...] [--json] | --entries [--json] [--data DIR]
sysreport-search resets [--boots N]                                                (4.2.1, read only)
sysreport-search boot-check [--json] [--accept] [--keep KEY[,KEY...]] [--notify] [--no-redact]   (4.3, read only on the hardware)
sysreport-search cpu status [--json]                                                (4.0, read only)
sysreport-search cpu monitor [--once|--count N] [--interval S] [--json|--csv] [--pm-index LIST]   (4.0, read only)
sysreport-search cpu checks boost|stretch|vf|efficiency [--cores LIST] [--secs N] [--yes]   (4.0, a CPU load: asks first)
sysreport-search cpu mce [--follow]                                                (4.0, read only)
sysreport-search cpu-tune status | agree | set-co | set-limits | set-boost | profile ... | check-write ...   (4.0, CHANGES the CPU, live: asks first; exit 3 = safety stop or start values not confirmed back)
sysreport-search ir [--status|--list|--send REMOTE BUTTON|--send-code HEX|--learn [--save REMOTE BUTTON]|--probe|--reset|--export FILE|--import FILE] [--repeat N] [--dry-run] [--yes]
sysreport-search gpu-top|big-top [--list|--dump|--gpu-metrics|--drm-info|--pp-table|--process|--xdna|--smi|--tui] [-J] [--device N [--wake]] [--pc] [--interval MS] [-n COUNT]

srs-gui [--gui-open=WHAT[,WHAT...]] [--gui-tray | --tray] [--gui-classic | --gui-new]
srs-gui --power-recorder
srs-gui --boot-check-notify FILE                    (4.3, no window: Boot Check's login notification)
srs-root [--user NAME]
srs-root --acpi-eval METHOD [ARG...]
srs-root --ec-sys load|unload|status                (4.0, read only: the EC reader)
srs-root -h | --help
/usr/lib/srs/srs-burnerd --setup [--user NAME] [--accept-agreement=1] [--accept-cpu-agreement=V] | --remove [--user NAME]   (3.0; as root: pkexec)
/usr/lib/srs/srs-burnerd --set-limit voltage-floor=MV|sclk-ceiling=MHZ|allow-lact-override=0|1|cpu-co-floor=N|cpu-ppt-max=W|cpu-tdc-max=A|cpu-edc-max=A|cpu-tctl-max=C|NAME=default [--i-accept-the-risk]   (as root: pkexec)
/usr/lib/srs/srs-burnerd --agreement | --cpu-agreement | --cpu-agreement-version | --limits | --paths | --version | --help
srs-sysreport
```

---

## Information commands (safe, read-only)

### `--help`, `-h`

Prints the usage text: every command, `-save`, `--list`, `guide`, the load commands and the
`srs-gui` start options. Exit code 0.

```
usage: sysreport-search [-h] [--version] [--report-issue] {id,find,devices,-save,--list,burn,cycle,co-search,memtest,bench,ipi,latency,pi,crypto,prime,cachemem,storage,os-latency,compute,work,net,gpu,gpu-burn,gpu-compare,gpu-tune,cpu,cpu-tune,burner,cuda-toolkit,gpu-top,big-top,ir,update-lists,explain,sensors,resets,boot-check} ...

SIV-style search for the native system report (srs-sysreport).

  --report-issue
        how to report a problem: the GitHub issue-form address and what the form asks for
        (prints only; SRS opens nothing and sends nothing)
  id VVVV[:DDDD[:SSSS:ssss]][:RR] [--bus pci|usb] [--mode tree|scan|info]
        hierarchical device-ID lookup, most specific key first
  find PATTERN [--report DIR] [-i] [-F] [--max N] [--color auto|always|never]
        regex search across a report's sections with highlighted matches
  devices [--bus pci|usb|all]
        resolve every local PCI/USB device

System information items (SIV syntax; quote the argument in zsh/fish, [..] is a glob):
  -save[=[item][item:arg]...][=FILE|STDOUT] [--no-redact | --redact]
        render items as text (no items = SIV's default set, [all] = every item)
        identifiers are masked by default (serial numbers, UUIDs, MAC addresses with the
        vendor prefix kept, boot/machine IDs, the host name); --no-redact keeps them
  --list
        every item: id, category, bucket (linux/absent/windows-only), group, title
  guide [ITEM] [--print]
        open the user guide at ITEM's section (PDF viewer, else the HTML guide);
        --print only shows the section and the command that would run

Benchmarks and Stress (load the CPU, the drive, the network or the GPU; run only when you ask):
  burn [--threads N | --cpus 0,2,5] [--seconds S] [--mode same|swap] [--load whetstone|matmul|sha256|sqrt] [--limit C]
       [--accept-high-limit] [--cool S] [--cycles N] [--memory N [--memory-mb MB]] [--sync N] [--disk N [--disk-mb MB]] [--disk-dir DIR]
        CPU burn-in with a temperature limit (default 10 s, limit 90 C); optional memory, sync and disk-write loads
  cycle [--preset quick|standard|overnight] [--minutes N] [--loads int,fp,avx2,avx512,sha,steps] [--threads one|both|cycle]
        [--cores 0,2,3] [--resume] [--skip-late-wait] [--no-redact] [--yes]
        Core Cycler: tests one physical core at a time under checked loads (the rest of the CPU idles) and says which
        core is not stable at its Curve Optimizer setting; Ctrl+C stops it; --resume continues a run a crash cut short;
        identifiers are hidden in its report and saved summary unless --no-redact
  co-search [--cores 0,2,3] [--floor N] [--resume | --start-over] [--skip-late-wait] [--ignore-smu-tool]
            [--accept-current-co] [--yes]  |  co-search agree [--show | --withdraw]  |  co-search status
            |  co-search --check-write CORE
        CO Search: finds, core by core, how far each Curve Optimizer value can go down and still pass the checked
        loads, through SRS's service (srs-burnerd); every value is put back when it ends. Needs the CPU agreement
        (co-search agree). Ctrl+C stops it; --resume continues after a crash or a Stop; exit 3 = a safety stop or start values not confirmed back
  memtest [--profile quick|light|standard|heavy|extreme|FILE] [--cycles N] [--time-pct P] [--workers N] [--memory-gb G | --per-worker-mb MB]
          [--headroom-mb MB] [--stop-on-error] [--no-lock] [--resume] [--skip-late-wait] [--no-redact] [--yes]  |  --list-profiles
          |  --import FILE.cfg --print  |  --discard-record [--yes]
        Memory Test: tests the RAM with software test patterns; Ctrl+C stops it; --resume continues a run a crash cut short;
        exit 0 green, 1 errors found, 3 less certain, 130 stopped, 2 not started
  bench {ac,as,dd,dw,ec,ep,lc,lp,pc,pp} [--seconds S] [--run-on all|ccd0|ccd1] [--yes]
        Dhrystone / Whetstone in a SIV benchmark mode (S = 0.1..60 s per measurement);
        --run-on: the whole CPU (default) or one CCD of an AMD CPU with two CCDs; asks first, --yes starts at once
  ipi [--cpus N] [--rounds R] [--yes]
        core-to-core (cache-line ping-pong) latency matrix; asks first, --yes starts at once
  latency [--max MB] [--yes]
        memory latency by block size on 4 KiB and on 2 MiB pages, up to MB (1..4096, default 256);
        asks first, --yes starts at once
  pi [--digits 128k|1m|..|32m|16ki|..|1mi|..|32mi|N] [--threads N] [--method chudnovsky|agm] [--save-digits FILE]
     [--yes]
        SRS Pi: pi to N decimal places (default 1m, 1 thread), every digit checked;
        ki / mi = SuperPi sizes (powers of two): 1mi = 1,048,576 digits, 32mi = 33,554,432;
        asks first (with the time and the memory it needs), --yes starts at once
  crypto [--threads N] [--seconds S] [--all-threads-only] [--yes]
        AES-128 and SHA-256 speed, plain C and with AES-NI / SHA-NI (default all threads, 1 s);
        --all-threads-only skips the 1-thread pass (the GUI's All Cores; about half the time);
        asks first, --yes starts at once
  cachemem [--threads N] [--seconds S] [--isa avx512|avx2|sse2] [--mem-mib M] [--only mem,l1,l2,l3]
           [--tests read,write,copy,latency] [--mib] [--mem-write auto|clzero|stream] [--run-on all|ccd0|ccd1] [--yes]
        Cache & Memory Benchmark: Read / Write / Copy and Latency of the RAM and L1-L3 (all threads,
        ~20 s; --run-on: the whole CPU or one CCD of a two-CCD AMD CPU; asks first, --yes starts at once)
  storage --dir FOLDER [--size MB] [--seconds S] [--profile standard|light] [--allow-usb] [--yes]
  storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]
        read / write speed of the drive holding FOLDER, on a temporary test file (default 1024 MB,
        5 s per test); never touches existing files; asks first, --yes starts at once
        --slc: SLC cache size - one long write until the speed drops (tens of GB; keeps 5 % (20-50 GB)
        free; at most 512 GB, or N GB with --slc-max-gb 4..512)
  os-latency [--samples N] [--tick-seconds S] [--only syscall,switch,spawn,wake,timer,memory,files] [--yes]
        how quickly the OS answers: system calls, context switches, thread / process start, wake-ups,
        timer lateness (with the CPU scheduler in use), page faults, file create / stat / unlink
        (default 20000 samples, 3 s tick test; ~6 s on one or two CPUs; asks first, --yes starts at once)
  compute [--threads N] [--seconds S] [--tests sgemm,dgemm,fma-sp,fma-dp,fft-sp,fft-dp,nbody,mandelbrot,raytrace]
          [--code auto|c|sse2|avx2|avx512] [--single | --all-threads-only] [--yes]
        CPU Compute: matrix multiply, peak multiply-add, FFT, N-body, Mandelbrot, ray tracer in GFLOPS /
        Mpixels/s, 1 thread and N threads (default all), every answer checked; ~10 s, all threads 100%
        busy (--single: one thread; --all-threads-only: N threads only, as All Cores); asks first,
        --yes starts at once
  work [--threads N] [--seconds S] [--only compress,sort,hash,text,interp] [--libs zlib,zstd,lz4,xz]
       [--single | --all-threads-only] [--part-kib K] [--yes]
        Everyday work: compression (system zlib / zstd / lz4 / xz), sorting, checksums, text processing
        and a bytecode interpreter, 1 thread and N threads (default all; --all-threads-only: N threads
        only, as All Cores), every result checked;
        generated data only; asks first, --yes starts at once
  net [--local] [--internet] [--seconds S] [--streams N] [--samples N] [--max-mb MB] [-4|-6]
      [--server URL] [--hosts HOST[:PORT],...] [--yes] [--yes-internet]
        Network: loopback TCP / UDP speed and round trip (default; nothing leaves the computer);
        --internet adds DNS, connect, HTTPS, download and upload tests against speed.cloudflare.com
        (up to ~1000 MB of data). Asks first; --yes answers the loopback question, the internet test
        asks separately and only --yes-internet skips that question
  gpu [--device N] [--seconds S] [--only fp32,fp16,fp16s,fp64,int32,read,write,copy,upload,download,latency]
      [--mem-mib M] [--list] [--yes]
        GPU compute (Vulkan): FP32 / FP16 (packed pairs and one at a time) / FP64 / INT32 multiply-add
        (GFLOPS / GIOPS), video memory read / write / copy and upload / download (GB/s), dispatch
        latency (us), every result checked;
        ~18 s at full GPU load; Vulkan is loaded at run time; asks first, --yes starts at once
  gpu-burn [--seconds N] [--backend vulkan|hip|cuda|opencl|auto] [--device N|all | --pci ADDR] [--fp32|--fp64]
           [--load compute|vram] [--probe-reps N] [--limit C] [--accept-high-limit] [--pulse ON:OFF] [--list] [--yes]
           [--json] [--json-live] [--watch-kernel] [--allow-rocm-rdna4 | --skip-rocm-rdna4]
        GPU Burnin: repeated matrix multiplications at full GPU load, compute errors counted
        (0 = PASS), live temperature / power / clock; stops at the temperature limit (default
        100 C), on a driver error or a GPU that stops answering; never changes clocks, voltages
        or fans (default 60 s); asks first, --yes starts at once. --json / --json-live: the result
        as JSON for programs, with exit codes 0 PASS, 10 stopped, 11 FAIL, 12 could not start, 13 ended
        early, 14 GPU reset in the kernel log, 15 temperature limit or a temperature sensor that stopped
        answering. --watch-kernel: a GPU reset or ring timeout in the kernel log during the run fails it,
        also when it hit another program
        --load vram: VRAM pattern (checked) - most of the free video memory filled with changing
        patterns and read back, every value compared (it stops at the first wrong value: FAIL), then
        a bandwidth probe (the median of timed runs of copies); Vulkan only
  gpu-compare [--backends vulkan,hip,cuda,opencl] [--seconds S] [--device N] [--yes]
              [--matrix-large off|4096|8192|auto] [--allow-rocm-rdna4 | --skip-rocm-rdna4]
        GPU Compute comparison: the same tests (matrix multiply with the own kernel and the vendor
        library, and FP16 on the matrix units (vendor library; on Vulkan SRS's own kernel), multiply-add,
        copy, upload / download, launch time) through every installed back end on the same GPU, side by
        side: fastest marked, % of Vulkan; asks first, --yes starts at once. --matrix-large
        4096|8192|auto adds the FP32 / FP16 matrix rows at that size after the 1024 ones (default
        off).
        ROCm (HIP and OpenCL) on an RDNA4 card has hung the GPU: without one of the two flags the run is
        refused (exit 2) as soon as ROCm would run on such a card, and nothing is opened on it (the
        earlier names --allow-rocm-opencl-rdna4 / --skip-rocm-opencl-rdna4 still work)
  burner status [--json] [--pci ADDR | --all] [--wake]      (gpu-tune status is the same command)
        SRS Burner (GPU Tuning), read-only: what the graphics card is set to right now (voltage offset, clock
        offset, memory clock, power limit), the driver's ranges, the limits and state of SRS's GPU service
        (srs-burnerd), LACT's state and saved values, and "Modified from stock". It only reads
  burner agree [--show | --withdraw]
        the one-time GPU tuning agreement (at your own risk: damage, warranty, your responsibility); type
        I ACCEPT on a terminal. Until then SRS offers no tuning control
  burner apply [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W]
               [--memory-offset MHZ] [--clock-lock MIN:MAX | --clock-unlock] [--override-lact] [--confirm WHAT=VALUE]... [--yes]
        try a setting through SRS's GPU service (srs-burnerd): a warning for every change, the typed number
        past a rated limit (power above factory, clock above +500 MHz), then one request to the service.
        NVIDIA (UNTESTED on real cards): core and memory clock offsets, a power limit at or below factory, a clock lock
  burner curve [--pci ADDR] [--json]
        an NVIDIA card's voltage / clock curve, as SRS's GPU service reads it; read only (UNTESTED on real cards)
  burner restore start|stock|lact [--pci ADDR] [--override-lact] [--confirm WHAT=VALUE]... [--yes]
        go back to how it was / to factory settings / to LACT's settings (LACT's own command, as you)
  burner plan [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W] [--factory]
              [--memory-offset MHZ] [--clock-lock MIN:MAX | --clock-unlock]
              [--override-lact] [--past-suggested-cap] [--above-factory-power] [--wake] [--json]
        what SRS's GPU service would write for these values, in its own order and by its own checks
        (driver range, undervolt floor, clock ceiling, factory power limit, LACT); changes nothing
  burner events [--pci ADDR] [--json]
        the GPU resets SRS's GPU service has seen since it started (the kernel's device events), and how
        long changes still wait after one (15 s); only reads
  burner search undervolt [--pci ADDR] [--start MV] [--step MV] [--to MV] [--seconds N] [--margin MV]
                          [--final-check S] [--pulse ON:OFF] [--backend B] [--plan] [--yes] [--events]
                          | search stop | forget-crash
        Find a safe undervolt: the voltage offset step by step through SRS's GPU service, GPU Burnin at every
        step, stop at the first failure, suggestion = deepest pass + 20 mV margin (never past -110 mV, or past a
        floor the administrator moved deeper), final
        check, the card ends on its start values. CAN CRASH THE PC OR THE DRIVER: save your work first
  burner search overclock [--start MHZ] [--step MHZ] [--to MHZ] [--margin MHZ] [--drop PCT] [...]
        Find a safe overclock: the core clock offset up in 25 MHz steps, ONLY the clock (never the power limit,
        never the voltage); ends at the first failure or when a step is slower than the one before; PAUSES at
        the suggested cap (+500 MHz) until its last value is typed then (search continue). CAN CRASH THE PC
  burner search efficiency [--start W] [--step W] [--to W] [--keep PCT] [...]
        Find best efficiency: a table of LOWER power limits (never above the limit now or the factory limit),
        the best work per watt that keeps 90 % of the speed; SRS never suggests more power
  burner search vram [--start MHZ] [--step MHZ] [--to MHZ] [...]
        Find best VRAM speed: the highest memory clock up in 25 MHz steps (1 % of the start above 2500 MHz),
        ONLY the memory clock; GPU Burnin's checked VRAM pattern load and a bandwidth probe at every step;
        ends at the first wrong value or when the bandwidth stops rising; suggestion = one step below the
        best bandwidth. CAN CRASH THE PC
  burner search continue --confirm to=MHZ | --no
        answer the pause of a running overclock search
  burner history [--json]
        the searches that ran, newest first; only reads
  burner fan [status] | curve T:S,... [--confirm fan=C] | zero-rpm on|off [--stop C] | auto  [--yes]
        the card's OverDrive fan curve and zero RPM, through SRS's GPU service: every point at least 15 %,
        full speed at 85 C or lower; never while LACT or CoolerControl runs or is set to start; never pwm1
  burner live [--seconds N] [--interval-ms MS] [--csv FILE|-]   /   burner csv RUN [--out FILE]
        the live values and what limits the card (power, current, temperature); a search's steps as CSV;
        only read
  burner launch-options NAME
        prints the launch line for a game (burner profile apply NAME --until-exit --yes -- %command%);
        never edits Steam's or a launcher's files
  burner profile list | show NAME | save NAME ... | import-result RUN | apply NAME [...] | rename | tier | delete
                 | save-for-lact NAME | import-tux-burner        (burner profile --help names every option)
        named sets of values for one card; only apply changes the card (the same warnings as burner apply;
        --until-exit -- COMMAND holds it while a game runs)
  burner startup status | on NAME [--yes] | off | run
        the start-up profile: ONE checked profile SRS's GPU service applies again after each start of the PC
        (after you log in); off by default. burner startup off turns it off
  burner expert [status | on | off]   /   burner expert clock-limits [--json]
  burner expert power-details [--json] [--pci ADDR]
        the expert GPU pages, read only (off until "burner expert on": the agreement again, I ACCEPT): the
        exact clock floor / ceiling of a patched kernel, the driver's power details
  burner vrm [--json]
        Power stages (VRM), detection only: prints a large warning FIRST, every time; never sends anything to
        the regulator chips (no I2C, no SMBus, no module load)
  cuda-toolkit [--check|--install|--ask-again|--never-ask]
        the optional NVIDIA CUDA toolkit (its runtime compiler, NVRTC): whether it is installed, what it
        is for, the install command for this distribution; --install runs that command after you type
        yes (needs a terminal; warns and asks twice when ZLUDA is in use; not offered without an NVIDIA card). SRS's CUDA tests are built
        in, so it is optional. --ask-again / --never-ask: whether the GUI may ask about it
  gpu-top [--list|--dump|--gpu-metrics|--drm-info|--pp-table|--process|--xdna|--smi|--tui] [-J] [--device N [--wake]]
          [--pc] [--interval MS] [-n COUNT]       (big-top is the same command)
        The Big Top's GPU part: activity, GRBM blocks, VRAM, sensors, gpu_metrics and processes of every GPU (AMD like
        amdgpu_top; NVIDIA through NVML); read-only, changes nothing
  ir [--status|--list|--send REMOTE BUTTON [--repeat N]|--send-code HEX [--nec]|--learn [--save REMOTE BUTTON]|
     --probe|--reset|--export FILE|--import FILE [--replace]] [--dry-run] [--yes]
        IR Blaster: ELK Smart / OCRUSTAR USB infrared dongles - learn and send remote-control codes, kept in IR
        Remote's remotes.json (shared with that app); --send and --learn ask first, --yes starts at once
  explain [--boot|--prev-boot|--since 24h|7d] [--kernel|--services] [--all] [--json]
  explain --line TEXT [--line TEXT ...] [--json]      (--line - reads lines from standard input)
        Problems and errors: the PC's warnings and errors from the kernel log and the journal, repeats
        grouped, each explained in plain words or marked unknown; --line explains one line from any PC;
        --entries lists the explanations. Read only; identifiers removed unless --no-redact
  resets [--boots N]
        Reset history (why did my PC restart?): the last N start-ups (default 20, at most 100) from the systemd
        journal - when each started and ended, how it ended (a clean restart, power off or shutdown, or a log
        that just stops), the AMD chipset's reset reason the next start-up logged, machine checks and pstore
        records. Read only. Exit codes: 0 shown; 1 the journal's list of start-ups could not be read; 2 usage
  boot-check [--json] [--accept] [--keep KEY[,KEY...]] [--notify] [--no-redact]
        Boot Check: what changed since your good settings (CO, PBO, FCLK, EXPO, memory speed and timings, BIOS, GPU
        tuning) and since the previous start-up, and how the last start-up ended. --accept marks this start-up's
        settings as good; --keep keeps just those changes; --notify is the login step (one desktop notification
        through srs-gui). Read only on the hardware. Exit codes: 0 nothing to report; 1 changes or an ending worth
        reporting; 2 error or usage; 3 --notify could not show its notification (the text is printed)
  cpu status [--json]
  cpu monitor [--once | --count N] [--interval S] [--json | --csv] [--pm-index LIST]
  cpu checks boost|stretch|vf|efficiency [--cores LIST] [--secs N] [--yes]
  cpu mce [--follow]
        CPU views. status: what can be read on this PC and why not (driver, PM table fields, the CO read, SRS's GPU
        service and its CPU abilities, MSR CPUs, ec_sys, the machine-check log); reads no hardware. monitor: the CPU
        Monitor's sample every second (never faster: the PM table is read at most once a second) until Ctrl+C; --pm-index
        adds raw PM table floats, labelled raw, not interpreted. checks: CPU loads that watch what the CPU does under
        them; asks first, --yes starts at once; another SRS load refuses it (exit 3); Ctrl+C stops it; the table is
        saved to ~/.cache/srs/cpu-check-*.txt. mce: the kernel log's machine-check reports since boot, counted per core,
        bank and kind in plain words (a wrapped log: its older lines from the systemd journal); a log this user cannot
        read, lost lines or a wrapped log the journal cannot fill are reported as such, never shown as no errors; --follow keeps
        reading and prints each new report.
        Exit codes: 0 done, nothing found; 1 a check found something or mce saw errors; 2 usage; 3 not possible here,
        refused by the load gate, or not read completely; 130 a check was interrupted
  sensors --log FILE|- [--interval S] [--duration D] [--sensors PATTERN[,PATTERN...]] [--pm-table]  |  sensors --columns
        Sensor log: the Sensors page's readings to a CSV file every S seconds (default 1, 0.5..60) until Ctrl+C or for D
        (10m, 2h); a "run" column names the SRS test running at each row; FILE.summary.txt gets min / average / max per
        column when it ends. Each row is on the disk at once (survives a crash). Only reads; sensors --help says more
  update-lists [--list] [--yes]
        download fresh pci.ids, usb.ids and pnp.ids from their official sources into
        ~/.local/share/srs/lists (no root); SRS then uses the newer of these and the system's copies.
        Each download is checked first; a failed one leaves the copy in use. --list shows the copies in
        use and their versions; asks first, --yes downloads at once
  prime [--limit 1e8|1e9|1e10|1e11|N] [--threads N] [--yes]
        count the primes up to the limit, checked against the known count (default 1e9, all threads);
        asks first, --yes starts at once

srs-gui only: --gui-open=ITEM[,ITEM|stressburn|burnin|stress|bench|ipi|latency|pi|crypto|prime|cachemem|storagebench|oslatency|compute|work|netbench|gpubench|gpuburn|gpucompare|gputune|gputune-vrm|cputune|cudatoolkit|loadterms|sensors|idlookup|find|explain]
        open those panels / tools at start (also SRS_OPEN=...), --gui-tray start in the tray
        --gui-classic start in the classic SIV-style main window, --gui-new in the new one
        --gui-open=power-cost the Power & Cost page; --power-recorder record its history with no window
```

`--gui-scan-empty` (not listed) is internal: the main window runs it in a child process to find the
items that have nothing to show on this PC, only on Options > Check now or Check daily; it never
runs the network items or Ping.

### `--version`

```
sysreport-search 4.3.3 (ELF x86-64, gcc 16.2.1 20261122, glibc (system C runtime))
Inspired by SIV64X (System Information Viewer) by Ray Hinchliffe, RH Software (rh-software.com),
built to improve on it; free for the Linux and open-source community.
Independent project, not affiliated with SIV or its author.
SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under the GNU General Public License v3.0 or later (GPL-3.0-or-later).
Home page: https://github.com/eugenesflanagin-spec/srs-sysinfo
```

The part in brackets describes how your copy was built.

### `--report-issue`

(4.2) How to report a problem: prints the address of SRS's GitHub report forms, your version line (the first line of
`--version`) and the command that saves a redacted report - the same as **Menu -> Report a Problem...** in the window
([User Guide 18.1](USER-GUIDE.md#181-reporting-a-problem-42)). It only prints: it opens no browser and sends nothing.
Exit code 0; any other argument after it is a usage error (exit 2).

```
Report a problem with SRS: open this page in your web browser and choose a form (a bug, a wrong
hardware value, or an explanation for a log line). Sending it needs a free GitHub account.

  https://github.com/eugenesflanagin-spec/srs-sysinfo/issues/new/choose

The form asks for your SRS version. Paste this line:

  sysreport-search 4.3.3 (ELF x86-64, gcc 16.2.1 20261122, glibc (system C runtime))

And, if you can, a saved report. By default it hides
serial numbers, MAC addresses and your PC's name:

  sysreport-search -save=srs-report.txt

For a wrong hardware value, every item: sysreport-search '-save=[all]' --redact > srs-report.txt
In the window: Menu -> Save Report..., with Menu -> Options -> Redact on (the default).
IP addresses, Wi-Fi names and folder paths (which can hold your user name) are not
hidden: check the file before you post it.

SRS sends nothing itself: only what you type or paste into the form leaves this PC.
```

### `--list`

Lists every item SRS knows (573 lines), one per line:

```
about                tuning    linux         siv      About SRS
acpi-buses           hardware  linux         machine  ACPI PCI root buses
acpi-ipf             hardware  absent        machine  ACPI IPF (Intel Platform Framework) methods
```

| Column | Meaning |
|---|---|
| 1 | Item id - use it in `-save=[id]` and `--gui-open=id` |
| 2 | Category (SIV's: hardware, tuning, ...) |
| 3 | Bucket: `linux` (real Linux data), `absent` (hardware most PCs lack), `windows-only` |
| 4 | Group (the Menu group: cpu, machine, sensors, storage, network, os, gpu, bus, tools, siv) |
| 5 | Title |

What each item shows: [Section Reference](SECTIONS/README.md).

### `-save` - text reports (SIV syntax)

| Form | What it does |
|---|---|
| `-save` | SIV's default set of items, to the screen. |
| `-save=FILE` | Default items, to FILE. |
| `-save=[id1][id2]` | Chosen items, to the screen. |
| `-save=[id1][id2]=FILE` | Chosen items, to FILE. |
| `-save=[all]` | Every item (about 52,000 lines and 12 seconds on the author's PC). Since 3.1 this includes `[problems]`, this start-up's warnings and errors with their explanations; redacted by default like the rest, and there also IP addresses and your user name. |
| `-save=...=STDOUT` | The file name `STDOUT` means the screen. |

- `-SAVE` works too (case does not matter), as in SIV.
- Some items take an argument after a colon, the same as the panel buttons:
  `[processor:4]` (CPU-4), `[cache:2]`, `[volumes:/]`, `[ntfs:/]`.
- 4.3: `[x3d]` (X3D V-Cache: the CCDs, the L3 of each, which has the 3D V-Cache, the cache preference switch) and
  `[irqmap]` (Where Interrupts Land: the 10 busiest device interrupts, the cores they may use and go to now, irqbalance);
  `[irqmap:all]` lists every device interrupt. `[cpu]` ends with amd-pstate's dynamic EPP and floor frequency lines
  when the kernel offers them. All read-only.
- An unknown id prints `No such item` for that item (the rest is saved; exit code 1).
- **Redacted by default (3.0).** A saved report masks identifiers, so it is safe to share as it is: serial
  numbers (board, system, chassis, DIMM, disk, NVMe, USB, monitor), UUIDs (file systems,
  partitions, the system UUID, the root file system in the kernel command line), MAC addresses
  (the vendor half is kept: `04:7c:16:XX:XX:XX`; 4.3: also in a network device named after its MAC address, `enx…`,
  `wlx…`, `wwx…`), WWNs, the GPU and Thunderbolt unique IDs, the
  boot and machine IDs, and the host name. Letters and digits become `X` and the length is kept, so
  columns stay aligned; the first line ends with `(identifiers redacted)` and the second line says
  what was removed and how to keep it. Published constants such as GPT partition-type GUIDs are left
  as they are. 4.3.2: also in the other forms these values are printed in (the host name in capitals or without its
  domain, an NTFS volume's short serial, smartctl's grouped WWN and EUI-64, LUKS / LVM / NVMe subsystem names,
  Bluetooth addresses with `_`, PCIe Device Serial Numbers). IP addresses, Wi-Fi network names and your login name are
  not masked.
- A report that cannot be written completely (no permission, a full disk) gives an error and exit 2 (4.3.2: also when
  the disk fills up while it is written).
- `--no-redact` (anywhere on the command line) keeps every identifier: the report is complete, as
  in SIV and as SRS saved it before 3.0. `--redact` still works (it is the default for `-save`; on
  other commands that print items it masks them too). Both at once: exit 2, nothing saved.
- Saving never starts the burner or a benchmark. Benchmark items print their last stored result.
- Root-only values come from `~/.cache/srs/root` (run `srs-root` first). Run as root
  (`sudo sysreport-search -save`) it uses the invoking user's cache, or collects one first.
- **NVMe power state (4.2.2).** `[stornvme]` and `[secnvme]` have a **Power state** row per drive, read through SRS's GPU
  service (`nvme_ps_read`, below), with the Power Usage page's text: `PS3, up to 0.05 W`, `PS4, up to 0.0050 W (sleeping)`,
  or `n/a (not live (resetting))` for a drive the service could not read. The watts are the drive's rating, not a
  measurement. The service is asked once per run (every drive and both items share one answer for 5 s) and waited for at
  most 1 s. It answers within 0.7 s whatever one drive does, so a slow or hung drive shows `n/a (still waiting for the
  drive's answer)` and the other drives keep their rows. With no answer (no service, an older one, not on its list of
  users, busy, none within 1 s) the rows are left out, as before 4.2.2,
  and nothing else changes (no error, exit code as before). There is no JSON output for report items.

Examples (all verified):

```
sysreport-search -save | less
sysreport-search '-save=[cpuid][cache]=cpu.txt'
srs-gui '-save=[sensors]'
sysreport-search '-save=[all]=full-report.txt'
sysreport-search '-save=[all]=for-forum.txt'               # identifiers masked (the default)
sysreport-search '-save=[all]=my-own-copy.txt' --no-redact   # everything, for yourself
```

Output starts with a header and then each item:

```
srs-gui - System Report Search V4.3.3 XXXX 2026-10-26 08:28:53  [[cpuid][cache]]  (identifiers redacted)
Identifiers removed for sharing: host name, serial numbers, MAC addresses (vendor half kept), UUIDs, boot and machine IDs. To keep them: add --no-redact to the -save command, or untick Menu > Options > Redact identifiers in the window.

[cpuid]  [hardware]
...
```

### `guide` - open the user guide at an item

```
sysreport-search guide [ITEM] [--print]
```

Opens this guide at ITEM's section (no ITEM: the start). With Okular, Evince or Papers as the
default PDF viewer the PDF opens at the section; with any other viewer the HTML copy of the guide
(`/usr/share/doc/srs-sysinfo/html/SRS-User-Guide.html`) opens in the web browser at the section.
`--print` only prints the section and the command that would run:

```
$ sysreport-search guide sensors --print
Item     sensors
Section  sections-sensors--sensor-status
Command  'okular' '/usr/share/doc/srs-sysinfo/SRS-User-Guide.pdf#sections-sensors--sensor-status'
```

Exit code 0, 1 when the guide is not installed, 2 for an unknown item. In `srs-gui` the same is
the **Guide** button on every panel, **F1** and the panel's right-click menu.

### `id` - device-ID lookup

Turns PCI or USB numbers into names, using hwdata's `pci.ids` / `usb.ids` (or systemd-hwdb).

| Argument / option | Meaning | Default |
|---|---|---|
| `VVVV` | Vendor ID (4 hex digits) | required |
| `:DDDD` | Device ID | |
| `:SSSS:ssss` | Subsystem vendor and subsystem device (the card maker's IDs) | |
| `:RR` | Revision (2 hex digits) | |
| `--bus pci\|usb` | Which list | `pci` |
| `--mode tree\|scan\|info` | `tree`: load the sorted list once, binary search (fast). `scan`: read the file line by line. `info`: ask systemd-hwdb, the system's device database. | `tree` |

Options can be written `--bus usb` or `--bus=usb`.

```
$ sysreport-search id 1002:7550
  < 1002:7550                Navi 48 [Radeon RX 9070/9070 XT/9070 GRE]
    1002                     Advanced Micro Devices, Inc. [AMD/ATI]
Vendor     Advanced Micro Devices, Inc. [AMD/ATI]
Stock      Navi 48 [Radeon RX 9070/9070 XT/9070 GRE]
Resolved   Navi 48 [Radeon RX 9070/9070 XT/9070 GRE]
tree mode: 42,228 records loaded in 9.4 ms, lookup 0.002 ms
```

- Each key tried is listed, most specific first; `<` marks the one that matched.
  `(no entry)` means that exact key is not in the list.
- **Vendor** - the maker. **Subsystem** - the card maker, when a subsystem ID is given and known
  (e.g. `1002:7550:1EAE:7550:C0` -> `XFX Limited`). **Stock** - the chip's plain name.
  **Resolved** - the most specific name found.

```
$ sysreport-search id 046d:c52b --bus usb
  < 046D:C52B                Unifying Receiver
    046D                     Logitech, Inc.
...
$ sysreport-search id 1002:7550 --mode info
Query      pci:v00001002d00007550
Vendor     Advanced Micro Devices, Inc. [AMD/ATI]
Resolved   Navi 48 [Radeon RX 9070/9070 XT/9070 GRE]
info mode (systemd-hwdb) in 5.00 ms
```

To find the IDs of your own devices: `sysreport-search devices`, or `lspci -nn` / `lsusb`.

### `devices` - every PCI and USB device, named

| Option | Meaning | Default |
|---|---|---|
| `--bus pci\|usb\|all` | Which buses | `all` |

```
$ sysreport-search devices --bus usb
[USB] 40 devices, 23,964 records (/usr/share/hwdata/usb.ids)
Slot           ID                         Matched              Vendor                       Resolved
1-2.4          0BDA:5411                  0BDA:5411            Realtek Semiconductor Corp.  RTS5411 Hub
1-2.4.5        0BDA:1100                  0BDA                 Realtek Semiconductor Corp.  Unknown Device
```

- **Slot** - where it is plugged in (PCI address, or USB bus-port path).
- **ID** - its full ID. **Matched** - the most specific key found in the list
  (`0BDA` alone means only the vendor is known). **Resolved** - the name, or "Unknown Device"
  when the list does not have it yet (update the `hwdata` package).

### `find` - search a full system report

Searches every section file (`*.txt`, `lshw.html`) of a folder made by `srs-sysreport`.

| Argument / option | Meaning | Default |
|---|---|---|
| `PATTERN` | A regular expression (Python-style), unless `-F` | required |
| `--report DIR` | Which report folder | the newest in `~/sysreports` |
| `-i`, `--ignore-case` | Ignore upper/lower case | off |
| `-F`, `--fixed` | Literal text, not a regular expression | off |
| `--max N` | Show at most N matches per section | 20 |
| `--color auto\|always\|never` | Highlight matches (auto = only on a terminal) | auto |

```
$ sysreport-search find 'RX 9070' --max 3 --color never
Searching /home/you/sysreports/sysreport-20261017-050453 for "RX 9070"

== devices.txt - 1 Match
     30: 0000:03:00.0   1002:7550:1EAE:8811:C0     1002:7550            Advanced Micro Devices, Inc. Navi 48 ...

== inxi.txt - 3 Matches
     59:   Device-1: Advanced Micro Devices [AMD/ATI] Navi 48 [Radeon RX 9070/9070
...
7 Matches in 4 of 16 sections
```

Numbers on the left are line numbers in that section file. When a section has more matches than
`--max`, a line says `... N more (raise --max)`.

### `sensors` - Sensor log: the sensors to a CSV file over time (4.2.1)

Writes the readings of the **Sensors** page to a CSV file (a plain table that a spreadsheet opens), one row every
second or at the interval you choose, until you press Ctrl+C or for a set time. Use it to see how temperatures,
fan speeds and power change during a game, a long test or an overnight run, or to find what the sensors said just
before the PC reset. It only reads; it changes nothing. The same log is on the Sensors tab of the window
(**Log to file...**).

| Argument / option | Meaning | Default |
|---|---|---|
| `--log FILE` | The CSV file (it is replaced if it is there). `-` writes the CSV to standard output and the summary to standard error | required (or `--columns`) |
| `--interval S` | Seconds between rows, 0.5 to 60 | 1 |
| `--duration D` | Stop after D: `90` or `90s` (seconds), `10m`, `2h`, `1h30m` | until Ctrl+C |
| `--sensors PATTERN[,PATTERN...]` | Only the columns whose name or key matches one of these shell-style patterns, upper/lower case ignored (`k10temp*,*fan*`). Repeatable | every sensor |
| `--pm-table` | Add the CPU's PM table values (needs the `ryzen_smu` driver; read at most once a second) | off |
| `--columns` | List the columns a log would have (name and unit, the value now, the key) and end | |

**What is in the file.** The first line names the columns: `time` (the date and time of the row, ISO-8601 with
milliseconds and the UTC offset, for example `2026-12-17T21:04:05.250-05:00`), `elapsed [s]` (seconds since the
first row), `run` (the SRS test running at that row, for example `CPU Benchmark` or `Stress & Burnin`; empty when
none), then one column per sensor with its unit in brackets (`k10temp Tctl [C]`, `nct6799 fan2 [RPM]`,
`amdgpu PPT [W]`). The sensors are every hwmon chip the Sensors page shows (temperatures, fans, voltages, power,
current, clocks, PWM %), the zenergy CPU watts (worked out from its energy counters the same careful way as the
Sensors page), and each AMD graphics card's busy %, memory busy % and VRAM used (MiB). When the card's firmware
reports its energy counter (see Power & Cost), a `cardN GPU energy counter power [W]` column is added too. The
counter's unit (2^-16 J per count) is documented by AMD only for its data-centre cards; on consumer Radeon cards
(such as the RX 9000 series) it is not, and in tests it did not match the board power. So the column has a number
only while the counter agrees by the same plausibility check Power & Cost uses: over the last 20 s in which the card
drew 5 W or more (time below 5 W does not count), the counter's energy within half and double of the driver's power
reading. The check runs all through the log: before the first agreement, and whenever a later 20 s do not agree, the
cells are empty (never a number from an unchecked counter). An interval in which the counter seems to have wrapped
around 32 bits gives a number only when it agrees with the driver's power reading (a counter that restarted just below
the wrap looks the same), and is never part of the check. The summary ends with a "GPU energy counters" part that
says whether it agreed, whether it agreed at first and then left the band, or why it is unverified.

- Numbers always use a dot as the decimal mark, whatever language the desktop uses; text with a comma or a quote
  is quoted the usual CSV way.
- A reading that is missing at a row is an **empty cell**, never 0: a sensor that went away, a card that is asleep,
  an energy counter that is still waiting for its second value, or a GPU energy counter that is not yet checked
  or does not agree (the summary says which) (a zenergy driver that makes a new value only every
  1 - 2 s leaves the first 2 - 3 seconds of its column empty; after that each row has its latest watts).
- The columns are fixed when the log starts. A sensor that appears later is not added.
- **Every row is written to the disk as soon as it is read**, so a log cut short by a crash or a hard reset keeps
  every row up to that moment.
- **Privacy:** no host name, user name, serial number or folder path is written, only sensor names (as the drivers
  give them) and their readings.

**The summary.** When the log ends (Ctrl+C, the duration, or a termination signal), SRS writes
`FILE.summary.txt` beside it: when it started and ended, how it ended, the test runs it saw, and for every column
the number of readings, the minimum, the average and the maximum, first for the whole log and then for each test run.
It also says when the file could not be forced to the disk (a pipe or a special file: the rows were handed to the
system only, so a hard reset can lose the last ones), and when something did not fit SRS's lists: sensors past 512
columns, readings past 1024 at a row, test runs past 32 (their rows still name them). Its numbers use a dot in every
language. `--duration` must be a finite time (`1e999` is refused).

```
$ sysreport-search sensors --log tdp-test.csv --duration 10m --sensors 'k10temp*,zenergy*socket*,amdgpu*'
Logging 9 sensors every 1 s to tdp-test.csv for 10:00. Ctrl+C stops it.
Logged 9 sensors, 600 rows over 9:59 (the duration was reached). Summary: tdp-test.csv.summary.txt

$ head -3 tdp-test.csv
time,elapsed [s],run,k10temp Tctl [C],k10temp Tccd1 [C],zenergy Esocket0 power [W],amdgpu edge [C],...
2026-12-17T21:04:05.250-05:00,0.000,,55.8,46.6,61.02,32.0,...
2026-12-17T21:04:06.250-05:00,1.000,,55.9,44.0,60.98,32.0,...
```

Exit codes: 0 done, 1 a row could not be written (the rows before it are in the file), 2 a usage mistake or the
log could not start (for example the folder cannot be written).

### `gpu-top` / `big-top` - The Big Top's GPU view

```
sysreport-search gpu-top [--list | --dump | --gpu-metrics | --drm-info | --pp-table | --process | --xdna |
                          --smi | --tui] [-J|--json] [--device N [--wake]] [--pc] [--interval MS] [-n COUNT]
sysreport-search big-top ...        (the same command, named after the window; 2.5)
```

**In plain words:** what each graphics card is doing right now, in a terminal: the GPU part of The
Big Top window (User Guide 6.13). It is a C reimplementation of amdgpu_top by Umio Yasuno for AMD
cards, with NVIDIA cards through NVML, and prints the same data in the same shapes (text and JSON).
**Read-only:** it never changes a clock, a voltage, a fan or a power limit. Needs no root.

Pick one view (at most one):

| Option | Shows |
|---|---|
| `--list` | The GPUs: number, name, PCI bus, vendor, device and revision ID, driver, device nodes, and "asleep (runtime suspended)" for a card that is asleep (listing never wakes it) |
| `--dump`, `-d` | Device info, in amdgpu_top's `-d` order: chip, type, family, ASIC, shader engines / arrays, compute units, render back ends, ROPs, peak fill rate, clocks and overclock maximum, peak FP32 / FP16, VRAM type / width / vendor / clock / peak bandwidth / Resizable BAR / ECC, VRAM / CPU-visible VRAM / GTT use, sensors (temperatures with critical / emergency limits, power, power cap, fan, PCIe links, FCLK / SOCCLK), power profiles, caches (with Infinity Cache), hardware IP, IP discovery, firmware, video caps, VBIOS, pp_feature_mask and the gpu_metrics version |
| `--gpu-metrics` | Every field of the driver's gpu_metrics table (versions 1.0-1.5, 2.0-2.4, 3.0). A field the card leaves all ones (not supported) is left out; `energy_accumulator` then says "not reported by the card's firmware (all ones)" (4.2.1), as Power & Cost does |
| `--drm-info` | Display connectors, their modes and properties (through libdrm; monitors are not probed again) |
| `--pp-table` | The PowerPlay table (Radeon RX 5000 / 6000 / 7000; other cards: "not available on this card") |
| `--process` | The processes using each GPU, with their VRAM and GTT |
| `--xdna` | The AMD XDNA NPU (Ryzen AI), from `/sys/class/accel` |
| `--smi` | A compact table, one block per GPU, after one interval (one sample; amdgpu_top's `--smi` is live - use `--tui` for that) |
| `--tui` | A live terminal view of every GPU; `q` or Ctrl+C quits |

With no view option it runs `--tui` on a terminal and `--smi` otherwise.

| Option | Meaning | Default |
|---|---|---|
| `-J`, `--json` | JSON in amdgpu_top's shapes. Alone (no view option) it prints one JSON sample per interval | off |
| `-n COUNT`, `--count COUNT` | How many JSON samples; `0` = until Ctrl+C | 0 |
| `--device N`, `-i N` | Only GPU N (the number from `--list`) | every GPU |
| `--wake` | With `--device N`: wake GPU N up and read it when it is asleep (runtime suspended) | off |
| `--pc` | Read the GRBM / GRBM2 performance counters for `--smi`, `--tui` and the `-J` stream. Off by default, as in the window: reading them can keep a card out of its power-saving states. The one-shot views never read them. `--no-pc` is still accepted and does nothing | off |
| `--interval MS`, `-s MS` | Sampling interval, 100-60000 ms, kept exactly (the counters are read in 10 ms steps) | 1000 |

`--tui` and `--json` do not go together. **Sleeping cards are not opened:** a card that is asleep
(runtime suspended, typically a laptop's second GPU) is skipped with "asleep (runtime suspended) - not
read", so the command never wakes it. `--device N` alone on a sleeping card exits with 2 and says to
add `--wake`; `--device N --wake` wakes it and reads it. An awake AMD card that no program uses is also
left free to fall asleep: values that would keep it awake are not read (the same rule as the window).
An awake NVIDIA card is read through NVML at every update while GPU Top watches it, which can keep it
from falling asleep; close GPU Top (or watch another card) to let it sleep.

```
$ sysreport-search gpu-top --list
$ sysreport-search gpu-top --smi
$ sysreport-search gpu-top --gpu-metrics --device 0
$ sysreport-search big-top -J -n 5 --interval 500
```

Libraries, each loaded at run time only when needed (none is needed to build SRS):
`libdrm_amdgpu.so.1` (AMD device info and GRBM), `libdrm.so.2` (`--drm-info`) and
`libnvidia-ml.so.1` (only for an NVIDIA card, PCI vendor 0x10de, bound to NVIDIA's `nvidia` driver - not for one on
`nouveau`, `vfio-pci` or no driver; never on an AMD-only PC). The card's UUID is not shown.

Exit code 0: printed; 1: no GPU found or a GPU could not be opened; 2: a bad option or value, two
views at once, `--tui` with `--json`, a `--device` that does not exist, or `--device N` on a sleeping
card without `--wake`.

### `burner` - SRS Burner (GPU Tuning)

```
sysreport-search burner status [--json] [--pci ADDR | --all] [--wake]
sysreport-search burner plan [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W]
                             [--factory] [--override-lact] [--past-suggested-cap] [--above-factory-power] [--wake] [--json]
sysreport-search burner agree [--show | --withdraw]
sysreport-search burner apply [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W]
                              [--override-lact] [--confirm WHAT=VALUE]... [--yes]
sysreport-search burner restore start|stock|lact [--pci ADDR] [--override-lact] [--confirm WHAT=VALUE]... [--yes]
sysreport-search burner events [--pci ADDR] [--json]
sysreport-search burner search undervolt [--pci ADDR] [--start MV] [--step MV] [--to MV] [--seconds N] [--margin MV]
                                         [--final-check S] [--final-load S] [--final-pause S] [--pulse ON:OFF] [--backend B]
                                         [--limit C] [--override-lact] [--confirm to=MV] [--without-service-watch]
                                         [--plan] [--yes] [--events]
sysreport-search burner search overclock [--pci ADDR] [--start MHZ] [--step MHZ] [--to MHZ] [--margin MHZ] [--drop PCT]
                                         [--seconds N] [--final-check S] [--final-load S] [--final-pause S] [--backend B]
                                         [--limit C] [--override-lact] [--without-service-watch] [--plan] [--yes] [--events]
sysreport-search burner search efficiency [--pci ADDR] [--start W [--confirm start=W]] [--step W] [--to W] [--keep PCT]
                                         [--seconds N] [--final-check S] [--final-load S] [--final-pause S] [--backend B]
                                         [--limit C] [--override-lact] [--without-service-watch] [--plan] [--yes] [--events]
sysreport-search burner search vram [--pci ADDR] [--start MHZ] [--step MHZ] [--to MHZ]
                                         [--seconds N] [--final-check S] [--final-load S] [--final-pause S] [--backend vulkan]
                                         [--limit C] [--override-lact] [--without-service-watch] [--plan] [--yes] [--events]
sysreport-search burner search continue --confirm to=MHZ | --no
sysreport-search burner search stop
sysreport-search burner search forget-crash [undervolt|overclock|efficiency|vram] [--pci ADDR] [--yes]
sysreport-search burner history [--json]
sysreport-search burner profile list [--json] | show NAME [--json]
sysreport-search burner profile save NAME --from-card | [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W]
                                    [--tier T] [--pci ADDR] [--replace] [--yes]
sysreport-search burner profile import-result RUN|FILE [--name NAME] [--yes]
sysreport-search burner profile apply NAME [--override-lact] [--confirm WHAT=VALUE]... [--yes]
sysreport-search burner profile rename OLD NEW | tier NAME efficiency|balanced|performance|none | delete NAME [--yes]
sysreport-search burner profile save-for-lact NAME [--lact-name LACTNAME] [--yes]
sysreport-search burner profile import-tux-burner [--dir FOLDER] [--yes]      (also: burner import-tux-burner)
sysreport-search burner startup status | on NAME [--yes] | off | run [--delay S]
sysreport-search burner profile apply NAME --until-exit --yes -- COMMAND [ARG...]
sysreport-search burner fan [status] [--json] | curve T:S,... [--confirm fan=C] [--yes] | curve --suggest
                            | zero-rpm on|off [--stop C] [--yes] | auto [--yes]           [--pci ADDR on each]
sysreport-search burner live [--pci ADDR] [--seconds N] [--interval-ms MS] [--csv FILE|-]
sysreport-search burner csv RUN|FILE [--out FILE|-]
sysreport-search burner launch-options NAME
sysreport-search burner expert [status | on | off] | clock-limits [--json] | power-details [--json] [--pci ADDR]
sysreport-search burner vrm [--json]
```

`burner` is the 3.0 name; `gpu-tune` is the same command and keeps working.

> **GPU tuning is at your own risk.** `apply` and `restore` change a graphics card's settings through SRS's GPU
> service. That can freeze the screen, crash programs and games, restart the PC, lose unsaved work and give wrong
> results without an error. A raised power limit, or anything that makes the card draw more power or run hotter, can
> **overheat or permanently damage the graphics card, its power cables and connectors, and the power supply**. The
> card's maker may refuse warranty for damage from running outside factory settings. SRS comes with no warranty
> (GPL v3, sections 15 and 16): you decide, and you alone are responsible. **To undo:** `burner restore stock`
> (factory settings), `burner restore start` (how it was: only after SRS's first change, and never a value outside
> SRS's limits), or switch the PC fully off and on - the card then starts at factory settings, unless you chose a
> start-up profile (it is applied again after login) or another program such as LACT applies its own. While LACT runs, the GPU service refuses both restores unless the
> administrator allowed tests while LACT runs.

#### `burner status`

Shows what a graphics card is **set to right now** - voltage offset, core clock offset, highest memory
clock, power limit - the driver's own ranges, the live readings, the state of **SRS's GPU service**
`srs-burnerd` (3.0; with the limits it reports and whether its changes are locked), and whether **LACT** runs,
with LACT's saved values for the card and whether the card is at them, and the **Modified From Stock** line (3.0: the
card's voltage offset, core clock offset or power limit differs from the driver's defaults, whoever set it; "factory
settings" otherwise). The same text as the **Report** of the SRS Burner (GPU Tuning) tab
([tools.md](SECTIONS/tools.md#srs-burner-gpu-tuning) explains every line).

**It only reads**, and it does not ask before it starts, because it loads nothing and changes nothing: it
reads the kernel's files under `/sys`, sends two read requests to srs-burnerd's socket (`status` and
`gpu_capabilities` - nothing else; only `apply` / `restore`, a search, `profile apply` and `startup run` send a
change, and only the window and a search open a tuning session) and reads LACT's
settings file. It never changes a clock, a voltage, a power limit or a fan and never contacts LACT's service.
The commands that change a setting are `burner apply`, `burner restore`, `burner search undervolt`,
`burner search overclock`, `burner search efficiency`, `burner search vram`, `burner profile apply` and - after login, once per boot -
`burner startup run` (below). No search raises the power limit or the voltage. (`auto-uv` is now `burner search
undervolt`, `auto-oc` is `burner search overclock`, `efficiency` is `burner search efficiency` and `export-lact`
is `burner profile save-for-lact`; the old names are refused (exit 2) with the list of burner commands and the new name.)
(2.6 and 2.7 asked Tux Burner's service here; 3.0 no longer does.)

**Inside a Flatpak or a strict snap** (the sandbox notice, User Guide 6.16) SRS does not use its GPU service: it is a
root service outside the sandbox, and neither package contains it. `burner status` still reads the card and says
`GPU Service: not used inside the Flatpak sandbox ...` (no set-up command, it cannot work from there), `can_write` is
false and `why_not` says why; `burner apply` / `restore` answer `nothing can be changed now: SRS runs inside the
Flatpak sandbox ...` and `burner search undervolt` (also `--plan`) answers `not started - SRS runs inside the Flatpak
sandbox ...`, all with exit 2 and nothing sent - and before any agreement question (a Flatpak keeps its own settings,
so a first-time user there has not accepted it; SRS does not ask for it for something that cannot work). SRS does not
contact the service at all inside a sandbox. **In a virtual machine** nothing is blocked (a graphics card passed
through to it is a real card); `burner status` adds a `Virtual Machine` line on what that means. Not tried with a
real passed-through card.

| Option | Meaning |
|---|---|
| `--json` (`-J`) | One JSON object for the card (with `--all`: a list of them) |
| `--pci ADDR` | The card at this PCI address, as in `0000:03:00.0`. Default: the first card with tuning controls, else the first card |
| `--all` | Every graphics card |
| `--wake` | Also read a card that is asleep (a second card the kernel powered down to save energy), and ask the GPU service to read it too. Reading wakes it; without `--wake` such a card is only named. With `--pci ADDR` only that card is woken (by SRS and by the service); without `--pci` (or with `--all`) every sleeping card is |

Exit code 0: shown; 1: no graphics card found; 2: a wrong option, or `--pci` names no card.

The JSON object (one line; shown wrapped here, with example values):

```json
{"gpu":{"name":"<GPU name>","pci":"0000:03:00.0","driver":"amdgpu","card":"card0","vendor":"amd",
        "asleep":false,"overdrive":"offsets","backend":"srs-burnerd-amd"},
 "now":{"voltage_offset_mv":-110,"sclk_offset_mhz":300,"sclk_max_mhz":null,"mclk_max_mhz":1375,"power_cap_w":374},
 "live":{"edge_c":27,"junction_c":31,"power_w":33,"clock_mhz":63,"vddgfx_mv":700,"fan_rpm":589},
 "ranges":{"voltage_offset_mv":[-200,0],"sclk_offset_mhz":[-500,1000],"sclk_mhz":null,"mclk_mhz":[97,1500],
           "power_cap_w":[212,374],"power_cap_default_w":304},
 "limits":{"voltage_floor_mv":-110,"voltage_floor_source":"default","suggest_floor_mv":-110,
           "sclk_ceiling_mhz":1000,"sclk_ceiling_source":"default","sclk_suggested_cap_mhz":500},
 "nvidia":null,
 "service":{"installed":true,"program":"/usr/lib/srs/srs-burnerd","state":"running","version":"4.3.3","build":"4.3.3",
            "mode":"read-only","protocol":"1.10","message":null,"code":null,"test_build":false,"serves_this_card":true,
            "missing_capabilities":[]},
 "lact":{"running":true,"active_profile":"123",
         "active_values":{"voltage_offset_mv":-110,"sclk_offset_mhz":300,"mclk_max_mhz":1375,"power_cap_w":374},
         "matches_card":true,"config_sha256":"...","changed_since_srs_change":false,"backup":null},
 "how_it_was":null,"session":null,"last_return":null,
 "reset_watch":{"listening":true,"source":"the kernel's device events for graphics cards (uevent WEDGED, netlink)",
                "why_not":null,"events_seen":12,"resets":0,"events_lost":0,"writes_wait_s":0},
 "can_write":false,"why_not":"SRS's GPU service has changes locked: changes are locked: the GPU tuning agreement has not been accepted ...",
 "modified_from_stock":true,"badge":"voltage -110 mV, clock +300 MHz, power 374 W (factory 304 W) (set by LACT)",
 "agreement_accepted":false}
```

| Field | Meaning |
|---|---|
| `gpu.overdrive` | `offsets` (a table SRS reads: a voltage offset, with a clock offset on RDNA 4 or the highest core clock on RDNA 3), `older-table` (clock and voltage points: not supported yet), `not-readable`, `none` |
| `now.sclk_max_mhz`, `ranges.sclk_mhz` | RDNA 3 only: the highest core clock and its range (these cards have no `sclk_offset_mhz`) |
| `gpu.backend` | `srs-burnerd-amd` when SRS's GPU service knows this AMD card, `srs-burnerd-nvidia` when it read this NVIDIA card through NVML (untested on real cards), else `null` |
| `nvidia` | **NVIDIA cards only (3.0, untested on real cards)**, from SRS's GPU service; `null` for every other card. `untested` (always `true`), `nvml` (`ok`, `unavailable` - the reason is in `why` - or `not-known` without the service), `core_offset_mhz` and `memory_offset_mhz` (P-state 0) with NVML's ranges `core_offset_range_mhz` and `memory_offset_range_mhz`, `supported_core_clocks_mhz` (a clock lock stays inside), `srs_core_lock_mhz` (the lock SRS set in this start of the PC, `null` = none it set; NVML cannot read a lock back), SRS's NVIDIA limits `core_offset_ceiling_mhz` (+300), `core_offset_suggested_cap_mhz` (+150) and `memory_offset_ceiling_mhz` (+1000), `power_ceiling` (`factory`: never above the factory limit) and `curve` (`read only`). A value NVML did not give, or one that cannot be true, is `null`. The power limit itself is in `now.power_cap_w` and `ranges.power_cap_w` / `power_cap_default_w` (whole watts, rounded down from NVML's milliwatts) |
| `now`, `ranges` | From the kernel's files. `null` = not available |
| `limits.*` | SRS Burner's limits as the GPU service reports them: the deepest voltage offset it will write (`voltage_floor_mv`, default **-110**, SRS's rule) and the deepest a search suggests (`suggest_floor_mv`, -110), the highest core clock offset it will write (`sclk_ceiling_mhz`, +1000) and the point past which a change needs a confirmation (`sclk_suggested_cap_mhz`, +500); `*_source` = `default`, or `file` when set in `/etc/srs-burner/limits.conf`. All `null` without the service, when its limits file cannot be used, and for cards that are not AMD |
| `service.mode` | `tuning` (the service may change settings) or `read-only` (changes locked: no agreement accepted, or a limits file that cannot be used; or a service without the write path) |
| `service.state` | `running`, `not-running` (no socket), `not-answering` (a socket nobody answers), `not-allowed` (the service does not serve this user, or is not set up for anybody; see `code`), `no-answer` (too slow, or not understood), `unusable-version` (another protocol, or not srs-burnerd), `not-checked` (tests) |
| `service.code` | The service's refusal code: `not-allowed`, `not-set-up`, `bad-settings` (its settings file is not safe, so it lets nobody in) |
| `service.installed`, `service.program` | Whether the service's program is on this system (`/usr/lib/srs/srs-burnerd` or `/usr/local/lib/srs/srs-burnerd`) |
| `service.missing_capabilities` | Abilities this SRS uses that the running service does not have (an older service: restart it after an update) |
| `lact.active_values` | LACT's saved values for this card: of the active profile, else of its base settings; `null` when the selected profile has nothing for the card |
| `lact.matches_card` | `true` the card is at those values, `false` it is not, `null` nothing to compare |
| `lact.config_sha256` | A fingerprint of LACT's settings file as it is now (to see later whether it changed) |
| `lact.changed_since_srs_change`, `lact.backup` | (the LACT fingerprint) `true` when LACT's file differs from the copy SRS kept at its last change of this boot; `backup` names that copy (`~/.local/share/srs/lact-backups/config-DATE.yaml`, the home folder as `~`) |
| `how_it_was` | The card's values right before SRS's first change since the PC started, as SRS's GPU service keeps them (`voltage_offset_mv`, `sclk_offset_mhz`, `mclk_max_mhz`, `power_cap_w`), or `null` |
| `session` | The card's open tuning session: `state` (`open`, `given-up`, `return-due`, `returning`), `yours` (this user's), `owner_uid`, `age_s`, `return_in_s`, `auto_return` (`false`: begun without an automatic return, the user typed NO RETURN), `override_lact` (begun with "test anyway": its return uses it too), `return_tries` and `return_waits_for` (the return was refused for a reason that passes - asleep, LACT, a reset - and waits: tried again after each quiet wait, at most 1 hour), `return_postponed` (the return fell due but waits for 15 s without a GPU reset of this card; the 1 hour counts from the first postponement, so a card reset more often than that is given up after 1 hour: the return then FAILS, nothing is written, the card is left as it is); `null` = none |
| `auto_return`, `auto_return_why` | Could SRS's GPU service put a tuning session's start values back on this card now, through all its checks? `yes`; `test-anyway` (only for a session begun with "test anyway": LACT runs and the administrator allows it); `no`, with the reason (for example LACT's undervolt below SRS's floor in the card's table: a commit would carry it). The window asks you to type NO RETURN before the first change then; `null` = not known |
| `last_return` | The last automatic return on this card: `ok`, `ago_s`, `message` (when it failed: why, and that the card was left as it was); `null` = none since the service started. A search counts a return as its own only when the service names the same session (`session_id`); when the service shows none (it restarted since), the search does not take the return for done |
| `reset_watch` | The service's reset watch: `listening`, `source`, `why_not`, `events_seen` (device events of any kind: shows that they arrive), `resets`, `events_lost`, `writes_wait_s` (how long changes to this card still wait after a reset) |
| `can_write`, `why_not` | `true` when SRS's GPU service may change this card (running, set up for you, its agreement accepted, the card served and awake); `why_not` names the first thing missing (the service, its set-up, its agreement, this card). Your own agreement is `agreement_accepted` |
| `modified_from_stock`, `badge` | The "Modified from stock" badge (3.0): `true` when the card's voltage offset, core clock offset or power limit differs from the driver's defaults, `false` at factory settings, `null` when not known (asleep, no OverDrive table); `badge` names what differs and, when LACT's saved values are on the card, "(set by LACT)". The factory memory clock is not known, so it is not judged |
| `agreement_accepted` | Whether this user accepted the GPU tuning agreement (`burner agree`, or Unlock GPU tuning... in the window) |

3.0 changes to this JSON: `how_it_was`, `session`, `last_return`, `reset_watch`, `lact.changed_since_srs_change` and
`lact.backup` are new (protocol 1.2); `modified_from_stock`, `badge` and `agreement_accepted` are new; `tux_burner` became `service`; `now.mclk_offset_mhz` and `ranges.mclk_offset_mhz` (NVIDIA
through Tux Burner) are gone - an NVIDIA card's values are in the new `nvidia` object instead, and `gpu.backend` can be
`srs-burnerd-nvidia` (protocol 1.5, untested on real cards); `limits` gained `sclk_ceiling_source` and `sclk_suggested_cap_mhz`; the floor default
is -110 mV; protocol 1.1.

On an NVIDIA card (made-up values; untested on real cards) the object reads, in part (`...` = left out here):

```
{"gpu":{"name":"<GPU name>","pci":"0000:01:00.0","driver":"nvidia","card":"card1","vendor":"nvidia",
        "asleep":false,"overdrive":"none","backend":"srs-burnerd-nvidia"},
 "now":{"voltage_offset_mv":null,"sclk_offset_mhz":null,"sclk_max_mhz":null,"mclk_max_mhz":null,"power_cap_w":400},
 "ranges":{...,"power_cap_w":[150,450],"power_cap_default_w":450},
 "limits":{"voltage_floor_mv":null,...},
 "nvidia":{"untested":true,"nvml":"ok","why":null,"core_offset_mhz":0,"core_offset_range_mhz":[-1000,1000],
           "memory_offset_mhz":0,"memory_offset_range_mhz":[-2000,3000],"supported_core_clocks_mhz":[210,2790],
           "srs_core_lock_mhz":null,"core_offset_ceiling_mhz":300,"core_offset_suggested_cap_mhz":150,
           "memory_offset_ceiling_mhz":1000,"power_ceiling":"factory","curve":"read only"},
 ...}
```

As text, an NVIDIA card's block has the lines *Settings Back End: SRS's GPU service (srs-burnerd), NVIDIA NVML*,
*NVIDIA Support: UNTESTED - ...*, *Core Clock Offset*, *Memory Clock Offset*, *Core Clock Lock*, *Limited By* and the
block *Limits (NVIDIA, untested)* ([tools.md](SECTIONS/tools.md#srs-burner-gpu-tuning) explains each). Without the
service it says: *NVIDIA cards are tuned only through SRS's GPU service (srs-burnerd), which uses NVIDIA's own
management library (NVML, part of the NVIDIA driver). For tuning, SRS's window and command line never load NVML:
they ask the service. (The Big Top's GPU tabs and gpu-top read an NVIDIA card through NVML themselves, read only.)*

#### `burner plan` - what SRS's GPU service would write (3.0)

Shows the writes `srs-burnerd` would make for the values you name, **in the service's own order** (memory clock,
core clock offset, voltage offset, then the power limit, then the commit) and **by the service's own checks** - the same code
(`burner_plan.c`) runs inside the service, and a test checks that the service then writes exactly this list.
**Nothing is written**; nothing is sent to the service but the two read requests of `status`. If a check would
refuse, it says which one and why; above the factory power limit and for an undervolt it shows the damage
warnings.

| Option | Meaning |
|---|---|
| `--voltage-offset MV` | The voltage offset in mV (0 or less; below 0 = an undervolt). Never below the floor (-110 mV by default), never above 0 |
| `--sclk-offset MHZ` | The core clock offset (RDNA 4). Never above the ceiling (+1000 MHz); above +500 MHz only with `--past-suggested-cap` |
| `--mclk MHZ` | The highest memory clock, inside the driver's range |
| `--power-limit W` | The power limit in watts, inside the card's range (never above its maximum); above the factory limit only with `--above-factory-power` |
| `--memory-offset MHZ`, `--clock-lock MIN:MAX`, `--clock-unlock` | **NVIDIA (untested on real cards):** the memory clock offset, the core clock lock, its removal; on an NVIDIA card the plan lists the NVML calls in the service's order (memory offset, core offset, lock, power limit last) by SRS's NVIDIA limits, from the values the GPU service read through NVML (for tuning, SRS's command line never loads NVML: it asks the service); `--json` then has `vendor` `nvidia`, `untested`, `limits` and `calls`. With a clock lock and other values, `burner apply` sends the values first and the lock as a second request, so the power limit is then written before the lock, not after it as the plan lists |
| `--factory` | Back to factory settings (the driver's own reset `r`, `c`, then the factory power limit; NVIDIA: NVML's resets, offsets 0, the default power limit); takes no values. While LACT or CoolerControl controls the card's fan: `vo 0`, `s 0`, `c`, the factory power limit - no `r`, the fan and the memory clock are not written (on Linux before 7.3.9 that commit can still put the memory clock back to factory while the file shows the old value); the plan says so (JSON: `fan_left_as_is`, else `null`), and so does the confirmation of `burner restore stock` and of the window's *Go back to factory settings* |
| `--override-lact` | As a request that says "test anyway" while LACT runs (without it, LACT running = refused) |
| `--past-suggested-cap`, `--above-factory-power` | As a request whose user confirmed a clock offset past +500 MHz / a power limit above factory |
| `--pci ADDR`, `--wake` | The card (default: the first with tuning controls); also read a sleeping card (with `--pci`, only that card is woken) |
| `--json` | `{"nothing_written":true,"card":...,"pci":...,"lact_running":...,"service":...,"limits":{...,"from":...},"refused":null or {"code","error"},"writes":[{"file","text"}],"note":...}` |

The limits come from the running service; without it from `/etc/srs-burner/limits.conf`; without that the
defaults - the line **Limits** says which. While the service runs but has changes locked (no agreement), the plan
says so and exits with 1.

Exit code 0: the service would write this (or nothing needs writing); 1: it would refuse; 2: a wrong option, no
value, or no such card.

```
$ sysreport-search burner plan --voltage-offset -100 --power-limit 330 --above-factory-power
...
The service would write, in this order (the kernel's own commands):
  echo 'vo -100' > /sys/class/drm/card0/device/pp_od_clk_voltage
  echo 's 300' > /sys/class/drm/card0/device/pp_od_clk_voltage
  echo 'm 1 1375' > /sys/class/drm/card0/device/pp_od_clk_voltage
  echo '330000000' > /sys/class/drm/card0/device/hwmon/hwmon4/power1_cap
  echo 'c' > /sys/class/drm/card0/device/pp_od_clk_voltage
```

**Why the power limit comes before the commit (4.2.1).** On Linux before 7.3.9 (and before 7.4-rc1), writing
`power1_cap` *after* an OverDrive commit could make the card's firmware silently drop the voltage offset while
`pp_od_clk_voltage` still showed it (drm/amd issue 5935; fixed by kernel commits 44d0d3031e and 9b0890e72d). On those
kernels every upload to the card - a commit as well as a power-limit write - puts back to factory each OverDrive feature
that was not staged since the last upload. So the service writes the power limit between the staged lines and the
commit, and every voltage, clock, memory clock or power-limit change stages the card's other OverDrive values (core
clock offset, memory clock, voltage offset) again with it, as they are - that is the `s 300` and `m 1 1375` above, the card's own values. A clock change
alone is written `s 200`, `vo -100`, `m 1 1375`, `c` (the plan's note says the other lines are staged again so the card
keeps its other values). A **power limit alone** on a card with a voltage or core clock offset or a memory clock line
is written the same way: the card's values staged again, the power limit, a commit (the *re-commit*); that commit also
sends values another program staged and did not commit (they are among the plan's writes, and the plan's `note` says so). A card with none
of those gets the power limit alone, one write, as before. The fan methods (`gpu_apply_fan_curve`, `gpu_apply_zero_rpm`,
`gpu_reset_fan`) and the line-by-line factory reset (while LACT or CoolerControl controls the fan) do not stage the other
lines again yet: on kernels before 7.3.9 their commit can put the voltage offset, core clock offset and memory clock
back to factory while the file still shows them; their `note` says so. If another program changes one of the lines being staged
again while the service writes, it stops before the commit and says so. When a commit puts a raised power limit back to
the firmware's own (older kernels do), the service first stages the values again, writes the earlier limit and commits
once more; only if that does not hold does it write the earlier limit alone and say that on older kernels this can drop
the undervolt. Reading the values back shows the driver's file, not what the card runs: the note says so after a change
that leaves an undervolt. On newer kernels either order works; the new one costs one extra commit and a few writes at
most.

#### `burner agree` - the one-time GPU tuning agreement (3.0)

Shows "GPU tuning is at your own risk" (what can go wrong, warranty, your responsibility, how to undo) and, on a
terminal, asks you to type **I ACCEPT**. Until you have, `apply` and `restore` send nothing (on a terminal they
show the agreement and ask for **I ACCEPT** first), and the window's Try a setting page shows only Unlock GPU
tuning... (which does the same). It is stored for you in SRSDEF.ini
(`GPU Tuning Agreement = 1, DATE`); a new text gets a new version and asks again. Without a terminal it refuses and
says how (exit 2): an agreement is never given by a script.

(3.0) Under the text it lists the **programs that conflict with GPU tuning** when there are any ("PROGRAMS THAT
CONFLICT WITH GPU TUNING": Tux Burner's service, CoreCtrl's helper, GreenWithEnvy or nvidia-settings with an NVIDIA
card; LACT and CoolerControl are only named, never switched off - the CoolerControl line gives the GPU service's
answer from CoolerControl's settings: "It does not control this card's fan", or "It controls a graphics card's fan
(device settings for amdgpu): SRS leaves that fan to CoolerControl"). After **I ACCEPT** the agreement is stored first,
then SRS runs ONE `pkexec systemctl disable --now -- UNITS` for the services among them (pkexec asks for the
password on the terminal) and prints per unit whether it is off; if the password is not given, the agreement stays
stored and it says that changes stay refused until they are off. Their files and settings are kept (`systemctl
enable --now UNIT` switches one on again).

| Option | Meaning |
|---|---|
| `--show` | Only show the text and whether you accepted it |
| `--withdraw` | Take your acceptance back |

SRS's GPU service needs the administrator's acceptance as well, once (`pkexec /usr/lib/srs/srs-burnerd --setup
--accept-agreement=1`, the same text). Exit code 0: accepted (or shown); 1: other words typed, not accepted; 2: no
terminal or a wrong option.

#### `burner apply` - try a setting (3.0)

Changes the values you name **through SRS's GPU service**, after the same warnings as the window:

1. **Every value you name is sent**, also one the card's file already shows: that file shows the driver's
   *staged* table, which may never have been committed, and the service stages and commits every value a request
   names. Only a power limit equal to the card's (the firmware's own value) is left out; with nothing else named,
   SRS says *Nothing to change* (exit 0).
2. The service's own checks run first (as `burner plan`): a change it would refuse is **not sent**; the reason is
   printed and the exit code is 2 (nothing was sent).
3. **The warning for every change:** what can go wrong, what can be damaged, warranty, your responsibility, how to
   undo. A raised power limit names the cable ratings (PCIe 8-pin 150 W, slot 75 W, 12V-2x6 600 W).
4. **Past a rated limit you type the new number** (on a terminal SRS asks; scripts pass `--confirm WHAT=VALUE`,
   one per item): a power limit **above the factory limit** (`power=W`; every time the new value is above factory,
   also when it lowers a higher one or equals the card's value next to another change), a clock offset **above the
   suggested cap** (`clock=MHZ`, +500 MHz; `clock=+650` or `clock=650`), a voltage offset below your suggested floor
   (`voltage=MV`). Each number confirms only its own item.
5. **While LACT runs** a change is a test only (LACT puts its own values back at its next apply): it needs
   `--override-lact`, and works only when the administrator allowed it.
6. The last question ("Send this change to SRS's GPU service now? Type yes"); `--yes` skips it. Without a terminal
   and without `--yes`, nothing is sent.
7. One request to `srs-burnerd` (`gpu_apply_settings`, the card by PCI address and its four ids, the values and the
   flags your confirmations gave). The service checks everything again, writes, and reads every value back. SRS
   prints what the card reads, or the refusal in plain words with the service's own sentence.

| Option | Meaning |
|---|---|
| `--voltage-offset MV` | The voltage offset (0 or less). Never below the service's floor (-110 mV by default) |
| `--sclk-offset MHZ` | The core clock offset (RDNA 4). Never above the ceiling (+1000 MHz); above +500 MHz the number is typed |
| `--mclk MHZ` | The highest memory clock, inside the driver's range and not below the card's lowest |
| `--power-limit W` | The power limit in watts. **Never above the card's own maximum** (SRS offers no way past it); above the factory limit the number is typed |
| `--memory-offset MHZ` | **NVIDIA (untested on real cards):** the memory clock offset, inside NVML's range, never above +1000 MHz. On an NVIDIA card `--sclk-offset` is the core clock offset: never above +300 MHz, the number typed above +150 MHz; `--power-limit` never above the factory limit; `--voltage-offset` and `--mclk` are refused (NVIDIA has neither) |
| `--clock-lock MIN:MAX` | **NVIDIA (untested):** lock the core clock between MIN and MAX MHz, inside the clocks the card supports (a warning; no typed number). NVML cannot read a lock back: `burner status` shows the lock SRS set |
| `--clock-unlock` | **NVIDIA (untested):** remove the core clock lock (NVML's reset; it removes another program's lock too) |
| `--override-lact` | While LACT runs: "test anyway" (only if the administrator allows it) |
| `--confirm WHAT=VALUE` | The typed confirmation for one item, as many as needed (`--confirm power=350 --confirm clock=650`). WHAT is `power`, `clock` or `voltage`; a bare number, another WHAT or two for one item is a wrong option (exit 2) |
| `--yes` | Do not ask the last question |
| `--pci ADDR` | The card (default: the first with tuning controls) |
| `--wake` | **Not taken** (exit 2, nothing sent): SRS never wakes a card to change it. Reading a sleeping card can wake it, and the change would then reach a card that was asleep a moment ago. The same holds for `burner restore` and `burner profile apply`; the commands that only read the card (`burner status`, `burner plan`, `burner profile save`, `burner search forget-crash`) still take `--wake` |

Before the first change since the PC started, **SRS's GPU service** notes the card's values as **how it was**
(kept by the service, not in your state folder), for `burner restore start`. Before
every change SRS keeps a copy of LACT's settings file, if there is one (`~/.local/share/srs/lact-backups/`, only when
it differs from the last copy: the *LACT fingerprint*; `burner status` shows a red line when the file changed after
SRS's last change). A command opens **no tuning session** (it is not there afterwards to keep one open): while an SRS
window of yours holds one on the card, `apply` and `restore` are refused with the reason (exit 2).

**Exit codes:** 0 done (or nothing to change); 1 the service refused or the change failed; 2 nothing was sent (a
wrong option, no agreement, no terminal and no `--yes` / `--confirm`, cancelled, no GPU service, or the service
would refuse the change: SRS checks first - and when that check cannot be made, because the card cannot be read
again, nothing is sent either).

**The refusals, in plain words** (the service's code in brackets): another value in the card's table is outside
SRS's limits, usually LACT's undervolt below the floor - set that value inside the limits in the same change, or go
back to factory settings; a power-limit change alone is refused too while it is there (`foreign-value`) · LACT is running
(`lact-running`) · the card is asleep; use it and try again (`asleep`) · the service's own agreement is not accepted;
the administrator unlocks it with `--accept-agreement=1` (`no-agreement`) · outside the driver's range
(`out-of-range`) · below the floor / above the ceiling: moving a limit needs the administrator password
(`below-floor`, `above-ceiling`) · another tuning program runs (`other-service`) · another change is in progress
(`busy`) · not the card SRS asked about (`wrong-card`) · no whole answer in 30 s: **not known whether the card
changed**, look at `burner status` before trying again (`timeout`) · another tuning session is open on the card
(`session-active`) or being given up (`session-returning`) · the GPU was just reset: the service writes nothing to
it for 15 s (`reset-wait`; a reset in the middle of a change stops the rest of it) · the service could not write to
its state folder, so it wrote nothing (`state-unwritable`).

```
$ sysreport-search burner apply --voltage-offset -80
$ sysreport-search burner apply --power-limit 330 --confirm power=330 --yes
$ sysreport-search burner apply --sclk-offset 650 --confirm clock=650 --yes
$ sysreport-search burner apply --pci 0000:01:00.0 --memory-offset 500 --power-limit 380 --yes     # NVIDIA (untested)
$ sysreport-search burner apply --pci 0000:01:00.0 --sclk-offset 200 --confirm clock=200 --yes      # NVIDIA: typed past +150
$ sysreport-search burner apply --pci 0000:01:00.0 --clock-lock 210:2520 --yes                     # NVIDIA: the clock lock
```

On an NVIDIA card (**untested on real cards - no NVIDIA card was ever used; please report what you see**) the same
command goes through the same steps, with NVIDIA's warnings (each ends with the untested line). A clock lock with
other values is sent as two requests: the values first, then the lock. If the values are refused, a new lock is
not sent (a removal of the lock still is: it is the safe direction). If only the lock is refused, `apply` says so plainly (exit 1): *The other values WERE changed and stay on the
card: it reads ... Only the clock lock was not set.*, with how to undo them (`burner restore start` / `stock`). The
refusals add: NVML cannot be used for this card, with the reason - not installed, did not start, not root's file,
not the loaded driver's version (`nvml-unavailable`) · a power limit above factory (`above-factory`) · another
program shaped the card's curve, so no offset is written (`curve-shaped`) · GreenWithEnvy or nvidia-settings runs
(`other-service`) · the service has no state folder, so it could not keep a record of a clock lock and sets none
(`state-unwritable`). A step the service refuses in the middle of a change is `write-failed`, with the reason: the
factory limit read again right before the power step is now below the watts asked; another tuning tool started
between two steps (*... started during the change*); the record of the clock lock could not be written to the state
folder, so no lock was set. What was already written is put back.
An offset may read back up to 15 MHz from what was written (a driver that rounds to its own step; a guess, untested),
never above SRS's limit; the note then says the driver rounded it.

#### `burner restore` - go back (3.0)

| Command | What it does |
|---|---|
| `burner restore start` | **Go back to how it was**: the values the card had right before SRS's first change since the PC started (kept by SRS's GPU service; on an NVIDIA card the offsets, the power limit and SRS's clock lock - removed when there was none), with the same warnings and confirmations as `apply` (on an AMD card a power limit above factory is typed again). On an NVIDIA card a start power limit above factory (another program's) is not written back, because SRS never sets one above factory there; SRS says so and puts the rest back. The removal of SRS's clock lock is sent even when the other values were refused. On an NVIDIA card every step is tried and none is undone. Every noted value is sent, also one the card's file already shows (only an unchanged power limit is left out); before SRS's first change there is nothing to go back to (exit 0, it says so). A value outside SRS's limits - such as LACT's -121 mV below the -110 mV floor - is not written back; SRS says so and puts the others back, and then ends with **exit 1** and *Not fully back* (the card is not on how it was; the same for the NVIDIA start power limit above factory) |
| `burner restore stock` (or `factory`) | **Go back to factory settings**: the driver's own reset, then the factory power limit (a short question; `--yes` skips it). NVIDIA (untested): NVML's resets one step at a time - the clock lock and a memory clock lock removed, both offsets 0, the default power limit (NVML's exact number); every step is tried and none is undone (*... did not fully work: ... Nothing is undone (each step that worked moves the card back)*). A lock that NVML cannot reset on this card is *nothing to remove* (a note), unless SRS set one. GreenWithEnvy or nvidia-settings running does not stop it |
| `burner restore lact` | **Go back to LACT's settings**: only while LACT runs. SRS runs LACT's own command as you, `lact cli profile set -- NAME` (NAME = the profile LACT's file names as in force; with none named, SRS refuses and runs nothing - it never guesses a name), from `/usr/bin` or `/usr/local/bin`. SRS never edits LACT's file and never restarts its service |

Exit codes as for `apply`.

#### `burner curve` - an NVIDIA card's voltage / clock curve (3.0)

**Untested on real cards** (no NVIDIA card was ever used). Prints an NVIDIA card's voltage / clock curve - at each
voltage, the clock the card runs - as SRS's GPU service reads it through the NVIDIA driver's undocumented NVAPI calls
(`gpu_vf_snapshot`). **It only reads:** SRS has no way to change the curve in this version. When another program
shaped the curve (its points carry offsets of their own), it says so: SRS then writes no clock offset. The service
reads the curve only after the GPU tuning agreement was accepted (`no-agreement`), because it loads NVAPI as root and
calls undocumented entry points. It shows no curve (`curve-unavailable`) when another NVIDIA card has the same PCI
bus number in another PCI domain, or NVAPI lists two cards on that bus: NVAPI tells cards apart by the bus number
only.

| Option | Meaning |
|---|---|
| `--pci ADDR` | The card (default: the first NVIDIA card) |
| `--json` | The points as JSON: `pci`, `untested`, `read_only`, `shaped` (`true` / `false` / `null`), `points` (`voltage_mv`, `clock_mhz`) |

**Exit codes:** 0 shown; 1 the curve could not be read (no GPU service, no NVML or NVAPI - the reason is printed);
2 a wrong option or no NVIDIA card.

```
$ sysreport-search burner curve
Voltage / clock curve of NVIDIA GeForce RTX 4090 (stub) (PCI 0000:01:00.0) - read only; NVIDIA support is UNTESTED on real cards

     Voltage       Clock
    700.0 mV     900 MHz
    730.0 mV    1050 MHz
  ...
```

(The card above is the tests' made-up one.)

#### `burner events` - the GPU resets SRS's GPU service has seen (3.0)

Lists the GPU resets `srs-burnerd` has seen since it started - the kernel's own device events for graphics cards: a
card the amdgpu driver has reset and recovered (`gpu-reset`, the kernel's `WEDGED=none`), one that still needs
recovery (`gpu-wedged`), a card that was removed (`card-removed`), and events the kernel could not deliver
(`events-lost`, counted as a reset of every card) - how long ago, the card, and the program the kernel names. After a
reset the service writes nothing to that card for **15 s**, and a tuning session whose window stopped answering is
put back only after that quiet wait. Not every hang sends an event (a job timeout the driver settles without a reset,
or a recovery that failed, send none), so the watch is one source of the quiet wait, not the only reset detector. It also prints how many device events of any kind arrived, which shows that the
kernel's events reach the service. **It only reads** (one request, `gpu_reset_events`).

| Option | Meaning |
|---|---|
| `--pci ADDR` | Only this card (events that name no card are always shown) |
| `--json` (`-J`) | The service's own answer |

Exit code 0: shown; 1: the service could not be asked; 2: a wrong option.

```
$ sysreport-search burner events
Reset watch: on (the kernel's device events for graphics cards (uevent WEDGED, netlink))
Device events seen since the service started: 12 (any device; shows that the kernel's events arrive)

       41 s ago  gpu-reset     PCI 0000:03:00.0  WEDGED=none
                 the kernel names the program: kwin_wayland
```

#### `burner search undervolt` - Find a safe undervolt (3.0)

> **This search can crash the PC or the graphics driver** (a freeze, a black screen, a driver reset, crashed programs,
> a restart, lost work). It is meant to find the point where the card fails. **Save your work and close other
> programs first.** At your own risk.

**In plain words:** lowers the card's voltage offset step by step and loads the card with GPU Burnin at every step
(a separate `sysreport-search gpu-burn --json-live --yes --watch-kernel --pci ADDR` process), until a step fails; then
suggests the deepest value that passed plus a safety margin. Every value goes through `srs-burnerd` inside one tuning
session (every check of the service; the session puts the start values back if the search dies). It changes **only
the voltage offset** - never the power limit, the clocks or the fans.

A step **fails** on: wrong results (GPU Burnin exit 11, or errors counted with exit 0); the GPU stopped answering,
device lost or a runtime error (exit 13; an exit 13 with `"end":"incomplete"` is no verdict instead: `kernel-log-gap` when GPU Burnin's own kernel-log watch lost lines, `vram-incomplete` for the VRAM search, else `load-too-short` - the compute load's set-up took more than half of the step); a GPU reset or ring timeout in the kernel log seen by GPU Burnin (exit 14)
or by the search's own reader of `/dev/kmsg` (it counts each card's lines without a cap, so a flood of another card's
lines cannot hide this card's); a reset of **this** card reported by the service's reset watch, or a lost kernel
event (polled every 2 s; which card a reset was about comes from `gpu_reset_events`; on a PC with **one** graphics
card, a reset SRS cannot pin on a card counts as this card's); no result within the planned seconds + 35 s (a hang: the test is ended); a test that does not end even
after SIGKILL (`stuck`: stuck in the graphics driver - a failure even when another card's reset came at the same
time); a crash of the test; the card disappearing from `/sys` (also between two steps: then the value set last is
the one that failed). Exit 0 counts only with a JSON result that says pass. **No verdict** (the search ends and
nothing is marked bad; nothing is suggested, except a labelled *partial suggestion* after Stop or the temperature
limit, see below): the temperature limit (exit 15; GPU Burnin compares the hotspot (junction) temperature when the
card has that sensor, else the edge), stopped (10), could not start (12), a wrong option (2) or another code, the
service ending the session, a reset of **another** card (`other-card-reset`) or one SRS cannot pin on this card
on a PC with two or more graphics cards (no answer from `gpu_reset_events`, the service's list of its last 64 was
full, or it gave back fewer events than it had counted: `unknown-card-reset`), the service restarting (its
`start_id` changed, or its reset or event count went down: `service-restarted`), the search's own kernel-log reader
missing lines (the log overran it, or it could not be read: `kernel-log-gap`; also when GPU Burnin's own watch lost
lines), GPU Burnin's set-up taking more than half of the step (`load-too-short`), or no longer answering the
connection (`service-gone`: noticed within about 15 s, then the step test gets up to 15 s to end, so the search ends
within about 30 s; it tries the session's end once more, and if the service still does not answer it says that
nothing can put the card back until the service runs again; a restart of the PC gives factory values, or LACT's if LACT applies its own at start-up). After Stop or the temperature limit the end may give a **partial suggestion**
(`partial_suggestion`: the deepest value that passed + the margin, never deeper than −110 mV - or than the floor, when the
administrator moved it deeper), labelled partial and
not checked by the final check; it is never the `suggestion`, no result record is written for it, and the exit
code stays 1. This also holds when Stop (or the temperature limit) comes after the steps - in the quiet wait after a
failure, the step back or the final check - before the final check that was asked for has passed, and (new in
3.0) when the search's session was lost before that final check could pass (none at all when the service went
away). With
`--final-check 0` there is no final check to wait for: Stop after the failing step still gives the suggestion,
marked "not checked" (exit 0 when the card is back on its start values).

**A pass is confirmed** (new in 3.0): a step (or a load of the final check) passes only when, after its test ended,
the service answered a heartbeat of the search's session with "open", the service's reset watch was read, and the
card reads the tested value. Every search (all four kinds) also checks that the card's **other** values - voltage
offset, core clock offset, highest memory clock, power limit (the power limit with its usual one-percent-step
tolerance) - are still those it had when the search began. Otherwise the step has no verdict (`session-unconfirmed`):
the runner may have been stopped for a while (Ctrl+Z, heavy swapping) and the service may have given the session up
and put the start values back in the middle of the step; or another program changed or staged one of the other
values, and the next commit would send it to the card (detail: "the card's voltage offset read -50 mV after the step,
not the 0 mV it had when the search began: another program changed or staged it, and the next commit would send it to
the card"). A value another program staged **before** the search began cannot be told apart from one on the card:
the driver shows only its staged table. The search never sends a change without its session: once the service has ended it
(`session-ended`), nothing more is sent, and the end says whether the service's own return put the start values
back - if it cannot say, it says that nothing else will put them back. SRS could not read the card's folder under
`/sys` (an error such as no file descriptor left, not "the folder is gone"): no verdict (`card-unreadable`). A file of
the search that cannot be written during the search (the marker before a step, the event log, the run record) ends
it without a verdict (`files-unwritable`) and nothing is suggested, not even a partial suggestion. The marker counts as
written only when its folder was synced to the disk too (a hard reset right after could lose it otherwise). The **final
check** ends the suggestion's chances the same way a step would: a failure (or a test stuck after SIGKILL) withdraws
it; a reset SRS cannot pin on this card (`unknown-card-reset`) or a restart of the service (`service-restarted`)
during a load or a pause withdraws it too (no result record, exit 1, said plainly); only another
card's reset (`other-card-reset`) keeps it, as "not checked". A value the service refuses because of a limit (`below-floor`, `out-of-range`, `above-ceiling`) ends the
search like its last value. `/dev/kmsg` is readable by a normal user only with `kernel.dmesg_restrict = 0`; otherwise
the search says so at the start.

After the first failure nothing is written until both reset watches were quiet for 15 s (SRS waits at most 5
minutes; when they are still not quiet then - a reset or ring timeout again and again - it writes nothing more: no step
back and no final check, the final check reads "not run (the reset watches were not quiet after the failure) - the
suggestion is withdrawn", **the suggestion is withdrawn** (no result record, exit 1 - also with `--final-check 0`; 3.0
RTM final fixes: it was kept, not checked), and the session's `restore start` puts the start values back); the card steps back to the last value that passed; the suggestion (that value + the margin, never deeper than the suggested floor −110 mV, never
above 0 mV) gets the final check; then the session ends with `restore start`: the card ends on the values it had when
the search began (if the service answers that the return is pending - a reset a moment ago, or it has just started -
the search waits for its outcome). **3.1.0: start values that crashed the card are never put back.** Before the
return the search checks the start voltage offset and core clock offset (not the memory clock: a VRAM search starts
at the card's own memory clock and never lowers it, so its start value is put back as before) against this run's own
failures, the run records of the last 24 hours on this card (a failure that shows instability - a GPU reset, a hang,
the GPU no longer answering, wrong results - at a value as deep or as high) and the note of a step that never
finished. If one of them crashed the card it is replaced, in this order, by this search's suggestion that passed its
final check just now, else the last value SRS checked on this card for that setting (a search result whose final
check passed, not a Quick tune test, that did not crash the card since, and whose `other_values_during_search` are the
other values the card keeps now), else factory settings (`gpu_reset_defaults`; a VRAM search, whose session only
raises the memory clock, puts the crashed offset alone at 0 instead) - also when the service refuses the
chosen values; only when it refuses the factory reset too does the session's `restore start` put the start values
back, and the text says so loudly. An offset of 0 (factory) is never judged a crashed start value, and (3.1.1) a crash AT an offset of 0 blames no other value - neither in the run records nor in SRS's GPU service's own 24-hour memory: there is
nothing safer, so it is put back as it is and the CAUTION below is not shown for it. When every value chosen instead
is the start value itself (an overclock search from +450 MHz that ends at the cap suggests and checks +450 MHz, while
an older run crashed the card at +50 MHz), nothing is replaced: the plain `restore start`, no `safe_return`, nothing
extra said. The other start values stay as they were; 3.1.1: a memory clock the search never changed is not written again (the start memory clock is sent back only when the card reads another one than at the start, i.e. after a VRAM search raised it). That is sent in the search's own session (after the service's quiet wait
following a reset), the session ends keeping it, and the text, the `session_end` event (`"safe_return":true`), the
`search_end` event (`safe_return`, `safe_text`) and the run record's summary (first) say what and why: *The start values were NOT put back: -150 mV crashed the card at 12:17 (GPU
reset in the kernel log; run undervolt-plan-...). So SRS put back -140 mV, the value this search just checked, and
the other start values as they were.* "Back on its start values" then means back on those values. A search that
begins on such a value says so first (`--plan`, the start text and the window's Start dialog: *CAUTION: the card is
on a value that crashed it: ... Set a safe value first?*; for a memory clock it adds that the memory clock is put back
as it was). `burner apply` / Try a setting are not limited by it.
When the search itself dies, SRS's GPU service puts the start values back by itself after its quiet wait - 3.1.0: except
a start voltage offset or core clock offset as deep / as high as one the card had when the kernel reported a GPU reset
of it during a tuning session of the last 24 hours (blamed on the values that session had changed; when none, on both
offsets): that one goes back to 0 (factory), and the outcome (`status`, `last_return`) and the journal say so. The
service does not read the search's records: it sees only the resets the kernel reports as device events, since it
started (see srs-burnerd(8)).
**Stop** does not wait for quiet itself: the step is ended at once, there is no
step back and no final check, and the session's `restore start` puts the start values back (the service waits its
own 15 s of quiet first after a reset). Before every step a marker is written to disk (`fsync`); it is removed only
when the card is confirmed off that value (the step passed, the step back worked, or the start values are confirmed
back). A value the service refuses before it writes anything (a limit, `reset-wait`, `busy`, LACT, another service,
the wrong card, its state folder, another program's staged value, or a request never sent) removes the marker; any
other failure of the write (`write-failed`, `read-back`, no answer, an unknown code) keeps it, and so does a card
gone between two steps (the marker then names the value set last). Once the suggestion is set after a step back that
did not work, the marker names the suggestion. A search that ends without the card confirmed back says so in the
marker (`"ended":"stopped"` or `"unconfirmed"`), so its note says that the search was stopped or ended - not that the
PC locked up. A step that never finished is kept per card and per search in `~/.local/state/srs/burner-crash-KIND-*.json`, and
every later search of the same kind stops one step before it (above it for the undervolt and efficiency, below it for
the overclock); a marker or note SRS cannot read is kept as "a step at an unknown value never finished", no search of
any kind starts until it is forgotten, and it is forgotten once per search (forgetting it for one search keeps the
"unknown value" note of the others). A search does not start when an earlier search's marker could not be turned
into its note (it would be lost otherwise). Stale pause and answer files (`RUN.pause`, `RUN.answer`, `RUN.decline`)
are removed at a search's start. The run record is written when the session opens and after every step
(`"ending":"unfinished"`), then once more at the end.

| Option | Meaning |
|---|---|
| `--pci ADDR` | The card (default: the first card with tuning controls) |
| `--start MV` | The first value (default 0) |
| `--step MV` | How far each step goes, 5 to 25 (default 10) |
| `--to MV` | The last value (default: the service's floor, never past −110 mV). Past −110 mV only with `--confirm to=MV` (the same number) and only as deep as the service's floor |
| `--seconds N` | GPU Burnin's load per step, 1 to 3600 (default 60) |
| `--margin MV` | The suggestion's margin, 10 to 50 (default 20) |
| `--final-check S` | The final check's seconds of load at the suggestion (default 600; 0 = none, "not checked"). At most 7200 s and at most 60 load cycles: when it would need more, make each load longer (`--final-load`) |
| `--final-load S` / `--final-pause S` | Its cycles (default 60 / 15; load 1 to 3600 s, pause 0 to 600 s) |
| `--pulse ON:OFF` | (4.2.1) A **pulsed load**: every load of the search - each step and each load of the final check - is ON seconds of full load, then OFF seconds idle, again and again (whole seconds, 1 to 30 each; the window's *Pulsed load* is `2:2`). Some cards fail on a sudden change from idle to full load (a hang or a GPU reset) and not under a steady load; this finds an undervolt that also survives those changes. Each step still lasts `--seconds`, idle parts included (a step must last at least one whole pulse). Every watch goes on in the idle parts - the kernel log, the service's reset watch, the card's presence, the temperature limit - and a GPU reset in an idle part fails that step. `--plan` says *load: pulsed - ...*; the run record's `plan` has `load` (`steady` / `pulsed`), `pulse_on_s` and `pulse_off_s`, the result record's `checked_by` `pulse_on_s` / `pulse_off_s`, and `burner history` adds *(pulsed load)*. The undervolt search only |
| `--backend B` | GPU Burnin's back end: vulkan (default), hip, cuda, opencl |
| `--allow-rocm-rdna4` / `--skip-rocm-rdna4` | (4.0) With `--backend hip` or `opencl` when ROCm would reach an RDNA4 card (any AMD card in the PC that is RDNA4, whichever card is searched; older cards alone are not asked): your answer to the ROCm (HIP and OpenCL) warning, passed to every step's `gpu-burn` (carry on / skip ROCm on that card: the step runs on the Vulkan back end, or on another OpenCL platform's entry for that card). The earlier names `--allow-rocm-opencl-rdna4` / `--skip-rocm-opencl-rdna4` still work. Without one, the first step is refused by `gpu-burn` ("not started", with the warning) and the search stops there; nothing was opened on ROCm. The SRS Burner window searches on Vulkan only, so it never asks |
| `--limit C` | The temperature limit, 50 to 100 °C (default 95): the hotspot (junction) when the card has that sensor, else the edge. 3.1: 101 up to the card's own critical temperature minus 5 °C (at most 110) with `--accept-high-limit`; without a critical temperature at most 100. The window's *Temperature limit* box is the same setting |
| `--accept-high-limit` | (3.1) Allow a `--limit` above 100 °C: the card is near its own throttle and critical point there, and SRS only stops at the value you set. In the VRAM search (GPU Burnin watches the memory's own sensor only with its VRAM load) the memory's limit is capped the same way at the memory's own critical temperature minus 5 °C (never below 100 °C), and `--plan` says so |
| `--override-lact` | While LACT runs: test anyway (only when the administrator allows it) |
| `--without-service-watch` | Search although SRS's GPU service's reset watch does not listen (`burner events` shows it). **Less safe**: the service cannot wait for quiet after a GPU reset before it writes or puts the card back, and the search sees resets only in the kernel log and the test's own checks; it says so at the start. Without this option such a search does not start (exit 2). The window never offers it |
| `--plan` | Show the values and limits; change nothing (no file or folder is made; it also works while a search runs) |
| `--yes` | No last question (the warning is still printed); without a terminal it is required. Without `--events` the plan is shown first, and the search that runs is the plan that was shown: the same card (also without `--pci`) and the same values - when the card or its values changed meanwhile (another card picked, another program changed this one), it does not start (exit 2, nothing changed) |
| `--run-id NAME` | The run's name (letters, digits, `-`; the window names its runs). A name used before - its run record, event log, messages or result is still there - is refused (exit 2, nothing changed), so an older checked result can never sit beside a newer run of the same name |
| `--events` | One JSON line per event on standard output (the window's event stream; see below). The warning is printed on standard error |
| `stop` | Ask the running search to stop (SIGTERM): it ends its step at once; its session puts the start values back (the service waits for quiet first after a reset). Only a search that holds the lock is asked; the lock file's process id is cleared when a search ends, so an old id is never signalled. `stop` takes nothing after it: `stop --help` prints the help and stops nothing, any other word is a wrong option (exit 2, nothing stopped) |
| `forget-crash` | Forget a step that never finished (it warns: that value was not proven safe). It takes the search lock first: while a search runs it removes nothing (exit 1). Exit 2 when you kept a step (did not forget it) |

Exit codes: **0** a suggestion was found (checked or not) and the card reads its start values again, **1** the search
ended without one (or with only a partial one) or the card is not confirmed back on its start values (the summary says
so), **2** it did not start
(nothing was changed: a wrong option, no agreement, cancelled, another search running, (3.2) a Core Cycler run going
in any SRS window or terminal - "the Core Cycler is running; wait for it or stop it in its window or terminal" (`--plan`
still works) -, no automatic return for the card, LACT, no service; new in 3.0: the service's reset watch does not listen (see `--without-service-watch`), the
service could not note the search's session in its state folder (`kept_on_disk` false: a restart of the service would
forget it), or a folder of the search's files cannot take a file - the state folder `~/.local/state/srs`, its
`burner-runs`, or `~/.local/share/srs/burner-results` - which is tried before the session opens). One search at a
time.

The event lines (`--events`, and always in `~/.local/state/srs/burner-runs/RUN.jsonl`): `search_start` (values,
card, limits, kernel_watch; `now`: the card's value of the searched setting at the start; 3.1.0: `final_load_s` and
`final_pause_s`, one load of the final check and the pause after it; 4.2.1: `pulse_on_s` and `pulse_off_s`, 0 for a steady load), `step_start`, `sample` (step_t_s, gflops, errors, hot_c, power_w, clock_mhz), `step_result`
(verdict pass / fail / none / limit, failure, detail, seconds, gflops, errors, hot_c, power_w), `quiet_wait`, `step_back`,
`final_check`, `final_result`, `note` (text), `session_end` (ok, pending; `service_gone` when the service stopped
running), `search_end` (ending completed / failure / limit / no-verdict / not-started, failure, last_good, suggestion,
partial_suggestion, checked, returned, service_gone, text, start_value, end_value; 3.1.0: `final_passed` and
`final_total`, the final check's loads that passed and the planned loads, when it began - after a Stop during it
the run record's `final_check` and summary also say *N of M loads passed*; and `final_check_end` (also in the run
record, empty there otherwise): why the final check that was asked for did not pass - `stopped`, `temperature-limit`,
`service-gone` or `session-ended`. When the steps ended on a failing value, `ending` stays `failure` with that step's
failure word (the safe return and the suggestion depend on them), so `final_check_end` is the one to read for a Stop
during the final check; a search that did not start has no `returned`:
it changed nothing). `step_back` has `ok` and, when it failed, `detail`. Every line has `event`, `t_s`
(seconds since the start) and `run`. Failure words: compute-errors, kernel-reset, service-reset, no-answer,
device-lost, runtime-error, timeout, crash, card-gone, temperature-limit, stopped, not-started, setup-error,
session-ended, refused, apply-failed, other-card-reset, unknown-card-reset, service-restarted, kernel-log-gap, service-gone, stuck,
session-unconfirmed, card-unreadable, files-unwritable, load-too-short; for the overclock and the efficiency search also speed-drop,
no-speed, no-power, power-implausible; for the VRAM search also vram-errors, memory-errors, bandwidth-flat,
bandwidth-fell, no-bandwidth, probe-changed, vram-incomplete, memory-counters-unclear (its `step_result` lines carry
`bandwidth_gbs`, `probe_mb` and `probe_reps`, its `sample` lines `bandwidth_gbs`).

A search is confirmed back on its start values when the session's return worked and the card reads them: each value
is compared only when it was readable at the start, and the search's own value must read back (so a card without a
voltage-offset line, or the efficiency search, can be confirmed back too).

**Did the undervolt take effect? (4.2.1)** The driver's file shows the value SRS wrote whether or not the card runs it
(on Linux before 7.3.9 the voltage offset could be dropped silently, drm/amd issue 5935), so the undervolt search
measures it with the load it runs anyway: GPU Burnin reports the card's core voltage (`vddgfx_mv`), and when the search
begins at 0 mV its first step is the measurement without an offset. After every later step that passed it compares the
voltage **at the same core clock** (a card held by its power limit may run a higher clock with an undervolt instead, so
the voltage is never compared across clocks) and says one line: *the undervolt took effect* (at least half the offset
measured), *may NOT be active* (about the same voltage as at 0 mV), *unclear*, or why it **cannot tell** - the search
did not begin at 0 mV, the card reports no core voltage, too few samples at the same clock, or an offset under 20 mV
(smaller than the reading varies). It never makes a step fail and adds no load of its own; with a pulsed load only the
full-load parts count. The run record's `undervolt_check` has `result` (`lower`, `not-lower`, `unclear`,
`cannot-compare`), `value` (the deepest step compared), `measured_mv` and `text`.

Files: the run record `~/.local/state/srs/burner-runs/RUN.json` (format `srs-burner-run` 1: plan, every step, the
card at the start and the end), `RUN.log` (GPU Burnin's messages), and with a suggestion the **result record**
`~/.local/share/srs/burner-results/RUN.json` (format `srs-burner-result` 1: the card's PCI address and ids, `values`,
`checked`, `checked_by`, `other_values_during_search`; the overclock's also `suggested_cap_mhz` and
`past_cap_confirmed`; the efficiency's also `factory_power_w`, `start_power_w`, `keeps_percent` and `measured`, the
numbers behind the suggestion) that `burner profile import-result` makes a profile of. A record that could not be written is said
("Warning: the run record ... could not be written"), and its path is then not printed.

```
$ sysreport-search burner search undervolt --plan
Find a safe undervolt on Made-Up Radeon RX Test (PCI 0000:0c:00.0)
  values (12): 0, -10, -20, -30, -40, -50, -60, -70, -80, -90, -100, -110 mV
  per step: 60 s of SRS GPU Burnin (vulkan), stop at the first failure
  temperature limit: hotspot (junction) 95 C (a temperature stop ends the search without a verdict)
  the card's own critical temperature: hotspot (junction) 112 C, so the limit can be set up to 107 C (above 100 C with --accept-high-limit)
  the deepest value SRS's GPU service writes: -110 mV; suggestions never past -110 mV
  suggestion: the deepest value that passed, 20 mV back toward factory
  final check: 600 s of load at the suggestion, in 60 s load / 15 s pause cycles
  at most 1320 s of GPU load (22 min); the card ends on the values it has now
Nothing was changed.
$ sysreport-search burner search undervolt
... (the plan, the warning, then: Type yes to start the search) ...
Step 1 of 12: 0 mV, 60 s of GPU Burnin ...
  passed (65 s)
...
Step 7 of 12: -60 mV, 60 s of GPU Burnin ...
  FAILED: wrong results - 7 wrong results (65 s)
Stepped back to -50 mV, the last value that passed
Final check, load 1 of 10: -30 mV, 60 s of GPU Burnin ...
...
Result: suggested -30 mV (checked); deepest value that passed -50 mV; ended at the first failure
$ sysreport-search burner history
```

#### `burner search overclock` - Find a safe overclock (3.0)

**In plain words:** the same search as `burner search undervolt`, upward on the **core clock offset**: 25 MHz
more at every step, GPU Burnin at every step, until a step fails **or the card gets slower instead of faster**.
Then the last value that passed, minus a 50 MHz margin, gets a final check, and the card ends on the values it had.

> **It can crash the PC or the graphics driver, and overclocking can shorten the card's life and void its
> warranty.** Save your work first. The warning is printed before every search.

**What it never does:** it changes ONLY the clock offset. It never raises the power limit, never raises the
voltage (it sends neither), and SRS never suggests more power.

| Option | Default | What |
|---|---|---|
| `--start MHZ` | the card's offset now, or 0 | The first value (never below 0) |
| `--step MHZ` | 25 | 10 to 100 |
| `--to MHZ` | the service's clock ceiling (+1000 MHz) | The last value the search may reach; also the number typed at the pause |
| `--margin MHZ` | 50 | 25 to 200; the suggestion is this much below the highest value that passed |
| `--drop PCT` | 2 | 1 to 10: a step this much slower than the step before ends the search (`speed-drop`); so does a step twice that much slower than the fastest step so far |
| the others | | `--seconds`, `--final-check`, `--final-load`, `--final-pause`, `--backend`, `--limit`, `--override-lact`, `--without-service-watch`, `--plan`, `--yes`, `--events`, `--pci`: as for the undervolt |

`--confirm` is **not** taken (exit 2): see the pause.

**The pause at the suggested cap (+500 MHz).** Before the first value above +500 MHz the search stops, keeps the
card on the last value that passed (with its marker on disk, its session's heartbeat going and both reset watches
read) and asks for a **typed number: its own last value**. This is the typed confirmation *Try a setting* asks
for a clock offset above the cap.

- On a terminal it asks there - only when both its input and its output are the terminal the search runs in the
  foreground of (with the output going to a file it prints the hint to use `burner search continue` instead). Type
  the number, or press Enter (or type `no`) to end the search at the cap. A line longer than 79 characters is not
  the number (the whole line is discarded). After Ctrl-D the search says the terminal gave up; then only `burner
  search continue` or the window can answer.
- From another terminal, or for a search started with `--events` or without a terminal:
  `burner search continue --confirm to=MHZ` (the number), or `burner search continue --no`.
- **Nothing given before the pause answers it**: not `--yes`, no option, no file that was there before, and
  nothing typed ahead on the terminal (what was typed before the question is thrown away right before it is asked).
- No answer in 10 minutes: the search ends at the cap (ending `cap`), with the suggestion from the values up to
  there and its final check. Exit 0 when that gave a suggestion.
- A GPU reset while it waits is a failure of the value the card waited on. A search killed (or a lock-up) while it
  waits leaves a note that says so (*... while it waited at the suggested cap with the card on that value (it had
  passed its step)*); the next overclock search stops one step below that value.
- A value above the cap is sent to SRS's GPU service only after the number was typed, and the service itself
  refuses one without that mark.

A suggestion above +500 MHz exists only after that typed number. The run and result records say so
(`past_cap_confirmed`; the `search_end` event carries `past_cap`), and a profile made of it still asks for `--confirm clock=MHZ` when applied, cannot be the
start-up profile and cannot be saved for LACT.

New words in the records and events: failure `speed-drop` (a failure: the search ends, the suggestion comes from
the values before it), `no-speed` (no verdict: the step test reported no speed, or one that is not a finite number
or is above 100 million (10^8) GFLOPS); ending `cap`; events `pause` (`value`, `to`, `cap`, `wait_s`) and `pause_end`
(`confirmed`); the run record's `plan` has `suggested_cap` and `drop_percent`.

The speed rule compares each step with the step before and with the fastest step so far. The first step is the
offset the card has now, so a card that is already past its useful point there cannot show it: use `--start 0` for
a full comparison.

#### `burner search efficiency` - Find best efficiency (3.0)

**In plain words:** a table, not a hunt for a failure. SRS sets a few **lower** power limits, loads the card with
GPU Burnin at each, measures the speed and the power the card draws, and suggests the limit that did **the most
work per watt** while keeping 90 % of the first row's speed.

**It only lowers the power limit.** Every value is at or below both the limit the card has now and its factory
limit. SRS never suggests more power. Nothing else is changed. No typed number is needed; `--margin` is refused
(exit 2), and so is `--confirm` except `--confirm start=W` (3.1.0, below).

**3.1.0 - a start above factory** (the author's request: "I wish I could test over 304"). On a card whose power limit
NOW is above its factory limit (LACT set 374 W on a card with a factory 304 W, for example), `--start W` may be
above factory - at most the limit the card has now, never above the card's maximum - when the same number is typed
again: `--confirm start=W`. Without it the start is refused and the message says how (exit 2); `--confirm start=`
without `--start`, or with another number, is refused too. Above factory the card draws more power and runs hotter:
this can overheat or damage the graphics card, its power cables and connectors, and the power supply; warranty may not
cover it; it is your decision and your responsibility. The search still only goes down from its start; every row
above factory is sent with `above_factory_power` (SRS's GPU service refuses it otherwise); the first row is the
speed reference; **only a row below the factory limit is suggested**. The plan says so ("no value above 374 W, the
start you typed to confirm it ..."); the run record's plan has `start_above_factory_confirmed: true`. A card at or
below factory: a start above the limit now is refused as before.

```
sysreport-search burner search efficiency --plan --start 374 --confirm start=374
sysreport-search burner search efficiency --start 374 --confirm start=374
```

| Option | Default | What |
|---|---|---|
| `--start W` | the lower of the limit now and the factory limit | A higher value is refused - 3.1.0: except, on a card above factory, up to the limit now with `--confirm start=W` |
| `--confirm start=W` | - | 3.1.0: the `--start` value typed again, for a start above the factory limit |
| `--to W` | the higher of the card's lowest power limit and half of its factory limit | Lower than that only down to the card's lowest power limit; never below 1 W |
| `--step W` | a fifth of the way to the last row (about six rows) | 5 to 200 |
| `--keep PCT` | 90 | 50 to 100: the share of the first row's speed a suggestion must keep |
| the others | | as for the undervolt |

Every row runs. A row that fails (wrong results, a reset, ...) ends the search with **no suggestion**: lowering
power does not make a card unstable, so the card is not stable as it is set now. Stop or a no-verdict ending gives
no suggestion and no partial one; so does an ending at a limit of SRS's GPU service (ending `limit`): only a whole
table (ending `completed`) gives a suggestion. `no-power` = a row without a power reading (no verdict).
`power-implausible` = the power readings do not fit the row's power limit (no verdict): the mean draw is below 30 %
or above 110 % of the row's limit, or the readings cover less than half of the row's samples or stop before half of
the row. A speed that is not a finite number or is above 100 million (10^8) GFLOPS is `no-speed`. A card that reports no
power draw, or no factory power limit, is not searched (exit 2). At the end the text shows the table (power limit,
GFLOPS, watts drawn, GFLOPS per watt, share of full speed).

If the card's limit was above factory when the search began (for example 374 W of a factory 304 W), the plan, the
start message and the summary say so in one line: the table starts at 304 W, and the share of full speed is
measured against 304 W, not 374 W. The session's return puts that limit back at the end. That is the card's own
start value, above factory, not a suggestion; it may read up to one percent step lower, as the driver keeps such
limits. Set the limit to factory before the search to avoid that write.

The run record's `plan` has `origin`, `factory_power_w` and `keeps_percent`; the result record has `factory_power_w`,
`start_power_w`, `keeps_percent` and `measured` (the numbers behind the suggestion).

#### `burner search vram` - Find best VRAM speed (3.0)

**CAN CRASH THE PC OR THE GRAPHICS DRIVER. Video memory clocked too fast can give wrong data without any error
message, and overclocking the memory can shorten a card's life and void its warranty. Save your work first.**

**In plain words:** SRS raises the card's highest memory clock step by step. At every step GPU Burnin's **VRAM
pattern** load fills most of the free video memory with changing patterns, reads every value back and compares it
(it stops at the first wrong value), and then a **bandwidth probe** measures how fast the memory is (the median of
seven timed runs of copies). Graphics memory sends data again when it arrives wrong, without an error message: memory
clocked too fast often shows no wrong value at all - it only gets slower. So a step ends the search when it finds a
wrong value **or when its bandwidth is not clearly higher than at the best step before**: a step passes only when its
bandwidth beats the best step before by **more than 0.5 %**, or by more than a quarter of the memory clock's own rise
in percent when that is more (a 100 MHz step at 1375 MHz needs more than 1.82 %). Otherwise it fell or stopped rising
(`bandwidth-fell`: more than 1 % below the best; `bandwidth-flat`: anything else up to the needed rise; both are
failures of that step). A marginal rise is not measured again: it counts as flat, the careful side. The suggestion is **one step below the step with the best
bandwidth** - never the start itself - and it gets the usual final check (the VRAM pattern load again; the
bandwidth is not judged there).

**It changes only the highest memory clock** (`mclk_max_mhz`, the driver's OD_MCLK "1:" line), inside the driver's
range: never the power limit, the voltage or the core clock, and not the memory timings (Linux offers no control for
them). It starts at the memory clock the card has now: SRS cannot read the factory memory clock, so if another
program raised it, go back to factory settings first. **It always starts at the card's present memory clock and only
goes up (3.1.0).** A start **above** it is refused ("the start (N MHz) is above the memory clock the card has now (M
MHz): this search starts at it, so its first step is never a jump and its first bandwidth is a clean reference"), and
so is a start **below** it ("the start (N MHz) is below the memory clock the card has now (M MHz): Find best VRAM speed
starts at the card's memory clock now and only goes up - it never lowers it ..."; exit 2, nothing written). 3.0
allowed a lower start and sent it as its first step: on the author's RX 9070 XT that one change (1375 -> 1259 MHz)
froze the PC. The first step measures the card as it is **without a write**, so the first change is always one step
up; the plan says so ("from 1375 MHz up to 1475 MHz: only up, never below 1375 MHz. The first step measures the card
as it is (nothing written); the first change is one step up, to 1425 MHz") followed by "CAUTION: changing the VRAM
speed can freeze the whole PC on some cards ... save your work first". The search's tuning session is begun "memory
clock up only" (`"memory_clock_up_only": true`), so SRS's GPU service itself refuses any lower memory clock, and going
back to factory settings, until the search ends (`below-start`). A card that does not
show its present memory clock is never searched, also with `--start`. Like every search it does not start while LACT
runs ("LACT is running and controls this card ..."; `--override-lact` when the administrator allows it), or while
another program left a value outside SRS's limits in the card's table (for example LACT's −121 mV, below the −110 mV
floor): "SRS's GPU service could not put this card back by itself if the search died ...". Go back to factory settings
(or bring that value inside the limits) first. No typed number is needed (the value stays inside the
driver's range); `--confirm`, `--margin`, `--drop` and `--keep` are refused (exit 2), and so is a back end other than
Vulkan (the VRAM pattern load is built for Vulkan only).

| Option | Default | What |
|---|---|---|
| `--start MHZ` | the card's present highest memory clock | Must be the card's present memory clock (3.1.0): a lower or a higher start is refused. Also not below the card's lowest memory clock (OD_MCLK "0:") or the driver's range |
| `--to MHZ` | the driver's highest memory clock | Higher is refused |
| `--step MHZ` | 25; above a start of 2500 MHz 1 % of the start rounded up to 5 MHz (30 at 2518 MHz) | 5 to 100, and at least 1 % of the start (twice the 0.5 % a step must gain): at 1375 MHz at least 14 MHz, at 2518 MHz at least 26 MHz; the message names the smallest step. The default is the smallest step that works, rounded up to 5 MHz, so a card above 2500 MHz can start a search without `--step`; `--step 0` is refused ("--step 0 is not a step; leave --step out for the search's default step"). The step is also the margin: the suggestion is one step below the best |
| `--limit C` | 95 | As for the undervolt. With the VRAM load GPU Burnin also watches the memory's own sensor when the card has one; a step that reaches the limit ends the search without a verdict |
| the others | | as for the undervolt (`--seconds`, the final-check options, `--limit`, `--plan`, ...) |

At least three values are needed (the start, the suggestion and the best): fewer are refused. A step that never
finished that would leave fewer than three is refused too ("... Forget that step first (it was not proven safe), or
use a smaller step (--step)"), and so is a note of a step below the card's memory clock now (3.1.0: "... below the
memory clock the card has now - never finished ... Forget that step first"). With `--step 50` on a card at 1375 MHz
whose driver allows 1500 MHz the values are 1375, 1425 and 1475 MHz: 1500 MHz is less than a whole step above 1475
MHz and is not tested. `vram-errors` = wrong values read back from video memory (GPU Burnin's exit 11, or errors with exit 0).
`memory-errors` = the card's memory error counters rose (only on cards whose driver offers them: amdgpu's
`ras/umc_err_count`; most desktop cards have none, and the plan says so; only the VRAM search reads them). They are compared across the **whole**
search against the last good reading: a rise during a step or between two steps fails it. `memory-counters-unclear`
= the counters could not be compared ("the memory error counters could not be compared (no verdict)"): they became
unreadable after a good reading, appeared in the middle of the search, or went down. Counters that are never
readable in a search (no file, or "Query currently inaccessible" all the time) are not judged. `vram-incomplete` =
the VRAM pattern load did not read all of the filled memory back ("the VRAM pattern load did not read all of the
filled memory back (no verdict)"): GPU Burnin ended with `"end":"incomplete"`, or a "pass" came without one whole
pass and the closing check (also in the final check). `no-bandwidth` = the step passed but its probe gave no
bandwidth, or did not say its buffer size and its copies (no verdict). From the second step on the search passes
`--probe-reps N` to GPU Burnin: the copies per timed run of the first step that passed, so the probe is the same in
every step. `probe-changed` = the probe used another buffer size or another count of copies than the steps before
(no verdict). A bandwidth must be the whole JSON value as a number (`612.5abc` is not one), at least 0.01 GB/s and at
most 100 000 GB/s. The temperature limit, also on the memory's own sensor, ends the search without a verdict
(`temperature-limit`). A bandwidth failure, like a pass, counts only
when the session and the memory clock are confirmed after the step (else `session-unconfirmed`, no verdict). After
Stop or the temperature limit a partial suggestion may be given (one step below the best so far, never the start).
At the end the text shows each memory clock with its bandwidth and result, the best step and the suggestion. If the
card disappears before a step, the step before it is withdrawn and is no longer named as the best bandwidth (summary
and `best_mhz`). A step that never finished is the VRAM search's own note: the next VRAM search stops one step
**below** it. Besides the memory clocks, the plan prints a line on the memory error counters, `memory temperature: the card reports one;
GPU Burnin stops a step at the temperature limit on it too` (or `the card reports none, so only the hotspot (or
edge) is watched`) and `faster means: more than 0.5 % above the best step before (or a quarter of the memory clock's
rise, if more)`.

The run record's `plan` has `load` (`vram`), `noise_percent` (1: a bandwidth more than 1 % below the best is said as
`bandwidth-fell`, anything else that is not a big enough rise as `bandwidth-flat`; both fail), `min_gain_percent`
(0.5: the smallest rise a faster step needs), `memory_error_counters` and `memory_temperature` (`true` when the card
reports its memory's own temperature); each step has `bandwidth_gbs`, `probe_mb` and `probe_reps`. The result record
has `start_mclk_mhz`, `best_mhz`, `best_gbs` and `bandwidth` (each step's memory clock, bandwidth and verdict - the
curve); its `checked_by.step` and `checked_by.margin` are the step. `burner profile import-result` takes a VRAM result
only when its memory clock is above `start_mclk_mhz` and exactly one step (`checked_by.step`) below `best_mhz`.

Example:

```
sysreport-search burner search vram --plan
sysreport-search burner search vram --to 1450 --seconds 60
```

#### `burner search continue` - answer the pause of an overclock search (3.0)

`burner search continue --confirm to=MHZ` confirms going past the suggested cap for the search that is waiting now
(MHZ must be that search's last value: the command checks it, and so does the search). `burner search continue
--no` ends it at the cap. It says **Sent**, then waits up to about 3 seconds for the search's own outcome and prints
it (*The search took the typed number: it goes on past the suggested cap ...*, or *The search ends at the suggested cap ...*).

- **The first confirmation stands**: a second one is not taken ("An answer for the search RUN was already sent (the first one stands); this one was not sent.").
- **A decline always wins** over a confirmation the search has not read yet.
- The answer is a small file for that one run in `~/.local/state/srs/burner-runs/` (`RUN.answer` for a
  confirmation, `RUN.decline` for a decline), read once by the search. Left-over pause and answer files are removed
  at the next search's start.

Exit codes: **0** the search did what was sent; **1** no search is waiting, the number does not match (nothing is
confirmed then), the answer could not be written, the search did the other thing, or it has not answered within
the wait ("The search has not answered yet (it reads answers four times a second). Its terminal or page, or burner
history, shows what it did.");
**2** a wrong option.

#### `burner search forget-crash [undervolt|overclock|efficiency|vram]`

Each search keeps its own note of a step that never finished. Without a word, every search that has a note is
shown and asked about in turn; with a word, only that one. An overclock or VRAM search stops one step **below** its
note, an undervolt or efficiency search one step above. A marker SRS cannot read blocks every search and is asked about
once per search: forgetting it for one keeps the "unknown value" note of the others. Exit 0 forgotten (or nothing
noted), 1 a search runs or the note could not be removed, 2 a step was kept (or a wrong option).

#### `burner history` - the searches that ran (3.0)

Lists the run records, newest first: when, which kind, which card, the range (each in its own unit; the column is as
wide as its longest range; for the efficiency search the last planned row; the VRAM search in MHz), the result. `--json` gives a list of
objects (`run`, `kind`, `started`, `card`, `start`, `stop`, `step`, `seconds`, `steps_done`, `last_good`, `suggestion`,
`partial_suggestion`, `checked`, `ending` (also `unfinished`: a search that runs, or one that ended without its last
record - a lock-up), `failure`, `summary`, `quick_tune`). A run of Quick tune's **Test...** (`quick_tune` "test", search
column `test`) or **Stress test the plan...** ("plan-stress-test") is listed as such - "Quick tune test at -50 mV: passed
(not a search: no suggestion)" - with `suggestion` null: it is never offered as a search result. It only reads. Exit 0.

#### `burner profile` - SRS Burner's profiles (3.0)

A profile is a named set of values for one card (any of `voltage_offset_mv`, `sclk_offset_mhz`, `mclk_max_mhz`,
`power_limit_w`; a value it does not name stays as the card has it), a tier label and how it was checked. One file
each: `~/.config/srs/gpu-profiles/NAME.json` (`XDG_CONFIG_HOME`; format `srs-burner-profile` 1, mode 0600). Names: 1 to
48 of letters, digits, space and `- _ . + ( )`; two names that differ only in case or punctuation are the same profile.
Only `apply` changes the card; the others read or write your own files. `--yes` skips the last question (without a
terminal and without it nothing is written or sent).

| Command | What it does |
|---|---|
| `list`, `show NAME` | The profiles; `[START-UP]` marks the start-up profile - only when it is yours and the values the service keeps are the profile's own; a file changed after it was chosen shows "the START-UP profile of this name has OTHER values" (the service applies what was chosen then). With more than 200 profile files it lists 200 and says how many were not read (`--json`: `name`, `card`, `values`, `tier`, `checked`, `checked_by`, `checked_with`, `source`, `note`, `file`, `startup`). `show` also prints what a profile from a search was *checked with* |
| `save NAME --from-card` | A new profile from the card's values now (all four, also a power limit another program raised: applying it later asks for the typed number); *not checked* |
| `save NAME --voltage-offset MV ...` | A new profile from typed values (only those named); *not checked*. `--tier`, `--pci`, `--replace` (overwrite a profile of that name; over your start-up profile it turns the start-up profile off first, because the new values are not checked). Typed values are command line only: the window has no such button |
| `import-result RUN\|FILE` | A search's **result record** (Find a safe undervolt, Find a safe overclock, Find best efficiency, Find best VRAM speed; only the value that search finds - a clock offset above +500 MHz only when its record says the number was typed at the pause, a power limit only at or below the card's own factory limit, a memory clock only above the memory clock its search started from and exactly one step below its `best_mhz`) (`~/.local/share/srs/burner-results/RUN.json`; `burner history` names the runs; a Quick tune Test... or plan stress test is refused: it is not a search) becomes a profile with **only the value the search found** (`other_values_during_search` is never set by it), *checked* when its final check passed. The other values the card had during the search are kept as **checked with** (`checked_with` in the file, and in the note). It prints the profile and asks. A result that names a value its search does not find is refused, and so is an undervolt deeper than −110 mV. `--name` (default: the search's name and the run's time, for example `overclock 20261126 101010`) |
| `apply NAME --until-exit --yes -- COMMAND` | The launch-option helper's line: the profile on the card while COMMAND runs, then back (see `burner launch-options` below) |
| `apply NAME` | The profile's values as one change, exactly as `burner apply` (the same warnings, `--confirm WHAT=VALUE` past a rated limit, `--override-lact`, the agreement, the sandbox reason first). The card must be the profile's (PCI address and all four ids): `--pci` is not taken. For a *checked* profile the warning's last line says how it was checked ("From a checked profile. Checked: ... No test proves a value stable in every program.") instead of "This value has not been checked on your card." - but only when the card's values that the profile does not name fit what it was *checked with*: if the card's voltage offset is **lower**, its core clock offset or memory clock **higher**, or its power limit **different** than during the search, SRS says so plainly and this apply counts as **not checked** (with every warning of an unchecked change). Example: after an undervolt profile of −90 mV, an overclock profile found at 0 mV is not checked. A checked profile without `checked_with` (made by an earlier SRS 3.0 test build) counts as not checked |
| `rename OLD NEW`, `tier NAME T`, `delete NAME` | The file only. Renaming or deleting the start-up profile turns the start-up profile off first (a rename onto a name that exists is refused before that, so it stays on) |
| `save-for-lact NAME` | Writes a **new** file `~/.local/share/srs/lact-export/LACTNAME.yaml` (`XDG_DATA_HOME`) with a `profiles:` entry for LACT: the values the profile names (`power_cap`, `max_memory_clock`, `gpu_clock_offsets: 0:`, `voltage_offset`), the card's fan settings copied unchanged from LACT's main settings (below), and never a performance-level setting, under the card's key as LACT's file has it (only a key with this card's four ids and its address, any case; a key of another card at the same address is never used and is named in a note), else `VVVV:DDDD-SSSS:ssss-PCI`. The file's comment *Passed SRS's final check* says how it was checked and only together with which other values (*checked with*; no for a profile that does not say). While that profile is chosen, LACT uses only these values for the card (in LACT 0.10.1 a profile's `gpus:` replaces the main one; not tried with a real LACT): LACT's power limit and other settings are not taken over unless added to the entry, except the fan: the fan settings of LACT's main settings for this card (`fan_control_enabled`, `fan_control_settings`, `pmfw_options`) are copied into the entry unchanged, so the fan stays as it is (SRS never makes up fan values); when there are none, the entry has none and LACT then leaves the fan to the card. The `Fan:` line says which. Default name `srs-<profile>-<YYYYMMDD>`; `--lact-name` 1 to 64 of `a-z A-Z 0-9 - _ .` (written in quotes, so `true` or `123` stays a name). SRS tests every value as if LACT did not run and with no confirmation. Refused (exit 1, nothing written): a value outside the card's ranges, below SRS's floor or above its ceiling, a raised voltage, **a power limit above factory, a clock offset above the suggested cap (+500 MHz)** - a file cannot carry a typed confirmation - a card that is asleep (its ranges cannot be read); a name LACT's `/etc/lact/config.yaml` already has (every name is compared, and the file is read again right before writing), a LACT file that cannot be read or is not written the way LACT writes it (Windows line ends, tabs, flow style, several documents: SRS cannot tell its names), an existing file of that name. A card that is not in this PC: exit 2. A value outside SRS's limits that another program left in the card's table, and that the profile does not name, is refused too (SRS does not know whether the card keeps it beside the profile's own when LACT switches to it): put it inside the limits first, or name it in the profile. A copy of LACT's file is kept first (`lact-backups`). **SRS never writes LACT's file and never restarts LACT.** To use it: keep a copy of `/etc/lact/config.yaml`, add the entry under `profiles:` as the administrator, choose the profile in LACT. **Not yet tried with a real LACT: keep the copy, and if LACT does not start or does not show the profile, put the copy back** |
| `import-tux-burner` | Reads `~/.config/TuxBurner/auto-uv-profiles/*.json` and `~/.config/PenguinBurner/auto-uv-profiles/*.json` (or `--dir`), shows what it would import and asks. Each AMD profile (its `amd` block) becomes `tb PROFILE-ID` with its voltage offset, core clock offset (when not 0), memory clock, tier and Tux Burner's words as a note; bound to the card at its PCI address. Skipped: a card that is not here; a profile made for **another card model** than the one at that address now (Tux Burner's `gpu_identity.pci_device_id` against the card's PCI ids; a file that does not name its model is skipped too; the card's *name* is not compared, because Tux Burner writes the PCI database's name and SRS the driver's); a raised (positive) voltage offset. A number with a fraction is cut toward 0 (−50.9 mV becomes −50, never deeper). **Never checked**; its power limit only in the note. NVIDIA curve profiles: "cannot be imported yet". A profile imported before is skipped. Tux Burner's limits files under `/etc/tux-burner/` are shown, not taken over. At most 200 `.json` files per folder are read, the first by name; how many more were not read is said. Nothing in Tux Burner's folders changes |

Exit codes: 0 done; 1 the service refused or it failed (also: a file that cannot be written, a name that exists);
2 SRS did not ask or write (a wrong option, cancelled, not found, no terminal, the card not in this PC).

#### `burner startup` - the start-up profile (3.0)

One **checked** profile that SRS's GPU service applies again **after each start of the PC - once, after you have
logged in** (never while the PC starts). Off by default. There is one start-up profile per PC: another user's can
only be changed by that user or the administrator. On a PC where **LACT runs or is set to start** it is skipped
every time: use `burner profile save-for-lact` and let LACT apply the values (`on` and `status` say so).

| Command | What it does |
|---|---|
| `status` | What is chosen, on or turned off (and why), whether it was applied (or skipped once after an unclean shutdown) in this boot, the last outcome, the autostart entry |
| `on NAME` | Only a checked profile whose *checked with* values match what the card has right after a start (its factory values: voltage offset 0 mV, clock offset 0 MHz, the factory power limit; the memory clock is not compared, SRS does not know the factory memory clock; a profile without `checked_with` is refused), none past a rated limit (no power limit above factory, no clock offset above the suggested cap, no voltage offset deeper than −110 mV). Prints the warning and asks (type `yes`; `--yes` for scripts); the agreement must exist; the sandbox reason first. Then the service keeps it (`set_boot_profile`) and SRS writes `~/.config/autostart/srs-burner-startup.desktop` (`PROGRAM burner startup run --delay 30`). If that file cannot be written - also from an AppImage, whose program path is gone after a restart - the service is told to forget it again. Choosing it changes nothing on the card now: it is first applied after the next start. If the service had turned a start-up profile off, `on` shows why before it asks |
| `off` | The service forgets it (`clear_boot_profile`) and the autostart entry is removed (also when the service cannot be asked). **The card is not changed**: to get it back at once use `burner restore stock`, or restart the PC |
| `run [--delay S]` | What the autostart entry runs: waits S seconds (default 30, 0 to 600), compares the profile's *checked with* values with the card as it is then (and skips with the reason, without asking the service, when they differ, or the profile's file is gone or has other values than the start-up record), then asks the service to apply it (`apply_boot_profile`) and prints the outcome: `applied`, `already` (once per boot), `lact-skipped`, `skipped` (a reason that passes: busy, a GPU reset a moment ago, the card asleep, a tuning session, another GPU tool; also while the agreement is not accepted, the limits file cannot be used or the service's state folder cannot be written - it then stays on and is skipped at every login until that is put right; `status` shows the last outcome), `off` (turned off, with why), `failed` (with what became of the card: *the earlier values were put back*, *nothing was committed* or *NOT (fully) put back* and what to do; `status` shows the same, the service's log the writes), or that none is kept. Exit 1 after `failed` and after an `off` this run caused (refused, another card); 0 when it was off already. If the service cannot be asked yet, does not answer in time or is busy, it asks again for about 30 s (this request is what starts the service after login) |

Exit codes: 0 done (`run`: also skipped, off, nothing kept, or not asked because your agreement is missing); 1 the service refused or it failed (`run`: also when
the service could not be asked for about 30 s); 2 SRS did not ask (a wrong option, cancelled, not found, not checked,
past a rated limit, no agreement, no terminal, inside a sandbox).

After a PC that went down without a clean stop of the service while SRS had changed a card in that boot, the service
**skips** the start-up profile **once**, in the next boot (`run` prints `skipped: not applied in this start of the PC
...`, code `unclean-shutdown`; `status` says "This boot  SKIPPED once"): it **stays on**, and the next boot that
follows a clean one applies it again. A profile
that freezes the PC after every apply therefore freezes it every second start until you turn it off. The service
turns the start-up profile **off** by itself (until `on` again): when the kernel reports a reset of the graphics card
(or a card that needs recovery) in a boot in which it was applied, after a start-up apply that began and never ended,
after an apply that failed or was refused for a reason that would not pass by itself, and when another card is at its
PCI address. While LACT runs or is set to start (a `lactd.service` link under `/etc/systemd/system/*.wants/`) it is
skipped, never applied with "test anyway". **After a normal shutdown or restart it stays on**, also when the screen
was frozen and you ended it with a short press of the power button: if it misbehaves, turn it off before you log in
to the desktop (a text console: Ctrl+Alt+F3, log in, `sysreport-search burner startup off`), or remove
`~/.config/autostart/srs-burner-startup.desktop`. It is applied at most once per boot: values lost later to a GPU
reset, hibernate or another program are not put back until the next start. While a start-up profile is on and the
service cannot note in its state folder that it changes a card, it refuses every change (`state-unwritable`) except
`burner restore stock` and `burner fan auto` (they only put the card's own settings back): a freeze after that change would otherwise not turn the profile off. A turn-off that the
service cannot write there is kept and written as soon as it can (until then the next start turns the profile off
again); `burner startup off` then says that the record could not be removed yet (exit 1) - the profile is off
meanwhile, ask again later.

#### `burner fan` - the fan curve and zero RPM (3.0)

```
sysreport-search burner fan [status] [--json] [--pci ADDR]
sysreport-search burner fan curve T:S,T:S,... [--confirm fan=C] [--yes] [--pci ADDR]
sysreport-search burner fan curve --suggest [--pci ADDR]
sysreport-search burner fan zero-rpm on|off [--stop C] [--yes] [--pci ADDR]
sysreport-search burner fan auto [--yes] [--pci ADDR]
```

The card's OverDrive fan settings (amdgpu's `gpu_od/fan_ctrl`, on RDNA 3 and RDNA 4 cards), through SRS's GPU service
only (`gpu_apply_fan_curve`, `gpu_apply_zero_rpm`, `gpu_reset_fan`).

> **A fan curve that is too slow can overheat the graphics card.** A curve slower than the card's own lets it run
> hotter; hotter chips age faster, and a card that runs hot for a long time can be damaged (its chip, video memory,
> power stages). The maker may refuse warranty for damage from running outside factory settings, and a fan curve of
> your own is outside them. This is your decision and your responsibility. **To undo:** `burner fan auto`, `burner
> restore stock`, or switch the PC fully off and on.

| Command | What it does |
|---|---|
| `status` (the default) | Read only: the curve the card's file shows (`T C S %` per point, the hotspot temperature), the driver's range ("the driver shows no range for its fan curve (SRS sets no curve then)" when it shows none), zero RPM and its stop temperature, `hwmon pwm1_enable = N` when a fan program holds the fan at a fixed speed (RDNA 3), the fan now (RPM and %), SRS's fan rules, and whether SRS may change the fan now (and why not). A card that is asleep: "the card is asleep (powered down to save energy): its fan files were not read, and it was not woken". `--json`: `fan_curve` (`T:S,...`), `range` (`null` when the driver shows none), `asleep`, `zero_rpm`, `zero_rpm_stop_c`, `zero_rpm_stop_range`, `pwm1_enable` (`null` without the file), `fan_rpm`, `fan_percent`, `lact_running`, `lact_enabled`, `coolercontrol_running`, `coolercontrol_enabled`, `srs_may_change`, `why_not`, `rules`. The driver does not say whether the card's firmware runs this curve or its own automatic control: SRS does not claim either |
| `curve T:S,...` | Set the curve: **every** point of the card's curve (five on current cards), temperature C : speed %, comma between, no spaces. Checked by SRS first and by the GPU service again (`fan-unsafe`): every point at least **15 %** and inside the driver's range; on or above a line from 15 % at 40 C to **100 % at 85 C**; the **first point at 40 C or lower** (or at the driver's lowest temperature when that is higher: what the firmware does below the first point is not known); temperatures rising, speeds never falling; the **last point 100 % at 85 C or lower** (from there up the curve asks for full speed). Also refused while zero RPM is on with a stop temperature above 50 C or not known (`fan-unsafe`: turn zero RPM off, or set its stop to 50 C or lower, first) and while hwmon `pwm1_enable` is not 2, automatic (RDNA 3: a fan program's fixed speed, `other-service`). It prints the warning, then needs the **typed full-speed temperature** (the curve's first 100 % point): on a terminal it asks, without one `--confirm fan=C` is required; then `yes` (or `--yes`) |
| `curve --suggest` | Print a curve that keeps the rules on this card (`35:30,47:34,60:58,72:81,85:100` on an RX 9070 XT). Changes nothing |
| `zero-rpm on\|off [--stop C]` | Fans may stop when the card is cool (on) or always spin (off); `--stop C` the temperature below which they may stop: **50 C or lower**, inside the driver's range. `on` without `--stop` keeps the card's own stop temperature, which must then be known and 50 C or lower (else `fan-unsafe`: give `--stop`); a card without the stop temperature file cannot have zero RPM turned on (`off` works). The warning, then `yes` / `--yes` |
| `auto` | The card's own fan curve and zero-RPM setting back (`r` in each file) |

**Never while LACT runs or is set to start** (its socket `/run/lactd.sock`, a process whose name starts with `lact`
in any case, or a `lactd.service` link in a `*.wants` folder under `/etc/systemd/system`, `/run/systemd/system` or
`/usr/lib/systemd/system`), **nor while CoolerControl runs or is set to start** (a process whose name starts with
`coolercontrol` in any case - its daemon, helper or window -, or a `coolercontrold.service` link in those places; a
unit file merely installed does not count; a `/proc` that cannot be read counts as running) **and its settings
control a graphics card's fan** (SRS's GPU service reads `/etc/coolercontrol/config.toml`: a `[device-settings.<uid>]`
section with a channel for a device it lists as a graphics card, or does not list; one such setting blocks every
card; settings it cannot read count as controlling, "SRS could not read CoolerControl's settings ..."; a CoolerControl
that only runs case fans does not block the fan; `burner status` has a CoolerControl line): there is no
`--override-lact` for the fan. The service checks both again right before every commit; if one starts in the middle,
nothing is committed (`lact-fan`, `other-service`) and SRS writes nothing more to the fan, not even a set-back. It
also checks Tux Burner's service and CoreCtrl's helper again there, as before every other commit (`other-service`;
not for `burner fan auto`, which only moves the fan back). Never on a card that is
asleep (`--wake` is refused). SRS writes only `fan_curve`, `fan_zero_rpm_enable` and
`fan_zero_rpm_stop_temperature`, never hwmon `pwm1` / `pwm1_enable` (read-only on RDNA 4; on RDNA 3 SRS only reads
`pwm1_enable`), `fan_minimum_pwm`, `fan_target_temperature` or the acoustic thresholds. A fan commit sends the
driver's whole OverDrive table, so a value outside SRS's limits in it refuses the change (`foreign-value`). It does not
stage the card's other values again: on Linux before 7.3.9 it can put the voltage offset, core clock offset and memory
clock back to factory while the file still shows them (4.2.1 Known limit; the answer says so). If a
curve did not reach the card as asked, the service puts the card's own automatic fan back; if even that cannot be
written, the card is marked `fan-staged`. A zero-RPM change marks the card before its first write too (the stop
temperature is staged before on / off, so an interrupted change never leaves "on" beside an earlier stop
temperature above 50 C) and the mark goes when the change worked or its earlier values were staged back. While a
card is marked `fan-staged` no voltage or clock change and no power-limit change (raising or lowering: on some
kernels a power-limit write may send the staged values too) is made on it until `burner fan auto` or `burner
restore stock`. The
mark is kept in the service's state folder with the boot's id: a restart of the service keeps it, a restart of the PC
clears it. At its start the service also marks a card whose fan curve is outside SRS's fan rules (it cannot tell a
curve another program set from points left staged) - not for the card's own curve, as it showed right after SRS's
`r` (noted and kept across restarts of the PC, so `burner fan auto` clears it for good), and not for a curve without
a range. The command line opens no tuning session: while an SRS window
of yours holds one, change the fan there. `burner restore start` and a session's automatic return do not change the
fan - with one exception: on a card marked `fan-staged` by an SRS change that did not finish, the automatic return
first puts the card's own automatic fan back, because it could not commit anything otherwise. `burner restore
stock` puts the card's own fan settings back (while LACT or CoolerControl controls the fan it leaves the fan, and the
memory clock, as they are: the voltage and core clock offsets go to 0 and the factory power limit is written; the answer
names what was NOT reset and why - on Linux before 7.3.9 that commit can still put the memory clock back to factory while
the file shows the old value, and the answer says so too. To reset those too: quit LACT or CoolerControl, then `burner restore stock` again).
Profiles carry no fan settings.

**If LACT or CoolerControl own the fan:** leave the fan to that program and set the curve there. Only if you want
SRS to set it instead: `sudo systemctl disable --now lactd.service` (or `coolercontrold.service`) and close
CoolerControl's window. That also ends everything else that program did - LACT's own voltage, clock and fan
settings for the card, CoolerControl's control of your CPU and case fans. There is no "test anyway" for the fan.

**Tested on a made-up card only:** SRS has never changed a real card's fan, and the real system service's write
access to the three fan files is not checked yet. Not checked either: how the firmware follows a curve between and
above its points ("from N C up the curve asks for full speed" is what the curve asks, not a measured fact), when the
fans start again after a zero-RPM stop (the firmware has a start temperature of its own that the driver does not show
and SRS cannot set), and the sixth fan curve point the firmware's table holds but the driver does not show (it shows
and accepts five; what it holds and whether the firmware uses it is not known). Other cards (RDNA 3 too) may have
bugs - please report them.

Exit codes: 0 shown or done; 1 the service refused or it failed; 2 nothing was sent (a wrong option, a curve outside
the rules, no agreement, no terminal, cancelled, LACT or CoolerControl, the card asleep, no GPU service).

#### `burner live`, `burner csv` - live values, limited by, and CSV (3.0)

```
sysreport-search burner live [--pci ADDR] [--seconds N] [--interval-ms MS] [--csv FILE|-]
sysreport-search burner csv RUN|FILE [--out FILE|-]
```

Read only: they never change the card, never ask SRS's GPU service to change anything, and never wake a card that is
asleep. `burner live` finds the card once when it starts; each sample then reads only that card's sensors (no other card, no OverDrive table). A card that may
sleep (its `power/control` is `auto` and no screen is connected to it) is read only every autosuspend delay + 1 s,
so an idle card can fall asleep between two readings; it then prints "paused so the card can sleep - one reading
every N s instead of every M s" on standard error. A reading a sensor cannot mean is left empty.

| Command / option | What it does |
|---|---|
| `live` | One line per sample: core clock, GPU voltage, hotspot (or edge) and memory temperature, power, fan RPM and %, and **limited by** - what the card's firmware says holds it back now, from its `gpu_metrics` file (`indep_throttle_status`): `power` (PPT, SPL, FPPT, SPPT), `current` (TDC, EDC, APCC), `temperature` (TEMP_*, VRHOT, PROCHOT), `other (the firmware's own reasons)`, `nothing holds it back`, or `not reported` (no file, a layout SRS does not know, one without the field, or one whose header size is not the bytes read); the firmware's names in brackets. As SRS's window shows it in its live strip |
| `--seconds N`, `--interval-ms MS` | How long (1 to 86400 s, default 1: one line) and how often (100 to 60000 ms, default 1000) |
| `--csv FILE` | The samples as CSV into a **new** file (an existing file or a link is never written over); `-` = standard output. Columns: `seconds,clock_mhz,voltage_mv,hotspot_c,edge_c,memory_c,power_w,fan_rpm,fan_percent,limited_by,firmware_reasons` (empty = not reported) |
| `csv RUN` | A search's run record (`~/.local/state/srs/burner-runs/RUN.json`; `burner history` names the runs; or a record's path; a plain file only - a pipe or a link is refused) as CSV. A record that is not whole JSON, has broken steps or more than 4096 steps is refused before anything is written (no file is left), one line per step and per load of the final check: `run,search,value_mv` (`value_mhz`, `value_w`), `final_check,verdict,failure,seconds,gflops,errors,hottest_c,power_w,clock_mhz,watts,bandwidth_gbs,detail` |
| `--out FILE` | A new file (never written over); default and `-` = standard output |
| the voltage / clock chart | Window only: the fold of the SRS Burner tab's live strip draws the core clock against the GPU voltage, with a kept sample set beside it (*Keep these samples as...*, `~/.local/share/srs/burner-samples/NAME.csv`, the same columns as `--csv`). On the command line `burner live --csv FILE` gives the same samples for a chart of your own; SRS's own sample sets can be read as CSV too |

A text that starts with `= + - @`, a tab or a line break is written with a `'` in front (a spreadsheet does not read
it as a formula); a text with a comma, a quote or a line break is quoted (line breaks and tabs become spaces), and a
cell cut at its end keeps its closing quote. The search's kind is such a text too. Exit codes (`live`): 0 done, 1 no
such card, 2 a wrong option, or the file or standard output could not be written; (`csv`): 0 written, 1 not found,
not a plain file or not a whole run record (nothing is written then), 2 a wrong option, or the file or standard
output could not be written.

**Tested on a made-up card only** (and the window under a virtual display): whether a real laptop's graphics card
really falls asleep with the live strip on screen, and *limited by* on a loaded real card, are still to be checked.
Other cards may show something odd - please report it.

#### `burner launch-options` - the launch-option helper (3.0)

```
sysreport-search burner launch-options NAME
sysreport-search burner profile apply NAME --until-exit --yes -- COMMAND [ARG...]
```

`launch-options` **only prints** the text for a game's launch options; it never edits Steam's or any launcher's
files:

```
Steam (Properties > Launch options):
  sysreport-search burner profile apply 'NAME' --until-exit --yes -- %command%
Other launchers (a wrapper or command prefix before the game's command):
  sysreport-search burner profile apply 'NAME' --until-exit --yes --
```

From an AppImage (`$APPIMAGE` names a file, and this program runs from inside that AppImage: its own file is in
`$APPDIR`) the line starts the AppImage instead of `sysreport-search`. A path that is not a plain word is put in
single quotes (a folder such as `R&D (x)` works); a path with a single quote, a `%` or a control character is
refused. A profile whose name starts with `-` or `.` cannot be used in a launch line (other unsafe characters cannot
be in a profile name at all); a profile that does not exist is refused too (exit 2).

`profile apply NAME --until-exit --yes -- COMMAND` is the line itself: it applies the profile as `burner profile
apply` does (the same checks) **in a tuning session of its own**, starts COMMAND, sends the session's heartbeat while
it runs, and when it ends puts back what the driver's table showed before (`tuning_session_end` with `restore
start`). If this program is killed meanwhile, SRS's GPU service puts that back by itself after its quiet wait.
**COMMAND always runs:** when the profile is not applied (no agreement, LACT runs, a value past a rated limit, no
service, a refusal) it runs on the card's present values, the reason is printed on standard error, and a session that
was begun is ended at once. Everything this line prints goes to standard error, never to COMMAND's standard output.
SIGINT, SIGTERM and SIGHUP sent to this program alone are passed on to COMMAND once; one the terminal sends to both
(Ctrl-C) is not sent a second time. Everything after `--` belongs to COMMAND: a game's own `-h 1080` or `--help` is
passed to it and never read as SRS's `--help` (3.0). The heartbeat goes to the service every 5 s whatever an
earlier status answer said: one slow status answer while the game loads no longer stops it (before, the service then
gave the session up and put the start values back in the middle of the game).

Cases to know: a launcher that starts the real game and exits at once ends the session at once (the card goes back
while the real game runs - put the line in front of the game's own program); a second game while the first runs is
*NOT applied* (one tuning session at a time) and runs on the first game's values until the first ends, then on the
card's values from before; after COMMAND ends this program can wait up to the quiet wait plus 60 s for the outcome,
so Steam may show the game as running a little longer; if SRS's GPU service is gone while COMMAND runs, the card may
still run the profile - when the service runs again within 10 minutes it puts the card back after its quiet wait,
later it does not (check `burner status`, use `burner restore start`). When the service **answers** that putting the
card back failed, the line says `putting the card back FAILED (CODE): ...` with the service's own words and the way
back (`burner restore start` or `burner restore stock`): the service does not try again then. The same is said when
the profile was not applied but its session had begun (its end is reported too; the program is not kept waiting for
an outcome then). `--confirm` and `--override-lact` are refused
with `--until-exit` (a launch line is for a profile inside the rated limits, with LACT not running); a command after
`--` without `--until-exit` is refused. Exit code: COMMAND's own (128 + N when signal N ended it, 127 when it could
not be started); 2 for a wrong option (then COMMAND is not started). **Not yet tried with a real Steam** (only run
by a shell, and on a pseudo-terminal for Ctrl-C).

Examples:

```
$ sysreport-search burner status
$ sysreport-search burner status --all
$ sysreport-search gpu-tune status --pci 0000:03:00.0 --json
$ sysreport-search burner plan --factory
$ sysreport-search burner plan --sclk-offset 650 --past-suggested-cap --json
$ sysreport-search burner agree
$ sysreport-search burner restore start
$ sysreport-search burner events --json
$ sysreport-search burner search undervolt --plan
$ sysreport-search burner search undervolt --seconds 30 --to -60 --final-check 0
$ sysreport-search burner search overclock --plan
$ sysreport-search burner search overclock --to 400
$ sysreport-search burner search continue --confirm to=1000
$ sysreport-search burner search efficiency --plan
$ sysreport-search burner search efficiency --keep 85
$ sysreport-search burner search vram --plan
$ sysreport-search burner search vram --to 1450 --seconds 60
$ sysreport-search burner search stop
$ sysreport-search burner search forget-crash overclock
$ sysreport-search burner search forget-crash vram
$ sysreport-search burner history
$ sysreport-search burner profile import-result undervolt-20261125-101010-w1 --name "uv found"
$ sysreport-search burner profile apply "uv found"
$ sysreport-search burner profile save-for-lact "uv found"
$ sysreport-search burner startup on "uv found"
$ sysreport-search burner startup off
```

`burner profile` and `burner startup` were tested on the made-up card only (the service's test build stopped, killed
and started in new made-up boots; made-up kernel reset reports; a made-up LACT; made-up Tux Burner files). A real
start-up apply, a real LACT importing a file SRS wrote and real Tux Burner profiles are still to be checked. Also
still to be checked on a real PC: that a normal shutdown is seen as clean (otherwise the start-up profile would turn
itself off after every shutdown that followed a change), when the autostart entry really runs on KDE Plasma and
GNOME, that the kernel's GPU reset reports reach the service, and what the driver leaves on the card after a reset.

`burner search` was tested on a made-up card with a scripted stand-in for GPU Burnin (every way a step can end) and
one short search with the real GPU Burnin on lavapipe; it has never searched a real card yet. `burner search
overclock` and `burner search efficiency` were tested on the made-up card only, with a stand-in for GPU Burnin that
reports made-up speeds and power draws; the real GPU Burnin was not run in them at all (not even on a software
renderer), and they have never searched a real card. Whether real speed readings are steady enough for the 2 %
speed rule is still to be checked (if they are not, the search ends too early, never too late). Also still to be
checked on a real card: the power draw it reports under load, and how it behaves at and above +500 MHz. `burner
search vram` was tested on the made-up card only, with a stand-in that reports made-up bandwidths; `gpu-burn --load
vram` ran only on lavapipe (three 5 s runs, before its latest changes); neither has touched a real card. The stop at
the first wrong value, the closing check and the first fill one submission per part have run only through a fake
back end in the PC's memory (`tests/gpuburn_vram_unit.c`), not on lavapipe or a real card; the new lavapipe runs of
`tests/gpu-burn-vram-test.sh` (32 parts of 1 MiB, a wrong value put in before the closing check) have not run yet.
How much a real card's bandwidth readings spread at one memory clock is not measured.

Built and tested with made-up files, srs-burnerd's test build on a made-up amdgpu driver that records every write,
and a fake service (`agree`, `apply` and `restore` also on a pseudo-terminal against a stand-in service that records
every request). On the author's real card (Radeon RX 9070 XT, with LACT) `gpu-tune status` was read and showed the
same settings as LACT, and one manual change made in the window's Try a setting (LACT running, Test anyway) was set
correctly - the author checked the value in LACT. Apart from that one change, srs-burnerd has not been used on a real
PC, and the command line's `apply` / `restore` have never changed a real card; other AMD generations, NVIDIA, Intel and laptops with two cards may show something odd.

`burner fan`, `burner live`, `burner csv` and `burner launch-options` (with `profile apply --until-exit`) were tested
on the made-up card only: a made-up RX 9070 XT whose fan files behave like the real driver's and record every write
(never `pwm1`), a made-up LACT and CoolerControl, a made-up GPU reset in the middle of a curve, a restart of the
service with a curve left staged, a launch line run by a shell with a stand-in game. No real card's fan was ever
changed; a real Steam has not started a launch line yet.

#### `burner expert`, `burner vrm` - the expert GPU pages, read only (3.0)

```
sysreport-search burner expert [status | on | off]
sysreport-search burner vrm [--json]                       (the same as: burner expert vrm)
sysreport-search burner expert clock-limits [--json]
sysreport-search burner expert power-details [--json] [--pci ADDR]
```

**In plain words:** the three expert pages of the SRS Burner tab on the command line. **They only read**: they
change nothing, send nothing to the GPU service and wake no sleeping card. They are off until you turn them on.

| Command | What it does |
|---|---|
| `expert` / `expert status` | Whether the expert GPU pages are on for you (and since when) |
| `expert on` | Shows the GPU tuning agreement again with one more paragraph about the expert pages and asks you to type `I ACCEPT` (needs a terminal; without one: exit 2, nothing stored). Stored for you in `SRSDEF.ini` (`Expert GPU Pages = 1, <date>`); the window's Options -> Show expert GPU pages in SRS Burner does the same. It turns on the expert pages only; it does not accept the GPU tuning agreement |
| `expert off` | Turns them off (the key is removed; the GPU tuning agreement stays). A window that is already open notices it at once (it watches its settings file). An `SRSDEF.ini` that is a symbolic link is never replaced: refused with a message (exit 2) |
| `vrm` | **Power stages (VRM), detection only.** Prints its **large warning first, every time** - also when the expert pages are off and it then refuses, and before `--help`, a wrong option, an extra word or a bad `--pci` is answered - and then the page: per card the name, the firmware block (`ip_discovery`), the running firmware (`fw_version/smc_fw_version`), the firmware file the driver asks for and its date (looked up in the kernel's order, `stat` only), the regulators' temperatures (`gpu_metrics`, awake cards only), the firmware's I2C buses by name, the facts with their sources (RDNA 4: the firmware file `smu_14_0_3.bin` of the RX 9070 series was changed in November 2025 so that it no longer passes this traffic on, and `smu_14_0_2.bin` was updated in the same batch, not separately confirmed; your file's date only suggests which firmware runs - on or after 2025-12-01 after the change, before 2025-11-19 before it, in between not known, an impossible date no verdict); the board (DMI) and its sensors labelled VRM (hwmon); a sensor chip on USB (a power supply's such as `corsair-psu`, or another USB device's) is not read at all: listed under *Not read* as *on USB - not read (detection only)* (JSON: `board.not_read`, `why` "on USB"); a power supply's driver found elsewhere comes after the board's sensors under *Not the motherboard's*, marked *another device* (JSON: `on_board` false). A sensor chip on an I2C bus or on a graphics card is **not read** at all (listed by its driver's name). A card that is asleep gets only its name and ids: nothing more of it is read. The regulator controller is always *not known to SRS* |
| `expert clock-limits` | **Exact clock floor / ceiling.** Whether the kernel has fpsflow's `debugfs.patch`: its two debug files `amdgpu_soft_min_sclk` and `amdgpu_soft_min_max_sclk`, per AMD card - looked at directly when the kernel's debug folder opens (as root, or where it is open; the cards are told by the folder names, nothing inside is opened), else from Run as root's list (`~/.cache/srs/root/dri-debugfs.txt`: names only; a list from before this start of the PC is marked; a link is never followed). Never reads or writes the two files |
| `expert power-details` | **Driver power details** of each awake AMD card (or only `--pci ADDR`): what limits it now and the firmware's limiter bits, the power limits (now, factory, range, draw), temperatures with the driver's critical and emergency marks, performance level, power profile, active clock levels and the full `gpu_metrics` |
| `--json` | The page as one JSON object. `vrm --json`: the warning goes to standard error first, and is the object's first member (`"warning"`); also `"read_only": true`, `"i2c_traffic": "none"`, each card's `"firmware_i2c_buses"` with `"opened": false`, `"firmware_after_nov_2025"` (true, false, or null when not found, in the undo window or an impossible date) and `"firmware_date_usable"`, and the board's `"not_read"` (chips on an I2C bus or on a graphics card: `hwmon`, `driver`, `device`, `bus`, `why`). With the expert pages off: `{"page": ..., "expert_pages": false, "error": "expert-pages-off", ...}` (exit 2; for `vrm` after the warning, which is again the first member) |

**What these commands never do:** open any `/dev/i2c*` device, send I2C or SMBus traffic, load a kernel module,
start a program (no `modprobe`, `srs-root`, `pkexec`), open a file for writing, connect to a socket (no question to
SRS's GPU service), or wake a sleeping card. `tests/burner-expert-test.sh` checks every one of them with `strace` on
made-up system files that hold bait `/dev/i2c-*` files, with a positive control.

**Exit codes:** 0 shown (or done); 1 `expert on`: other words than I ACCEPT typed (nothing stored); 2 the expert
pages are off (the page is refused - `vrm` after its warning), no terminal for `expert on`, no card at `--pci`,
`SRSDEF.ini` could not be written (or is a symbolic link, which SRS does not replace), or a wrong option (`vrm`: after
its warning, which comes first also here); 3 the output could not be written (for example a full disk or a closed
output) - for `vrm` a warning that could not be written means nothing more is shown.

Examples:

```
$ sysreport-search burner expert on
$ sysreport-search burner vrm
$ sysreport-search burner vrm --json 2>/dev/null | python3 -m json.tool
$ sysreport-search burner expert clock-limits
$ sysreport-search burner expert power-details --pci 0000:03:00.0
$ sysreport-search burner expert off
```

**Tested on made-up system files only** (a made-up RX 9070 series card with a real card's `gpu_metrics` and sensor
files, a "kicker" card, a 14.0.2 card, a sleeping RDNA 3 card, a card that falls asleep while it is read, an NVIDIA
card, firmware files dated by hand, a made-up board with VRM sensors, an MP2975 regulator controller on an I2C bus
and a chip on the card's own bus - never read -, the debug folder open, closed, absent and under several names). Not yet checked on a real PC: other cards' `fw_version` and
`ip_discovery`, a real patched kernel, a list made by a real Run as root, real board VRM sensors.

The service itself, its options and its requests: see the section `srs-burnerd` below.

### `ir` - IR Blaster: learn and send infrared codes

```
sysreport-search ir [--status | --list | --send REMOTE BUTTON [--repeat N] | --send-code HEX [--nec] [--frequency HZ] [--repeat N] |
                     --learn [--save REMOTE BUTTON] [--timeout S] [--frequency HZ] | --probe | --reset |
                     --export FILE | --import FILE [--replace]] [--dry-run] [--huffman] [--yes]
```

**In plain words:** uses an ELK Smart / OCRUSTAR USB infrared dongle (USB IDs `045c:0132`, `045c:0184`,
`045c:0195`, `045c:0134`) as a TV remote: learn a button from your real remote, keep it under a name,
send it again. The codes live in IR Remote's `~/.config/irremote/remotes.json` and are shared with
that app (User Guide 6.15). Only the `045c:0132` has been used for real so far.

| Option | Meaning |
|---|---|
| `--status` | (default) Is a dongle plugged in, and may it be used? Read-only (sysfs). Its `Rule` line shows the `70-elksmart-ir.rules` found (in `/etc`, `/run`, `/usr/local/lib` or `/usr/lib` `udev/rules.d`) or "not installed"; with no permission it says how to fix it (install the rule, or replug when the rule is there, or a missing device file) |
| `--list` | The remotes and their codes |
| `--send REMOTE BUTTON` | Send a saved code (names as `--list` shows them; case does not matter) |
| `--send-code HEX` | Send a code given as hex; with `--nec`, NEC address + command pairs (4 hex digits per press) |
| `--learn` | Wait for one button of a remote, held within 1 cm of the dongle, and print its code; `--save REMOTE BUTTON` also keeps it (a new remote or button is made when needed) |
| `--probe` | Ask the dongle to identify itself and say which protocol it uses (plain or Huffman); sends no infrared. Exits 1 when the dongle is busy (IR Remote or another SRS action is using it): it was not asked |
| `--reset` | USB reset, for a dongle that stopped answering (for example left in learn mode); sends no infrared |
| `--export FILE`, `--import FILE` | Copy the codes to / from a file in IR Remote's format; import adds, `--replace` replaces them all |
| `--repeat N`, `-r N` | Send it N times (1-100), 0.1 s apart |
| `--frequency HZ`, `-f HZ` | Carrier frequency for `--send-code` / `--learn`, 10000-100000 (default 38000) |
| `--timeout S`, `-t S` | How long `--learn` waits, 1-600 s (default 20) |
| `--dry-run` | With `--send` / `--send-code`: print the USB packets only, send nothing (works without a dongle); `--huffman` for a dongle that uses the compressed protocol |
| `--yes` | `--send` and `--learn` ask first (`[y/N]`); `--yes` starts at once |

```
$ sysreport-search ir --status
$ sysreport-search ir --send TV Power --dry-run
$ sysreport-search ir --send TV "Volume Up" --repeat 3
$ sysreport-search ir --learn --save TV "Input"
```

The first time SRS changes the codes file it keeps a copy, `remotes.json.before-srs`; it never
overwrites a file it cannot read. Exit code 0: done (or `--status` found a usable dongle); 1: no usable
dongle, not confirmed (or no terminal and no `--yes`), nothing learned, or the dongle did not answer;
2: a bad option or value, or two actions at once.

---

## Load and benchmark commands (make the CPU busy)

**Numbers in options** (`--seconds`, `--limit`, `--cool`, sizes; 3.0): the whole value must be one number. Text such as
`nan`, `inf` or `10x` is refused like a number out of range (exit 2); before 3.0 `--limit nan` was taken and switched
the temperature stop off, and `--seconds nan` never ended.

**Live CPU settings (4.0).** When a CPU Tuning session holds changed CO values, PBO limits, boost, EPP or highest clocks while one of these commands runs (`cycle`, `memtest`, `cpu checks`, every benchmark and GPU command, `burner search`), its report ends with one extra line, `live CPU settings in effect: core 3 CO -28, PPT 120 W` (the values in effect); a green verdict (`cycle`, `memtest`) reads "... with the live CPU settings". With none the output is exactly as before. `co-search` never runs beside such a session, so it has no such line.

**What every benchmark result adds (4.3).** No change to options or exit codes; the same lines are in the window and in
the saved result (`~/.cache/srs/bench-<name>.txt`):

- **Another program was busy:** right under the title, `Warning: another program was busy during this run: <program>
  used N % of one core (M % of the whole CPU): results will be lower` (or `Warning: another program is using N % CPU
  (...): results will be lower`) when other programs together used 10 % or more of the whole CPU, or one program 50 % or
  more of one core. SRS's own programs and kernel threads never count.
- **Run conditions:** `Run conditions: amd-pstate active, EPP performance on 16 of 16 CPUs, boost on, CPU clock range
  426-5053 MHz, tuned cachyos-gaming, scheduler scx_lavd, THP always` (a storage run adds `, I/O scheduler adios`). When a
  run condition lowers results (boost off, the powersave governor without EPP, the highest CPU clock capped), the
  command prints `Warning: <what> during this run - results are lower than this CPU can do.` on standard error as the run
  starts; the result repeats it under `Run conditions: ...`. On an Intel PC (`intel_pstate`) the boost warning reads
  `Turbo was off during this run (switched off, or this CPU has none) - results may be lower than with turbo.`, because
  Linux shows a CPU without turbo and a CPU with turbo switched off the same way. `gpu-burn --json` prints no
  conditions warning on standard error. The run still goes ahead. `Run conditions changed during the
  run: ...` (then → now) when they changed while it ran.
- **Compared with earlier runs:** each result ends with a table: **Row**, **This run**, **vs last**, **vs best**
  (`+4.7 %`, `-2.1 %`; `-` = nothing to compare with; `~` = within the row's normal run-to-run spread; `(busy)` = the last
  run was busy), with the lines `older run: ...`, `settings changed since that run: FCLK, CO - see Boot Check` and
  `conditions differed: tuned profile powersave → throughput-performance` under it when they apply. It compares with the
  last and the best earlier run of the same test, options and build flavour, read from `~/.cache/srs/bench-rows.tsv`
  (new in 4.3, one line per row: time, test, options, flavour, boot_id, busy, row, value, dir, cond) and, for runs from
  before 4.3, `~/.cache/srs/bench-history.tsv`. It changes nothing on the hardware. A benchmark's own `--json` is not
  added in 4.3; the comparison's JSON is the Benchmark History item's
  ([below](#bench-history-as-json-43)). [User Guide 9.10.1](USER-GUIDE.md#9101-compared-with-your-last-and-best-run-43).

`burn` starts at once: it is the burn-in itself, and you choose its threads, time and temperature
limit on the command line. So does `cycle` (3.2, the Core Cycler): you choose its time, loads and cores on the
command line. `memtest` (4.0) starts at once too unless there is a warning to answer or another benchmark runs (see its section). **While a Memory Test runs** (4.0), `burn`, every benchmark and the GPU commands (`bench`, `ipi`, `latency`, `pi`, `crypto`, `prime`, `cachemem`, `storage`, `os-latency`, `compute`, `work`, `net`, `gpu`, `gpu-burn`, `gpu-compare`) do not start: they exit 2 with `<command>: not started - a Memory Test run is in progress in this or another SRS window; wait for it or press Stop on its page.` (see `memtest`, "One load at a time"). `gpu --list`, `gpu-burn --list` and `<command> --help` still work when that is the **only** argument. **Every benchmark asks first** - `bench`, `ipi`, `latency`, `pi`,
`crypto`, `prime` and the ones below - on the terminal (stderr): what it runs, about how long, how
many CPU threads it keeps busy and (SRS Pi) how much memory it needs, then `Start now? [y/N]`.
Only `y` starts it. `--yes` (or `-y`) starts it without the question, for scripts. Without a
terminal and without `--yes` it does not start and exits with 2. `--help` (`-h`) prints the
command's usage and exits 0; an unknown option or a missing value exits 2 - neither starts
anything. The windows ask the same question. Close other heavy programs first. Press **Ctrl+C** to
stop. Never run them on a PC you are not allowed to load.

**Use at your own risk (2.3.1).** These commands push the CPU, GPU, memory, drives and power supply to
their limits; SRS comes without any warranty, and its authors are not responsible for any damage (see
the licence, GNU GPL v3). The question (`Start now (and agree)? [y/N]`), every load command's
`--help`, `burn` and `cycle` print that notice. **`--yes` counts as agreeing to it** (so do answering `y` and
starting `burn` or `cycle`). The window asks once with I Agree / I Disagree.

```
$ sysreport-search crypto --threads 1
It checks the official AES and SHA-256 test vectors, then measures AES-128 encryption and SHA-256
speed with the CPU's crypto instructions and in plain C, 1.0 s per measurement: about 8 seconds.
Each test runs on one CPU thread (light load).

Close other programs for accurate results.
Use at your own risk: SRS comes without any warranty, and its authors are not responsible for any damage (see the licence, GNU GPL v3).
Start now (and agree)? [y/N] n
crypto: not started
```

### `burn` - CPU Burnin from the command line

`burn --help` (new in 2.3.1) prints the options and the notice. In the window this is the CPU part of
**Stress & Burnin**; the GPU part is `gpu-burn` below.

| Option | Meaning | Default |
|---|---|---|
| `--threads N` | Use logical CPUs 0..N-1 | all |
| `--cpus 0,2,5` | Use exactly these logical CPUs | all |
| `--seconds S` | Burn time per cycle, 1 to 2,700,000 seconds | 10 |
| `--threads N` / `--cpus none` | `--cpus none` (2.7): no CPU load, only the side loads below | |
| `--mode same\|swap` | `same`: each worker stays on its CPU. `swap`: workers move between CPUs (affinity test). | same |
| `--load NAME` | What each worker runs (2.7): `whetstone` (score in MWIPS), `matmul` (checked double-precision matrix multiply with the CPU's widest vector units - AVX-512 or AVX2 with FMA, or SSE2 - GFLOPS, the hottest), `sha256` (checked SHA-256 hashing, MB/s) or `sqrt` (checked square roots, millions per second). A wrong result from `matmul`, `sha256` or `sqrt` fails the run. | whetstone |
| `--memory N` / `--memory-mb MB` | N workers (0-32) that each write their own block of MB megabytes and read it back, over and over; a wrong value fails the run. All together at most 75 % of the free memory (more is refused, exit 2). For a thorough memory check use Memory Test (`memtest`, 4.0): `burn --help` says so too. | 0 / 256 |
| `--sync N` | N workers (0-16) that rewrite 64 KB of a file and flush it to the disk, over and over | 0 |
| `--disk N` / `--disk-mb MB` | N workers (0-16) that each write a file of MB megabytes over and over (data that cannot be compressed, flushed every 16 MB). Needs that much free space plus 1 GB. An SSD wears with every write: a fast NVMe drive can take 1-2 TB in 15 minutes, so keep `--seconds` short. A folder in `/tmp` fills the RAM instead. | 0 / 1024 |
| `--disk-dir DIR` | Folder for the sync and disk files. They have no name there and are gone when the run ends. | `~/.cache/srs` |
| `--limit C` | Stop if the hottest CPU sensor reaches C degrees Celsius: 50-100, or 101-110 with `--accept-high-limit` (2.4; any other value exits 2 without starting) | 90 |
| `--accept-high-limit` | Allow a `--limit` of 101-110 °C. Above 100 °C many CPUs and GPUs are already at or near their own maximum; using it means you accept that risk (the window asks the same once, Yes / No) | off |
| `--cool S` | Rest between cycles, seconds (0 or more; a negative value exits 2, 3.0) | 0 |
| `--cycles N` | Number of burn + cool cycles | 1 |

Output: a start line, then one line per second (example values):

```
    12s  load 100.0%  Tctl 78.5 C  CPUTIN 33.0 C  CPU 5050 MHz  GPU 3% 28.0 C  Burning
```

(elapsed, CPU load, hottest core sensor, hottest motherboard sensor, CPU clock, GPU load and
temperature, state), then the load's name and code path (for example `Matrix multiply (AVX-512)`), a
table per worker (Thread, CPU, Passes, the score last / average / min / max in the load's unit -
MWIPS, GFLOPS, MB/s or M/s - and Check `ok`, `FAIL (affinity)` or `N wrong`), one line per side load
(memory passes, GB written and read back and wrong values; sync flushes; disk GB written and MB/s),
the maxima and the final status. The last line names the file the summary
was saved to (`Summary saved to /home/you/.cache/srs/burnin-YYYYMMDD-HHMMSS.txt`, one file per run; the same
layout as srs-gui's Burnin window).

Exit codes: **0 = Pass**, **1 = Fail** (affinity error, a wrong result from a checked load or the
memory load, a side load that could not write its file, or the temperature limit), **130 = stopped**
(Ctrl+C), **2 = bad option, nothing to run, or a side load refused** (too much memory asked, not
enough disk space, or a folder that cannot be used - the message says which).

Examples (2.7):

```
sysreport-search burn --threads 4 --seconds 600 --load matmul             # the hottest CPU load, 10 minutes
sysreport-search burn --load sha256 --memory 2 --memory-mb 1024           # CPU and memory together
sysreport-search burn --cpus none --seconds 300 --disk 1 --disk-mb 4096 --disk-dir /mnt/data   # only the disk
```

An unknown option prints the usage line and exits 2 **without starting anything**:

```
$ sysreport-search burn --nope
usage: sysreport-search [-h] [--version] {id,find,devices} ...
sysreport-search: error: burn [--threads N | --cpus 0,2,5] [--seconds S] [--mode same|swap] [--load NAME] [--limit C] [--accept-high-limit] [--cool S] [--cycles N] [--memory N [--memory-mb MB]] [--sync N] [--disk N [--disk-mb MB]] [--disk-dir DIR]
```

A limit over 100 °C without `--accept-high-limit` is refused the same way (exit 2, nothing started):

```
$ sysreport-search burn --limit 105
burn: a --limit over 100 C needs --accept-high-limit (above 100 C many CPUs and GPUs are already at or near their own maximum; using it means you accept that risk)
```

### `cycle` - Core Cycler: one core at a time

New in 3.2. In the window this is the **Core Cycler** tab ([User Guide 9.24](USER-GUIDE.md#924-core-cycler)). It
tests one physical core at a time under checked single-thread loads while the rest of the CPU idles, and says which
core is not stable at its Curve Optimizer (CO) or voltage setting. A wrong result, a load that stops responding (no
finished pass for 10 s), a machine-check error the kernel logs for one of the core's CPUs, or a crash fails that core;
the run then goes on with the next core. Before the run it reads each core's CO from the CPU (read only, through
SRS's GPU service; [User Guide 9.24](USER-GUIDE.md#the-co-read-from-the-cpu)) and prints the CO line. **It changes no
CPU setting**: finding each core's best CO is [`co-search`](#co-search---find-each-cores-curve-optimizer) (4.0).

```
sysreport-search cycle [--preset quick|standard|overnight] [--minutes N] [--loads int,fp,avx2,avx512,sha,steps]
                       [--threads one|both|cycle] [--cores 0,2,3] [--resume] [--skip-late-wait] [--no-redact] [--yes]
```

| Option | Meaning | Default |
|---|---|---|
| `--preset quick` | About 2 minutes per core | quick |
| `--preset standard` | About 6 minutes per core | |
| `--preset overnight` | Standard's time per core, round after round, until Ctrl+C; a failed core is not tested again, and the run ends by itself when every core failed or was skipped | |
| `--minutes N` | A custom run: N minutes per core, a whole number from 1 to 120 (not together with `--preset`) | |
| `--loads LIST` | Which loads to run, comma-separated: `int` (Integer), `fp` (Floating point), `avx2` (AVX2), `avx512` (AVX-512), `sha` (SHA-256), `steps` (Idle-to-load steps). A load this CPU does not have is refused (exit 2). The time per core is split evenly over them. | every load this CPU can run |
| `--threads one` | The first thread of each core; its second thread idle | one |
| `--threads both` | All the core's threads at once | |
| `--threads cycle` | The first thread, then the second, then both - three steps, each with the full time per core (three times as long); the core fails if any step fails | |
| `--cores LIST` | Only these cores, in this order: the **Core** numbers of the report (not Linux CPU numbers); a core this CPU does not have is refused (exit 2). A list is read whole, however long | every core |
| `--resume` | Continue a run that a crash or a closed SRS cut short (it takes no other run options: the run goes on as it was set up). After a restart of the PC the core that was running is marked FAIL ("crash"); after SRS ended without Stop being pressed it is tested again (a second time on the same core: FAIL) | |
| `--skip-late-wait` | Do not wait at the end for errors the kernel reports late | wait |
| `--no-redact` | (4.3) Keep identifiers in the report it prints and in the summary it saves. Without it they are hidden, as in a saved report: a network device named after its MAC address in a core's interrupt note (`enx…`, `wlx…`, `wwx…`) keeps only the maker's half (`enx02005e123456` becomes `enx02005eXXXXXX`). Before 4.3 they were shown unless `--redact` was given | hidden |
| `--yes` (`-y`) | Start even when another SRS benchmark runs (it warns) | |

It **starts at once** when no other SRS load runs, and prints the "Use at your own risk" notice. When another SRS
benchmark holds `bench.lock` it asks first (`--yes` warns and starts). It does **not** start (exit 2) while a Core
Cycler run is in progress in another SRS window or command ("one run per PC"), while an SRS Burner search runs, or with
`--resume` when there is no interrupted run. When the last run was cut short and you run `cycle` without
`--resume`, it prints one `Note:` line and then starts a **new** run, which replaces the record (the crash verdict is
lost) and loads the CPU again: use `--resume` to continue, or `sysreport-search '-save=[core-cycler]'` to only look.

Output: one line each time the step changes (example values), then the same text as the window's **Copy report** -
the preset with the seconds per load, Threads, Loads, the CO line of the run's start, the status, the table (Core,
CPUs, CO, Result, Failed load / after, Errors (MCE), Top clock, Max temp), the machine-check lines and the verdict - and
the file it saved (4.3: with identifiers hidden in both unless `--no-redact`). The CO line comes first, before the run:

```
CO (read from the CPU): all-core -25
Core 0 (CPUs 0,8)  Integer  first thread  20 s left
Core 0 (CPUs 0,8)  Floating point  first thread  20 s left
...
Core 7 (CPUs 7,15)  Idle-to-load steps  first thread  20 s left
Waiting for late errors, 300 s left
...
Verdict  core 2 failed at CO -25 under AVX-512 (wrong result) - raise its CO (less negative), e.g. by 3, and test again.
Summary saved to ~/.cache/srs/core-cycler-YYYYMMDD-HHMMSS.txt
```

(The real line names your home folder in full.) The CO line is `CO (read from the CPU): all-core -25` or `... per core,
-25 to -18` (with `- core numbering not verified on this CPU's layout` on two CCDs or disabled cores), or why it was not
read: `CO: needs the ryzen_smu driver`, `CO: needs the SRS GPU service (Setup on the SRS Burner page)`, `CO: not read on
this CPU yet` (SRS reads it only on Zen 4 Raphael), `CO: could not be read reliably (another SMU program is busy: NAME)`
or `CO: not read - REASON` (for example `the SMU did not answer this read message (0xD5)`: every core refused it); the
run goes on either way, and the CO column then says the same in short. When a known SMU writer runs (ZenTune, ZenSMU,
RyzenAdj, ryzen_monitor), `cycle` still reads and adds `- read while ZenTune runs (it shares the SMU buffer; two
passes agreed)` (warn, don't refuse). Each core keeps the CO it ran at (run record, report, `core 2 failed at CO
-25`); `--resume` reads again: finished cores keep their recorded CO, the cores still to run take the new one (`At
Resume: CO (read from the CPU): ...`), and it prints `CO changed since the run began: core 2 -25 -> -22.` when a
recorded value changed. `SRS_DEBUG_CO=1` also prints `CO raw answers: core 0 0xFFFFFFE7, ...` - each core's 32-bit
answer word (the SMU sign-extends the CO: 0xFFFFFFE7 = -25; a word that is not sign-extended is not believed). **Core** and **CPUs** are different numbers: the core's number (the
physical cores counted from 0 in package, die and core order) and the Linux CPU numbers of its threads - on an
8-core CPU with SMT, core 3 is usually CPUs 3 and 11. When the kernel log cannot be read (for example
`kernel.dmesg_restrict = 1`), the Errors column says `not checked`, never 0, and the line under the table says why.
When the kernel log overran while SRS read it (lines lost before SRS saw them), a line says "Some kernel log lines were
lost - machine-check errors may have been missed" at once and the report says so too. The verdict never claims a pass
for a run that is not over (a cut-short run's report says what `--resume` does next), and it adds a "less certain"
note when the errors were not checked, log lines were lost, machine-check errors could not be tied to a core, a core was
skipped, the run was resumed after a crash or a stop, or it ended with Stop.
After the last core it waits up to 5 minutes (the kernel's `check_interval`) for errors reported late; a late error
for a core that passed turns it into FAIL ("error reported after its turn").

**Ctrl+C** (also SIGTERM or SIGHUP) stops the run and keeps the results so far. A signal `cycle` was started with
ignored stays ignored: `nohup sysreport-search cycle --preset overnight &` goes on when the terminal or SSH session
closes (stop it then with `kill -TERM`).

**Interrupt note (4.3).** Under a core's row the report can carry `Interrupts: core N also handled most of the <kind>
interrupts during this test (<count>) - results on this core can be a little lower` (or `core N (CPU M) ...` when the
CPU is not the core's own number): the core handled at least 1,000 of one device's interrupts a second during its turn
and more than half of that device's. `<kind>` is the kind of device (`the NVMe interrupts`); when the PC has more than
one device of that kind the note names the device (`most of nvme0's interrupts`, or `most of the interrupts of xhci_hcd
(IRQ 41)` for two devices with one name). Information only: no change to the verdict, the options or the exit
codes; the run record keeps the note with its core (`irq_note`) ([User Guide 9.24](USER-GUIDE.md#924-core-cycler)).

Exit codes, checked in this order: **1** = a core failed (also when the run was then stopped: a failed core is never
hidden), **130** = stopped (Ctrl+C, SIGTERM, SIGHUP, or the run ended early - for example when its run record could
not be written), **0** = the run finished and no core failed, **2** = not started or a usage error.

Files: the run record `~/.local/state/srs/core-cycler-run.json` and the lock `core-cycler.lock` beside it
(`$XDG_STATE_HOME/srs` when that is set); the summary of each run `~/.cache/srs/core-cycler-YYYYMMDD-HHMMSS.txt`.
`sysreport-search '-save=[core-cycler]'` shows the last run as a report item; it never starts one.

Examples:

```
sysreport-search cycle                                   # Quick: every core, every load, one thread
sysreport-search cycle --preset standard --threads cycle # the longer test, each thread on its own and then both
sysreport-search cycle --minutes 10 --cores 2 --loads avx512,steps   # core 2 again, after its CO was changed
sysreport-search cycle --resume                          # go on after the PC restarted during a run
```

### `co-search` - find each core's Curve Optimizer

New in 4.0. In the window this is the **CO Search** tab ([User Guide 9.25](USER-GUIDE.md#925-co-search)). It finds,
core by core, how far each core's Curve Optimizer (CO) can go down (undervolt) and still pass the checked loads, and
prints one value per core to type into the BIOS. **It writes the CPU:** every value goes through SRS's GPU service
(`srs-burnerd`), which reads each write back on every core and puts the start values back when the search ends; the
command line never sends an SMU command itself. It writes only on a Zen 4 desktop Ryzen 7000 (Raphael) with one CCD and
all 8 cores; anywhere else it says why and writes nothing. **Use at your own risk: a core with too little voltage can
crash or restart the PC. Save your work first.** It needs the CPU agreement (below) and the `ryzen_smu` driver.

```
sysreport-search co-search [--cores 0,2,3] [--floor N] [--resume | --start-over] [--skip-late-wait]
                           [--ignore-smu-tool] [--accept-current-co] [--yes]
sysreport-search co-search agree [--show | --withdraw]
sysreport-search co-search status
sysreport-search co-search --check-write CORE [--yes] [--ignore-smu-tool] [--accept-current-co]
```

| Option / word | Meaning | Default |
|---|---|---|
| (none) | Start a search: print the limits, the time estimate and the "tested on one PC" and risk sentences, then ask **YES** in a terminal (without a terminal it needs `--yes`) | |
| `agree` | Show the CPU agreement and accept it: type **I ACCEPT** in a terminal (once per user; it is kept in `SRSDEF.ini`, key `CPU Tuning Agreement`). `--show` only shows it, `--withdraw` takes your acceptance back. **`--yes` never accepts it** and nothing runs without it | |
| `status` | The service's CPU block in plain words: the agreement, the floor, whether this CPU may be written and why not, the session, the last return, an earlier boot's record | |
| `--check-write CORE` | A small first check of the write path: begin a session, move CORE **one step toward 0** (never away), read every core and print the raw answers, wait 2 s, end the session and read every core again. Refused when the core's CO is 0 or above. Takes the same locks as a search | |
| `--cores LIST` | Only these cores, in this order: the **Core** numbers of the report (not Linux CPU numbers) | every core |
| `--floor N` | A lowest CO of your own, -50 to -1, **stricter** (closer to 0) than the service's floor | the service's floor (-30) |
| `--resume` | Continue a search that a crash of the PC, a closed SRS or a Stop cut short (never a safety stop). It prints the same limits, warnings and questions as a start | |
| `--start-over` | Set the unfinished record aside (`co-search-run.cleared.json`; an earlier one is kept as `co-search-run.cleared-DATE-TIME.json`) and begin a new search; also the way on after a safety stop | |
| `--skip-late-wait` | Do not wait at the end for errors the kernel reports late (the result is then less certain) | wait |
| `--ignore-smu-tool` | Carry on although another program that sends SMU commands (ZenTune, ZenSMU, RyzenAdj, ...) runs. It answers only a warning that was shown, and only for the programs that warning named: one that starts after the question is asked about again, naming it (nothing is written meanwhile). The result is then orange, never green. In a terminal you are asked instead: type `CARRY ON` | |
| `--accept-current-co` | Answers only the question "the CPU still holds the last session's test values" (after a kexec, or a damaged earlier record) that this very run is asked: the present values become the start values (the result is then orange) | |
| `--yes` (`-y`) | Start without the YES question (also when another SRS benchmark runs: it warns). It does not accept the agreement and does not carry on past an SMU program | |

A plain `co-search` with a record of a crash, a Stop, a safety stop or one that cannot be used prints what it found and
**starts nothing** (a safety stop needs `--start-over`). Another SRS benchmark (`bench.lock`) is asked about as for `cycle`;
a Core Cycler run, a CPU check, Memory Test or an SRS Burner search refuses (exit 2). **Ctrl+C**, SIGTERM or SIGHUP stop
the search, wait for the service to put the values back and report. A signal the command was started with ignored stays
ignored: `nohup sysreport-search co-search --yes &` goes on when the terminal closes (stop it then with `kill -TERM`).

Output: the limits and estimate, one line each time the step changes, the table (Core, CPUs, BIOS CO, Testing, Best so
far, Result, Errors, Top clock, Max temp), the line `For your BIOS  Core 0: -29, Core 1: -24, ...`, the reasons a result is
less certain, the verdict, and `Summary saved to ~/.cache/srs/co-search-YYYYMMDD-HHMMSS.txt`. When the start values are
**not confirmed back** it prints a loud `WARNING` (check every core's CO; restart the PC) and no "type these in" line.

Exit codes, checked in this order: **3** = a **safety stop** (a core's CO was not what SRS set, a read failed, the service
stopped for safety; never resumed), or the search ended while the start values were **not confirmed back** (also a core 0 that started at 0 and was put back to 0: a read of 0 cannot be told from no answer; the author's ruling 2026-12-07) - then check
every core's CO and restart the PC; **130** = stopped (Ctrl+C, SIGTERM, SIGHUP, a Stop, a refusal that can be retried: resumable);
**2** = not started or a usage error (no agreement, no YES, a question that needs its flag, another load running, a begin the service gave no readable answer to: a begin writes nothing, and `--check-write` says the same);
**1** = finished but not every searched core has a found value (unstable at its BIOS value, a BIOS CO above 0, not
confirmed after two crashes) or something makes the result less certain (an SMU program carried on, start values taken
as found, errors not tied to a core, the wait skipped, a crash charged); **0** = finished, every searched core has a
found value and nothing makes it less certain.

Files: the search record `~/.local/state/srs/co-search-run.json` (mode 0600) and the lock `co-search.lock` beside it
(`$XDG_STATE_HOME/srs` when that is set); the summary of each search `~/.cache/srs/co-search-YYYYMMDD-HHMMSS.txt`. The
service's side: `/etc/srs-burner/cpu.conf` (see [`srs-burnerd`](#srs-burnerd---srs-burners-gpu-service-30)).

Examples:

```
sysreport-search co-search agree                         # once: read the agreement, type I ACCEPT
pkexec /usr/lib/srs/srs-burnerd --setup --accept-cpu-agreement=1   # once: the administrator's acceptance (V = srs-burnerd --cpu-agreement-version)
sysreport-search co-search --check-write 7               # the first small check: core 7, one step toward 0
sysreport-search co-search                               # every core
sysreport-search co-search --cores 2,5 --floor -25       # two cores, never below -25
sysreport-search co-search --resume                      # after the PC restarted during a search
```

### `memtest` - Memory Test

New in 4.0. In the window this is the **Memory Test** tab. It tests the PC's RAM with software test patterns (random
data, March, moving inversions, wide moves, a refresh hold ...) on worker threads, checks every word it reads back, and
watches the kernel for machine-check and ECC (EDAC) reports at the same time. It runs in a separate engine process
(`sysreport-search --memtest-engine`, started by the command), so a crash of the test never takes SRS with it. A profile
says which tests, in which order, how many cycles. **No real result is claimed beyond what ran**: a pass that is less
certain (a step skipped, the area not fully locked, a Resume, the kernel log unreadable ...) is orange, and every such
reason is printed.

```
sysreport-search memtest [--profile quick|light|standard|heavy|extreme|FILE.srsmt|FILE.cfg] [--cycles N] [--time-pct P]
                         [--workers N] [--memory-gb G | --per-worker-mb MB] [--headroom-mb MB] [--stop-on-error]
                         [--no-lock] [--resume] [--skip-late-wait] [--no-redact] [--yes]
sysreport-search memtest --list-profiles
sysreport-search memtest --import FILE.cfg --print
sysreport-search memtest --discard-record [--yes]
```

| Option | Meaning | Default |
|---|---|---|
| `--profile P` | A built-in profile, a `.srsmt` or TestMem5 `.cfg` file, or the file name of a profile in `~/.config/srs/memtest/` | `standard` |
| `--cycles N` | Cycles, 0 to 9999 (0 = until Ctrl+C; such a run can only end orange, exit 130: use a count for a pass) | the profile's |
| `--time-pct P` | Time scale in percent, 1 to 10000 | the profile's |
| `--workers N` | Worker threads, 0 = one per allowed CPU | the profile's |
| `--memory-gb G` | Memory to test in total, in GB (GiB) | automatic: the free memory less the headroom |
| `--per-worker-mb MB` | Memory per worker, in MB (MiB). Not together with `--memory-gb` (exit 2) | automatic |
| `--headroom-mb MB` | Memory left to the desktop, at least 2048 MB, a tenth of the RAM or the profile's, whichever is largest | automatic |
| `--stop-on-error` | Stop at the first error found | off |
| `--no-lock` | Do not lock the area in RAM (the run is then orange: Linux may move parts of it to swap) | off |
| `--resume` | Continue a run that a crash, a restart or a closed SRS cut short. Takes no other run option except `--skip-late-wait` and `--yes` | |
| `--skip-late-wait` | Skip the wait for late errors (up to 5 minutes, the kernel's check interval); the result is then orange | |
| `--no-redact` | Keep identifiers (host name, serials, MAC and IP addresses, user name) in the saved report; without it the saved report `~/.cache/srs/memtest-DATE-TIME.txt` has them removed, like `-save` | redacted |
| `--yes` | Answer the warnings and the other-load question with yes. **Counts as agreeing to the "Use at your own risk" notice** | |
| `--list-profiles` | The five built-in profiles and the `.srsmt` files in `~/.config/srs/memtest/`, then exit 0 | |
| `--import FILE.cfg --print` | Show how a TestMem5 `.cfg` file reads in SRS (what each step becomes, what is approximated or not used) and exit 0. **Runs nothing.** Without `--print` the command exits 2 | |
| `--discard-record` | Remove the run record when it is damaged, finished or cut short (a cut-short one needs `--yes`: the record is the evidence that a test was cut short). Never a record of another PC or user | |

At Start it prints the four boxes of the window as text (Processor, Memory, Tests, Run; the Run line ends with "about N min (an estimate)" for all the cycles, test steps only: the wait for late errors, up to 5 minutes, comes on top), then one line each time a step
begins and the controller's log lines as they come: the first 100 error lines in full ("ERROR step 2 Random data, cycle
1, worker 0 ... bit 46 ..."), then only counts. At the end it prints the report (the same text as the window's **Copy
report**) and saves it to `~/.cache/srs/memtest-YYYYMMDD-HHMMSS.txt`.

**Before it starts.** Refusals (exit 2, "not started", with the reason): not an x86-64 CPU, an unreadable profile, no
step SRS can run, memory or cycles out of range, a run record that cannot be written, a Memory Test or another heavy SRS load already running (a Core Cycler
run, a CO search, a CPU check, Stress & Burnin, a GPU test, an SRS Burner search: the reason names it and says where to
stop it), and test settings (`SRS_TEST_*` variables) found outside test mode. Warnings (printed; they need your OK, or
`--yes`): less than half the RAM would be tested, the area cannot be fully locked, the PC runs on battery, the DIMMs are
above 70 C, memory-heavy programs run (a virtual machine, Steam, Wine, another memory tester, or a browser above 4 GB; a name match under 100 MB, an idle background service for example, is not listed), a step is not available, the profile has notes. When another SRS **benchmark**
holds `bench.lock`, the question is "Start anyway?": without a terminal it exits 2 and starts nothing, and `--yes`
prints a warning and starts. Without a terminal and without `--yes`, warnings also mean "not started" (exit 2). A size above the automatic one is a
warning too ("this leaves only N MB for the desktop - it may freeze or close programs"). **`--resume` shows the same
warnings as a start**, worked out for the profile and sizes saved in the record, this PC as it is now and the free memory
now; it asks, or needs `--yes`, and without either it prints the warnings, exits 2 and starts nothing. While the test area
is being set up SRS stops taking memory when less than 512 MB is free (also with `--no-lock`): the run ends orange, "stopped
to protect the desktop (only N MB left)".

**Records.** The run record `memtest-run.json` is written before every step, and the command tells these kinds of
record apart:

| Kind | What it is | `memtest` | `memtest --resume` | `--discard-record` |
|---|---|---|---|---|
| none, finished or stopped | there is nothing to continue; the last result is the report | starts a new run | "nothing to resume", exit 2 | removes the record (finished) |
| **cut short** | the PC restarted (a crash), SRS ended without Stop being pressed, or SRS cannot tell which | **not replaced**: reports it, prints the hint `sysreport-search memtest --resume` and exits 2 | continues the run (below) | needs `--yes`: the record is the evidence that a test was cut short |
| **DAMAGED** | cut off, or its rows do not match its profile: shown as "no result" | refused, exit 2, says why | refused, exit 2 | removes it |
| **FOREIGN** | written by **another PC or user** (a shared or synced state folder, a file left by `sudo`) | refused, exit 2, names the file | refused, exit 2 | **never touched**, exit 2: it is not SRS's to remove |
| **LIVE** | a Memory Test is going in another SRS window or terminal | refused, exit 2 ("one run per PC") | refused, exit 2 | not removed, exit 2: stop that run first |

`--discard-record` also refuses (exit 2) when the record file is a symbolic link, not a plain file, or owned by another
user, and it holds the run lock while it removes, so a run that starts at that moment never loses its fresh record.
`--resume` refuses, with the reason, when the installed RAM, the DIMM count, the CPU, the profile saved with the run or
SRS itself changed since the run began, when a Memory Test is already running or the load gate blocks the start, or when the position saved in the record is out of range. A Resume goes on with the next step after a crash (the step that was running is
red for good: "PC restarted during this test") and runs a step again after SRS ended without Stop being pressed (a second time it
fails: "SRS itself stopped twice during this test"). What a Resume cannot watch makes the result orange, with the reason:
"machine checks not watched across the restart", "EDAC not watched across the restart", "the installed memory or CPU
could not be compared at Resume" (MemTotal or the CPU name unreadable; the DIMM count is still compared). A last-level
cache size that could not be read (1 GB assumed) is printed as information only and does not make a pass less certain.

**Stop.** Ctrl+C (also SIGTERM and SIGHUP; a signal the command was started with ignored, as by `nohup`, stays ignored)
ends the step the engine is in and keeps the results so far. This usually takes 1 to 3 s and at most about 6.5 s; the
command says so when it begins to stop.

**The watchdog.** The test process reports a heartbeat at least once a second while it works. A worker that gives no sign
of life for **10 s** (also during a refresh hold: the workers send a heartbeat then too) fails its step as "test stopped
responding"; the test process is ended and a new one carries on with the rest. Linux's out-of-memory killer ending the
test (`oom_score_adj` 1000) is told apart from a crash of the test process, and the result is orange for the first and
red for the second.

**One load at a time (the load gate).** `memtest` does not start while another SRS load that must not run beside it is
going: a Memory Test, a Core Cycler run, a CO search, a CPU check, Stress & Burnin, a GPU test or an SRS Burner search
(exit 2, `memtest: not started - <the load, and where to stop it>`). It **asks** when another SRS **benchmark** holds
`bench.lock` ("Start anyway?"; no terminal: exit 2; `--yes` warns and starts). A live CPU settings session does not stop
it. The other way round, while a Memory Test runs (here or in a window), `burn`, every benchmark and the GPU commands exit
2 with `<command>: not started - a Memory Test run is in progress in this or another SRS window; wait for it or press Stop on
its page.`; only `gpu --list`, `gpu-burn --list` and `<command> --help`, when that is the command's **only** argument,
still work. Programs outside SRS (games, virtual machines, other memory testers) only produce a warning.

**The saved report is redacted by default** (host name, serials, MAC and IP addresses and your user name are removed,
as for `-save`; `--no-redact` keeps them). The report block printed to the terminal is masked the same way (unless `--no-redact`); the four boxes and the log lines above it are not.

**Exit codes.** The exit code is never cleaner than the verdict:

| Code | Meaning |
|---|---|
| 0 | Green: every step ran, 0 errors, nothing less certain |
| 1 | Red: errors found, a step failed or hung, machine-check or ECC errors, a PC restart during a test, a page taken away. **Also after a stop**: a failure is never hidden by Ctrl+C |
| 3 | Orange, or no verdict at all: no error found, but the pass is less certain (a step skipped or cut short, not fully locked, a Resume, the late-error wait skipped, the kernel log or ECC not readable ...) |
| 130 | Stopped by Ctrl+C, SIGTERM or SIGHUP, and **not red**; the record says "stopped" |
| 2 | Not started (a refusal, no OK, no terminal), or a usage error |

Examples (the first needs about 8 minutes on 20 GB):

```
sysreport-search memtest                                   # the standard profile; asks only when there are warnings
sysreport-search memtest --profile light --workers 8       # a shorter check on 8 threads
sysreport-search memtest --profile my-ram.srsmt --cycles 5 --yes
sysreport-search memtest --import their-profile.cfg --print    # how a TestMem5 profile would run; nothing runs
sysreport-search memtest --resume                          # go on after the PC restarted during a run
```

Files: the run record `~/.local/state/srs/memtest-run.json` and the lock `memtest.lock` (`$XDG_STATE_HOME/srs` when that
is set); your profiles `~/.config/srs/memtest/*.srsmt`; the report of each run `~/.cache/srs/memtest-YYYYMMDD-HHMMSS.txt`.

### `cpu` - the CPU views (4.0): status, monitor, checks and machine checks

**In plain words.** `cpu` is the command-line side of the CPU Tuning views. `cpu status` says what SRS can read on this PC
and why not. `cpu monitor` prints what holds the CPU back, every second. `cpu checks` runs a CPU load that watches what the
CPU does under it (it asks first). `cpu mce` counts the machine-check reports in the kernel log. Everything but `checks`
is read only: nothing is changed and nothing is sent anywhere; `checks` only loads the CPU, after you say yes.

```
sysreport-search cpu status [--json]
sysreport-search cpu monitor [--once | --count N] [--interval S] [--json | --csv] [--pm-index LIST]
sysreport-search cpu checks boost|stretch|vf|efficiency [--cores LIST] [--secs N] [--yes]
sysreport-search cpu mce [--follow]
```

**Exit codes of `cpu`** (an exit status is never cleaner than what was read):

| Code | Meaning |
|---|---|
| 0 | Done, nothing found (`status`: the ryzen_smu driver's folder and the kernel log could both be read; `monitor`: everything asked was read) |
| 1 | A check found something (a wrong result, a machine-check error, clock stretching), or `mce` saw errors |
| 2 | Usage error; also `checks` without `--yes` and without a terminal, or answering No to its question |
| 3 | Not possible here, or refused by the load gate (the reason is printed); also a result that is not complete: machine checks that could not be watched, a step that could not run, stretching that could not be measured, no Efficiency score, a PM table or kernel log that could not be read |
| 130 | A check was stopped with Ctrl+C, SIGTERM or SIGHUP |

#### `cpu status`

What can be read on this PC, and why not: the ryzen_smu driver (its folder, the PM table version, whether `pm_table`
is readable by your user, and each PM table field as "read", "read (not checked on a real CPU yet)", "not read (waits
for a check on a real CPU)" (a row that is not confirmed for this table; none on a Ryzen 7000 desktop since the 2026-12-07 check) or "not mapped"), the Curve Optimizer read, SRS's GPU service (not set up, an older one that
cannot make every CPU read, or running, with its four CPU abilities `cpu-pm-read-v1`, `msr-read-v1`, `umc-read-v1`,
`ec-read-v1` and "MSR CPUs passed": how many `/dev/cpu/N/msr` devices systemd handed the service), `ec_sys` (loaded or
not, read-only or writing allowed, and whether SRS loaded it) and whether the machine-check log can be read. It opens no
`pm_table`, reads no MSR and no EC register. When srs-root's marker says SRS loaded the EC reader, the last line is the
unload line `SRS loaded the EC reader for this view. Unload it now: pkexec srs-root --ec-sys unload`; a module another
program loaded, a module loaded again by someone else, or a marker left with no module never gets that line. `--json`
prints one object (`driver`, `co`, `service`, `ec_sys`, `machine_checks`; 4.0.1: `machine_checks.journal` is true when the kernel log had wrapped and the systemd journal filled the gap, as `cpu mce` does). Exit 0 when the ryzen_smu driver's folder and the kernel log could both be read; 3 when either could not (the report is still printed in full); 2 usage error. The GPU service and `ec_sys` are optional parts, reported either way, and machine-check reports counted are not an error here (`cpu mce` gives the verdict).

#### `cpu monitor`

| Option | Meaning | Default |
|---|---|---|
| `--once` | One sample | |
| `--count N` | N samples (not with `--once`) | until Ctrl+C |
| `--interval S` | Seconds between samples; below 1 s it is raised to 1 s with a note (the PM table is read at most once a second per user, across SRS's programs: a protection against power side-channel reads; `SRS_DEBUG_PM=1` says when the shared limit file cannot be used and each program keeps the rule alone) | 1 |
| `--json` | One JSON object per line (`pm_ok`, `pm_age_s`: 0 = the table was read for this sample, `limiter` (`unknown`, `ppt` / `tdc` / `edc` / `thm`, `none` only when all four limits were read, else `partial (N of 4 read)`; the CSV column says the same), `use`, per-`cores`, `fields` with each state `ok` / `not_read` / `not_mapped` / `out_of_range`) | text |
| `--csv` | A header, then one row per core; an empty cell is "not read", never 0 | text |
| `--pm-index LIST` | Add the PM table's raw floats at those indices (`2,3,61-63`; 0 up to the table's size), labelled "raw, not interpreted" | off |

The sample is the CPU Monitor page's (what holds the CPU back, the measured base clock, per core the cpufreq clock, the
SMU's effective clock, voltage, temperature, the SMU's requested clock, boost rank and Curve Optimizer). (4.0.1) The text's
per-core table shows the **Requested**, **Power** and **C0** columns only when at least one core has a value for them, and a
line under it says which were left out and why; per-core power and C0 have no checked place in any PM table SRS knows yet, so
they are left out today. The note under the page explains only the clocks that are shown. The temperature line is named
"Temperature (k10temp Tctl, THM limit)" (k10temp's Tctl against the THM limit); the PM table's own reading of it is the row
"THM (the SMU's own reading)", read at a different moment, so the two can differ by a few degrees. The Curve Optimizer is read once at the
start, through SRS's GPU service. `--pm-index` is for the author's check on a real CPU (step C-1): `pm_table` is readable by
every user, so it shows nothing new; the values come from the same read as the sample (never a second one), a NaN or an
infinity is `null` in `--json` with its bits (`"bits":"0x7FC00000"`), and the raw values never make a field that waits
for that check appear: PPT still reads `not_read` beside a raw value at index 3. An index beyond the table is refused
(exit 2) before anything is read. Exit 0 every sample was read, 3 the PM table (or the raw values) could not be read
(printed with the reason), 2 usage error. Ctrl+C or SIGTERM ends it.

#### `cpu checks`

| Check | What it does |
|---|---|
| `boost` | Boost by core count: 1 to N busy cores in CPPC order, one pinned thread per core (15 s a step) |
| `stretch` | Clock stretch & frequency: one core at a time, best-ranked core first (the CPPC order; the result lists the cores in that order, 4.0.1), the timed chain (10 s a core). The requested clock (PM table) is compared with the timed chain and with the effective clock; the smaller gap decides, so both must show it (the effective clock also counts sleep, so alone it gives at most "possible stretching"). Under 1.5 % no stretching seen, 1.5 % possible stretching, 3 % or more stretching (exit 1 for either). The requested clock is worked out at a 100 MHz base clock and multiplied by the eCLK; the effective clock is measured, already real MHz. An effective clock more than 1 % **above** the requested clock is not used (the row says so) and the timed chain alone then gives at most "possible stretching" (4.0 release fix) |
| `vf` | The V/F picture: the observed voltage against clock under light to heavy loads (8 s a load). A slope is printed only from at least 5 readings with the core awake (effective clock at least 95 % of its requested clock) spanning at least 300 MHz (10th to 90th percentile); otherwise "no slope: not enough spread in clock to fit a slope (the core sat at its boost ceiling ...)". The run record's `vf` rows carry `no_slope` (`narrow`, `few_points`, `unconfirmed` or empty), `fit_points` and `spread_mhz` |
| `efficiency` | Passes per joule of a fixed workload (60 s); needs the package-power row, confirmed on a Ryzen 7 7800X3D (2026-12-07), so it runs there; on a table where that row is not confirmed it is refused (exit 3) |

| Option | Meaning |
|---|---|
| `--cores LIST` | Only these cores ("Core N", as `cpu monitor` names them; a core that does not exist is a usage error) |
| `--secs N` | Seconds per step, 1 to 600 (each check has its own default) |
| `--yes` | Start without asking |

It asks first: `This runs a CPU load for about N minutes. Save your work first. Start? [y/N]`. Without a terminal it
needs `--yes` (exit 2: "needs --yes when not run in a terminal"). The load gate is looked at before anything is asked:

- another SRS load running (a Core Cycler run, Stress & Burnin, a GPU test, a Burner search, a memory test, a CO search, or
  another CPU check) refuses the check: its words are printed and the exit status is 3;
- another program's SRS benchmark (`bench.lock`) asks `<the other load> is running. Start anyway? [y/N]` at a terminal;
  without one it exits 3 with the words, unless `--yes` was given (then it starts and says so).

While it runs, each step is printed as it starts. `Warning: another program is using N % CPU: results will be lower` is printed
when the median of the last 5 one-second readings of the CPU busy outside the check is 10 % or more; SRS's own processes
(`srs-gui`, another `sysreport-search` such as `cpu monitor`, `srs-burnerd`) are not counted. It never stops the check.
4.3: when the programs together stay under 10 % but one of them kept 50 % or more of one core busy over the whole check,
`Warning: another program was busy during this run: <program> used N % of one core (M % of the whole CPU): results will be
lower` is printed when the check ends (several warnings are joined with "; ", each kept whole). `stretch` and `vf`'s
one-core steps can add a line under a core: `Interrupts: core N also handled most of the <kind> interrupts during this
test (<count>) - results on this core can be a little lower` (at least 1,000 of one device's interrupts a second and more
than half of them; the device is named, as in `most of nvme0's interrupts`, when the PC has more than one of that kind;
information only, never in the exit status). `efficiency` shows vs last / vs best on its `Work per
joule` row. No change to options or exit codes. At the end the table is printed and saved to
`~/.cache/srs/cpu-check-*.txt`, then a `Result:` line says why the exit status is not 0. Under the table one line sums up the
run's machine checks (4.0.1): "Machine checks: none during the run." when every reading was watched and none was logged,
"Machine checks: not watched for all of the run, so SRS cannot say there were none." when part of the run was not watched;
when some were logged the rows and the result say so. Ctrl+C, SIGTERM or SIGHUP stops it: the
rows so far are kept and the exit status is 130 (1 if a wrong result had already been found). A clock basis that is not
confirmed (the eCLK is not 100 MHz while a table's clock basis is open; the Ryzen 7000 desktop table's requested clock is confirmed 100 MHz based, C-1, 2026-12-07; its effective clock is real MHz) is said in the table ("unconfirmed"),
never shown as a firm percentage, and is never exit 0: V/F and Efficiency exit 3 then. The Checks tab of the CPU Tuning
window uses the same rule (one function), so its colour is never worse than the exit status says. Exit 0 done, nothing found;
1 a wrong result, a machine-check error or stretching; 3 not possible, refused, or not complete (machine checks not
watched, a step that could not run, stretching that could not be measured, no score, an unconfirmed clock basis, a boost run
with no rows); 2 usage; 130 stopped.

#### `cpu mce`

| Option | Meaning | Default |
|---|---|---|
| (none) | Print the counts since boot, then exit | |
| `--follow` | Keep reading the kernel log and print each new report as it arrives, with the new totals; Ctrl+C (or SIGTERM) ends it | off |

It is the same as the **Machine Checks** item (User Guide: [Machine Checks](SECTIONS/processors.md#machine-checks)).
The counts are per core, per bank (the CPU's error-report slot for one unit) and per kind (corrected;
uncorrected or deferred; logged but not decoded), each in plain words. In this version a deferred error is counted
with the uncorrected ones. Reports that are not one core's (the shared L3 cache, the memory controller, other shared
units) are counted under "Not one core's". The kernel log is read as your own user (`/dev/kmsg`). It never says "no
errors" when the log was not fully read:

- where only root may read the log (`kernel.dmesg_restrict=1`) it says "Not checked: the kernel log cannot be read by this user" and exits 3;
- when the kernel log overran it says "some kernel lines were lost: errors may have been missed";
- when the log has wrapped (on some PCs the kernel's log is small and wraps minutes after boot) SRS reads this boot's
  kernel lines from the systemd journal (`journalctl -k -b 0 -o json`, as your user, read only, at most 10 s) and counts
  the journal's lines that are older than the kernel log's oldest kept line, so nothing is counted twice (4.0.1; as far as
  the journal kept them). Only
  when the journal reaches back to the boot's first kernel line does it say "since boot (the kernel log has wrapped, so its
  earlier lines were read from the systemd journal)". Otherwise it says "since the oldest kernel line still kept" instead
  of "since boot", and why the journal could not fill the gap (for example "the systemd journal gave no kernel lines of
  this boot (it may not keep them, or this user may not read them: that needs the systemd-journal or wheel group)", or
  "there is no journalctl on this PC");
- when more than 20 000 machine-check lines were logged it says "counts from the newest lines only".

```
$ sysreport-search cpu mce
Counted  since boot
Corrected errors  3  (the hardware fixed it)
Uncorrected or deferred  0

Per core
Core 3  3 corrected

Per bank (unit)
Bank 3 (Decode Unit)  3 corrected - the part of a core that decodes instructions

Newest reports (newest first)
Core 3: corrected error in the Decode Unit (bank 3) - the part of a core that decodes instructions; the hardware fixed it
...
```

Exit code 1: at least one machine-check error was seen (whether or not the log was read completely); 3: not checked, or
not read completely (lost lines, a wrapped log the journal could not fill, counts from the newest lines only) and no error seen; 0: the log was read completely (a wrapped log: with the journal's older lines, 4.0.1) and holds none; 2: a
bad option or no subcommand. `--follow` ended by Ctrl+C or SIGTERM exits by the same rule (1 once errors were seen).

### `cpu-tune` - live CPU settings: CO, PBO limits, boost, EPP, highest clock (4.0)

New in 4.0. **It changes the CPU.** Every value goes through SRS's GPU service (`srs-burnerd`): the service writes it,
reads it back and puts the start values back. The command only asks. It needs the CPU agreement (`cpu-tune agree`,
the same agreement as `co-search agree`). It writes only on a Zen 4 desktop Ryzen 7000 (Raphael) with one CCD and all 8
cores; anywhere else it says why and writes nothing. **Use at your own risk: a bad value can crash or restart the PC.**

```
sysreport-search cpu-tune status [--json]
sysreport-search cpu-tune agree [--show | --withdraw]
sysreport-search cpu-tune set-co CORE=VALUE[,CORE=VALUE...] | all=VALUE [--for MINUTES] [COMMON]
sysreport-search cpu-tune set-limits [--ppt W] [--tdc A] [--edc A] [--tctl C] [--for MINUTES] [COMMON]
sysreport-search cpu-tune set-boost [--boost on|off] [--epp WORD] [--max-mhz N [--core C]] [--for MINUTES] [COMMON]
sysreport-search cpu-tune profile list | show NAME | compare NAME | save NAME [--from now|start] | apply NAME | rename OLD NEW | delete NAME
sysreport-search cpu-tune check-write co CORE | boost [--core C] | limits [COMMON]
COMMON = [--ignore-smu-tool] [--ignore-pstate-tool] [--ignore-cooler] [--allow-raise] [--ack-crash] [--accept-current-co]
         [--accept-current-boost] [--accept-current-limits] [--no-mce-watch-ok] [--yes]
```

A change lives only while a session holds it. So `set-co`, `set-limits`, `set-boost` and `profile apply` **hold in the
foreground**: they print what was set and what was read back, then "Holding these values. Ctrl+C (or --for) puts the start
values back." At the end (Ctrl+C, SIGTERM, `--for`, or 24 hours) the start values go back and every value is read again.
A stopped or hung command stops its heartbeat, and the service then puts the start values back by itself.

| Option / word | Meaning |
|---|---|
| `status` | Only reads. Your agreement, what may be changed (CO, boost, limits) and why not, the values now, the session, the last return, an earlier boot's session, programs found. The limits: now (the PM table as you read it), the open session's start values, the highest and lowest values the service allows, and "Tctl: only lower than its start value". Fmax and the PBO scalar are not read (no PM field). |
| `set-limits` | The PBO limits: `--ppt` watts, `--tdc` and `--edc` amperes, `--tctl` degrees C. All in one request; the service writes them in the order PPT, TDC, EDC, Tctl and reads all four back after each. Each limit stays between its lowest and highest value; for PPT, TDC and EDC the highest is the administrator's maximum or the session's start value, whichever is higher (lowering from the start is always allowed). **Tctl only goes lower** than its start value: SRS reads no fused maximum (Tjmax) on this CPU. |
| `check-write limits` | A small first check: each limit **one small step down**, one at a time (PPT -10 W, TDC -5 A, EDC -5 A, Tctl -1 C). All four are read back after each step. The raw words follow each step, and a failed step too: the PM table's four limits, not rounded, with each float's 32-bit word (`PPT 78.000 W (0x429C0000)`), and the service's whole answer. Then 2 s idle, then all back. A step that would go below a limit's lowest value is skipped and said; when every limit is skipped it exits 2 ("nothing was checked"). It never raises a limit. |
| `--ignore-smu-tool` | Carry on although another program that sends SMU commands (ZenTune, ZenSMU, RyzenAdj) runs. For a **limit** change this is asked again before **every** change: "Another SMU program is running (ZenTune). A limit change while it runs can restart the PC at once. Stop it first, or carry on?" In a terminal you type CARRY ON instead. |
| `--allow-raise` | (The warning is SRS's own, in this command and the window; the service itself enforces only lowest .. max(the administrator's maximum, the start value), and Tctl never above its start value.) Set PPT, TDC or EDC **above** its start value (the value when the session began, normally the BIOS value). It is allowed, but without this switch it is warned about first, naming the start value and the new one ("WARNING: this raises a limit ABOVE its start value ...: PPT from 88 W (its start value) to 120 W"); in a terminal you type CARRY ON, without a terminal nothing is sent (exit 2). A profile that raises limits asks once, before its first step. Lowering never asks. `--yes` never answers it. |
| `--ignore-cooler` | Raise a limit above its start value although CoolerControl runs or is enabled. The warning: "CoolerControl controls your CPU fans. Higher limits make more heat; check that its CPU fan curve follows the CPU temperature." In a terminal you type CARRY ON instead. Lowering a limit needs nothing. |
| `--accept-current-limits` | Answers only the limits question: a limit still reads the last session's test value (the PC did not reset it, for example after a kexec). The values the CPU has now become the start values. It is the limits' own answer to the service (`accept_current_limits`): the CO and boost answers never accept the limits. In a terminal you type CONTINUE instead. |
| `--accept-current-co`, `--accept-current-boost` | The same, for the CO question and the boost question. A boost record the service cannot read (a damaged file) is never cleared by the CO answer: it has its own boost question, answered only by `--accept-current-boost` (or CONTINUE at the prompt). |
| `--yes` | Start without the YES question. It never accepts the agreement and never answers a program warning or a machine-check warning. |

Limits that are not there: when the SRS service is an older build (its status lacks the word `cpu-limits-tune-v1`), when
it cannot read the PM table, or when this CPU's limits are read only, a limit command says "limits are not available" with
the reason and sends nothing (exit 2). CO and boost still work in such a session.

A request cut short: when one limit was written and the next was refused, the command prints what was applied before it
stopped. That limit goes back with the session's return, like every other value.

Timing: on a real PC each limit takes about 2 s to read back (the PM table is read at most once a second). A change of all
four limits can take 10 s or more. The command waits up to 119 s for a change of one limit and 164 s for four: 15 s plus
15 s per limit for the change, plus up to 89 s for the return the service runs before it answers a safety stop. The end
waits up to 89 s when a limit was changed (the service may write all four back, each read back).

`cpu-tune set-limits` and its siblings: tested on one PC. The automated tests use a made-up SMU, PM table and kernel power
files; on a real Ryzen 7 7800X3D `check-write co` (core 7, -25 to -24 and back), `check-write limits` (PPT 1000 to 990 W, TDC and
EDC 1000 to 995 A, Tctl 89 to 88 C, each read back, all back to the BIOS values), boost off and on, one core's highest clock
(5053 to 4953 MHz and back) and `profile save` / `compare` / `apply --for 1` (a one-step plan) ran, each read back, with the start
values back at the end. Not checked on a real CPU: the EPP (the `performance` governor locked it), raising a limit, and the
returns after a hung command (no heartbeat), a stopped or removed service, a crash or a kexec. **Check this CO** is a window feature ([User Guide 9.27.5](USER-GUIDE.md#9275-curve-optimizer));
the command line has `check-write` instead. Bounds, warnings and what SRS never does: [User Guide 9.27.8](USER-GUIDE.md#9278-the-cpu-agreement-and-limits).

Questions in the middle of a session (CoolerControl, the SMU program, the limits question) keep the session's heartbeat
going while you think, so a slow answer never loses the session. Declining one sends nothing; the start values go back.

Profiles carry the limits: `profile save` writes them (from now, or the session's start values with `--from start`), and
`profile compare` shows them now and, while a session is open, at its start.

Exit codes, checked in this order: **3** = a safety stop (the service put the start values back) **or** the start values
are NOT confirmed back (the words printed say which; if they are not confirmed back, restart the PC). It is one code,
the same as `co-search` uses for the two; **1** = refused (the service's words), a load is running, or another
command holds a live CPU session; **2** = not started or a usage error (no agreement, a question that needs a terminal
or its flag, limits not available, a read-only CPU); **0** = held (or the check ran) and the start values are back.

```
sysreport-search cpu-tune status
sysreport-search cpu-tune set-limits --ppt 120 --for 10 --yes      # PPT 120 W for ten minutes, then back
sysreport-search cpu-tune check-write limits --yes                 # each limit one small step down, then back
```

### `bench` - Dhrystone and Whetstone

```
sysreport-search bench MODE [--seconds S] [--run-on all|ccd0|ccd1] [--yes]
```

| Mode | What runs |
|---|---|
| `ac` | All CPUs concurrently: Dhrystone then Whetstone on every logical CPU at once |
| `as` | All CPUs sequentially, one logical CPU at a time |
| `dd` | Per core: both SMT threads run Dhrystone, then both run Whetstone |
| `dw` | Per core: one thread Dhrystone while its sibling runs Whetstone, then swap |
| `ec` / `ep` | Efficiency cores concurrently / one at a time (Intel hybrid CPUs; Linux lists the E-cores in `/sys/devices/cpu_atom/cpus`) |
| `lc` / `lp` | Logical (SMT sibling) threads concurrently / one at a time |
| `pc` / `pp` | Performance (physical) cores, one thread per core, concurrently / one at a time (E-cores left out) |

`--seconds S` is the time per measurement, 0.1 to 60 (default 1). **Asks first** (the mode, the
time and how many CPU threads are busy; the modes that load many threads at once also warn about
unstable overclocks); `--yes` starts at once. The result is
stored and shown in the window and in `-save` reports. Results: DMIPS (Dhrystone) and MWIPS
(Whetstone), per CPU and in total; see [tools.md](SECTIONS/tools.md#cpu-benchmarks).
Exit code 0 when it ran, 1 when there is nothing to run in that mode on this CPU (for example
`ec` without efficiency cores; then there is no question either), 2 for a bad mode or option, or
when it was not started.

**Run on one CCD (4.3, `--run-on`):** on an AMD CPU with two CCDs (such as a Ryzen 9 7950X3D or
9950X) `--run-on ccd0` or `--run-on ccd1` runs the benchmark on that CCD only - the group of cores
that shares one L3 cache. `--run-on all` is the whole CPU, the default; it is accepted on every CPU
and pins nothing. See [Run on one CCD](#run-on-one-ccd---run-on) below `cachemem`; it works the same
way for both commands. On one CCD the question counts that CCD's CPU threads (`... on 8 CPU threads
of CCD 1 ...`), and the time follows them.

### `ipi` - core-to-core delay

```
sysreport-search ipi [--cpus N] [--rounds R] [--yes]
```

`--cpus N` tests CPUs 0..N-1 (default all), `--rounds R` round trips per pair (default 20,000).
Two CPU threads are busy at a time, for about a second at the defaults. **Asks first**; `--yes`
starts at once. Prints a matrix of nanoseconds, one row and column per CPU. With one CPU
(`--cpus 1`, or a one-CPU system) there is no pair to measure: it says so, exits with 2 and keeps
the last saved result. (4.2.2) A finished run adds a line to the Benchmark History (sibling and cross-core delay in ns, `sibling n/a` on a PC without SMT); a one-CPU or stopped run adds none. See [tools.md](SECTIONS/tools.md#cpu-ipi-delay).

### `latency` - memory latency by block size

```
sysreport-search latency [--max MB] [--yes]
```

`--max MB` is the largest block, 1 to 4096 MB (default 256; the window allows the same range). Since
4.2 the walk runs twice, on 4 KiB pages and then on 2 MiB pages, one buffer at a time: it uses that
much memory at a time (rounded up to whole 2 MiB) and one CPU thread, for about 6 seconds at the
default. **Asks first**; `--yes` starts at once. Prints a table - `Block`, `4 KiB pages` and
`2 MiB pages` (nanoseconds per read; `not run` when transparent huge pages are switched off, when
SRS could not read whether they are on, when it could not get the memory for that pass, or for a
block a Stop left out) and `Level` (the cache level, with `, TLB-bound (page walks)` added when a
block larger than the L2 cache that still fits in L3 is at least 1.3 times and 1 ns slower on 4 KiB
pages, and at least 90 % of the 2 MiB buffer was on huge pages; smaller blocks get no label) - then notes: how many 2 MiB blocks really were huge pages (or
that `/proc/self/smaps` could not be read, and then no block is called TLB-bound), why when few
were, what TLB-bound means (the small pages' cost: address look-ups, and scattered pages that do
not all fit in the cache), and the cache sizes. SRS changes no huge-page setting. The 4 KiB
column is always on 4 KiB pages since 4.2, so it can be higher than older results on a PC with
transparent huge pages set to `always`. See [tools.md](SECTIONS/tools.md#memory-latency).

### `pi` - SRS Pi: pi to many digits, every digit checked

```
sysreport-search pi [--digits 128k|1m|..|32m|16ki|..|1mi|..|32mi|N] [--threads N] [--method chudnovsky|agm] [--save-digits FILE] [--yes]
```

`--digits` is the number of decimal places (default `1m` = 1,000,000; `k` = thousand, `m` =
million; `ki` = 1,024 and `mi` = 1,048,576 for the **SuperPi sizes** 16ki ... 32mi; 100 to 32mi). The listed sizes are checked digit for digit with built-in SHA-256
checksums; other sizes only have their first 100 digits checked. `--threads N` (default 1) splits
the Chudnovsky series over N threads; `--method agm` uses Gauss-Legendre (always one thread).
`--save-digits FILE` writes the digits (without "3.") to FILE. **Asks first**, with the time, the
threads and the memory it needs (up to about 1.6 GB for 32mi digits); from 8 million digits, or
with all threads, it also warns about unstable overclocks. `--yes` starts at once. Exit code 0
when every checked digit is right, 1 when a digit is wrong or memory ran out, 2 for a bad option or
when it was not started. See
[tools.md](SECTIONS/tools.md#srs-pi).

### `crypto` - AES-128 and SHA-256 speed

```
sysreport-search crypto [--threads N] [--seconds S] [--all-threads-only] [--yes]
```

Measures AES-128-CTR and SHA-256 in MB/s on one thread and on N threads (default all), with
AES-NI / SHA-NI when the CPU has them and in plain C. `--seconds S` per measurement, 0.1 to 60
(default 1), about 8 measurements in all (4 with `--all-threads-only`, which skips the 1-thread
pass like the window's **All Cores**: the 1-thread column says "skipped", the run history has "-" there
and `1-THREAD-SKIPPED`). **Asks first** (with all threads it warns that every CPU
thread is 100% busy); `--yes` starts at once. The FIPS test vectors are checked first; exit code 1
if they fail, 2 for a bad option or when it was not started. See
[tools.md](SECTIONS/tools.md#crypto-benchmark).

### `prime` - count the primes up to a limit

```
sysreport-search prime [--limit 1e8|1e9|1e10|1e11|N] [--threads N] [--yes]
```

Counts the primes up to `--limit` (default 1e9; any number from 100 to 1e11, for example `5e9` or
`1g`) on N threads (default all) and checks
the count for the powers of ten 1e7 to 1e11. **Asks first** (from 1e10, or with all threads, it
also warns about unstable overclocks); `--yes` starts at once. Exit code 1 when the count is wrong,
2 for a bad option or when it was not started. See
[tools.md](SECTIONS/tools.md#prime-sieve).

### `cachemem` - Cache & Memory Benchmark

```
sysreport-search cachemem [--threads N] [--seconds S] [--isa avx512|avx2|sse2] [--mem-mib M]
                          [--only mem,l1,l2,l3] [--tests read,write,copy,latency] [--mib]
                          [--mem-write auto|clzero|stream] [--run-on all|ccd0|ccd1] [--yes]
```

Read / Write / Copy (MB/s, caches in GB/s) and Latency (ns) of the RAM and the L1, L2 and L3
caches. It loads every CPU thread and the memory bus for about 20 seconds and **asks first**;
`--yes` (`-y`) starts at once (scripts). Without a terminal and without `--yes` it does not start
(exit code 2).

4.3: the result can have a line `RAM write speed is much lower than your usual N GB/s - check memory interleaving and
channels in the BIOS` (or `RAM copy speed ...`) when RAM write or copy is more than 30 % below the median of the last 5
good runs measured alike (the same memory speed, MB unit, threads, `--isa`, `--mem-write`, `--mem-mib` and CCD; at least 3
such runs, and the memory speed from the root data). It catches a sudden drop, not a lasting one: after about three low
runs in a row the low speed is the usual. No change to options or exit codes.

| Option | Meaning |
|---|---|
| `--threads N` | Threads for the bandwidth tests (default all logical CPUs) |
| `--seconds S` | Measuring time per value, 0.1-60 (default 1) |
| `--isa` | Force the vector code (default: the best the CPU has) |
| `--mem-mib M` | RAM block in MiB, all threads together (default 1024, at least 4 x L3) |
| `--only` / `--tests` | Run only some rows / columns, e.g. `--only l1 --tests read` |
| `--mib` | Binary units (MiB/s, GiB/s) |
| `--mem-write` | RAM write method: `auto` (CLZERO on AMD CPUs that have it), `clzero`, `stream` |
| `--run-on` | (4.3) `all` (the whole CPU, the default), `ccd0` or `ccd1`: one CCD of an AMD CPU with two CCDs; see below |

x86-64 only. Exit code 0 when it ran, 1 if memory could not be allocated or a CCD run was refused
before it started (the message says why; SRS does not then say "could not allocate"), 2 for a bad
option or no confirmation. See [tools.md](SECTIONS/tools.md#cache--memory-benchmark).

#### Run on one CCD (`--run-on`)

`bench` and `cachemem` take `--run-on all|ccd0|ccd1` (4.3). It is for AMD CPUs with **two CCDs**
(such as a Ryzen 9 7950X3D, 9950X3D or 9950X): a CCD is a group of cores that shares one L3 cache,
and on X3D chips one of them carries the stacked cache, marked "(V-Cache)".

- `all` - the whole CPU, as before 4.3 (the default). Accepted on every CPU; nothing is pinned.
- `ccd0` / `ccd1` - only that CCD's CPU threads run the benchmark, one worker per CPU thread, so at
  most that many threads (`cachemem --threads` is cut to it). Each of the benchmark's own threads is
  kept on one of those CPU threads while it runs; no other program is moved and nothing on the PC is
  changed. The result has a line `Ran on: CCD 1` (or `Ran on: CCD 0 (V-Cache)`), in the terminal and in
  the saved result, and its Benchmark History settings end with ` ccd=1`, for example
  `mode=benchmark-as seconds=1 cpus=8 ccd=1` or `threads=8 seconds=1.0 code=AVX-512 ccd=1`. A CCD run
  is compared (vs last, vs best, Cache & Memory's "your usual" RAM speed) only with earlier runs on
  the same CCD - never with a whole-CPU run or the other CCD. Cache & Memory sizes its cache tests by
  that CCD's own caches.

Where `ccd0` / `ccd1` cannot be used, nothing starts. Exit code **2**, with one of these sentences
(the command's name first, e.g. `bench: this CPU has one CCD: ...`):

| The CPU | The sentence |
|---|---|
| One CCD (one L3 cache, such as a Ryzen 7 7800X3D; Intel CPUs with one L3 cache too) | `this CPU has one CCD: --run-on is for two-CCD chips` |
| Two L3 caches but not an AMD CPU (or `/proc/cpuinfo` could not be read) | `this CPU is not an AMD chip (or /proc/cpuinfo could not be read): --run-on is for two-CCD AMD chips` |
| Three or more CCDs (Threadripper, EPYC) | `this CPU has N CCDs: --run-on is for two-CCD chips` (`this CPU has 64 or more CCDs: ...` beyond what SRS lists) |
| An AMD CPU older than Ryzen 5000 (Zen, Zen+, Zen 2: `cpu family` below 25) | `--run-on needs a Ryzen 5000 or newer AMD CPU with two CCDs: on older AMD CPUs the L3 caches are not the CCDs, so SRS cannot tell the CCDs apart` |
| No L3 cache that SRS could read in `/sys` | `this CPU's CCDs (its L3 caches) could not be read: --run-on is for two-CCD chips` |

A value other than `all`, `ccd0` or `ccd1` is refused the same way (exit code 2, `unknown --run-on
value '...' (valid: all, ccd0, ccd1)`). When the CCD is there but SRS may not use any of its CPU
threads (`taskset` or a cgroup keeps it off them), the run does not start and says so: `SRS may not
use the CPUs of CCD 1 (taskset or a cgroup keeps it off them). Run it on the whole CPU.` (exit code
1, as the benchmark itself refuses it). Linux only, like the other benchmark commands. Untested on a
real two-CCD chip: the author's PC has one CCD (it was tested on made-up two-CCD CPUs); reports are
welcome.

Example (a two-CCD PC):

```
$ sysreport-search cachemem --run-on ccd0 --yes
...
Ran on: CCD 0 (V-Cache)
...
```

### `storage` - drive read / write speed

```
sysreport-search storage --dir FOLDER [--size MB] [--seconds S] [--profile standard|light] [--allow-usb] [--yes]
```

Tests the drive that holds FOLDER on a new temporary test file (`--size`, 16-65536 MB, default
1024) that is unlinked at once and gone when the test ends - existing files are never touched.
Six tests of `--seconds S` each (0.5-60, default 5): sequential 1 MiB Q8T1, 4K random Q32T16
(`--profile light`: Q8T4) and 4K random Q1T1, read and write; average, peak, IOPS and 4K Q1T1
response times. Refuses RAM (tmpfs), network and FUSE folders and too little free space; USB
drives only with `--allow-usb`. **Asks first**; `--yes` starts at once. Exit code 0 when it ran,
1 when it was stopped or hit an I/O error, 2 when it did not start (the message says why). See
[tools.md](SECTIONS/tools.md#storage-benchmark).

**SLC cache size (4.2):**

```
sysreport-search storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]
```

Writes one long new file in FOLDER (direct I/O, 1 MiB requests, 8 in flight, random data that cannot
be compressed, NOCOW on btrfs) and records the speed every second, until the speed has stayed below
60 % of the cache speed for 15 s: the drive's SLC cache, the part it writes at full speed (a slowdown
of 5 s or more when the run ends first is reported too, marked less certain). The report
gives **Today's cache size** (GB written before the drop, at the file system's fill level; or "no
drop found in N GB written"), the speed in the cache and after it, how full the file system was, what
was written, why it stopped, the drives under the folder when there are two or more (models and
kernel names only), and a speed table. A dynamic SLC cache shrinks as the drive fills, so this is
today's size, not a fixed figure.

- **Limits:** it keeps 5 % of the file system's size free (at least 20 GB, at most 50 GB) and writes at most the free
  space minus that, at most 512 GB, and at most `--slc-max-gb N` (4-512) when given. Less than 4 GB
  to write: not started (the message says how much free space it needs). Free space is read every
  second: it writes only up to the margin (then "the most SRS may write here", with the GB written)
  and stops when free space falls below it ("free space fell to ...", ` LOW SPACE` in the history).
- **The file:** new, unlinked at once (no name while it runs; the space comes back at the end, also
  after Ctrl+C, a crash or a kill). A file system that refuses direct I/O is refused (no buffered
  fallback); on btrfs a NOCOW flag that does not stick is refused.
- **Refusals** as for the speed test (RAM, network, FUSE, read-only; USB only with `--allow-usb`).
  `--slc` with `--size`, `--seconds` or `--profile`, `--slc-max-gb` outside 4..512 or without `--slc`:
  exit 2.
- **Asks first** on a terminal, with the folder, the drive, the most it writes, the free space it
  keeps and the wear ("a real write load: tens of GB written once means a little SSD wear"); No is the
  default. No terminal and no `--yes`: not started (exit 2). Ctrl+C ends the run at once and saves no
  result.
- **Progress:** while it runs, one line such as `SLC cache test: 42.0 GB written, 1850 MB/s now` goes to
  stderr about every 10 s, so a long run does not look stuck. The report on stdout is unchanged;
  `2>/dev/null` hides the progress lines. A run shorter than 10 s prints none.
- **Exit code** 0 when it ran to its end (the drop, the most it may write, the free-space margin or the
  2-hour limit), 1 on an I/O error (the result so far is shown), 2 when it did not start.
- **Result** in `~/.cache/srs/bench-storage-slc.txt` (the speed result is kept); history test
  `storage-slc`, settings `drive=<model> dev=<kernel name> fs=... full=N% max=NGB` (4.3: `dev=`, such as `dev=nvme1n1`,
  keeps two drives of the same model apart; if the kernel gives a drive another name after a restart, that drive's
  comparison starts fresh; a file system on more than one drive has `devices=N` and no `dev=`),
  result `cache N GB, A -> B MB/s` (with `, slowdown seen only N s` for a drop seen only at the end) or `no drop in N GB, best A MB/s, end B MB/s` (fewer than 5 whole seconds: `no drop in N GB, A MB/s`), plus ` ERROR` or ` LOW SPACE` when the run ended that way, then the drive's memory: `, DRAM likely`, `, DRAM no (HMB 64 MiB)`, `, DRAM unknown` or `, DRAM not checked`. `-save` shows it in the `storage-bench` item after the speed result.
- **Under tests** (`SRS_TESTING` or `SRS_TEST_BENCH_AUTO` set) it refuses with `test mode: a full SLC
  run is not allowed here` unless a test hook is active (a made-up speed trace that writes nothing,
  or a real write of at most 256 MiB).

### `os-latency` - how quickly the OS answers

```
sysreport-search os-latency [--samples N] [--tick-seconds S]
                            [--only syscall,switch,spawn,wake,timer,memory,files] [--yes]
```

Times many single samples of system calls, pipe context switches (threads and processes, same CPU
and two cores), thread create, fork and posix_spawn, futex and condition-variable wake-ups, sleep
overshoot and a periodic 1 ms tick, page faults (4 KiB and 2 MiB), mmap / munmap, and small-file
create / stat / unlink. Each row shows the median, 95%, 99%, worst and best. The CPU scheduler in
use (sched_ext such as scx_lavd, BORE, EEVDF), the preemption mode, the timer tick, the clock
source and the timer slack are shown with the result. It keeps one or two CPUs busy for about
6 seconds at the defaults and **asks first**; `--yes` (`-y`) starts at once. Without a terminal and
without `--yes` it does not start (exit code 2).

| Option | Meaning |
|---|---|
| `--samples N` | Samples for the fast tests, 100-1,000,000 (default 20,000); the slow tests use a tenth to a fortieth |
| `--tick-seconds S` | How long the 1 ms tick is watched, 0.1-60 (default 3) |
| `--only` | Run only some groups, e.g. `--only syscall,switch` |

Nothing on the system is changed. The file test uses a temporary folder in `~/.cache/srs` that
is always removed. Exit code 0 when it ran, 1 when it was stopped, 2 when it did not start (bad
option, not confirmed, not available). Example:

```
$ sysreport-search os-latency --only syscall,timer --yes
```

See [tools.md](SECTIONS/tools.md#os-latency-benchmark).

### `compute` - CPU Compute (floating-point work)

```
sysreport-search compute [--threads N] [--seconds S]
                         [--tests sgemm,dgemm,fma-sp,fma-dp,fft-sp,fft-dp,nbody,mandelbrot,raytrace]
                         [--code auto|c|sse2|avx2|avx512] [--single | --all-threads-only] [--yes]
```

Matrix multiply (SGEMM / DGEMM), peak multiply-add, FFT, N-body, Mandelbrot and a small ray tracer,
in GFLOPS or Mpixels/s, on 1 thread and on N threads, with the best vector code the CPU has. Every
answer is checked; a wrong one is shown as WRONG. With N threads every CPU is 100% busy (AVX-512
where the CPU has it), so it **asks first**; `--yes` (`-y`) starts at once. Without a terminal and
without `--yes` it does not start (exit code 2). An unstable overclock or undervolt can crash the
PC under this load; `--single` keeps it light.

| Option | Meaning |
|---|---|
| `--threads N` | Threads for the right-hand column (default 0 = all logical CPUs) |
| `--seconds S` | Measuring time per test and column, 0.1-60 (default 0.5) |
| `--tests` | Run only some tests, e.g. `--tests dgemm,mandelbrot` |
| `--code` | Force a code path (a path the CPU lacks falls back to the best it has) |
| `--single` | Only the 1-thread column (light load, half the time) |
| `--all-threads-only` | Only the N-threads column, as the window's **All Cores**: the 1-thread column says "skipped", the history line has "-" and `1-THREAD-SKIPPED` (about half the time; not with `--single`) |

Exit code 0 when every check passed, 1 when a check failed (WRONG) or it was stopped, 2 when it did
not start (bad option, not confirmed, Stress & Burnin running). Example:

```
$ sysreport-search compute --single --tests sgemm,nbody --yes
```

See [tools.md](SECTIONS/tools.md#cpu-compute-benchmark).

### `work` - Everyday work

```
sysreport-search work [--threads N] [--seconds S] [--only compress,sort,hash,text,interp]
                      [--libs zlib,zstd,lz4,xz] [--single | --all-threads-only] [--part-kib K] [--yes]
```

Compression and decompression with the system's zlib, zstd, lz4 and xz libraries (MB/s and
ratio), sorting (Mkeys/s), checksums and hashes (GB/s), text processing (GB/s) and a bytecode
interpreter (Mops/s), on 1 thread and on N threads; every result is checked. The data is generated
by SRS (your files are never read or written). It keeps every CPU busy and **asks first** with the
expected time; `--yes` (`-y`) starts at once. Without a terminal and without `--yes` it does not
start (exit code 2). A library that is not installed shows "not installed" and its rows are
skipped.

| Option | Meaning |
|---|---|
| `--threads N` | Threads for the right-hand column (default 0 = all logical CPUs) |
| `--seconds S` | Measuring time per test and column, 0.1-60 (default 0.5) |
| `--only` | Test groups, e.g. `--only compress,hash` |
| `--libs` | Compression libraries, e.g. `--libs zstd,lz4` |
| `--single` | Only the 1-thread column |
| `--all-threads-only` | Only the N-threads column, as the window's **All Cores** ("skipped" in the 1-thread column, `1-THREAD-SKIPPED` in the history; not with `--single`) |
| `--part-kib K` | Size of each generated data part per thread, 64-16384 KiB (default 1024) |

Exit code 0 when every check passed, 1 when a check failed or it was stopped, 2 when it did not
start (bad option, not confirmed, Stress & Burnin running, not enough memory). Each test group adds a
line (`work-compress` ... `work-interp`) to the history. Example:

```
$ sysreport-search work --only compress --libs zstd,lz4 --single --yes
```

See [tools.md](SECTIONS/tools.md#everyday-work-benchmark).

### `net` - Network Benchmark

```
sysreport-search net [--local] [--internet] [--seconds S] [--streams N] [--samples N] [--max-mb MB]
                     [-4|-6] [--server URL] [--hosts HOST[:PORT],...] [--yes] [--yes-internet]
```

Without options: the loopback test only - TCP throughput with 1 and N streams, UDP throughput and
loss, TCP and UDP round trip time between two programs on this PC (127.0.0.1). Nothing leaves the
computer. It **asks first**; `--yes` (`-y`) starts the loopback test at once.

`--internet` adds DNS, connect, HTTPS, download and upload tests against
`https://speed.cloudflare.com`. Before it starts it prints the server, the hosts, the tests, the
time and the data use (up to about 4 x `--max-mb`, 1000 MB with the defaults) and says the server
sees your public IP address. **It asks its own question, which `--yes` does not answer**: type `y`
at the prompt, or pass `--yes-internet` (scripts). Without a terminal and without
`--yes-internet` the internet test does not start (exit code 2). `--internet` alone runs only the
internet part; `--local --internet` runs both.

| Option | Meaning |
|---|---|
| `--local` | The loopback test (the default when neither `--local` nor `--internet` is given) |
| `--internet` | The internet tests (asks separately) |
| `--seconds S` | Seconds per throughput test, 0.1-60 (default 5); round trip tests use at most 1 s |
| `--streams N` | Connections for the "N streams" tests, 1-32 (default 4) |
| `--samples N` | TCP connects per host for the connect-time test, 1-100 (default 10) |
| `--max-mb MB` | Each transfer test stops after this many MB (default 250, 0 = no cap) |
| `-4` / `-6` | IPv4 only / IPv6 only |
| `--server URL` | Another speed test server with the same `/__down` and `/__up` paths (https only; a port in the URL is used for its connect-time row too) |
| `--hosts H,H` | Extra hosts for the connect-time test (`host` or `host:port`); one typed as a numeric address is printed and saved as "host N (a numeric address)" |
| `--yes` | Start the loopback test without asking |
| `--yes-internet` | Start the internet test without asking |

Without libcurl the DNS and connect tests still run and the HTTPS and speed rows say "not
available". No IP address, MAC address, network name or host name is printed or saved. Exit code
0 when it ran, 1 when it was stopped or a test failed, 2 when it did not start (bad option, not
confirmed, no network connection for the internet test). Examples:

```
$ sysreport-search net --yes                      # loopback only
$ sysreport-search net --internet --seconds 3 --max-mb 50   # asks; at most about 200 MB
```

See [tools.md](SECTIONS/tools.md#network-benchmark).

### `gpu` - GPU Benchmark (Vulkan)

```
sysreport-search gpu [--device N] [--seconds S] [--only fp32,fp16,fp16s,fp64,int32,read,write,copy,upload,download,latency]
                     [--mem-mib M] [--list] [--yes]
```

Measures the graphics card through Vulkan: FP32, FP16, FP64 and INT32 multiply-add (GFLOPS /
GIOPS), video memory read, write and copy, upload and download (GB/s, 1 GB = 10^9 bytes) and the
round trip of an empty dispatch (µs). Every result is checked; a wrong one is printed as WRONG
RESULT. The Vulkan loader is opened at run time: without it, or without a Vulkan driver, the
command says so and exits with 2. It **asks first** (the GPU, the time, full GPU load, and that
an unstable overclock or undervolt can crash the PC); `--yes` (`-y`) starts at once. Without a
terminal and without `--yes` it does not start (exit code 2).

| Option | Meaning |
|---|---|
| `--device N` | The Vulkan device to test, numbered as `--list` shows them (default: the first discrete GPU, else the first device) |
| `--seconds S` | GPU time per test, 0.1-60 (default 1) |
| `--only LIST` | Run only these tests (comma-separated): fp32, fp16 (FP16 packed pairs), fp16s (FP16 one value at a time; 4.1), fp64, int32, read, write, copy, upload, download, latency |
| `--mem-mib M` | Buffer size of the memory and transfer tests in MiB, 1-4096 (default: 256, less on small cards); a size above a quarter of the video memory or of the PC's memory is lowered to that, and the result says so |
| `--list` | List the Vulkan devices (number, name, type, video memory, driver) and exit; nothing runs on a GPU (like `vulkaninfo`, this creates a Vulkan instance to name the devices) |
| `--yes` | Start without asking |

Exit code 0 when every test ran and was right, 1 when it was stopped, a result was wrong or the
GPU failed during the run, 2 when it did not start (bad option, not confirmed, no Vulkan, no such
device, Stress & Burnin running). Examples:

```
$ sysreport-search gpu --list
$ sysreport-search gpu --only fp32,read,upload --seconds 0.5
```

See [tools.md](SECTIONS/tools.md#gpu-benchmark).

### `gpu-burn` - GPU Burnin

```
sysreport-search gpu-burn [--seconds N] [--backend vulkan|hip|cuda|opencl|auto] [--device N|all | --pci ADDR]
                          [--fp32|--fp64] [--load compute|vram] [--probe-reps N] [--limit C]
                          [--accept-high-limit] [--pulse ON:OFF] [--list] [--yes] [--json] [--json-live]
                          [--watch-kernel] [--allow-rocm-rdna4 | --skip-rocm-rdna4]
```

Keeps the GPU fully busy with large matrix multiplications and counts every result that differs
from the first one (0 = PASS). On a terminal a live line shows the time, GFLOPS, the error count,
edge and hotspot temperature, power and clock; the full result follows at the end. It **asks
first** (the GPU, the back end, the time, high power and heat, the overclock / undervolt warning,
the temperature limit); `--yes` (`-y`) starts at once; without a terminal and without `--yes` it
does not start (exit code 2). Before you say yes it starts no HIP, CUDA or OpenCL runtime; to name
the GPU in the question it reads only Vulkan's device list (like `vulkaninfo`, no work is sent; the Stress & Burnin window, for the OpenCL or Auto back end, also lists the OpenCL devices by name in a separate process to find ROCm on an RDNA4 card, and for HIP reads the card's graphics generation from /sys - nothing is opened). It
ends by itself at the temperature limit, on a driver error, when the GPU stops answering or when a
piece of work takes more than 2 s; Ctrl+C stops it. A driver call that never comes back is waited
for 15 s after the end, then the run ends ("the GPU driver did not come back"). A card that reports
no temperature is shown with "no temperature sensor: limit not active". **It never changes clocks,
voltages or fans.** It never burns a software renderer such as llvmpipe as a GPU: the default and
`--device all` skip it, and with only a software renderer in Vulkan it does not start (exit 2).

| Option | Meaning |
|---|---|
| `--seconds N` | How long, 1-86400 (default 60) |
| `--backend B` | `vulkan`, `hip` (ROCm), `cuda`, `opencl` or `auto` (default: Vulkan when it has a GPU, else the first back end that has one) |
| `--device N` | The device number in that back end's list (see `--list`), or `all` (default: the first GPU; CPU / software devices are skipped) |
| `--fp32` / `--fp64` | Precision of the multiplications (default FP32) |
| `--load L` | `compute` (default): the matrix multiplications. `vram` (3.0): **VRAM pattern (checked)**, see below. Vulkan only (`--backend vulkan` or `auto`; another back end is refused, exit 2); `--fp64` does not go with it |
| `--probe-reps N` | Only with `--load vram` (3.0): the copies in each timed run of the bandwidth probe, 1-256 (default: worked out from the first copy). `burner search vram` passes the count of its first step that passed to every later step, so every step's probe is the same. With the compute load it is refused (exit 2) |
| `--pulse ON:OFF` | (4.2.1) A **pulsed load**, the compute load only: ON seconds of full load, then OFF seconds idle, again and again (whole seconds, 1 to 30 each, as in `2:2`), so the GPU goes through many sudden changes from idle to full load. `--seconds` counts the idle parts too. Every check and stop goes on in the idle parts (the temperature limit, Ctrl+C, `--watch-kernel`); the report has a *Pulsed load* line and a `--json-live` sample `"pulse":"load"` or `"idle"`. With `--load vram` it is refused (exit 2) |
| `--limit C` | Stop at this GPU temperature in °C, 50-100 (default 100; hotspot / junction when the card reports it, else edge; with `--load vram` also the memory's own sensor when the card has one); 101-110 only with `--accept-high-limit` (2.4; before 2.4 the range was 50-120). `--limit-c` is the same |
| `--mem-limit C` | (3.1) `--load vram`: stop at this memory temperature instead of `--limit`, 50 to the `--limit`. SRS Burner's VRAM search sets it to the memory's own critical temperature minus 5 °C when that is below its limit |
| `--accept-high-limit` | Allow a `--limit` of 101-110 °C (above 100 °C many GPUs are already at or near their own maximum; you accept that risk) |
| `--list` | List the devices of each installed back end (or only `--backend`'s) and exit. This starts each runtime but runs no work. (4.0) On a PC with an RDNA4 card, ROCm's HIP and CUDA through ZLUDA are not started for the list unless `--allow-rocm-rdna4` is given; their lines say "not started (ROCm on RDNA4: use --allow-rocm-rdna4 to list it)" (Vulkan and OpenCL are listed as before: OpenCL by name, nothing opened). A listed device that the ROCm question covers - on such a PC every ROCm OpenCL device, and with `--allow-rocm-rdna4` every HIP and ZLUDA device, whichever card it is on - ends in `  - ROCm on RDNA4: asked before use` (`allowed (your choice)` with `--allow-rocm-rdna4`, `skipped (your choice)` with `--skip-rocm-rdna4`). With `SRS_GPU_SOFTWARE_ONLY=1` HIP and CUDA say "left out - software renderers only" and are never started |
| `--pci ADDR` | The GPU at this PCI address (as in `0000:03:00.0`) instead of a device number; not together with `--device` (2.6) |
| `--yes` | Start without asking |
| `--json` | For programs (2.6): print **one JSON object** on standard output when the run is over - nothing else is written there, the usual report still goes to `~/.cache/srs/bench-gpuburn.txt` - and use the exit codes of the table below. Needs `--yes` |
| `--json-live` | `--json`, plus one JSON line every half second while it runs (`"event":"sample"`); the result object is the last line |
| `--watch-kernel` | Also watch the kernel log during the run and for 5 seconds after it (2.6): a GPU reset or ring timeout there fails the run. See below |
| `--allow-rocm-rdna4` | (4.0) Carry on with ROCm (HIP and OpenCL) on an RDNA4 card (gfx12xx). On RDNA4 cards (Radeon RX 9000) ROCm compute has hung the GPU and caused a full GPU reset on the author's PC (the screen goes black for a moment and what is in video memory is lost), first through ROCm's OpenCL, then through HIP. So without this flag - or `--skip-rocm-rdna4` - a HIP or ROCm OpenCL run on such a card does not start: on a terminal (stdin and stderr) `gpu-burn` asks (type `CARRY ON`, or `SKIP` / Enter to skip ROCm on that card; `--yes` does not answer it; never with `--json`), else it exits 2, `not started`, and in both cases nothing (no context, no queue, no HIP start) is opened on it before the answer. The card is told by the kernel's graphics generation (read only, GC major 12; for HIP before HIP is started), else by its name; an unclassifiable card counts as RDNA4. CUDA through ZLUDA (which runs on HIP) on such a card is held back the same way, also told from /sys before ZLUDA's `cuInit` (SRS knows ZLUDA's library from the file). HIP, ZLUDA and a ROCm OpenCL context start ROCm on every AMD card in the PC, so the question comes (for ROCm's OpenCL too, whatever card its device is on) whenever any AMD card in the PC is RDNA4 (or cannot be told), also when another card is tested, and it names that card ("... so it would also start on the card at PCI 0000:03:00.0 (RDNA4)"; with one AMD card in the PC "ROCm would start on the card at ..."); older cards are not asked unless an RDNA4 card is also in the PC. The choice comes before hipInit, ZLUDA's `cuInit` and any ROCm OpenCL context; ROCm's OpenCL platform and device names are still listed before it (the OpenCL loader's query). With this flag ROCm starts on every AMD card in the PC. The report says it was used by your choice and names the RDNA4 card that caused the question. `--allow-rocm-opencl-rdna4` (the earlier name) still works and now covers HIP too |
| `--skip-rocm-rdna4` | (4.0) Skip ROCm (HIP and OpenCL) on an RDNA4 card: with `--backend opencl` another OpenCL platform's entry for that card (for example Rusticl) is used when there is one, otherwise - and always with `--backend hip` - the run goes to the Vulkan back end for that card (HIP is never started); when Vulkan cannot take it either, `gpu-burn` does not start and says why. The report says ROCm was skipped, names the RDNA4 card that caused the question, and which back end ran. `--skip-rocm-opencl-rdna4` (the earlier name) still works |

With `--device all`, a card that cannot start is marked in the table and a `note -` line says how many;
the exit code comes from the cards that ran (all of them failing to start = 1, ended early).
Exit code 0 = PASS, 1 = FAIL (errors found), stopped, ended early by a safety rule, or no verdict (see exit 13 below), 2 = not
started (bad option, not confirmed, back end not installed, no device, Stress & Burnin running).

**The VRAM pattern load (`--load vram`, 3.0).** Most of the free video memory is filled with changing patterns
(an address hash, its inverse, a checkerboard, a walking one) in parts of up to 512 MiB. How much:

- a graphics card: 70 % of what the driver reports free (Vulkan's memory budget);
- a driver that gives no such figure: half of the video memory;
- an integrated GPU (its "video memory" is the PC's RAM) or a device of another kind: the same, but at most 512 MiB;
- a software renderer: a fixed 32 MiB of the PC's memory;
- a driver that says nothing is free: the run does not start (exit 12);
- a graphics card with less than 512 MiB to fill (for example a game holds nearly all of its memory), or whose driver
  gives fewer parts than that: the run does not start (exit 12) - a smaller fill can sit in the GPU's own cache
  (64 to 128 MB on current cards), so the memory chips would not be checked (3.0);
- a graphics card with 512 MiB to 1 GiB to fill: it runs, but only part of the video memory is tested - the JSON has
  `"partial_fill":true` (also per device, with its `fill_mb`), the report and the history line say how much, and
  `gpu-burn: note - only part of the video memory was tested: ...` is printed (3.0).

The first fill is one GPU submission per part, so no single piece of work holds the desktop up. Then, in pieces of
about 20 ms, each part is read back - **every value is compared with what was written there the pass before** - and
gets the next pattern. **The run stops at the first wrong value: FAIL** (exit 11 with `--json`). The checkerboard comes
in both of its forms and the walking one reaches all 32 bit places over the passes (both are picked by the seed's top bits), and two parts that see
the same word numbers never hold the same pattern. Before the probe every part is read back once more without a new
pattern (the **closing check**). A run passes only with at least one whole pass over the fill and the closing check;
the time they need is kept free at the end. A run too short to read every part back ends early without a verdict
(`"end":"incomplete"`, exit 13). The last fifth of the run (0.2 to 5 s) is the **bandwidth probe**: seven timed runs
of copies of a 256 MiB buffer inside video memory (4 MiB on a software renderer), and their median in GB/s. Only the
copies are timed: the compare of each run's last copy with its source is a GPU submission of its own. A probe that
cannot be prepared ends the run (exit 13), and a run can end a little before its planned seconds. When the driver
refuses the 256 MiB buffer, smaller ones are tried; one below 256 MiB on a graphics card measures **no bandwidth**
(`"bandwidth_gbs":null`; the report says the buffer could fit in the GPU's cache): the verdict of the patterns stands (3.0).

Graphics memory re-sends data that arrived wrong without an error, so memory clocked too fast can pass with 0 wrong
values and only get slower: compare the bandwidth between memory clocks (that is what `burner search vram` does).
The temperature limit watches the hotspot (or edge) and, when the card has one, the memory's own sensor (hwmon
`mem`): the run then ends at the temperature limit (exit 15). The live line shows GB/s and wrong values; the report
shows the fill, the wrong values, a **Passes** line (whole passes over the fill, then the closing check), the pattern
speed and the bandwidth ("the median of 7 timed runs of N copies of M MiB inside video memory (the last copy of each
run compared with its source)"); the history line starts `load=vram`. It needs as much free video memory as it
fills: other programs that need video memory meanwhile, the desktop too, can become slow, stutter or fail. The
question before a run says how much it fills and that the desktop can stutter. The matrix load is unchanged.

**For programs: `--json` (2.6).** Without `--json` the exit codes above stay as they are. With it:

| Exit code | Meaning | `result` in the JSON |
|---|---|---|
| 0 | PASS: no wrong result, and (with `--watch-kernel`) no GPU reset seen. **Also 0 when `--watch-kernel` was asked for but the kernel log could not be read**: then `"kernel_watch":"unreadable"`, and a caller **must treat the run as not watched** (see below) | `pass` |
| 10 | Stopped by a signal (Ctrl+C, or SIGTERM from the program that started it); no errors so far | `stopped` |
| 11 | FAIL: wrong results were found (with `--load vram`: wrong values read back from video memory). Wrong results always win (3.0): also when another device (`--device all`) or the same one ended the run first, for example at the temperature limit | `fail` |
| 12 | Could not start: no device, the back end is not installed, `--pci` names no device of that back end, the GPU could not be opened | `not-started` |
| 13 | Ended early: the GPU did not answer in time, the device was lost, or the GPU runtime reported an error. With `--load vram` also: the run was too short to read every part of the fill back and do the closing check (`"end":"incomplete"`, no verdict), or its bandwidth probe could not be prepared. **No verdict** (3.0 RTM final fixes, `"end":"incomplete"`) for a run whose own numbers passed when: the compute load's set-up (opening the GPU, sizing the work) took more than half of `--seconds`, so less than half was sustained load ("the set-up ... took most of the run: only N s of the M s were sustained load, under half - run it longer"; not on a software renderer); or, with `--watch-kernel`, the watch lost kernel-log lines ("kernel log lines were lost - a GPU fault could have been missed (N lines)"). Wrong results (11) and a reset (14) still win | `ended-early` |
| 14 | A GPU reset or ring timeout appeared in the kernel log during the run (`--watch-kernel`), even if the numbers were right (a `parser-error` line alone does not count) | `fail` |
| 15 | Ended early for temperature safety, **not** a verdict about stability. Two cases: the temperature limit was reached (a cooling limit), or (3.0) a temperature sensor that could be read stopped answering 4 times in a row, so the limit could no longer work - the GPU was not reported too hot; `reason` then begins "a temperature sensor stopped answering". The JSON `end` is `temperature-limit` in both | `ended-early` |
| 2 | A wrong option (also `--json` without `--yes`); no JSON is printed | |

Wrong results **and** a reset in the kernel log give 11 (the kernel events are in the JSON all the same); a
reset together with anything else gives 14. A process killed by a signal it cannot catch has no exit code of
its own: treat that as a crash of the test.

The result object (one line; shown wrapped here, with example values from an older version, SRS 2.6.0):

```json
{"tool":"srs gpu-burn","version":"2.6.0","result":"fail","exit":14,
 "reason":"kernel log: the GPU stopped answering, ring timeout (gfx_0.0.0, in kwin_wayland), then GPU reset (MODE1, video memory wiped)",
 "end":"completed","backend":"vulkan","device":"<GPU name>","pci":"0000:03:00.0",
 "seconds":61.3,"planned_seconds":60,"precision":"fp32","limit_c":100,
 "iterations":18234,"errors":0,"gflops_avg":2710.4,
 "max":{"edge_c":64,"junction_c":83,"power_w":338,"clock_mhz":3140},
 "devices":[{"device":"<GPU name>","state":"done","iterations":18234,"errors":0,"gflops_avg":2710.4,"matrix":4096,
             "temperature_limit_active":true,"max":{"edge_c":64,"junction_c":83,"power_w":338,"clock_mhz":3140},"note":""}],
 "kernel_watch":"on",
 "kernel_events":[{"t_s":41.1,"kind":"ring-timeout","pci":"0000:03:00.0","detail":"gfx_0.0.0","process":"kwin_wayland","text":"..."},
                  {"t_s":41.9,"kind":"gpu-reset","pci":"0000:03:00.0","detail":"MODE1","vram_lost":true,"text":"..."}],
 "kernel_events_other_cards":0,"kernel_records_lost":0,"kernel_other":[]}
```

| Field | Meaning |
|---|---|
| `result`, `exit` | The verdict and the exit code (table above) |
| `reason` | Why it ended early, could not start or failed, in plain words; empty after a clean PASS |
| `end` | How the test itself ended: `completed`, `stopped`, `compute-errors`, `not-started`, `temperature-limit`, `no-answer`, `device-lost`, `runtime-error`, `incomplete` (no verdict: 3.0, `--load vram`: too short to read every part back; 3.0 RTM final fixes: the compute load's set-up took more than half of the run, or `--watch-kernel` lost kernel-log lines - `reason` says which) |
| `backend`, `device`, `pci` | What ran and where (`null` when nothing ran or the back end gives no PCI address, as a software renderer) |
| `seconds`, `planned_seconds` | How long it ran, and how long it was asked to |
| `iterations`, `errors`, `gflops_avg` | Matrix multiplications done, wrong results, average speed - summed over the devices. With `--load vram`: the parts checked, the wrong values read back, and `gflops_avg` 0 |
| `load`, `pattern_gbs_avg`, `fill_mb`, `fill_parts`, `passes`, `closing_check`, `bandwidth_gbs`, `probe_mb`, `probe_runs`, `probe_reps` | Only with `--load vram` (3.0): `"vram"`, the pattern passes' average speed (GB/s, read and write), the video memory filled (MiB) and in how many parts, the whole passes over the fill and whether the closing check ran (`true` / `false`; a pass needs at least 1 and `true`), the bandwidth probe's median (GB/s; `null` when the run did not reach the probe - stopped, ended early - or with several GPUs, whose bandwidths are in `devices[].bandwidth_gbs`, beside each device's `pattern_gbs_avg`, `passes` and `closing_check`; a device's `gflops_avg` is then 0), its buffer (MiB), how many timed runs were measured, and the copies in each run (`probe_mb`, `probe_runs` and `probe_reps` only when there is one device). A `--json-live` sample then has `"gflops":0.0` and `"gbs"`: the pattern speed now |
| `max` | The highest sensor readings of the run; `null` for a sensor the card does not have |
| `devices` | The same per device (`--device all`); `state` is `done`, `stopped`, `failed`, `ended-early` or `not-started` |
| `kernel_watch` | `off` (not asked for), `on`, or `unreadable` with a `kernel_watch_note` saying why. **`unreadable` = not watched**: the exit code and `result` then come from the test's own numbers alone, exactly as without `--watch-kernel`. A program that needs the watch must check for `"kernel_watch":"on"`, not only for exit 0 |
| `kernel_events` | With `--watch-kernel`: what the kernel log said about **this** card during the run (with `--device all`: about any of the run's GPUs). `kind` is `ring-timeout`, `gpu-reset`, `gpu-reset-done`, `device-lost`, `parser-error`, `nvidia-xid` or `gpu-hang`; `t_s` = seconds after the watch began; `process` = the program the driver blamed, when it said |
| `kernel_events_other_cards` | How many kernel-log lines were about another graphics card (each line of a reset counts; they do not fail this run) |
| `kernel_records_lost` | Kernel-log lines the watch could not read (the log overran it because the kernel wrote faster than it was read, a read error, or a line too long). A reset among them would not have been seen: the run says so on standard error ("note - N kernel-log lines lost"), and a run that would have passed ends **without a verdict** (3.0 RTM final fixes): exit 13, `"result":"ended-early"`, `"end":"incomplete"`, `reason` "kernel log lines were lost - a GPU fault could have been missed (N lines)" (without `--json`: exit 1, "ended early - ..." and NO VERDICT in the report and the history). Wrong results (11) and a reset (14) keep their codes. A search step with lost lines gets no verdict (`kernel-log-gap`) |
| `kernel_other` | Driver error lines seen that SRS does not know as a reset (shown, not counted) |

A `--json-live` line: `{"event":"sample","t_s":12.5,"planned_seconds":60,"iterations":3620,"errors":0,
"gflops":2712.0,"edge_c":61,"junction_c":79,"power_w":331,"clock_mhz":3105,"vddgfx_mv":905}` - 4.2.1: `vddgfx_mv`, the
GPU core voltage (hwmon `in0_input`, `null` when the card does not report it), and with `--pulse` `"pulse":"load"` or
`"pulse":"idle"`.

**`--watch-kernel` (2.6).** A GPU that is undervolted or overclocked too far often does not fail inside the
test program. The driver notices that the GPU stopped answering one of its work queues (a *ring timeout*),
resets the GPU, and the program that was hit is the desktop, not the test. `--watch-kernel` reads the
kernel log (`/dev/kmsg`, opened read-only, from its end: only lines that appear after the start count) while
the test runs **and for 5 seconds after the load ends**, because the moment the clocks drop is a known moment
for hangs. It knows these lines: amdgpu's `ring ... timeout`, `GPU reset begin` / `succeeded`, `MODE1 reset`,
`VRAM is lost`, `device lost from bus`, `Failed to initialize parser`; NVIDIA's `NVRM: Xid` reports; and, best
effort, i915's `GPU HANG` / `Resetting` and xe's `Engine reset`. A line that names another card's PCI address
is not counted. A line that names no card (older kernels) cannot be ruled out and is counted - also right after another
card's line (only a follow-up line - a program's lost context, a reset's "succeeded" - is taken as that card's).
With `--device all` the lines of **every** GPU of the run count (3.0: only the first GPU's did). Program names and
the text kept from a line have the PC's host name and anything shaped like a UUID masked with X, as in saved reports. **`Failed to
initialize parser` is listed (`parser-error`) but does not fail the run (3.0):** it is a program that
keeps using the GPU context an *earlier* reset took away (amdgpu writes it at every try, with no card address), not
a reset of this run - a program left open after a reset no longer fails every later run (and every step of a search). Each card's lines
are counted without a cap (3.0), so a flood of another card's lines cannot hide this card's. SRS keeps only the
newest lines; when all of this card's lines were pushed out by newer ones, the reason still names this card's first
line (kept apart) and how many there were: "... - N kernel-log lines for this card (older lines no longer kept)".
Without `--json` a reset is said on standard error ("FAIL - kernel log: ...") and the exit code is 1.

When the kernel log cannot be read (many distributions set `kernel.dmesg_restrict=1`), the run says so -
"Kernel log not readable ...: only the test's own result is checked." - and the JSON has
`"kernel_watch":"unreadable"`. It never reports "nothing seen" for a log it could not read. **The exit code
stays the test's own (0 after a clean run), so callers must treat `unreadable` as "not watched"**: a GPU
reset during such a run would not have been seen. Check `kernel_watch` for `on` before you trust a 0 as
"no reset" (to let a user read the log: run as root, add the user to a group that may read `/dev/kmsg`, or
set `kernel.dmesg_restrict=0`).

A run that fails on the kernel log (exit 14, or 1 without `--json`) is also **saved** as a failure:
`~/.cache/srs/bench-gpuburn.txt` has a red "Result of the run: FAIL - kernel log: ..." line and
"FAIL (kernel log)" in the table, and the Benchmark History line starts with FAIL and ends with the reason
(2.6.0 as first built saved such a run as PASS, because the report was written before the log was looked at).

The JSON of `gpu-burn` and `gpu-tune` is always valid, whatever a device name, a service or a settings file
holds: quotes, backslashes and control characters are escaped, and bytes that are not UTF-8 (also a letter cut
in the middle) are written as U+FFFD, the replacement character.
Not tested with the messages of a real reset yet: the patterns follow the drivers' wording.

Examples:

```
$ sysreport-search gpu-burn --list
$ sysreport-search gpu-burn --seconds 600 --limit 95
$ sysreport-search gpu-burn --backend hip --fp64 --seconds 120
$ sysreport-search gpu-burn --seconds 900 --limit 105 --accept-high-limit
$ sysreport-search gpu-burn --pci 0000:03:00.0 --seconds 60 --yes --json --watch-kernel
$ sysreport-search gpu-burn --seconds 60 --pulse 2:2      # (4.2.1) 2 s of full load, 2 s idle, again and again
```

Since 2.4 every back end uses a register-blocked matrix multiply (64 x 64 tiles, 4 x 4 results per
thread) that loads the GPU much harder; the result's `Kernel` line says which kernel ran, and
`SRS_GPUBURN_SIMPLE=1` forces the older one.

See [tools.md](SECTIONS/tools.md#gpu-burnin).

### `gpu-compare` - GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL

```
sysreport-search gpu-compare [--backends vulkan,hip,cuda,opencl] [--seconds S] [--device N] [--yes]
                             [--matrix-large off|4096|8192|auto] [--allow-rocm-rdna4 | --skip-rocm-rdna4]
```

Runs the same tests (matrix multiply FP32 / FP16 / FP64 with SRS's own kernel and with the vendor
library - hipBLAS, cuBLAS, CLBlast -, FP16 through the library's matrix-unit path - hipBLASLt, cuBLASLt -
(4.1), FP32 / FP16 (packed pairs, 4.1) / FP64 multiply-add chain, video memory copy, upload,
download, kernel launch round trip) through every chosen back end that is installed, on the same
GPU, and prints one table: `*` = fastest in the row, (N%) = that column compared with Vulkan.
The rows of 4.0 keep their names and order, so results compare with older ones; the two new rows are
"FP16 matrix multiply, vendor library, matrix units" (Vulkan: "not available: Vulkan has no vendor
library; its matrix-unit row is SRS's own kernel ..." since 4.2; OpenCL: "not available: OpenCL has no access to the matrix units") and "FP16
multiply-add chain, packed pairs (peak)". Under a ROCm / HIP or CUDA (ZLUDA) column an **FP16 library**
line says when the vendor library's own files have no matrix-unit kernels for the card (SRS only reads
the files); the note on the 1024 size is shown only when no column has that line.
4.2: a row "FP16 matrix multiply, own kernel, matrix units" (and the same row with large matrices) after the
vendor-library matrix-unit row: on Vulkan SRS's own FP16 matrix multiply on the card's matrix units, through
the driver's cooperative matrices (`VK_KHR_cooperative_matrix`); the first result is checked against SRS's own
sums (positions spread over the matrix, two whole rows, every position of one tile block), then every value of each
timed result is compared with that first result, and any difference is WRONG RESULT; ROCm / HIP and CUDA say their way is hipBLASLt / cuBLASLt, OpenCL says it has no access; a Vulkan driver without a fitting
shape says why and runs nothing. The history line gains `gemm16ownmx`. `--help` and the question before a run
name the Vulkan row.
CUDA that is really ZLUDA is labelled "CUDA (ZLUDA)" (3.0: on a PC without an NVIDIA graphics card only
ZLUDA's `libcuda` / `libnvrtc` / `libcublas` are ever loaded, never NVIDIA's own; the same in `gpu-burn`, also
for `--list` and the automatic back end choice); every OpenCL driver is its own column; a
back end that is not installed shows "not installed" and a hint. It **asks first**; `--yes`
(`-y`) starts at once; without a terminal and without `--yes` it does not start (exit code 2).
HIP, CUDA and OpenCL start their runtimes only after that. Ctrl+C stops it. CUDA runs SRS's
built-in kernels (PTX, since 2.3), so it needs no runtime compiler (NVRTC); the CUDA column's
software line says so. When CUDA was used and NVRTC is missing, one note at the end gives the
`cuda-toolkit` command and the menu path (only on a PC with an NVIDIA graphics card; not after "Don't ask again"). An OpenCL driver without
FP64 shows its FP64 rows as "not available: this OpenCL driver has no FP64 (double precision)". When the GPU hangs or
stops answering in one column, the run ends there: no later back end touches that GPU, and the
tests that did not run say "not run".

Since 2.6 a column can have a **how it ran** line under the table. ROCm / HIP and OpenCL (ROCm): the
FP32 own kernels are built for 64-wide waves, as the Vulkan driver builds its shaders
(`SRS_GPU_WAVE=32` keeps AMD's default of 32; if the compiler refuses the option or SRS's tuned
kernel text, the other is kept, and the line says what was refused and what the compiler said). OpenCL (Rusticl): the kernels are timed on the host on a queue without profiling
(`SRS_CL_TIMING=events` keeps the driver's event times), and upload and download are GPU copies
between a system-memory buffer and video memory (`SRS_CL_XFER=plain` keeps
`clEnqueueWriteBuffer` / `ReadBuffer`, and so does a driver that refuses the copy). All of this is
for `gpu-compare` only: `gpu-burn` builds, times and queues as in 2.5. A WRONG RESULT in a 64-wide
column: run again with `SRS_GPU_WAVE=32` before suspecting the card. The launch round
trip is timed on the host from the launch call until the host knows the kernel has finished, with
no sleep in SRS's wait loop for the first 2 ms; run it on a quiet PC.

| Option | Meaning |
|---|---|
| `--backends L` | Comma-separated: `vulkan`, `hip`, `cuda`, `opencl` (default: every installed one). `--backend B` is the same |
| `--seconds S` | GPU time per test, 0.1-60 (default 1) |
| `--device N` | The Vulkan device that fixes "the GPU" (numbers from `gpu --list`); the others use the card at the same PCI address (default: the first discrete GPU) |
| `--yes` | Start without asking |
| `--matrix-large W` | (4.1) `off` (default), `4096`, `8192` or `auto`: also run FP32 own kernel, FP32 vendor library, FP16 own kernel, FP16 vendor library and FP16 matrix units at that size, after the 1024 rows (FP64 stays at 1024); the rows are titled with the size that ran. `auto`: 8192 on a graphics card of its own with 8 GB or more, 4096 with 3 GB or more, else none (the Sizes line says what it chose and why). The size climbs one doubling at a time and the next is tried only when 8 x the time of one multiply at the size before x 1.5 stays under 0.5 s; a cell also needs 6 matrices + 256 MiB in half the video memory and twice its system memory free; unknown video memory: no 8192. A cell left out says "not available: not run at ..." and why. Anything else: exit 2 |
| `--allow-rocm-rdna4` | (4.0) Carry on with ROCm (HIP and OpenCL) on an RDNA4 card (gfx12xx). On RDNA4 cards ROCm compute has hung the GPU and caused a full GPU reset on the author's PC (the screen goes black for a moment and what is in video memory is lost). The comparison tells the card first - for HIP from the kernel's graphics generation in /sys before HIP is started, for OpenCL from the platform and card names (nothing is opened: the OpenCL loader's platform query lists them before the question, no context is made); ROCm starts on every AMD card, so this counts whenever any AMD card in the PC is RDNA4 (or cannot be told), whichever card is compared, and older cards are not asked unless an RDNA4 card is also in the PC; when ROCm would run and neither this flag nor `--skip-rocm-rdna4` is given, it asks on a terminal (after its start question: type `CARRY ON`, or `SKIP` / Enter to skip ROCm on that card), else it prints "On RDNA4 cards (Radeon RX 9000), ROCm compute has hung the GPU ..." with both flags and exits 2, `not started` - also when `--yes` is given, because `--yes` answers the start question, not this one. The saved report says ROCm on RDNA4 was used by your choice and names the RDNA4 card that caused the question. `--allow-rocm-opencl-rdna4` (the earlier name) still works and now covers HIP too |
| `--skip-rocm-rdna4` | (4.0) Skip ROCm on that card: the ROCm / HIP column (HIP is not even started) and the ROCm OpenCL column are not run (their cells say "not run") and the report says so, naming the RDNA4 card that caused the question, and whether another OpenCL platform's column (such as Rusticl) is the OpenCL result or there is none for this GPU. Vulkan and the other back ends run as usual; with only ROCm columns chosen, nothing runs (exit 2). `--skip-rocm-opencl-rdna4` (the earlier name) still works |

Exit code 0 when it ran and every result was right, 1 when it was stopped, a result was wrong or
a GPU failed, 2 when it did not start (bad option, not confirmed, none of the chosen back ends
installed). Example:

```
$ sysreport-search gpu-compare --backends vulkan,hip --seconds 0.5
$ sysreport-search gpu-compare --backends vulkan --matrix-large auto
```

History (4.1): the line in `bench-history.tsv` also has `fma16`, `gemm16lib` and `gemm16mx` per column, and with large
matrices `large=N` (`large=auto:N` with auto) in the settings and `large N: gemm32 ..., gemm32lib ..., gemm16 ...,
gemm16lib ..., gemm16mx ...` per column. Older lines have none of these keys.

See [tools.md](SECTIONS/tools.md#gpu-compute-vulkan-vs-hip-vs-cuda-vs-opencl).

### `cuda-toolkit` - the optional NVIDIA CUDA toolkit

```
sysreport-search cuda-toolkit [--check|--install|--ask-again|--never-ask]
```

**In plain words:** the NVIDIA CUDA toolkit is NVIDIA's free set of developer tools for NVIDIA
graphics cards. SRS can use one small part of it, the runtime compiler (NVRTC), but since 2.3 its
CUDA tests are built in, so most people do not need it. This command explains that, shows what is
installed and the install command for your Linux, and can run it.

| Option | Meaning |
|---|---|
| `--check` | (default) The explanation; NVIDIA card found or not (only a card that uses NVIDIA's driver `nvidia` counts - one passed to a virtual machine on `vfio-pci`, or on `nouveau`, does not, as for GPU Burnin's CUDA; without one: "Install: not offered", and why); the CUDA library (NVIDIA's, ZLUDA, none); NVRTC installed (version, file) or not; the install command and its size (or instructions); a red-flag warning when ZLUDA is in use; whether the GUI will ask |
| `--install` | Checks first (no install command for this Linux, pacman's database locked, no network, no `sudo` / `pkexec`), needs a terminal, shows the exact command and the full paths of the programs it uses, and runs it with `sudo` only after you type `yes` - with ZLUDA you must type `yes` twice. Then reports the result and looks for NVRTC again. Without an NVIDIA graphics card (3.0) it does not start (exit 1): SRS never uses NVIDIA's NVRTC there, and with ZLUDA, ZLUDA provides its own CUDA libraries |
| `--ask-again` | Let the GUI ask again before the next CUDA run (`Ask CUDA Toolkit=1` in `~/.config/srs/SRSDEF.ini`) |
| `--never-ask` | The GUI never asks, and `gpu-burn` / `gpu-compare` print no toolkit note (`Ask CUDA Toolkit=0`, the GUI's "Don't ask again") |

Commands it offers: Arch-based `sudo pacman -S --needed cuda` (about 2.4 GB download, 5.2 GB on
disk); Debian / Ubuntu `sudo apt-get install libnvrtc12` or `libnvrtc11.2` (about 20 MB), else
`nvidia-cuda-toolkit`; Fedora, openSUSE and others: instructions for NVIDIA's CUDA repository
(<https://developer.nvidia.com/cuda-downloads>, package `cuda-nvrtc-<version>`). With ZLUDA,
installing the toolkit is not recommended (it can replace ZLUDA's cuBLAS on the library path, and
NVIDIA's driver libraries conflict with ZLUDA). The package manager, `sudo` and `pkexec` are only
taken from `/usr/bin`, `/usr/sbin`, `/bin` or `/sbin` and run by their full path; a program of the
same name elsewhere in `PATH` (for example `~/.local/bin`) is never used, and without them in those
folders SRS does not start the install and shows the command to type yourself. The GUI has the
same under **Options -> NVIDIA CUDA toolkit for GPU tests...** (User Guide 9.20).

Exit code 0: shown, or installed and NVRTC found; 1: not started (with the reason) or the install
failed; 2: not confirmed, no terminal, or a bad option.

### `explain` - Problems and errors (3.1)

**In plain words.** The PC's warnings and errors, each explained in plain words; or explain any log line you give it.
Read only: nothing is changed and nothing is sent anywhere. The same as the window's Operating system -> Problems and
errors tab ([User Guide 6.17](USER-GUIDE.md#617-problems-and-errors-31)).

```
sysreport-search explain [--boot | --prev-boot | --since 24h|7d] [--kernel | --services] [--all] [--json]
sysreport-search explain --line TEXT [--line TEXT ...] [--json]      (--line - reads up to 200 lines from standard input)
sysreport-search explain --entries [--json]
```

| Option | Meaning | Default |
|---|---|---|
| (none) / `--boot` | This start-up's warnings and errors | this start-up |
| `--prev-boot` | The start-up before (needs a journal kept on disk) | |
| `--since 24h`, `--since 7d` | The last 24 hours / 7 days | |
| `--kernel`, `--services` | Kernel lines only / service lines only | both |
| `--all` | Also the lines SRS knows to be harmless (otherwise hidden and counted) | off |
| `--line TEXT` | Explain this line (repeat for more); `-` reads lines from standard input. Prefixes such as `[  3.14]`, `Nov 28 10:00:00 MYPC kernel:` or a `/dev/kmsg` header are removed first | |
| `--entries` | List the explanations SRS has (id, level, where the line is printed, source-checked, a sample) | |
| `--data DIR` | Use the entries in `DIR/*.txt` instead of the built-in list (to try a new entry before you suggest it) | |
| `--json` | JSON for scripts (`"format": "srs-explain"`, `"srs-explain-lines"` or `"srs-explain-entries"`) | |
| `--no-redact` | Keep identifiers. Without it the output removes them like a saved report: host name, serials, MAC and IP addresses, the user's name | redacted |

Where the lines come from: kernel lines of this start-up from `/dev/kmsg` (as your user; where only root may read it,
srs-root's saved `dmesg-raw.txt` - with levels, 3.1 - or an older cache's `dmesg.txt` without them, if it was saved after this start-up, else the journal's copy); service lines and earlier
periods from `journalctl -o json --priority=warning -n 20000` with `-b 0`, `-b -1`, `--since=-24h` or `--since=-7d`,
run with a fixed argument list (no shell). Repeats are grouped; information lines are left out unless SRS knows them as
a real problem.

```
$ sysreport-search explain
Problems and errors - this start-up, kernel and services
Read from: the kernel log (/dev/kmsg); the system journal (journalctl)
Identifiers removed (host name, serials, MAC and IP addresses, your user name); --no-redact keeps them.
1 line known to be harmless hidden (--all shows them).

Level             Count  First            Last             From             Line
Worth a look          3  Nov 24 16:00:02  Nov 24 16:00:02  kernel           usb 1-2: device descriptor read/64, error -71
Unknown (warning)     1  Nov 24 16:00:09  Nov 24 16:00:09  kernel           made-up driver: link to XXX.XXX.X.XX lost

Explain one: sysreport-search explain --line "<the line>"
```

```
$ sysreport-search explain --line "usb 1-2: device descriptor read/64, error -71"
usb 1-2: device descriptor read/64, error -71
  Explained: Worth a look [usb-descriptor-read-eproto]

  In plain words
    A USB device did not answer properly when the PC tried to start it (USB port 1-2).

  Does it matter? Worth a look
    Harmless if all your USB devices work: the PC usually tries again and the second try works. ...
  ...
  What you can do
    1. If every device works, you can leave it. It often appears once at start-up while devices wake up.
    2. Plug the device into another USB port, ideally one on the back of the PC (those are on the board itself).
  ...
```

Exit status: 0 the list was read, or at least one `--line` was explained; 3 no line given with `--line` was explained
(SRS does not know them yet); 1 no log could be read, or the `--data` folder does not load; 2 usage error.

### `resets` - Reset history (4.2.1)

**In plain words.** Why did my PC restart? The last start-ups from the systemd journal: when each started and when its log
ends, how it ended (a clean restart, power off or shutdown that the system logged, or a log that just stops; 4.3: a
shutdown that started but did not finish, "Shutdown started but did not finish (waiting for X.service)", on a PC where
one of the five start-ups before logged a line that proves a good shutdown is recorded there (a successful unmount or
swapoff, a "Reached target" shutdown line or the journal's own last line; a "Failed unmounting" line is not such proof),
and "<kind> (no 'finished' line logged)" on a PC without that proof; a shutdown that took longer than 5 minutes and
then finished is a clean one; the summary then counts "N where a shutdown did not finish"), the AMD
chipset's reset reason that the next start-up's kernel logged, machine checks and pstore crash records. Read only:
nothing is changed and nothing is sent anywhere. The same as the `[resets]` item ([User Guide 6.18](USER-GUIDE.md#618-reset-history-why-did-my-pc-restart-421)).

```
sysreport-search resets [--boots N]
```

| Option | Meaning | Default |
|---|---|---|
| `--boots N` | How many start-ups, newest first (1 to 100); fewer when the journal keeps fewer | 20 |

What it runs, as you, with a fixed argument list and no shell: `journalctl --list-boots -o json` (the plain table on systemd
older than 251), one `journalctl -o json` query for the shutdown lines of all those start-ups (by message ID, no pattern
search), and `journalctl -k -b ID -o cat` once per start-up, newest first (about 0.3 s for 20 on the author's PC; 10 s
at most each, 30 s in all). When the time runs out, the oldest start-ups are the ones whose kernel lines are not read,
and a note says which. When `journalctl` ends with an error status or is stopped after giving some lines, a note says
the list (or those lines) may be incomplete (4.3, for the shutdown lines: `The shutdown lines may be incomplete (<why>),
so a start-up may show "Ended abruptly" or "did not finish" though it was shut down cleanly.`). A query that asks for the
oldest lines (this start-up's kernel lines, where the reset reason is) keeps what fitted when it reaches its size
(64 MB) or time limit; a query for the newest lines is dropped whole, as before. A soft reboot (systemd's "System userspace is rebooting.") keeps the boot
and is not counted as an end; a journal with more than 4096 start-ups keeps the newest. It lists `/sys/fs/pstore` and
`/var/lib/systemd/pstore` (names, dates and sizes; never opened, never removed). Boot IDs are used for matching and
never printed.

On the made-up journal of `tests/reset-history-test.sh`: a start-up that ended abruptly (the next one logged a sync flood),
then a clean restart:

```
$ sysreport-search resets --boots 3
Reset history - why did my PC restart?

Start-ups shown  the newest 3 of the 4 the journal keeps (newest first)
How they ended  1 clean, 1 ended abruptly
Reset reasons  1 point at a fault (in red below)
Machine checks  logged in 1 of these start-ups
pstore  0 records (/sys/fs/pstore listed; /var/lib/systemd/pstore listed)

Started           Ended              How it ended                Reset reason   Machine checks              pstore
2026-03-01 11:05  running            Still running               -              none                        none
2026-03-01 10:05  2026-03-01 11:00   Clean restart               0x00300800     1 corrected                 none
    Reset reason 0x00300800, logged at the next start-up: software wrote 0xE to reset control register 0xCF9; ACPI power state transition occurred
2026-03-01 09:05  2026-03-01 10:00   Ended abruptly              0x08000800     none                        none
    Reset reason 0x08000800, logged at the next start-up: an uncorrected error caused a data fabric sync flood event

How to read this
...
```

Exit status: 0 shown; 1 the journal's list of start-ups could not be read (no journalctl, or nothing this user may read:
the reason is printed, no table); 2 usage error.

### `boot-check` - Boot Check (4.3)

**In plain words.** After a BIOS flash, a CMOS reset or a restart you did not expect: which of your settings changed since
the settings you marked as good (memory speed, timings, FCLK, EXPO, Curve Optimizer, PBO limits, boost,
GPU tuning, the BIOS itself), what changed since the previous start-up, and how the last start-up ended. It never changes
a setting: it only reads the PC and keeps a small record of each start-up for you. The same page as the `[bootcheck]`
item ([User Guide 6.19](USER-GUIDE.md#619-boot-check-what-changed-since-my-good-settings-43)).

```
sysreport-search boot-check [--json] [--accept] [--keep KEY[,KEY...]] [--notify] [--no-redact]
```

| Option | Meaning |
|---|---|
| (none) | Read this start-up's settings, store them, and print what changed since your good settings and since the previous start-up, how the last start-up ended, and every setting read |
| `--json` | The same as one JSON object (`format`, `this_boot`, `end`, `good`, `vs_good`, `vs_previous`, `items`; `null` where there is nothing yet). Messages go to standard error |
| `--accept` | Mark this start-up's settings as your good settings ("Marked this start-up's settings as your good settings."). Refused (exit 2) when no settings of this start-up were read (an ending alone is not enough). Without srs-root's data for this start-up only the desktop settings are marked, and it says so |
| `--keep KEY[,KEY...]` | Keep only these changes in your good settings, the rest stays as it was. One sentence per key: kept, not different, not readable now (nothing kept), or not in this start-up's settings. A key that is not a Boot Check item is an error (exit 2) |
| `--notify` | The login step (started by the autostart entry that Options -> *Check each boot and tell me what changed* writes). Shows at most one desktop notification, through `srs-gui --boot-check-notify`. Prints nothing when there is nothing to tell. Not meant to be typed by hand, but harmless |
| `--no-redact` | Show identifiers (such as the disk UUID in the kernel command line) as they are. By default they are masked; the text that comes from the last start-up's journal (the ending's sentence and its waiting unit, the last warnings; in `--json` the `end` object's `sentence`, `why`, `client`, `waiting`, `detail` and `tail`) also hides IP addresses and your user name, as in `sshd: Failed password for XXXXXX from XXX.X.X.XX port 22 ssh2`. A UUID or MAC address inside an escaped unit name (`luks\x2d<UUID>`) is masked too. The values of the compared settings are not touched by the IP rule (a version such as 1.3.0.1 stays readable) |

`--accept` and `--keep` cannot be used together; `--notify` takes no other option.

**What it reads.** As you, read only: srs-root's cached data in `~/.cache/srs/root` (the BIOS and board from dmidecode,
the memory controller's clocks and timings, the AGESA version, and its `boot-check/` folder: this start-up's ID and the
previous start-up's shutdown lines; written by *Run as root* or by the boot unit), `/proc/cpuinfo`, `/proc/cmdline`,
the modules' SPD (spd5118 driver, for EXPO/XMP), the PM table (ryzen_smu, when loaded), the Curve Optimizer through SRS's GPU service
(`srs-burnerd`'s `cpu_co_read`), and the amdgpu tuning files of each awake card. A card that is asleep is not woken
("card asleep"). Memory interleaving cannot be read on AMD Ryzen CPUs without writing to the chip, so it is always "not
readable here"; the boost clock limit (Fmax) is not read either and says the same. Neither is ever reported as changed.
The Mesa version (4.3.1) is the installed driver library's version and, for a build from git, its commit; it is "not
readable here" with Mesa older than 24.2, with two versions installed side by side and inside a Flatpak or snap. Items that need srs-root's data say "not read yet for this start-up" until it is
there. When srs-root's boot data has no ending, or srs-root could not read the journal in time, it reads the journal
itself (`journalctl -b -1`, about a minute at most); only "the journal keeps only this start-up" is kept as srs-root's
final answer. A crash record in pstore counts for the ending only when it was written at the end of that start-up (within
5 minutes before its last journal line) or saved by systemd-pstore to `/var/lib/systemd/pstore` in the first 5 minutes
of this one. An over-long value (the kernel command line, a long list of memory modules) is cut at a space and ends
`... (cut, check 1a2b3c4d)`.

**What it stores.** `~/.cache/srs/boot-check/` (each start-up's settings, the newest 30) and
`~/.local/share/srs/boot-check/` (`good.snap`, your good settings; `notified.txt`, what was already told, with a line
`end.class <boot> <class>` after `end <boot>` for the kind of ending that was told);
`~/.config/srs/boot-check.conf` holds the two choices *Also tell me after a normal shutdown* and *Also tell me about
kernel and boot-option changes* (both off). The folders are yours alone (mode 0700). Boot IDs are used for matching and
never printed.

**What is told.** Settings (memory, CO, PBO, boost, GPU tuning) and identity (BIOS, board, CPU, DIMMs, VBIOS) changes are
told once each. Software changes (kernel, kernel command line, microcode, scheduler, amdgpu firmware) are shown but
told only when you tick **Also tell me about kernel and boot-option changes** on the Boot Check page (off). The base
clock (eCLK) is measured, so it is shown as `about 104 MHz` (`--json` and the stored value keep two decimals) and
differences under 0.5 MHz are ignored. The ending is told when the last start-up did not end normally (and after a
normal shutdown only when you tick **Also tell me after a normal shutdown**). No notification is sent for "lost power
or froze" on a PC whose journal recorded no shutdown for the last three or more start-ups either (the sentence says so).

**The login step (`--notify`).** It runs once per login: `~/.local/share/srs/boot-check/login.lock` keeps a second copy
out (it then exits 0 at once). It waits until the desktop has settled (at most 2 minutes: until LACT and SRS's own
start-up GPU profile have been applied, and while SRS's GPU service has not answered yet, so a Curve Optimizer read is
not stored as "not readable" just because the service was still starting), reads and stores this
start-up, and when something is due writes `notify-pending.txt` and hands it to `srs-gui --boot-check-notify` (in the
AppImage: the AppImage's own srs-gui, else the AppImage file itself; never an srs-gui on PATH first; outside an AppImage
the srs-gui beside this sysreport-search before one on PATH). The autostart entry names the sysreport-search of the same
install by its full path (`Exec=/usr/bin/sysreport-search boot-check --notify`). When
srs-root's boot data is not there yet (the boot unit is still running), a small helper stays behind at idle priority: it
looks every 30 seconds for up to 15 minutes, and when the data arrives it stores it and tells only what that adds (the BIOS
and memory items, and the ending), so a second notification can follow in the same login. If the ending was first read
as you and srs-root's answer differs, srs-root's replaces it; it is told again only when it is a different kind of ending
that is worth a notification. It runs in the background and prints nothing (its errors are dropped). `sysreport-search boot-check --accept` while the login step runs marks only the
start-up settings and says so.

On the made-up PC of `tests/bootcheck-cli-test.sh`, after `--accept` and a BIOS update that also lowered the GPU's power
limit:

```
$ sysreport-search boot-check
Boot Check - what changed since your good settings

Boot settings                     read at start-up by srs-root (2026-12-19 09:00)
Login settings                    read after login (2026-12-19 22:13)
Good settings                     marked 2026-12-19 22:13

How the last start-up ended
How the last start-up ended is not known: boot data not collected.
(from srs-root's boot data)

Changed since your good settings
GPU 1 power limit                 304 W                             was 374 W (setting)
BIOS version                      1818                              was 1817 (identity)
BIOS date                         12/20/2026                        was 12/05/2026 (identity)
10 items were not compared: not readable here, or not read yet for this start-up.

Changed since the previous start-up
GPU 1 power limit                 304 W                             was 374 W (setting)
BIOS version                      1818                              was 1817 (identity)
BIOS date                         12/20/2026                        was 12/05/2026 (identity)

This start-up's settings
Settings
Memory speed                      6000 MT/s
...
Curve Optimizer                   not readable here (no srs-burnerd)
...
Kernel command line               BOOT_IMAGE=/vmlinuz-linux root=UUID=XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX rw quiet
...
$ sysreport-search boot-check --keep gpu1.power_cap_w
GPU 1 power limit: kept in your good settings.
```

The first time there are no good settings yet, so nothing is reported as changed and the page ends that part with
"Mark as my good settings?  sysreport-search boot-check --accept".

The notification's words, for the same change: title *Settings changed since your good settings*, text "Changed since
your good settings: GPU 1 power limit 304 W (was 374 W). BIOS version 1818 (was 1817)." (the BIOS date is left out when the version is named) Settings come first, then the BIOS and
other identity changes; a BIOS flashed again with the same version reads "BIOS 1817 re-flashed (same version, new date)".
At most six are named, then "and N more". After a start-up that did not end normally the title is *The last start-up did
not end normally* and the text begins with the ending in plain words.

**Keys** for `--keep` (as `--json` names them): `board`, `bios.version`, `bios.date`, `bios.agesa`, `cpu.model`,
`mem.dimms`, `mem.mts`, `mem.fclk`, `mem.uclk`, `mem.mclk`, `mem.ratio`, `mem.expo`, `mem.timing.NAME` (such as
`mem.timing.tCL`), `mem.interleave`, `cpu.co.N`, `cpu.pbo.ppt`, `cpu.pbo.tdc`, `cpu.pbo.edc`, `cpu.boost`, `cpu.fmax`,
`cpu.epp`, `cpu.pstate_driver`, `cpu.eclk`, `cpu.microcode`, `gpuN.vbios`, `gpuN.od.voltage_mv`, `gpuN.od.sclk_off`,
`gpuN.od.mclk_max`, `gpuN.power_cap_w`, `os.kernel`, `os.cmdline`, `os.scheduler`, `os.mesa`, `os.amdgpu_fw`, `os.x3d_mode` (4.3; only where the kernel has the X3D cache preference switch). GPUs are
numbered by their PCI address, as on the GPU page.

Exit status: 0 nothing to report: no change since your good settings (software changes count only when you turn them
on), no good settings yet (the first run), and no ending worth telling; 1 changes since your good settings or an ending
worth telling (also after `--accept` or `--keep` when something still differs, such as desktop settings the login step had
not stored yet, or changes you did not keep); 2 a bad option, a key that is not a Boot Check item, `--keep` with no good
settings yet, no state folder, this start-up's ID not readable, `--accept` with no settings read, or (`--notify`) the
login lock could not be taken. With `--notify`: 0
nothing to tell, another login step already at work, or told (srs-gui's own status: 0 shown, 3 not shown); 3 the
notification could not be shown (no `srs-gui`, no session bus or no notification service: the text is printed, nothing
is recorded as told, and the next login tries again).

### `update-lists` - newer hardware name lists (2.4)

```
sysreport-search update-lists [--list] [--yes]
```

**In plain words:** downloads the newest PCI, USB and monitor maker name lists from their official
sources, so new devices get names. Only when you run it; no root.

First it prints each list in use: file, version (or the number of entries for `pnp.ids`, which has no
version), path and whether it is yours or the system's. Then it shows the sources - `pci.ids` from
<https://pci-ids.ucw.cz/v2.2/pci.ids>, `usb.ids` from <http://www.linux-usb.org/usb.ids>, `pnp.ids` from
hwdata (<https://raw.githubusercontent.com/vcrhonek/hwdata/master/pnp.ids>) - and asks `Go on? [y/N]`.
The files go to `~/.local/share/srs/lists` (`$XDG_DATA_HOME/srs/lists` when that is set), downloaded
with `curl` (or `wget`). Each must look like the real list (its header and enough entries) or the copy
in use stays; the previous copy is kept as `.old`. From then on every lookup uses the newer of your
copy and the system's (`/usr/share/hwdata`), by the list's own version.

| Option | Meaning |
|---|---|
| `--list` | Only show the copies in use; download nothing |
| `--yes` | Download without asking |

Exit code 0: at least one list was updated or checked; 1: not downloaded (answered no, no terminal,
or every download failed); 2: a bad option. The window has the same on the Tools page (User Guide 9.21).

Every `bench` (4.2.2; the test is named after the mode, such as `benchmark-ac`), `ipi` (4.2.2), `cachemem`, `storage` (the SLC cache size test as `storage-slc`), `os-latency`, `compute`, `work`, `net`, `gpu`, `gpu-burn`, `gpu-compare`, `pi`, `crypto` and `prime` run is added to `~/.cache/srs/bench-history.tsv`. A `bench` run that was stopped is marked `(partial)`; a `bench` stopped before any CPU was measured, a stopped `ipi` and `ipi` on one CPU add no line.
Its columns (4.3: eleven): time, test, settings, result, build, other_cpu_pct, busiest, busiest_core_pct, mem_mts,
mb_bytes, conditions (`-` = not measured or not known). An older file (five columns, from before 4.3) is added to as it
is and still read. Each measured row also goes to `~/.cache/srs/bench-rows.tsv` (4.3), which vs last / vs best read.

#### bench-history as JSON (4.3)

`sysreport-search '-save=[bench-history:json]'` prints the Benchmark History item's comparison part as one JSON object:
`{"newest_runs": [{"test", "options", "time", "busy", "conditions", "rows": [{"row", "value", "dir", "vs_last_pct",
"vs_best_pct", "noise_pct", "in_noise_last", "in_noise_best", "last_busy", "older_run", "settings_note",
"cond_note"}]}]}` for the newest run of each test. `vs_last_pct` / `vs_best_pct` are `null` when there is nothing to
compare with; numbers always use a `.`; `conditions` is the run's conditions token (`null` when not known) and
`cond_note` the "conditions differed: ..." note (`""` = none). Only the runs made by a build of the same flavour as the
one asked are listed.

---

## `srs-gui` window options

| Option | What it does |
|---|---|
| (none) | Open the main window (the window with the sidebar, or the classic one when **Options -> Start in classic view** is on). |
| `--gui-open=WHAT[,WHAT...]` | Also open these panels or tools at start. In the main window an item opens on its page (for example `sensors` on the Sensors page); in the classic view it opens as its own panel. `explain` (3.1): Operating system > Problems and errors with the keyboard in its **Explain a line** box (the main window, also from the classic view), like the menus' **Explain an Error...**. |
| `--gui-tray` | Start hidden in the system tray (used by the autostart entry). |
| `--tray` | The same as `--gui-tray` (2.5): start with only the tray icons - SRS's own and / or the live tray meters (User Guide 11.1). |
| `--gui-classic` | Start in the classic view: SIV's main window with its button row, every item in its own panel (as in SRS 1.1). |
| `--gui-new` | Start in the main window with the sidebar, even when **Start in classic view** is on. |
| `--power-recorder` | Record **Power & Cost** history with no window, following the page's Recording setting (Off / For a set time / Always). Used by the optional systemd user service that **Power & Cost -> Setup -> Keep recording when SRS is closed** writes. Only one process records at a time (a lock file beside the database); stop it with Ctrl+C or SIGTERM. |
| `--boot-check-notify FILE` | 4.3, no window and no display needed: show **Boot Check**'s one desktop notification after a start-up (used by `sysreport-search boot-check --notify` at login, which writes FILE). Buttons **Open Boot Check** (starts `srs-gui --gui-open=bootcheck`; in the AppImage the AppImage itself) and **Keep this change** (adds the told items to your good settings; not shown when only the last start-up's ending is told). The notification lasts 30 minutes, as long as its buttons work (less when it is answered or closed). What it told is recorded once the desktop has taken it, so it is not told again. Exit status 0 shown, 2 a bad FILE, 3 not shown (no session bus or no notification service: the text is printed, nothing is recorded, and the next login tries again). Not meant to be typed by hand. |
| `--gpu-burn-child`, `--gpu-compare-child`, `--gpu-rocm-check`, `--gpu-rocm-check-auto`, `--rocm-opencl-rdna4 allow\|skip`, `--test-rocm-pre-check`, `--test-rocm-dialog` | Internal: SRS starts its own helper processes with these (the GPU load and the GPU Compute comparison in a process of their own; 4.0: the ROCm check on RDNA4 cards, which only lists the OpenCL platform and device names and opens nothing - for HIP the card is read from /sys, no helper - and the answer to "use ROCm (HIP and OpenCL) on this RDNA4 card?" handed to the run's own child). `--test-rocm-pre-check` and `--test-rocm-dialog` work only in the tests (`SRS_TESTING=1`). Not meant to be typed by hand. |
| any other argument | Run as the command line (`srs-gui -save` = `sysreport-search -save`). |

`WHAT` can be any item id from `--list` (e.g. `sensors`, `processors`, `pci-bus`, `processor:4`),
or one of these tool names:

| Name | Opens |
|---|---|
| `stressburn` | Stress & Burnin as last used (2.3.1) |
| `burnin` | Stress & Burnin set to Timed (CPU Burnin) |
| `stress` | Stress & Burnin set to Until Stop (CPU Stress) |
| `gpuburn` | Stress & Burnin with only GPU Burnin ticked |
| `loadterms` | Options -> Load test terms (warranty)... |
| `bench` | Benchmark |
| `ipi` | IPI Delay |
| `latency` | Latency |
| `pi` | SRS Pi |
| `crypto` | Crypto Benchmark |
| `prime` | Prime Sieve |
| `cachemem` | Cache & Memory |
| `storagebench` | Storage Benchmark (`storage` alone is the Storage page's item) |
| `oslatency` | OS Latency |
| `compute` | CPU Compute |
| `work` | Everyday Work |
| `netbench` | Network Benchmark (`network` alone is the Network page's item) |
| `gpubench` | GPU Benchmark |
| `gpucompare` | GPU Compute: Vulkan vs HIP vs CUDA vs OpenCL |
| `gputune` | The SRS Burner (GPU Tuning) tab on Benchmarks & Stress (2.6; 3.0: seven pages - Try a setting, Undervolt, Overclock, Efficiency, VRAM speed, Profiles, Report); the item name `gpu-tuning` does the same |
| `gputune-vrm` | (3.0) The SRS Burner tab on its expert page **Power stages (VRM)** - after its large warning (OK only, greyed for its first 2 seconds), as on every visit; while the expert GPU pages are off (Options -> Show expert GPU pages in SRS Burner) it opens the SRS Burner tab on Try a setting (no expert page, no warning) |
| `cputune` | The **CPU Tuning** window (4.0); opening it changes nothing |
| `cudatoolkit` | The **Options -> NVIDIA CUDA toolkit for GPU tests...** window |
| `lists` | Update hardware lists (asks first) (2.4) |
| `acpieval` | ACPI method evaluation (the one-time warning first, if not accepted yet) (2.4) |
| `idlookup` | Device ID Lookup |
| `gputop` | The Big Top window (2.5), on its Performance tab |
| `traysettings` | The Task Manager Settings (update speeds, start page, CPU units, tray meters, summon shortcut) (2.5) |
| `find` | Find |
| `explain` | (3.1) Operating system > **Problems and errors** on its Problems page, the cursor in its **Explain a line** box (the main window, also from the classic view) - like Menu -> **Explain an Error...** |
| `menu` | Pops up the Menu |
| `power-cost` | Shows the Power & Cost page (the item `power` is the expert Power status tab on Sensors) |

Opening a tool **never starts it**. Example: `srs-gui --gui-open=sensors,burnin`.
The environment variable `SRS_OPEN=sensors,burnin` does the same.

The menu entries use: `--gui-open=stressburn` (SRS Stress & Burnin),
`--gui-open=bench,ipi,latency` (SRS Benchmark), and the jump-list actions `sensors`, `processors`,
`burnin`, `stress`, `bench`, `cachemem`, `storagebench`, `oslatency`, `compute`, `work`,
`netbench`, `gpubench`, `gpuburn`, `gpucompare`, `pi`, `idlookup`, `find`, `explain` (3.1), and **Classic View** (`--gui-classic`).

---

## `srs-root`

```
pkexec srs-root            # or: sudo srs-root
sudo srs-root --user NAME  # collect for another user (used by the boot unit)
pkexec srs-root --acpi-eval METHOD [ARG...]   # evaluate one ACPI method (2.4; what the window's ACPI method evaluation runs)
pkexec srs-root --ec-sys load|unload|status   # the EC reader for EC Registers (live) (4.0; read only)
srs-root --help            # the usage text (also -h); needs no root
```

Collects root-only data for the user who started it (`PKEXEC_UID` under pkexec, `SUDO_UID` under sudo,
else root itself) and puts it into that user's `~/.cache/srs/root/`. It must run as root.

**What it checks first (2.6).** Before it creates or changes anything, srs-root checks its arguments and
that it is root. Only these forms are accepted: no arguments, `--user NAME` (exactly one name),
`--acpi-eval METHOD [ARG...]`, `--ec-sys load|unload|status` (4.0) and `-h` / `--help`. Anything else - an unknown option, `--user` with no
name, a stray word - prints the usage text and exits 2. Started without root it says
`srs-root: needs root (use: pkexec srs-root). Nothing was changed.` and exits 2. (Before 2.6 all of
these ran a full collection anyway, which without root overwrote the good cached files with
"Permission denied" texts.)

**How the data gets to you (2.6).** Root no longer writes inside your home folder:

1. Everything is collected in a new folder that only root can enter (`/run/srs-root.XXXXXX`). It is
   removed when srs-root ends, however it ends.
2. When the collection is complete, the folder is given to you (`chown`) and put in place of
   `~/.cache/srs/root` by a process that runs **as you** (through `runuser`, or `setpriv`). The cache
   is replaced only then, in one step: a run that fails or is interrupted leaves the earlier data as it
   was. `acpi-calls.txt` is carried over. The folder is yours alone (mode 700).
3. Only one srs-root runs at a time (a lock, `/run/srs-root.lock`), so the boot unit and the window's
   Run as root cannot mix their files. A second one waits up to 3 minutes, then exits 4.

Because the last step runs as you, a link planted in `~/.cache/srs/root` can no longer make root write
to the file it points at (this closes a symlink issue that was there since the helper was added).

| Exit code | Meaning |
|---|---|
| 0 | Done (or `--help`) |
| 2 | Wrong arguments, not root, or no such user; `--acpi-eval`: a method or argument that is not allowed. Nothing was changed |
| 3 | `--acpi-eval`: the `acpi_call` module is not installed; `--ec-sys`: `ec_sys` could not be loaded, came up writable (it is unloaded again at once), or could not be unloaded (in use, or another program turned writing on: the command to unload it by hand is printed) |
| 4 | Another srs-root did not finish within 3 minutes; nothing was collected this time |
| 5 | The data was collected but could not be put into the cache; the earlier data is unchanged |

**`--ec-sys load|unload|status` (4.0).** The EC reader for the live **EC Registers (live)** item; it collects nothing else.
`load` runs `modprobe --first-time ec_sys write_support=0` (read only: SRS never writes the EC, not even its bank register 0xFF)
and writes the mark `/run/srs-ec-sys.loaded` with the module's inode number, so the mark names that very copy; a module that
came up writable is unloaded again at once (exit 3), and an `ec_sys` that is already loaded is left as it is. `unload` removes the
module only when the mark names the copy loaded now (only what SRS loaded; a module you loaded, or one loaded again by someone else,
is left alone and the stale mark removed); a module that someone turned writing on in is left loaded, the mark removed, exit 3, with
`sudo modprobe -r ec_sys` for you to run. `status` prints `ec_sys: loaded` or `not loaded`, `write_support` and whether the mark is
SRS's. srs-gui offers `unload` when it quits and the mark is SRS's.

A collection prints one line per step:

```
srs-root: dmidecode
srs-root: decode-dimms
srs-root: smart
srs-root: acpi-tables
srs-root: lspci
srs-root: msrs
srs-root: umc
srs-root: aod
srs-root: ebda
srs-root: vbios
srs-root: gpio
srs-root: done -> /home/you/.cache/srs/root
```

Since 2.4 it also collects (each only where it applies; files in `~/.cache/srs/root/`):

| File | What |
|---|---|
| `umc.txt` | AMD Ryzen 7000 / 9000 desktop: memory controller (UMC) registers, read through the ryzen_smu driver's `smn` file (an address written there only selects what is read: 4 bytes, never the 8-byte form that writes; each value read twice under `/run/srs-smn.lock`). Without the driver: a "not read" line |
| `intel-imc.txt` | Intel Core 6th gen to Core Ultra (experimental): the memory controller's timing registers, read by `sysreport-search intel-imc-dump` (MCHBAR mapped read-only from `/dev/mem`, aligned 32-bit reads; the window is never switched on) |
| `aod.bin`, `aod.txt` | AMD: the BIOS's AOD table (memory settings), named by an SSDT; read from `/dev/mem` only when the kernel allows it (`iomem=relaxed` on kernels with IO_STRICT_DEVMEM), else `aod.txt` says why; without it, the page reads `/sys/kernel/aod_voltages/full_raw` when QTuxTimings' `aod_voltages` module is loaded (never loaded by SRS; `SRS_AOD_SYSFS` overrides the path for tests) |
| (`rapl.txt`) | SRS 2.4 to 3.2 only: AMD's package and per-core energy counters. Since 4.0 SRS does not read them (PLATYPUS) and removes an old file |
| `ebda.txt`, `ebda.bin` | The BIOS Data Area's EBDA pointer (0x40E) and, when there is one, the EBDA (below 0xA0000, at most 64 KiB) |
| `vbios-<pci>.bin` | Each AMD GPU's VBIOS, copied from the driver's memory (debugfs `amdgpu_vbios`); the GPU's ROM is not touched |
| `gpio.txt` | The kernel's GPIO table (debugfs `gpio`) |
| `dri-debugfs.txt` | (3.0) For each amdgpu card, whether the two debug files of fpsflow's `debugfs.patch` are there - names only, the files are never opened (the card is told by the debug folder's own folder name); for SRS Burner's expert page Exact clock floor / ceiling |
| `efi-systab.txt`, `esrt.txt` | The UEFI System Table pointers and the ESRT entries' root-only files |
| `pmic-*.txt` | Opt-in (Options > Read DIMM voltages from their PMIC chips, `Read DIMM PMIC=1`): each DDR5 PMIC's registers 0x00-0x3F, `i2cdump -y -r 0x00-0x3F BUS ADDR b` (byte reads, no `-f`) |
| `ec.bin` | Opt-in (Options > Read the embedded controller, `Read EC=1`): the EC's 256 registers via `ec_sys` loaded with `write_support=0`, unloaded again if srs-root loaded it |
| `acpi-calls.txt` | The log of `--acpi-eval` (time, call, result) |

**`--acpi-eval METHOD [ARG...]`** (2.4) evaluates one ACPI method through the `acpi_call` module and
exits; nothing else is collected. METHOD must be an ACPI name path (`\_SB.PCI0.GPP0._STA`, segments of
up to 4 characters `A-Z 0-9 _`); each ARG a number (decimal or `0x` hex), a `"string"` (letters,
digits, space, `. _ -`, up to 64) or a buffer `b` + hex bytes; at most 7. Anything else exits 2 without
running. It loads `acpi_call` (exit 3 if it is not installed), writes the call to `/proc/acpi/call`,
prints the result and appends it to `acpi-calls.txt`. **This runs BIOS code and can change hardware
state**; the window asks once before it allows it (User Guide 9.22).

- `-h` / `--help` prints the usage text (2.6). Any other argument than `--user NAME` or `--acpi-eval ...` is
  refused with exit 2; before 2.6 it was ignored and a full collection ran.
- The log line of `--acpi-eval` is appended by a process running as you as well (2.6).
- `--user NAME` works only as root; exit code 2 if not root or the user does not exist.
- Set `SRS_SMART_USB=1` to include USB-attached disks in the SMART collection.
- Tools that are not installed are skipped.

Boot unit: `srs-root@NAME.service` runs `srs-root --user NAME` once per boot (Nice 19, idle I/O).
`sudo systemctl enable --now srs-root@$USER.service` / `disable`.

## `srs-burnerd` - SRS Burner's GPU service (3.0)

```
pkexec /usr/lib/srs/srs-burnerd --setup [--user NAME] [--accept-agreement=1] [--accept-cpu-agreement=V]
pkexec /usr/lib/srs/srs-burnerd --remove [--user NAME]
pkexec /usr/lib/srs/srs-burnerd --set-limit voltage-floor=MV | sclk-ceiling=MHZ | allow-lact-override=0|1 | cpu-co-floor=N | cpu-ppt-max=W | cpu-tdc-max=A | cpu-edc-max=A | cpu-tctl-max=C | NAME=default [--i-accept-the-risk]
/usr/lib/srs/srs-burnerd --agreement | --cpu-agreement | --cpu-agreement-version | --limits | --paths | --version | --help
```

A small service that runs as root in the background and that the SRS Burner (GPU Tuning) tab and `burner status` ask about
the cards. It is the **only** part of SRS that changes a graphics card's settings: from 3.0 an AMD card's
voltage offset, core clock offset, highest memory clock and power limit, its fan curve and zero RPM, and back to
factory settings; and (untested: no NVIDIA card was ever used) an NVIDIA card's core and memory clock offsets,
power limit (never above factory) and core clock lock, and back to factory settings - inside the driver's range and
its own limits. Installing SRS never switches it on, and **its changes stay locked until the GPU
tuning agreement is accepted**. Full details: `man 8 srs-burnerd`.

> **At your own risk.** A change can freeze the screen, crash programs, restart the PC, lose unsaved work and give
> silently wrong results. A raised power limit can overheat or permanently damage the card, its power cables and
> connectors, and the power supply, and may void the warranty. SRS has no warranty; you are responsible.

| Option | Meaning |
|---|---|
| `--setup` | Put a user on the service's list (`/etc/srs-burner/srs-burnerd.conf`, `allowed_uids`) and switch it on (`systemctl enable --now srs-burnerd.socket`). Needs root: `pkexec` puts the user who typed it on the list. Without `--accept-agreement` it prints the agreement and leaves changes locked (an agreement accepted earlier is kept). **On a PC with an NVIDIA card** (only there) it also writes the unit's NVIDIA drop-in `/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf`: the NVIDIA device files only while the agreement is not accepted, and also `CAP_SYS_ADMIN` once it is (untested on real cards; see `man 8 srs-burnerd`, NVIDIA). It writes the file only when it changes, then runs `systemctl daemon-reload` and `systemctl try-restart srs-burnerd.service`; if either fails it prints a WARNING and the next `--setup` runs both again (a note `.srs-burnerd-reload-pending` in the drop-in's folder). On a PC without an NVIDIA card it removes a drop-in left from earlier. If the drop-in cannot be written or removed it prints a WARNING and the set-up goes on (exit 0) |
| `--accept-agreement=1` | With `--setup`: accept the GPU tuning agreement (version 1, the one this build shows; another number is refused): writes `agreement = 1` into the settings file and unlocks changes |
| `--accept-cpu-agreement=V` | (4.0) With `--setup`: accept the CPU agreement for the service (V = the version `--cpu-agreement-version` prints; another number is refused). It is written into its own file, `/etc/srs-burner/cpu.conf` (`cpu_agreement = V`), never into the two older files, so SRS 3.2.0 keeps trusting them if you go back. Alone it runs the normal set-up (user, socket) without the GPU agreement text and the "changes stay locked" notice, leaves GPU tuning as it was and **switches nothing off** (not Tux Burner, not another CPU tool: you stop those yourself). The floor and every other line already in `cpu.conf` stay byte for byte. A `cpu.conf` that is not trusted is not changed |
| `--user NAME` | With `--setup`: the user to allow (default: the one who ran pkexec or sudo). With `--remove`: take only that user off the list |
| `--remove` | First remove the unit's NVIDIA drop-in, if there is one (and its folder when empty; then `systemctl daemon-reload`; a WARNING if it cannot), then switch the service off (`systemctl disable --now srs-burnerd.socket`, `systemctl stop srs-burnerd.service`) and delete its settings file (a limits file stays) and the start-up profile it kept (`/var/lib/srs-burnerd/boot-profile`, `tuned`). If a tuning session was open (its record `session` is there after the stop) it prints a WARNING - the card keeps the values SRS was trying, its start values are not put back, restart the PC - and removes that record, so a later `--setup` does not write to the card by itself; with `--user` only that user's start-up profile - the running service drops it too: a start-up profile of a user who is no longer on the list is nobody's, it is removed at the next request and the other users can choose their own. Removing the package (not an update) runs `--remove` too, when the service was set up: the list of allowed users and the accepted agreement are deleted, so after a reinstall `--setup` and the agreement are needed again; it says what stays (a limits file, the notes in `/var/lib/srs-burnerd`) |
| `--set-limit NAME=VALUE` | Move a limit in `/etc/srs-burner/limits.conf`: `voltage-floor=MV` (-500 .. 0, default -110), `sclk-ceiling=MHZ` (0 .. 5000, default 1000) or `allow-lact-override=0|1` (whether "test anyway" while LACT runs is honoured; default 0), or `NAME=default`. Needs root. Stricter: done at once. Past the default: a strong warning, and nothing changes without `--i-accept-the-risk`. No power-limit setting exists |
| `--agreement`, `--limits` | Print the agreement; print the limits in force and where they come from (4.0: also the CPU floor `cpu-co-floor` and whether the CPU agreement is accepted) |
| `--cpu-agreement`, `--cpu-agreement-version` | (4.0) Print the CPU agreement; print its version number alone |
| `cpu-co-floor=N` (of `--set-limit`) | (4.0) The CPU Curve Optimizer floor in `/etc/srs-burner/cpu.conf` (`cpu_co_floor`), the deepest value a CPU search may write: -50 .. 0, default -30. Below -30 needs `--i-accept-the-risk` and shows the strong warning; `-30` or `default` removes the line. It never goes into `limits.conf` (the window's Limits dialog has only the three GPU limits). `--remove` takes `cpu_agreement` out of `cpu.conf`, keeps the floor and every other line there as it keeps `limits.conf`, first puts an open CPU session of this boot back (the service's return, CO, limits, clocks; only once the service is stopped; no new try after 30 s), warns "a CPU session is open ...; restart the PC to be sure the BIOS values are back" only when that does not succeed, and drops the `cpu-co-session` / `cpu-co-prev` records |
| `cpu-ppt-max=W`, `cpu-tdc-max=A`, `cpu-edc-max=A`, `cpu-tctl-max=C` (of `--set-limit`) | (4.0) The highest PBO limits the service sets, kept in `/etc/srs-burner/cpu.conf` (`cpu_ppt_max`, `cpu_tdc_max`, `cpu_edc_max`, `cpu_tctl_max`), never in `limits.conf`. PPT / TDC / EDC take 10 .. 1000 (defaults 1000 W / 500 A / 500 A); above the default (TDC and EDC only) it shows the strong warning and needs `--i-accept-the-risk`, a lower value needs nothing. Tctl takes 60 .. 115, never needs the flag, and a CPU session sets Tctl only lower than its value when the session begins (SRS reads no fused maximum on this CPU; no line = no bound but that). The floors are fixed in the program (40 W / 30 A / 40 A / 60 C): a value below one is refused, and a `cpu.conf` holding one is not trusted. `default` removes the line. These commands and `--limits` send nothing to the SMU. `--limits` also prints `co-ceiling 0 (fixed)`; `--remove` keeps these lines |
| `--paths` | Print the socket, settings and limits files and system folder it uses, and whether it is a release or a test build |
| `--version`, `--help` | Version (with the protocol and agreement version); short help |

Without an option it serves: systemd starts it through `srs-burnerd.socket` on the first request.

**Who may ask:** only the users on the list. No settings file, an empty list, or a settings file that is not
a plain root-owned file only root can change (in a folder that is root's alone): **everybody** is refused, root
included. With at least one user listed, root may ask too. The list is checked at the door and again before
every answer. At most 8 connections at once, 4 per user; 10 s without a request closes one (empty lines do
not count). Refusals are logged at most once per user every 10 s; every change is logged with the user, the card
and the writes.

**What it answers** (one JSON object per line on `/run/srs-burnerd.sock`, at most 64 KB per request; an
unknown field or method is refused by name):

| Request | Answer |
|---|---|
| `{"method":"status"}` | `service`, `version`, `build`, `protocol_major` 1, `protocol_minor` 10 (4.2.2; a client checks the minor it needs - `>= 7` for the CPU CO session, `>= 8` for the CPU reads, `>= 9` for boost, `>= 10` for the NVMe power state; the limits came later inside 1.9, so check `cpu-limits-tune-v1` for them - and the capability words), `capabilities` (`srs-burnerd-v1`, `gpu-capabilities-v1`, `gpu-telemetry-v1`, `amd-tuning-v1`, `amd-lact-gate-v1`, `amd-sclk-ceiling-v1`, `amd-limits-file-v1`, `gpu-reset-defaults-v1`, `tuning-session-v1`, `gpu-reset-events-v1`, `start-values-v1`, `boot-profile-v1`, `fan-curve-v1`, `nvidia-tuning-v1`, `cpu-co-read-v1`, `cpu-co-tune-v1`, `cpu-pm-read-v1`, `umc-read-v1`, `msr-read-v1`, `ec-read-v1`, `cpu-boost-tune-v1`, `cpu-limits-tune-v1`, `nvme-ps-read-v1`), `mode` (`tuning` / `read-only`), `agreement_version`, `agreement_accepted`, `writes_locked` (`null`, or `code` and `why`); `session`, `last_return`, `reset_watch` (`source`, `listening`, `why_not`, `events_seen`, `resets`, `events_lost`, `quiet_wait_s`, `writes_wait_s`, and - an added field, protocol 1.2 unchanged - `start_id`: a new random id each time the service starts, so a client sees a restart even when the counts were 0 before and after; an older service has none). Added in the same way (new in 3.0): `last_return` has `session_id`, the public id of the session that return was of (16 hex digits; `tuning_session_begin` answers it as `id`; it is never the secret session name), so a client can tell its own return's outcome from another session's. Protocol 1.3 (the start-up profile): `boot_profile` (`null`, or `name`, `pci`, the four ids, `values`, `state` `on` / `off`, `why_off`, `yours`, `done_this_boot`, `skipped_this_boot` (skipped once in this boot after an unclean shutdown), `last`) and `unclean_shutdown` (`null`, or `{}`: this start of the service found that an earlier boot ended without a clean stop while SRS had changed a card; no boot id is given); protocol 1.8 (4.0): `hw_read` (`msr_cpus`: how many CPUs' MSR files systemd handed the service) |
| `{"method":"gpu_capabilities"}` (optional `"pci":"0000:03:00.0"`, `"wake":true`) | `gpu_count`, `lact_running`, and per card: identity (PCI address and ids), `overdrive`, `tuning` (`writable` / `read-only`), `can_change`, the values now on the card with the driver's ranges, the power limit with its range and factory value, and for AMD cards with an OverDrive table the `limits` (floor -110, suggested -110, ceiling +1000, suggested cap +500, or the limits file's values; `null` with `limits_error` when that file cannot be used) |
| `{"method":"gpu_telemetry"}` (optional `pci`, `wake`) | per card: edge and hotspot temperature, power draw, core clock, core voltage, fan speed |
| (NVIDIA cards in `gpu_capabilities`, protocol 1.5) | an `nvidia` block: `untested` true, `nvml` (`ok`, `unavailable` with `why`, `not-read` for a sleeping card, `not-asked`), `name`, `core_offset` and `memory_offset` (`current_mhz`, `range_mhz` from NVML), `clock_lock` (`range_mhz`: the supported clocks; `srs_min_mhz` / `srs_max_mhz`: the lock SRS set in this boot; `readable` false), `limited_by_mask` (NVML's clock event reasons), `can_change`, `limits` (`core_offset_ceiling_mhz` 300, `core_offset_suggested_cap_mhz` 150, `memory_offset_ceiling_mhz` 1000, `power_ceiling` the default limit, `curve` read only); the power limit is in `power_limit` (NVML's management limit, its constraints and its default) |
| `{"method":"cpu_co_read"}` (no fields; protocol 1.6, `cpu-co-read-v1`, 3.2) | every CPU core's Curve Optimizer value, READ only, without the agreement: `state` (`ok`, `no-driver`, `not-yet` - a CPU family whose reading is not verified (only Zen 4 Raphael is read) or not known: no SMU command is sent -, `unreliable` - two passes did not agree in 3 tries, with `busy` naming another SMU program when one is seen -, `failed`, `not-asked`), `codename` (ryzen_smu's number, `null` = no driver), `family`, `layout_verified` (one CCD, no disabled cores), `tries`, `busy`, `why`, `cores` (`core`, `co`; only for `ok`), `raw` (`core`, `word`: each core's answer word of the last pass in hex, for a check by hand; `failed` with `why` "the SMU did not answer this read message (0xD5)" when every try was refused with an echo by every core). Only Raphael is read: checked on a Ryzen 7 7800X3D (Zen 4 Raphael, one CCD) against two real values - all 8 cores read -25 while -25 was applied (by a boot-time SMU tool) and -10 after the BIOS was set to -10 (raw words 0xFFFFFFE7 / 0xFFFFFFF6, the CO sign-extended; a word that is not sign-extended is not believed). It is the value in effect, which a boot-time tool (ZenSMU, ZenTune, ryzenadj) can make differ from the BIOS's. The service picks the SMU message from its own table (RSMU 0xD5 on Raphael, one core's mask at a time, through the ryzen_smu driver's `smu_args` and `rsmu_cmd`); a message ID, a core or a value in the request is refused as an unknown field, and there is no CO write |
| `{"method":"cpu_co_session_begin"}` (optional `co_floor` -50 .. 0, `ignore_smu_tool`, `accept_current`, `accept_current_limits` (the limits' own answer to `cpu-limits-not-reset`, see `cpu_limits_set`) and `accept_current_boost` (the boost record's own answer: the only answer that clears a boost record that is damaged; one that can be read is still cleared by `accept_current` after its own question); 4.0; protocol 1.7, `cpu-co-tune-v1`) | begins the one CPU CO session (separate from the GPU's tuning session). Refused, in this order: `no-cpu-agreement` / `cpu-conf-bad` (nothing touches the SMU before these), `cpu-return-failed` (the last session's start values could not be confirmed back in this boot - until a retry of that return succeeds -, or a record that cannot be trusted, or its record is still kept: restart the PC; the kept record is never overwritten), `cpu-session-active` / `cpu-session-returning`, `smu-tool-running` (another SMU program runs, named; begin again with `"ignore_smu_tool":true` when the user chooses to carry on), `cpu-read-only` (why: not Zen 4 desktop Raphael with one CCD and all 8 cores), `co-unreadable`, `cpu-co-not-reset` (a core still reads the last session's test value - after a kexec, say -, `not_reset` names them (`core`, `co`); or the last record was damaged, `record_damaged` true; begin again with `"accept_current":true` when the user chooses to keep the current values as the start values. The record's whole evidence is logged on every such choice and before any clear; the record's owner or root clears it by that choice, another user's choice begins but keeps it (not asked again in that service run); an unusable `cpu-co-prev` counts as damaged), `state-unwritable`. Answer: `session` (32 hex digits), `id` (16, public), `floor` (cpu.conf's, made stricter by `co_floor` only), `cap` 0, `start` (`core`, `co`: every core's value now), `smu_tools` (`null` or the program the user carried on with), `kept_on_disk` |
| `{"method":"cpu_co_set","session":"...","core":3,"co":-28}` (optional `ignore_smu_tool`) | one core's CO. Refused: `no-session`, `not-yours`, `no-such-core`, `outside-limits` (below the floor or above 0 - except the core's own start value, which is always allowed; a positive value, and any value for a core whose start value is positive, never), `smu-tool-new` (a program that was not there at begin), `smu-tool-locked` (ZenSMU's or linux-ryzen-undervolt's lock held for 5 s; names it. Only a plain file owned by root is such a lock: a FIFO, a folder, a link or another owner's file there is not, and is named once in the log), `state-unwritable` (the record is written before every SMU write; nothing is sent without it). Answer: `core`, `co`, `readback` (every core, read back after the set); `unconfirmed` [0] and `note` when core 0 is expected at 0 and reads 0 ("not confirmed"). Safety stops (the session ends, the start values go back at once): `readback-mismatch`, `write-failed`, each with `returned` (true = every core reads its start value again), `differs` (`core`, `want`, `got`), `cores` |
| `{"method":"cpu_co_heartbeat","session":"..."}` | `{"state":"open"}` (every 5 s; any request naming the session counts, also when it ends). With no heartbeat for 20 s the service's thread gives the session up and puts the start values back AT ONCE, with no client (the outcome in `status` `cpu.last_return`). A return that failed leaves the session `returning` (every request naming it: `cpu-session-returning`) and is tried again every 30 s for 10 min. A restart of the service in the same boot brings the session back from its record (its client has the heartbeat time to answer; a session whose return had failed is tried again at once); a stop (SIGTERM) leaves it and writes nothing |
| `{"method":"cpu_co_session_end","session":"..."}` | always puts the start values back: `returned` true and `cores`, or `returned` false and `why` ("restart the PC to get the BIOS values back"; also when another tool's lock stays held: the return waits at most 3 s for the locks in all and never writes while one is held by a root process; a lock whose every holder is positively identified - /proc/locks read to its end, a live pid, its REAL uid - as not root never blocks the return: it is ignored and logged; a dead pid, an unreadable or cut-short /proc/locks or any doubt counts as held; a set still refuses any holder); `unconfirmed` / `note` as above. `status` shows `cpu` (4.0, protocol 1.7): `agreement`, `floor`, `floor_source`, `write` (`ok` / `read-only`, the CPU's write gate checked WITHOUT reading the CO: status never sends an SMU command) and `write_why`, `session` (`null` or `state` `open` / `returning`, `uid`, `id`, `floor`, `cap`, `cores` with `core`, `start`, `cur`), `last_return` (`null` or `id`, `ok`, `why`, `at_boot_s`, `unconfirmed` / `note`, and - an ADDED field, protocol minor 7 unchanged; a reader that does not know it ignores it, an older service has none - `core0_unconfirmed`: `true` only when the session moved Core 0 (wrote it, or tried to: a set that timed out or got no answer counts, the service may have written it) to a value other than its start value, Core 0's start value was 0 and the return's read of 0 cannot be told from no answer; `ok` can still be `true` then, and a reader must NOT call the start values confirmed back; SRS's window and command line show red / say "NOT confirmed back", the author ruling of 2026-12-07 "core-0-at-0 = not confirmed back"; otherwise `false`), `earlier_boot` (`null`, or the record of an EARLIER boot - the PC went down while SRS had changed a CO, kept as `/var/lib/srs-burnerd/cpu-co-prev`, never written back; SRS checks at the next begin that the values are back -: `boot`, `uid`, `id`, `core` and `co` (the last write it names; `null` when none), `phase` (`open` / `writing` / `applied` / `returning`), `start` and `cur` (`core`, `co`), `time` (its last change, UTC); cleared when the same user begins a new session, or by a begin with `accept_current`). `last_return` may carry `saved` false and `saved_why` ("state not saved (disk full?)": the start values were written, the state folder could not be) |
| `{"method":"cpu_pm_read"}` (no fields; protocol 1.8, `cpu-pm-read-v1`, 4.0) | the ryzen_smu driver's PM table, raw: `version`, `codename`, `n` floats (`floats`, as text) and `age_ms`; READ only, no agreement. At most one fresh read a second **for each user** (the peer's user id): a second ask within the second gets the same answer and its age. Under SRS's one SMU lock. Without the driver, or when the table cannot be read, the answer is a refusal with a sentence (a driver loaded after the service started: restart the service once) |
| `{"method":"umc_read","channel":N}` (protocol 1.8, `umc-read-v1`, 4.0) | the named memory-controller (UMC) registers of channel N (`channel`, `channels`, `regs`: `name`, `off`, `value`, and `unstable` for a word whose two reads disagreed three times), `age_ms`. The request names a channel, never an address; only the named offsets 0x50000 - 0x50FFC of SRS's own list are read, each word twice, selected with a 4-byte write to the driver's `smn` file (an 8-byte write, a real write, has no code path). One SMN user at a time with srs-root (`/run/srs-smn.lock`, at most 2 s, then "busy"), then the SMU lock; cached one second per channel for the whole PC |
| `{"method":"msr_read"}` (optional `"msr":"0xC0010015"`; protocol 1.8, `msr-read-v1`, 4.0) | one MSR of SRS's compiled list, or the whole named list, on every CPU whose `/dev/cpu/N/msr` systemd opened read-only and handed over (`OpenFile=`, systemd 253 or newer): `msrs` (`msr`, `name`, `cpus` with the value or "not readable" per CPU) and `age_ms`. An MSR that is not on the list is refused before any file is touched. The list has no register that holds a kernel or physical address and no RAPL energy MSR (0xC0010299 - 0xC001029B; PLATYPUS). At most one fresh read of each MSR a second per user; a machine-check bank register only one at a time. The service has no capability, and a read-only descriptor cannot write |
| `{"method":"ec_read"}` (no fields; protocol 1.8, `ec-read-v1`, 4.0) | the embedded controller's 256 registers (`bytes`, hex text; `write_support` true / false / null; `warning` when `ec_sys` was loaded with writing allowed, a warning, not a refusal) and `age_ms`, read through debugfs (`ec0/io`) opened read-only, 4 registers at a time; a read still running after 5 s is `partial`, never shown as a full reading. At most one fresh read a second for the whole PC. `ec_sys` not loaded: `not-here` "the EC reader (ec_sys) is not loaded" (`pkexec srs-root --ec-sys load` loads it read only). Never a write, never a bank switch |
| `{"method":"nvme_ps_read"}` (no fields, any field is refused; protocol 1.10, `nvme-ps-read-v1`, 4.2.2) | every NVMe drive's current power state, READ only: `ok`, `age_ms` and `nvme`, a list with one entry per controller: `ctrl` (`nvme0`), `ok`, `ps` (the state's number), `npss` (the last state's number), `max_w` (the drive's **rated** maximum for that state in watts, `null` when it states none; never measured) and `nonop` (true for a sleeping, non-operational state, `null` for a state beyond the drive's table); a drive that cannot be read has `ok` false and a short `why` (`not live (resetting)`, `not a PCIe drive (tcp)`, `skipped for 10 minutes after a slow answer`, `still waiting for the drive's answer`, `Identify failed: ...`), and the others are still answered; at most 32 controllers, the lowest numbers first. Only two NVMe admin commands exist in the service (the allow-list): Identify Controller (opcode 0x06, CNS 1, a 4096-byte buffer) and Get Features (opcode 0x0A) for feature 0x02, every other field zero; every other command is refused before any ioctl. That list is the only limit: with `CAP_SYS_ADMIN` the kernel would pass any command (`man 8 srs-burnerd`, What CAP_SYS_ADMIN costs). Only controllers whose state is `live` and transport `pcie` are asked. No time limit of SRS's own: the kernel's (`nvme_core` `admin_timeout`, 60 s by default) applies, so SRS never makes the kernel reset a drive that is only slow; a controller that took more than 1 s or failed a command is skipped for 10 minutes (until its serial number and model change). The request waits at most 0.7 s for the drives and answers with what it has; a later request does not wait for a drive still being read from an earlier one (`still waiting` at once) and gives its late answer once when it has come. Stopping the service while a drive hangs can take up to the kernel's limit (60 s), as the command cannot be interrupted. At most one fresh read every 5 s for each user (the peer's user id); a second ask within 5 s gets the same answer with its age. While a read is still running, any ask from any user gets the last answer with its age, or `busy` before the first one, at once. (SRS's Power Usage page asks at most every 5 s, waits 30 s after a failed ask, keeps its rows on `busy`, and stops asking after `not-allowed`, `not-set-up` or `bad-settings` until the page is opened again; a system report asks once, waits at most 1 s, and shows each drive's **Power state** row in `[stornvme]` / `[secnvme]` (a drive slower than 0.7 s: `n/a (still waiting for the drive's answer)`), or no rows without an answer.) The unit holds `CAP_SYS_ADMIN` because the kernel allows Get Features only to a program that has it. An older service answers "unknown method" |
| `{"method":"cpu_boost_set","session":"...",...}` (at least one of `boost` true / false, `epp` a word, `max_mhz` 100 .. 10000 with optional `core`; `ignore_pstate_tool`; 4.0, ; protocol 1.9, `cpu-boost-tune-v1`) | boost, the energy preference (EPP) and each core's highest clock in the SAME CPU session as the CO: the kernel's own power files, no SMU message, no new agreement beyond the CPU agreement. Every check before any write; then each item: the record synced first, the write, the whole power state read back and compared. Refused with nothing written: `no-session`, `not-yours`, `cpu-session-returning`, `boost-read-only` (the power files cannot be read or written, passive mode, no boost switch), `epp-locked` (the PC's EPP is locked: performance governor, or a start EPP SRS cannot put back), `epp-unknown`, `no-such-core`, `outside-limits` ("Core N: X MHz is outside A MHz .. B MHz (its lowest clock and the top in effect now / after the boost change[, boost is off]); only its start value (S MHz) may be set outside them. Nothing was written"), `max-start-unknown` (boost was off at the start: the kernel hides the start request, so the highest clock is not changed; boost and EPP still can be), `pstate-tool-running` / `pstate-tool-new` (another program changes the kernel's power settings; `"ignore_pstate_tool":true` to carry on), `state-unwritable`, `sysfs-refused` (the kernel refused, nothing changed: the session stays open). A mismatch or a failed write that changed something ends the session with `readback-mismatch` / `write-failed`, `returned`, `differs` (`item`, `want`, `got`; a value that could not be read always differs) and `kinds`. Answer: `boost` (0/1), `epp`, `epp_locked`, `epp_why`, `cores` (`core`, `max_mhz`, `min_mhz`, `top_mhz`). `cpu_co_session_begin` also answers `boost` (the same object, or `null`), `boost_why` and `boost_code` (`null`, `cpu-boost-not-reset` - an earlier boot's session had changed boost / EPP / a highest clock and the kernel still shows those test values, or they cannot be compared now; begin again with `"accept_current":true` to keep the current values -, `boost-read-only` or `state-unwritable`), and `limits` (see `cpu_limits_set`). The return (end, safety stop, watchdog, restart, retries; no client request) is CO first, then the limits (see `cpu_limits_set`), then the clocks: the highest clocks that differ from their start, EPP, boost, a settle (up to 1 s per try, a failed read never counts, a missing nominal clock makes the try not clean), the highest clocks still off once more; up to 3 tries; `last_return.kinds` = `{"kind":"co"}`, then `{"kind":"lim",...}` when the session has a limits part, then `{"kind":"boost","ok","tries","touched"[,"why"][,"saved":false]}`; a failed kind says "restart the PC to get the BIOS values back" and does not stop the others. `status` "cpu" gains `boost` (`write` ok / read-only, `why`, `start` and `cur` as `{"boost","epp","cores":[{"core","max_mhz"}]}` or `null`, `epp_locked`, `epp_why`) and `agreement_needed`; `earlier_boot` gains `boost` (`null` for an A-format record, else `touched`, `start`, `cur`, `write`). Nothing is written at start; there is no boot apply for any CPU value |
| `{"method":"cpu_limits_set","session":"...",...}` (at least one of `ppt_w` 1 .. 5000, `tdc_a` 1 .. 2000, `edc_a` 1 .. 2000, `tctl_c` 30 .. 115; `ignore_smu_tool`; 4.0, ; protocol 1.9, `cpu-limits-tune-v1`) | The PBO limits (PPT watts, TDC and EDC amperes, Tctl degrees C) in the SAME CPU session as the CO and boost, through the SMU's limit messages (Zen 4 Raphael only). `cpu_co_session_begin` answers `limits`: the four start values read from the PM table (`ppt`, `tdc`, `edc`, `tctl`), `tjmax` `null` with `tjmax_source` `"none"` (this CPU's PM table has no fused maximum SRS reads, so Tctl is only ever lowered), `max` (the administrator's maxima from `cpu.conf`, or for PPT / TDC / EDC the session's start value when that is higher - so a BIOS "Motherboard" start of 1000 A can still be lowered; Tctl never above its start value), `floor` (40 W, 30 A, 40 A, 60 C), `read_only` (limits SRS will not change); or `null` with `limits_why` and `limits_code` (`limits-read-only`: no confirmed limit message; `limits-unreadable`: no driver, a PM table version SRS does not know - the table is then not read at all - or a limit out of range; `cpu-limits-not-reset`: an earlier boot's session had changed the limits and ANY limit it changed still reads its test value (a partial reset asks too) - the PC did not reset them, as after a kexec; restart the PC, or begin again with `"accept_current_limits":true` to keep the current values as the start values - `accept_current` does not answer this one and does not clear the limits evidence, so each record has its own answer; `state-unwritable`). The limits part does not depend on the boost part: a session whose `boost` is `null` can still change limits. A maximum of 0 is never "no maximum": nothing above the start value. Every check before any write. Refused with nothing written: `no-session`, `not-yours`, `cpu-session-returning`, `no-cpu-agreement` (the agreement of THIS build, version 2; version 1 unlocks no limit), `limits-read-only`, `limits-unreadable`, `outside-limits` ("PPT 39 W is outside the limits for it: lowest 40 W, highest 1000 W ..."; a limit's own start value is always allowed; PPT / TDC / EDC go up to the maximum or the start value, whichever is higher ("highest 1000 A (its start value)"); Tctl "only lower than the start value"), `smu-tool-new`, `smu-tool-running` (the session began beside an SMU program that still runs: "a limit change while it runs can restart the PC at once" - asked again before EVERY limit change; `"ignore_smu_tool":true` carries on for that change), `smu-tool-locked`, `limit-not-sent` (the service's own checks refused that limit at that moment, before any message went to the SMU: nothing was written and the session stays open; it is a refusal, never a safety stop), `state-unwritable` (after a limit of the same request was already written, the refusal carries `applied` - the four limits as read back - and says "Nothing more was sent"). Then each limit in the order PPT, TDC, EDC, Tctl (one already at its value is skipped): the record synced first (`lim_touched` 1, `lim_write` such as `ppt:120`), the limit message, ALL FOUR limits read back from the PM table (two agreeing real reads; every 50 ms for up to 1 s, at least one whole read; the PM table is read at most once a second, so on a real PC a read-back waits about 2 s per limit). A value outside the PM table's range never matches. Any difference in any of the four (a firmware clamp too) or a set error ends the session: `readback-mismatch` / `write-failed`, `returned`, `differs` (`what`, `want`, `got`; `got` `null` when not read), `kinds`. Answer: `{"limits":{"ppt","tdc","edc","tctl"}}` as read back. The return puts the limits back after the CO and before the clocks: each limit whose read value differs from its start (one SRS did not ask for too), each write read back on all four, up to 3 tries, only the start values; `last_return.kinds` gains `{"kind":"lim","ok","tries"[,"skipped":true][,"why"][,"saved":false]}` between `co` and `boost`. The record gains its own limits tier: `lim_start`, `lim_cur`, `lim_touched`, `lim_write` (all or none, with or without the boost lines; a record without them means "limits not touched"); an earlier boot's tier that changed a limit is kept as evidence (`cpu-limits-prev`) for the next begin's `cpu-limits-not-reset` check (cleared by its owner's or root's `accept_current_limits`, never by `accept_current`). `status` "cpu" gains `limits` (`write` ok / read-only, `why`, `max` with `tctl` `null` for no line, `floor`, `tjmax` `null`, `tjmax_source` `"not-read-yet"` before the first session of this service run, then `"none"`, `start` and `cur` or `null`); `earlier_boot` gains `limits` (`null`, or `touched`, `start`, `cur`, `write`). No SMU "get" message; status, `earlier_boot` and `--limits` never read the PM table |
| `{"method":"gpu_vf_snapshot","pci":"..."}` | an NVIDIA card's voltage / clock curve, READ only (NVAPI): `shaped`, `points` (`index`, `type`, `voltage_based`, `voltage_mv`, `clock_mhz`, `base_clock_mhz`, `offset_mhz`). Needs the accepted GPU tuning agreement (`no-agreement`): it loads NVAPI as root and calls undocumented entry points. `curve-unavailable` without NVAPI, and when another NVIDIA card sits on the same PCI bus number in another PCI domain or NVAPI lists two cards on that bus (NVAPI tells cards apart by the bus number only); an offset change still works then, and its note says the curve could not be checked. There is no curve write: Tux Burner's `gpu_apply_vf_offsets` is an unknown method |
| `gpu_apply_locked_core_clock` (`core_lock_min_mhz`, `core_lock_max_mhz`) | NVIDIA: lock the core clock (inside the supported clocks); SRS keeps its own record (`/var/lib/srs-burnerd/nv-lock-PCI`, this boot): NVML cannot read a lock back. The record is written first: if it cannot be, no lock is set (`write-failed`; with no state folder at all `state-unwritable`) |
| `gpu_reset_locked_core_clock` | NVIDIA: remove the core clock lock (NVML's reset) |
| `gpu_apply_voltage_offset` (`voltage_offset_mv`) | change the voltage offset |
| `gpu_apply_clock_offsets` (`sclk_offset_mhz`, `past_suggested_cap`; NVIDIA also `memory_offset_mhz`) | change the core clock offset (RDNA 4; NVIDIA: the core and / or memory clock offset, P-state 0) |
| `gpu_apply_memory_clock` (`mclk_max_mhz`) | change the highest memory clock |
| `gpu_apply_power_limit` (`power_limit_w`, `above_factory_power`) | change the power limit |
| `gpu_apply_settings` (any of the four, and the flags; NVIDIA: `sclk_offset_mhz`, `memory_offset_mhz`, `power_limit_w`) | change several at once, in one commit (NVIDIA: one NVML call each, memory offset, core offset, power limit last) |
| `gpu_reset_defaults` | back to factory settings (`r`, `c`, factory power limit; `r` puts the card's own fan settings back too). While LACT or CoolerControl controls the card's fan (`gpu_od/fan_ctrl` there, running or set to start) `r` is not used: `vo 0`, `s 0`, `c`, the factory power limit - the fan and the memory clock (RDNA 3: the core clock limits) are not written (on kernels before 7.3.9 the `c` can still put the memory clock back to factory while the file shows the old value; the `note` says so), and the `note` says "NOT reset: ..." with how to reset them (quit that program, then back to factory again); refused (`fan-staged`) on a card marked fan-staged. When the driver reports no factory power limit inside its range, no power limit is written and none is written back after the commit: the `note` says what the reset moved it to. NVIDIA: the clock lock and a memory clock lock removed, both offsets 0, the default power limit (NVML's exact default in milliwatts, read again right before that step; if that read fails the power step is left out and said) - every step tried, never undone; a lock reset NVML answers "not supported" (or has no call for) is "nothing to remove", a note, unless SRS holds a record of a lock it set |
| `gpu_apply_fan_curve` (`fan_curve` `"T:S,..."` with every point, `fan_full_c`) | set the fan curve (3.0, protocol 1.4): SRS's fan rules (`fan-unsafe`, also while zero RPM is on with a stop temperature above 50 C or not known), `fan_full_c` must be the curve's first 100 % temperature, the number the user typed (`not-confirmed`; missing: `bad-request`); hwmon `pwm1_enable` not 2 (RDNA 3, a fixed speed): `other-service`. The card is marked `fan-staged` (on disk) before the first point; `state-unwritable` when that cannot be written. Writes `P T S` for each point, then `c`, in `gpu_od/fan_ctrl/fan_curve`; reads it back. The answer's `note`: "the driver took this fan curve and committed it (above its last point the curve asks for full speed; how a real card's firmware follows a curve between and above its points is not checked yet)", and (4.2.1), on a card with a voltage offset, core clock offset or memory clock line, that on kernels before 7.3.9 this commit can put those back to factory while the file still shows them (the fan methods do not stage them again yet) |
| `gpu_apply_zero_rpm` (`zero_rpm` true/false, optional `zero_rpm_stop_c`) | zero RPM on or off, the stop temperature 50 C or lower inside the driver's range (`fan-unsafe`, `out-of-range`); on without `zero_rpm_stop_c` needs the card's own stop temperature known and 50 C or lower (`fan-unsafe`); the card is marked `fan-staged` (on disk) before the first write (`state-unwritable` when that cannot be written); the stop temperature (when given) is staged before `fan_zero_rpm_enable`, both must show SRS's values right before `c` in `fan_zero_rpm_enable` (`foreign-value`). A failed change that was committed is put back - but never zero RPM on with a stop temperature above 50 C or not known: then zero RPM is put off |
| `gpu_reset_fan` | the card's own fan curve and zero-RPM setting back: `r` in `fan_curve`, `fan_zero_rpm_stop_temperature`, `fan_zero_rpm_enable`, in that order (also when the curve file cannot be read as amdgpu prints it: `r` takes no numbers); a zero-RPM file that is there but cannot be read is not reset, and the answer is an error that names it (never "the card's own fan settings are back") |
| `set_boot_profile` (the card's `pci` and four ids, `name`, any of the four values; no flags) | keep the start-up profile (3.0, protocol 1.3): refused (nothing kept) without the agreement, with a limits file that cannot be used, with no state folder, for another card, a voltage offset deeper than the suggested floor (−110 mV, `below-suggested-floor`), and any value the planner would refuse without a confirmation flag (a power limit above factory or a clock offset above the suggested cap: `needs-confirmation`); `name` 1 to 48 of letters, digits, space and `- _ . + ( )`, shown only. Another user's start-up profile: `not-yours`; while an apply runs: `busy`. Outcome `set`. It is applied from the next boot on |
| `clear_boot_profile` (no fields) | forget the start-up profile (its user or root). Outcome `cleared`, or `none` when none was kept |
| `apply_boot_profile` (no fields) | apply it now, as an ordinary change with every check and no flag: at most once per boot; `lact-skipped` while LACT runs or is enabled; `skipped` for a refusal that passes, and once (code `unclean-shutdown`; it stays on, the next start after a clean one applies it again) after an unclean shutdown that followed a change by SRS; turned `off` after a GPU reset the kernel reports in a boot in which it was applied, an apply that never ended, a failed apply, a refusal that would not pass, another card. Answer: `outcome` (`none`, `applied`, `skipped`, `lact-skipped`, `already`, `off`, `failed`), `code` (the reason of a skip or refusal; `gpu-reset` with `applied` = written, but turned off because a reset was reported meanwhile), `message`, the change's own answer as `write`, and `boot_profile` |

Every change request names its card with `pci`, `vendor_id`, `device_id`, `subsystem_vendor_id` and
`subsystem_device_id` (as `gpu_capabilities` gives them, for example `"vendor_id":"0x1002"`) and may carry
`"override_lact": true` (honoured only when the administrator set `allow-lact-override=1`) - except the three fan
requests, which take no `override_lact` at all (an unknown field) and are refused while LACT runs or is set to
start (`lact-fan`: its socket, a `lact*` process in any case, or a `lactd.service` link in a `*.wants` folder under
`/etc`, `/run` or `/usr/lib` `systemd/system`) and while CoolerControl runs or is set to start (`other-service`: a
`coolercontrol*` process in any case, or a `coolercontrold.service` link there) and its settings control a graphics
card's fan or cannot be read (`status` reports `"coolercontrol":{"state":"none|reads-only|controls|unknown",
"devices":...,"text":...}`) - checked again right before every
fan commit. Numbers are plain whole
numbers; the flags are `true` or `false`. A change is refused, and nothing written, unless every check passes:
agreement accepted and limits file usable; Tux Burner's service (socket) and CoreCtrl's helper (process) not
running; the card and its ids (read through its held-open folder, again before the commit); not asleep (checked
before every write); LACT not running (its socket; or `override_lact`, when allowed); the driver's range; floor and no overvolt;
ceiling, and `past_suggested_cap` above +500 MHz; the memory clock not below the card's lowest (`OD_MCLK` `0:`);
power never above the card's maximum, and `above_factory_power` above its factory limit; and every OTHER value in the
driver's table inside the same limits, because the commit (`c`) sends the driver's whole staged table to the card
(code `foreign-value`, also checked again right before the commit). So while a value outside SRS's limits sits in the
card's table - for example LACT's -121 mV, below the -110 mV floor - every voltage, clock or memory-clock change that
does not set that value is refused, and so is a power-limit change alone (`foreign-value`: on some kernels a power-limit write may also send the driver's staged values - Linux 7.4 sends only the committed ones, other kernels were not checked - and SRS cannot tell a staged value from one the card already runs; checked again right before the power-limit write, where a table that cannot be read counts as not usable; the service's own write-back of a power limit and a tuning session's automatic return are not blocked). The OverDrive fan settings
(`gpu_od/fan_ctrl`: `fan_curve`, `fan_minimum_pwm`, the acoustic limits, the target temperature, zero RPM) are part
of the same table and the commit sends them too; a voltage, clock or power change never sets them (only the three fan
requests do), so it reads them at the start of a change and again right before every commit (afresh after `r`) and does not commit if one changed or cannot be read
(`foreign-value`, each file named with its old and new value). A fan value staged before the change started cannot
be told from the committed one (the driver shows only its staged table). The writes follow the order memory clock, core clock, voltage, commit, power limit. The
driver stages the first three and its file shows the staged table, so every named value is staged and committed, and
a refused stage leaves the card as it was, and the staged lines are set back
(staging only; a refused line too, since the driver assigns a memory clock before refusing it; exactly what the file
showed before, also a value below the floor such as LACT's -121 mV, which is only staged, never committed). Only SRS's own lines are set back: a value another program staged on one of them meanwhile is replaced
too (the answer says so), the other lines and the fan settings are left alone. A commit (`c` / `r`, also a fan commit) that reached the driver and then failed may have reached the card (amdgpu uploads the table before the step whose error it can return): it is handled as committed - the earlier values inside the limits are put back with a commit and read back, then the power limit is checked again (a commit can move it) and written back if it moved; "put back" only when it reads as before too; "how it was" is kept, the answer says the commit's result is not known. The tuning session's automatic return never puts back the values before it (the trial values): it commits the staged start values once more, and on a second error writes nothing more and says so. A refused power limit is read again,
since amdgpu sets the firmware's own limit before the step that can fail: if it moved, the earlier value is written
back (through the same checks) and the answer says what the card reads. An equal power limit
is not written. Every value is read back (a power limit above factory may read up to one step lower: SMU 14 keeps it
in whole percent of the firmware's own message limit, which the driver does not show, so the step is at most 1 % of
the value read, plus a watt); a failure after the commit puts the earlier values back (never
one outside the limits). `gpu_reset_defaults` is never undone. One change at a time (another waits up to 5 s, then
`busy`); at SIGTERM a running change is finished first; SIGHUP is ignored (nothing to reload). The answer lists `writes` (each with its `result`), `before`, `after`, `changed` and `also_committed` (the
other values of the driver's table the commit sent along, such as `mclk_min_mhz`; `{}` without a commit; the `note`
names them too). For a fan commit and the line-by-line factory reset it lists the values the driver's table showed:
those commits do not stage them again, so on Linux before 7.3.9 the commit may not keep them (see the 4.2.1 Known
limit). `sysreport-search burner plan --json` has the same `also_committed`.

**NVIDIA (3.0, protocol 1.5; UNTESTED on real cards).** NVML (`libnvidia-ml.so.1`) and NVAPI (`libnvidia-api.so.1`) are
loaded at run time, never linked, and only for a card the service found under `/sys/class/drm` with vendor `0x10de`,
the `nvidia` driver, awake - never on a PC without one. An NVIDIA change passes every check above that is not about
the OverDrive table, then: GreenWithEnvy (`gwe`) or `nvidia-settings` running = `other-service`; NVML's PCI ids for
that address must be the kernel's (`wrong-card` / `nvml-unavailable`), and NVML must still answer for the same card
(UUID, never shown) right before every write; SRS's NVIDIA limits (core offset at most +300 MHz with
`past_suggested_cap` above +150, memory offset at most +1000 MHz, power limit never above the default limit -
`above-factory` -, a lock inside the supported clocks); no voltage offset or highest memory clock (`not-supported`);
the LACT gate as for AMD; no offset while another program shaped the curve (`curve-shaped`). NVML is used only when
the library file that was loaded and its folder are root's alone and its driver version is the loaded `nvidia`
kernel module's (`/sys/module/nvidia/version`); else `nvml-unavailable` with the reason. (These checks run after the
library is loaded; what keeps another program's library out is that only root controls the service's library search
path, and that NVML is loaded only for an NVIDIA card the service found itself.) A failure to load or start NVML is
kept for 5 s. Before every write of a change of several steps the service looks again at the sleep state, the reset
watch, gwe / nvidia-settings, Tux Burner's socket, CoreCtrl's helper, LACT (unless `override_lact`) and NVML's
identity of the card, and before a power write it reads the factory limit again (a step refused there is
`write-failed`, with the reason); not for back to factory, the automatic return or a set-back. (AMD: the other tools are looked at
again right before the commit and the power write.) Power: whole watts rounded down from NVML's milliwatts (the
lowest rounded up); "never above factory" compares watts x 1000 with NVML's exact default. A tuning session keeps its start power limit in milliwatts too, so its automatic return (and a put-back after a failed change) writes it back exactly (250.5 W stays 250.5 W). A one-off NVML error when a step looks the card up again is asked once more right away. Values that cannot be true
(below 1 W, above 99999 W, a clock of 0 or above 100000 MHz) are not believed (`null`, "not readable"). Read back:
the offsets (within 15 MHz of what was written - a driver that rounds to its own step, a guess, untested - never
above SRS's ceiling; the `note` then says so) and the power limit (within 1 W); a lock cannot be read back
(`lock_read_back` false): SRS's record of it is written to the state folder before the lock is set (no record, no
lock: `write-failed`; no state folder at all: `state-unwritable`, before anything is written), and a record outside the card's clocks or of another boot is dropped. A
failed ordinary change puts back what NVML took (inside the limits); "another program may be changing this card" is
said only for a read-back mismatch. A card found asleep is not read through NVML again. **The two ways back** -
`gpu_reset_defaults`, and a change that only puts back the card's "how it was" values (the tuning session's automatic
return, and Go back to how it was: the service recognises such a request) - try every step and undo none: "...
did not fully work: ... Nothing is undone (each step that worked moves the card back)". gwe or nvidia-settings
running does not block back to factory or the automatic return (the `note`: "X was running; ... went ahead anyway
(it only moves the card back)"); Go back to how it was by hand is still refused while they run. At the automatic
return a start power limit above the card's factory limit now is left out ("the power limit of X W was left out: it
is above this card's factory limit now (Y W) ...") and the rest goes back; a session whose start power limit is
already above factory is begun only with `accept_no_return` (`no-auto-return`). A card NVML reports lost or needing
a reset gets nothing more and a `gpu-lost` reset event (the quiet wait; one per card in 5 s). The answers carry
`vendor` `nvidia` and `untested` true. No start-up profile for NVIDIA cards (`not-supported`). NVML is never asked
for a serial number. The unit's NVIDIA drop-in: see `--setup` above and `man 8 srs-burnerd`, NVIDIA.

A refusal is `{"ok":false,"error":"<a sentence>","code":"..."}` with the codes `not-set-up`, `not-allowed`,
`bad-settings`, `bad-request`, `no-card`, `too-long`, `busy`, and for changes `no-agreement`, `bad-limits`,
`other-service`, `wrong-card`, `asleep` (a sleeping card is not woken to be changed, also when it starts to sleep
during a change), `not-supported`, `lact-running`, `no-range`, `out-of-range`, `below-floor`,
`overvolt`, `above-ceiling`, `needs-confirmation`, `foreign-value`, `write-failed`, `read-back`, for NVIDIA
`nvml-unavailable`, `above-factory`, `curve-shaped`, `curve-unavailable` (and `no-agreement` for `gpu_vf_snapshot`; `state-unwritable` also when there is no state folder for a clock lock's record), and for the fan
`lact-fan`, `fan-unsafe`, `not-confirmed`, `unsupported` (no OverDrive fan files) and `fan-staged` (a fan curve
change did not finish and left points staged that `r` could not undo, or the service found the card's curve outside
SRS's fan rules at its start - never for the curve it saw right after its own `r` on that card, kept in
`/var/lib/srs-burnerd/fan-own` across boots: every voltage, clock or memory-clock change and every power-limit change (raising or lowering)
on that card is refused until a successful `r` - `gpu_reset_fan` or `gpu_reset_defaults`; neither is possible while LACT or CoolerControl controls the fan, so quit that program first - or a whole curve inside (a tuning session's automatic return of a power limit alone is not refused by it)
the rules that reads back as committed; kept in the state folder with the boot's id, so a restart of the service
keeps it and a reboot drops it; a record that cannot be trusted marks every card). A card
counts as asleep unless its `power/runtime_status` reads `active` (also when the file cannot be read).

Exit codes: 0 done; 1 it could not be done (also a limit past its default without `--i-accept-the-risk`); 2 a wrong
option, or not run as root.

For developers: `make test-burnerd` runs its tests on its test build (compiled with `-DSRS_BURNERD_TEST`,
never packaged), which alone reads `SRS_TESTING=1`, `SRS_TEST_SYSFS_ROOT`, `SRS_BURNERD_SOCKET`,
`SRS_BURNERD_CONFIG`, `SRS_BURNERD_SYSTEMCTL` and `SRS_BURNERD_TEST_IDLE_MS` (3.0: also `SRS_BURNERD_TEST_NVML_LIB`,
`SRS_BURNERD_TEST_NVAPI_LIB` - an absolute stand-in library, `tests/nvml_stub.c`; with none named nothing NVIDIA is loaded - and
`SRS_BURNERD_TEST_DROPIN`), and refuses to run without them;
the write tests run it on a made-up amdgpu driver (`tests/fake_sysfs.c`) that records every write, and compare it
with Tux Burner's service on the same requests (`make test-conformance TUX_BURNERD=...` against a live one).
`make fuzz-burnerd [FUZZ_SECONDS=60]` fuzzes the request reader and the write path with libFuzzer.

## `srs-sysreport`

```
srs-sysreport
```

No options. Writes `~/sysreports/sysreport-YYYYMMDD-HHMMSS/` (one file per tool plus `index.html`),
asks once for your password (pkexec) for the root sections, opens `index.html` in your browser and
prints:

```
Report written to: /home/you/sysreports/sysreport-20261017-050453
Search it with: sysreport-search find PATTERN   (or: sysreport-search id VVVV:DDDD)
```

The root part collects in a folder of its own and your account unpacks the files, so root never writes into your folder
(4.3.3). If you decline, or it does not finish, `root-sections-skipped.txt` says so.

## Exit codes (sysreport-search)

| Code | Meaning |
|---|---|
| 0 | Success; `find` found matches; `burn` passed; `memtest` green; `explain` read the logs or explained a line; `resets` shown; `co-search` finished, every searched core found and nothing makes it less certain |
| 1 | `resets`: the journal's list of start-ups could not be read; `co-search` finished but a core has no found value or something makes the result less certain; `find` found no matches; lookup or benchmark failed; `burn` failed; `memtest` red (errors found, also after a stop); `gpu-top` found no GPU or could not open one; `gpu-tune status` found no graphics card; `burner plan` would be refused; `burner apply` / `restore`: the GPU service refused or the change failed; `burner agree`: other words typed |
| 3 | Defined per command. `explain --line`: no line was explained (SRS does not know them yet). `co-search` (4.0): a **safety stop** (a core's CO was not what SRS set, a read failed, the service stopped for safety; not resumed), or the search ended with the start values **not confirmed back** (check every core's CO; restart the PC). `memtest` (4.0): orange or no verdict (no error found, but the pass is less certain) |
| 2 | Usage error (missing or unknown argument, bad value); `co-search` did not start (no agreement, no YES, a question that needs its flag, another load running); `find` found no report folder; `burn` had nothing to run; a benchmark or `memtest` was not started (answered No, or no terminal and no `--yes`, or a refusal); `burner apply` / `restore` sent nothing (no agreement, no terminal and no `--yes` / `--confirm`, cancelled, no GPU service, the service would refuse it, LACT names no profile for `restore lact`); `burner agree` without a terminal |
| 130 | `burn` stopped with Ctrl+C; `co-search` stopped (Ctrl+C, a signal, a Stop; resumable); `memtest` stopped by Ctrl+C, SIGTERM or SIGHUP and not red |
| (`cpu`) | `cpu` has its own codes: 0 done, nothing found; 1 a check found something or `mce` saw errors; 2 usage; 3 not possible here, refused by the load gate or not read completely; 130 a check was interrupted - see [`cpu`](#cpu---the-cpu-views-40-status-monitor-checks-and-machine-checks) |
| 10-15 | `gpu-burn --json` only: 10 stopped, 11 FAIL (compute errors, or wrong values read back from video memory), 12 could not start, 13 ended early (with `--load vram` also a run too short to read every part back), 14 a GPU reset in the kernel log (`--watch-kernel`), 15 the temperature limit - see [`gpu-burn`](#gpu-burn---gpu-burnin) |

## Environment variables

| Variable | Effect |
|---|---|
| `SRS_SMART_USB=1` | `srs-root`: include USB disks in SMART |
| `SRS_KWH_COST`, `SRS_CURRENCY` | Price per kWh and currency symbol for the kWh Cost item (default `$` 0.15) |
| `SRS_OPEN` | Same as `--gui-open=` |
| `SRS_POWER_DB`, `SRS_POWER_INI` | Power & Cost: use another history database / settings file instead of `~/.local/share/srs/power.db` and `~/.config/srs/power.ini` (for tests) |
| `SRS_DATA_DIR` | Folder holding `power-zip-rates.tsv` for the offline US ZIP price lookup (default: next to the program, then `/usr/share/srs-sysinfo`) |
| `SRS_DOC_DIR` | Folder holding `SRS-User-Guide.pdf` / `html/` for `guide`, F1 and the Guide button (default `/usr/share/doc/srs-sysinfo`) |
| `SRS_VULKAN_LIB` | GPU Benchmarks: open this file instead of `libvulkan.so.1` (a name that does not exist = "not installed"; for tests) |
| `SRS_HIP_LIB`, `SRS_CUDA_LIB`, `SRS_OPENCL_LIB` | GPU Burnin and the GPU Compute comparison: open this file instead of the ROCm / HIP, CUDA or OpenCL library (a name that does not exist = "not installed"; for tests). A CUDA library named here is loaded as named, also on a PC without an NVIDIA card |
| `SRS_TEST_CUDA_DIRS` | Tests only (with `SRS_TESTING=1`): the only folders in which the CUDA back end looks for `libcuda` / `libnvrtc` / `libcublas` (colon-separated), with `SRS_PCI_SYSFS` as the PCI device list that says whether the PC has an NVIDIA card (3.0) |
| `SRS_TEST_CLINFO` | Tests only, with `SRS_TESTING=1` (and a made-up root in `SRS_TEST_SYSFS_ROOT`): the absolute path of a stand-in `clinfo` that the report's OpenCL and DirectX pages run instead of the PC's own; without it a test never runs clinfo (4.0) |
| `SRS_TEST_SENSOR_LOG`, `SRS_TEST_SENSOR_LOG_INTERVAL`, `SRS_TEST_SENSOR_LOG_SECONDS`, `SRS_TEST_SENSOR_LOG_SENSORS` | Tests only, with `SRS_TESTING=1`: the Sensors tab starts a sensor log to this file when it opens, without the file chooser, every INTERVAL seconds (0.5), for SECONDS (0 = until Stop or SRS ends), only the columns matching SENSORS (4.2.1) |
| `SRS_TEST_ROCM_ANSWER` | Tests only, with `SRS_TESTING=1`: `allow` or `skip` answers the GUI's ROCm-on-RDNA4 question without a window (4.0) |
| `SRS_TEST_CUDA_CONF` | Tests only (with `SRS_TESTING=1`): a made-up `ld.so.conf` that replaces `/etc/ld.so.conf` and the system folders in that lookup (`LD_LIBRARY_PATH` still comes first) (3.0) |
| `SRS_HIP_RTC`, `SRS_CUDA_RTC`, `SRS_HIP_BLAS`, `SRS_CUDA_BLAS`, `SRS_CLBLAST_LIB` | Same, for the runtime compiler (hipRTC / NVRTC), the GEMM library (hipBLAS / cuBLAS) and CLBlast (for tests: `tests/gpu-stub-test.sh` runs against a fake runtime) |
| `SRS_HIP_BLASLT`, `SRS_CUDA_BLASLT` | Same, for the matrix-unit library of the GPU Compute comparison's "FP16 matrix multiply, vendor library, matrix units" row (hipBLASLt / cuBLASLt; 4.1). A name that does not exist makes that row "not available: hipBLASLt is not installed" (or cuBLASLt) |
| `SRS_CTK_DRY_RUN=1` | `cuda-toolkit --install` and the GUI's toolkit install show what they would run and run nothing (for tests) |
| `SRS_CTK_TOOL_DIRS` | Only together with `SRS_CTK_DRY_RUN=1`: look for the package manager, `sudo` and `pkexec` in these folders (colon-separated) instead of `/usr/bin`, `/usr/sbin`, `/bin`, `/sbin` (for tests: fake tools that are never run). Ignored otherwise |
| `SRS_OS_RELEASE`, `SRS_PCI_SYSFS`, `SRS_CTK_ROUTE`, `SRS_CTK_PACMAN_LOCK` | NVIDIA CUDA toolkit checks: read this file instead of `/etc/os-release`, this folder instead of `/sys/bus/pci/devices` (`SRS_PCI_SYSFS` only with `SRS_TESTING=1`, as everywhere in SRS), this route table instead of `/proc/net/route`, this lock file instead of pacman's `db.lck` (for tests: `tests/cuda-toolkit-test.sh`) |
| `SRS_GPUBURN_SIMPLE=1` | GPU Burnin uses the older tiled matrix multiply instead of the 2.4 register-blocked one (for comparing) |
| `SRS_GPU_WAVE=32` | GPU Compute comparison, ROCm / HIP and OpenCL (ROCm): build the FP32 own kernels for AMD's default of 32 threads per wave instead of 64 (for comparing with 2.5 and older) |
| `SRS_CL_XFER=plain` | GPU Compute comparison, OpenCL (Rusticl): upload and download with `clEnqueueWriteBuffer` / `ReadBuffer` as before 2.6, instead of a GPU copy from a system-memory buffer (for comparing) |
| `SRS_CL_TIMING=events` / `host` | GPU Compute comparison, OpenCL: time the kernels with the driver's event times on a profiling queue (`events`: every driver, as before 2.6) or on the host on a plain queue (`host`). Default: host on Rusticl, events elsewhere |
| `SRS_SPD_DIR` | Memory Timings: read the modules' SPD from `<dir>/<device>/eeprom` instead of `/sys/bus/i2c/drivers/spd5118` (for tests) |
| `XDG_DATA_HOME` | Update hardware lists keeps its copies in `$XDG_DATA_HOME/srs/lists` (default `~/.local/share/srs/lists`) |
| `SRS_GPU_SOFTWARE_ONLY=1` | GPU Benchmarks: refuse every Vulkan device that is not a software renderer such as lavapipe; GPU Burnin leaves HIP and CUDA out ("left out - software renderers only (no software renderer exists for HIP / CUDA)") and GPU Compute's columns say "left out: software renderers only"; neither starts them (for tests) |
| `SRS_BURNERD_SOCKET` | SRS Burner (GPU Tuning), only together with `SRS_TESTING=1`: the path of SRS's GPU service socket instead of `/run/srs-burnerd.sock` (for tests: srs-burnerd's test build, a fake service, or a path that does not exist). 3.0: replaces `SRS_TUX_BURNER_SOCKET` |
| `SRS_TEST_PROFILE_SCRIPT`, `SRS_TEST_PROFILE_LOG` | Tests only (3.0): the SRS Burner tab's Profiles page runs the test script line by line (choose a profile, press buttons, type into and answer its dialogs, screenshots) and writes what the page and its dialogs show to the log. Honoured only together with `SRS_TESTING=1`, an absolute `SRS_TEST_SYSFS_ROOT` and an absolute `SRS_BURNERD_SOCKET` that is not the real service's `/run/srs-burnerd.sock` |
| `SRS_TEST_BURNER_SCRIPT`, `SRS_TEST_BURNER_LOG` | Tests only (3.0): the SRS Burner tab's Try a setting page runs the test script line by line (stage values, press buttons, type into and answer its dialogs, screenshots) and writes what the page and every dialog show (texts, buttons, the default button) to the log. Honoured only together with `SRS_TESTING=1`, an absolute `SRS_TEST_SYSFS_ROOT` (a relative one is ignored by the card readers) and an absolute `SRS_BURNERD_SOCKET` that is not the real service's `/run/srs-burnerd.sock`, so never against the real card or service |
| `SRS_TEST_SEARCH_SCRIPT`, `SRS_TEST_SEARCH_LOG` | Tests only (3.0): the SRS Burner tab's search pages (Find a safe undervolt, Find a safe overclock, Find best efficiency, Find best VRAM speed) run the test script line by line and write what the page and its dialogs show to the log. Honoured only together with `SRS_TESTING=1`, an absolute `SRS_TEST_SYSFS_ROOT` and an absolute `SRS_BURNERD_SOCKET` that is not the real service's |
| `SRS_TEST_LIVE_SCRIPT`, `SRS_TEST_LIVE_LOG` | Tests only (3.0): the SRS Burner tab's live strip runs the test script line by line and writes what it shows to the log. Honoured only together with `SRS_TESTING=1` and an absolute `SRS_TEST_SYSFS_ROOT` |
| `PATH` (tests) | In any test mode (3.0; `SRS_TESTING=1`, a made-up `/sys`, or the GUI tests' private bus), "Go back to LACT's settings" runs only a stand-in named `lact` found first on `PATH`, never a program installed on the system (under `/usr`, `/bin`, `/sbin`, `/lib*`, `/opt`, `/snap`, `/var/lib/flatpak`, `/nix`, or the same file as `/usr/bin/lact`): the real LACT is never run |
| `SRS_TEST_SYSFS_ROOT` | GPU Tuning and GPU Burnin's sensors: a folder put in front of `/sys`, `/proc`, `/run`, `/etc` and `/usr` (for tests: a made-up graphics card). With it set and no `SRS_BURNERD_SOCKET`, the real service socket is not used. srs-burnerd's release build ignores it |
| `SRS_TEST_RUNENV_ROOT` | Test switch (the virtual machine / sandbox notice): a made-up `/` from which SRS reads `/proc/cpuinfo`, the DMI names, `/.flatpak-info`, the snap's `meta/snap.yaml`, a file `cpuid-hv` (the hypervisor's CPUID signature), `environ` (instead of the real environment) and `exe` (instead of `/proc/self/exe`). **Works only together with `SRS_TESTING=1`**; without it the switch is ignored, so a stray value in somebody's environment never makes SRS report a made-up machine (for tests: `tests/runenv-test.sh`, `tests/burner-try-test.sh`) |
| `SRS_TEST_VRAM_WRONG=N` | Tests only (3.0): GPU Burnin's VRAM pattern load puts N (1 to 16) known wrong values (the inverse of the pattern there) into one part of the filled memory, once - the run must count exactly N and stop. With `SRS_TEST_VRAM_WRONG_PART=K` into part K (default: the part checked next), `SRS_TEST_VRAM_WRONG_WORD=W` from word W of that part (default 13; the others 1024 words apart), `SRS_TEST_VRAM_WRONG_PASS=P` once the part was read back P times (default: before its next read-back), or `closing` (just before the closing check). Honoured only with `SRS_TESTING=1` and on a software renderer (lavapipe), never on a GPU |
| `SRS_TEST_VRAM_PART_KB=K` | Tests only (3.0): GPU Burnin's VRAM pattern load cuts its fill into parts of K KiB (a multiple of 16, at least 16), so a small fill has several parts. Honoured only with `SRS_TESTING=1` and on a software renderer (lavapipe), never on a GPU |
| `SRS_TEST_KMSG`, `SRS_TEST_KWATCH_TAIL_S` | `gpu-burn --watch-kernel`: read this text file instead of `/dev/kmsg`, and watch this many seconds after the load instead of 5 (for tests). **Both work only together with `SRS_TESTING=1`** (`SRS_TEST_KWATCH_TAIL_S` since 3.0: a search's step test inherits the environment, and a stray value changed every step's watch) |
| `SUDO_USER`, `PKEXEC_UID` | Used to find whose root-data cache to use when run as root |
